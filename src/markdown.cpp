#include "markdown.h"

#include <KSyntaxHighlighting/AbstractHighlighter>
#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Format>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/State>
#include <KSyntaxHighlighting/Theme>
#include <QCoreApplication>
#include <climits>
#include <QDir>
#include <QHash>
#include <QImageReader>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextTable>
#include <QUrl>

namespace Markdown {

namespace {

namespace KSH = KSyntaxHighlighting;

// For tr(): the renderer's few words go through the app's catalogs too.
struct Text {
    Q_DECLARE_TR_FUNCTIONS(Markdown)
};

// Which fenced code block a block belongs to, counted from 1: Qt's parser
// keeps no line between two fences one after the other.
constexpr int FenceProperty = QTextFormat::UserProperty + 1;
// A block that holds a drawn diagram, laid out at the image's own height.
constexpr int DiagramProperty = QTextFormat::UserProperty + 2;

bool isCode(const QTextBlockFormat &format) {
    return format.hasProperty(QTextFormat::BlockCodeFence) || format.hasProperty(QTextFormat::BlockCodeLanguage)
           || format.nonBreakableLines();
}

QString language(const QTextBlockFormat &format) {
    // The info string's first word: ```js title="x" is JavaScript.
    return format.stringProperty(QTextFormat::BlockCodeLanguage).trimmed().section(' ', 0, 0).toLower();
}

bool isMermaid(const QTextBlockFormat &format) {
    return isCode(format) && language(format) == QLatin1String("mermaid");
}

// Loading the syntax definitions' index takes a moment, so it happens once,
// the first time code is highlighted.
KSH::Repository &repository() {
    static KSH::Repository repository;
    return repository;
}

// The syntax for a fence's language, by name (python, Rust), by extension
// (py, rs, ts), or by file name (Dockerfile, Makefile).
KSH::Definition definitionFor(const QString &name) {
    static const QHash<QString, QString> aliases{
        {"shell", "sh"}, {"console", "sh"}, {"shellsession", "sh"}, {"c++", "cpp"}, {"golang", "go"},
        {"jsonc", "json"}, {"objc", "m"}, {"objective-c", "m"}, {"terraform", "tf"}, {"hcl", "tf"},
    };
    if (name.isEmpty() || name == QLatin1String("text") || name == QLatin1String("plaintext")
        || name == QLatin1String("txt"))
        return {};
    KSH::Repository &repo = repository();
    KSH::Definition definition = repo.definitionForName(name);
    if (!definition.isValid())
        definition = repo.definitionForFileName("file." + aliases.value(name, name));
    if (!definition.isValid())
        definition = repo.definitionForFileName(name);
    return definition;
}

// Highlights one line at a time, keeping what it found for render() to color.
class Highlighter : public KSH::AbstractHighlighter {
public:
    struct Span {
        int offset, length;
        KSH::Theme::TextStyle style;
    };

    KSH::State line(const QString &text, const KSH::State &state) {
        m_spans.clear();
        return highlightLine(text, state);
    }
    const QList<Span> &spans() const { return m_spans; }

protected:
    void applyFormat(int offset, int length, const KSH::Format &format) override {
        if (length > 0)
            m_spans.append({offset, length, format.textStyle()});
    }

private:
    QList<Span> m_spans;
};

QColor colorFor(KSH::Theme::TextStyle style, const Syntax &syntax) {
    using T = KSH::Theme;
    switch (style) {
    case T::Keyword:
    case T::ControlFlow:
        return syntax.keyword;
    case T::DataType:
    case T::Attribute:
        return syntax.type;
    case T::String:
    case T::VerbatimString:
    case T::SpecialString:
    case T::Char:
    case T::SpecialChar:
        return syntax.string;
    case T::DecVal:
    case T::BaseN:
    case T::Float:
    case T::Constant:
        return syntax.number;
    case T::Comment:
    case T::Documentation:
    case T::Annotation:
    case T::CommentVar:
    case T::RegionMarker:
    case T::Information:
        return syntax.comment;
    case T::Function:
        return syntax.function;
    case T::BuiltIn:
    case T::Extension:
    case T::Variable:
        return syntax.builtin;
    case T::Preprocessor:
    case T::Import:
        return syntax.preprocessor;
    case T::Alert:
    case T::Error:
    case T::Warning:
        return syntax.error;
    default:
        return {};
    }
}

bool isComment(KSH::Theme::TextStyle style) {
    return style == KSH::Theme::Comment || style == KSH::Theme::Documentation || style == KSH::Theme::CommentVar;
}

int quoteLevel(const QTextBlockFormat &format) {
    return format.property(QTextFormat::BlockQuoteLevel).toInt();
}

// The runs of consecutive blocks that pass test, as [first, last] positions,
// within the document's top frame only (not inside tables or lists' frames
// made earlier). With byFence, each fenced code block is a run of its own.
template<typename Test>
QList<QPair<int, int>> runs(QTextDocument *document, Test test, bool byFence = false) {
    QList<QPair<int, int>> found;
    int start = -1, end = -1, fence = 0;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        const bool inRoot = document->frameAt(block.position()) == document->rootFrame();
        const int blockFence = byFence ? block.blockFormat().intProperty(FenceProperty) : 0;
        if (start >= 0 && blockFence != fence) {
            found.append({start, end});
            start = -1;
        }
        if (inRoot && test(block.blockFormat())) {
            if (start < 0) {
                start = block.position();
                fence = blockFence;
            }
            end = block.position() + block.length() - 1;
        } else if (start >= 0) {
            found.append({start, end});
            start = -1;
        }
    }
    if (start >= 0)
        found.append({start, end});
    return found;
}

void frame(QTextDocument *document, const QPair<int, int> &run, const QTextFrameFormat &format) {
    QTextCursor cursor(document);
    cursor.setPosition(run.first);
    cursor.setPosition(run.second, QTextCursor::KeepAnchor);
    cursor.insertFrame(format);
}

void styleTables(QTextFrame *frame, const Style &style) {
    for (QTextFrame *child : frame->childFrames()) {
        if (auto *table = qobject_cast<QTextTable *>(child)) {
            QTextTableFormat format = table->format();
            format.setBorder(1);
            format.setBorderBrush(style.border);
            format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
            format.setBorderCollapse(true);
            format.setCellSpacing(0);
            format.setCellPadding(7);
            format.setTopMargin(6);
            format.setBottomMargin(14);
            table->setFormat(format);
        }
        styleTables(child, style);
    }
}

// How many lines each fenced code block in the source holds, in order, as
// the parser will make them blocks; an empty fence makes none, so it is left
// out. Fences in lists and quotes count too.
QList<int> fenceLengths(const QString &markdown) {
    static const QRegularExpression opening(QStringLiteral(R"(^(?:\s*>)*\s*(?:(?:[-*+]|\d{1,9}[.)])\s+)*(`{3,}|~{3,})(.*)$)"));
    static const QRegularExpression container(QStringLiteral(R"(^(?:\s*>)*\s*)"));
    QList<int> lengths;
    QString fence;
    int lines = 0;
    for (const QStringView line : QStringView(markdown).split(u'\n')) {
        if (fence.isEmpty()) {
            const auto match = opening.matchView(line);
            if (match.hasMatch() && !(match.captured(1).startsWith('`') && match.captured(2).contains('`'))) {
                fence = match.captured(1);
                lines = 0;
            }
            continue;
        }
        const QStringView rest = line.mid(container.matchView(line).capturedLength()).trimmed();
        if (rest.startsWith(fence) && rest.size() >= fence.size()
            && rest.toString().count(fence.at(0)) == rest.size()) {
            if (lines > 0)
                lengths.append(lines);
            fence.clear();
        } else {
            ++lines;
        }
    }
    if (!fence.isEmpty() && lines > 0)
        lengths.append(lines);
    return lengths;
}

// Numbers each fenced block's lines with their fence, from the source's
// count of lines in each.
void markFences(QTextDocument *document, const QString &markdown) {
    const QList<int> lengths = fenceLengths(markdown);
    QTextCursor cursor(document);
    cursor.beginEditBlock();
    int fence = 0, left = 0;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        if (!block.blockFormat().hasProperty(QTextFormat::BlockCodeFence))
            continue;
        if (left <= 0) {
            // A source the scan misread puts the rest in one last fence.
            left = fence < lengths.size() ? lengths.at(fence) : INT_MAX;
            ++fence;
        }
        --left;
        QTextBlockFormat format;
        format.setProperty(FenceProperty, fence);
        cursor.setPosition(block.position());
        cursor.mergeBlockFormat(format);
    }
    cursor.endEditBlock();
}

// Mermaid's messages run long; what a reader needs is the first line, and
// where in the source it went wrong.
QString shortError(const QString &error) {
    QStringList lines;
    for (const QString &line : error.split('\n', Qt::SkipEmptyParts)) {
        if (line.startsWith(QLatin1String("Expecting ")) || lines.size() == 3)
            break;
        lines << line;
    }
    return lines.join('\n');
}

// Each ```mermaid block becomes its drawn diagram, centered; one still being
// drawn stays code until it is, and one that can't be drawn says why below.
void drawDiagrams(QTextDocument *document, const Style &style) {
    if (!style.diagram)
        return;
    // Diagrams are drawn with 16px text, then sized to the reading font.
    const qreal fontScale = style.font.pointSizeF() > 0 ? style.font.pointSizeF() * 4 / 3 / 16 : 1.0;
    const auto found = runs(document, isMermaid, true);
    int number = int(found.size());
    for (auto it = found.rbegin(); it != found.rend(); ++it, --number) {
        QString source;
        for (QTextBlock block = document->findBlock(it->first); block.isValid() && block.position() <= it->second;
             block = block.next())
            source += block.text() + '\n';
        const Diagram diagram = style.diagram(source);
        QTextCursor cursor(document);
        if (!diagram.image.isNull()) {
            cursor.setPosition(it->first);
            cursor.setPosition(it->second, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
            QTextBlockFormat block;
            block.setAlignment(Qt::AlignHCenter);
            block.setTopMargin(4);
            block.setBottomMargin(14);
            block.setProperty(DiagramProperty, true);
            cursor.setBlockFormat(block);
            cursor.setBlockCharFormat(QTextCharFormat());
            const QUrl name(QStringLiteral("mermaid:diagram-%1").arg(number));
            document->addResource(QTextDocument::ImageResource, name, diagram.image);
            qreal width = diagram.image.width() / diagram.scale * fontScale;
            qreal height = diagram.image.height() / diagram.scale * fontScale;
            if (style.maxImageWidth > 0 && width > style.maxImageWidth) {
                height *= style.maxImageWidth / width;
                width = style.maxImageWidth;
            }
            QTextImageFormat image;
            image.setName(name.toString());
            image.setWidth(width);
            image.setHeight(height);
            cursor.insertImage(image);
        } else if (!diagram.error.isEmpty()) {
            cursor.setPosition(it->second);
            QTextCharFormat text;
            text.setForeground(style.muted);
            cursor.insertBlock(QTextBlockFormat(), text);
            // The first line says what went wrong; the rest point at where,
            // in monospace so the caret lines up.
            const QStringList lines = shortError(diagram.error).split('\n');
            cursor.insertText(Text::tr("This diagram can't be drawn: %1").arg(lines.first()));
            QTextCharFormat mono = text;
            mono.setFontFamilies({QStringLiteral("monospace")});
            mono.setFontFixedPitch(true);
            for (const QString &line : lines.mid(1)) {
                cursor.insertBlock(QTextBlockFormat(), mono);
                cursor.insertText(line);
            }
        }
    }
}

} // namespace

QString slug(const QString &heading) {
    QString out;
    for (const QChar c : heading.trimmed().toLower()) {
        if (c.isLetterOrNumber() || c == '-' || c == '_')
            out += c;
        else if (c == ' ')
            out += '-';
    }
    return out;
}

int anchorPosition(const QTextDocument *document, const QString &fragment) {
    const QString wanted = QUrl::fromPercentEncoding(fragment.toUtf8()).toLower();
    // GitHub numbers repeated headings: intro, intro-1, intro-2.
    QHash<QString, int> used;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        if (block.blockFormat().headingLevel() == 0)
            continue;
        QString anchor = slug(block.text());
        const int repeat = used.value(anchor);
        used[anchor] = repeat + 1;
        if (repeat > 0)
            anchor += '-' + QString::number(repeat);
        if (anchor == wanted)
            return block.position();
    }
    return -1;
}

void render(QTextDocument *document, const QString &markdown, const Style &style, const QString &baseFolder) {
    document->clear();
    document->setDefaultFont(style.font);
    document->setDocumentMargin(0);
    document->setMarkdown(markdown, QTextDocument::MarkdownDialectGitHub);
    markFences(document, markdown);
    drawDiagrams(document, style);

    QFont mono("monospace");
    mono.setStyleHint(QFont::Monospace);
    const qreal codeSize = style.font.pointSizeF() * 0.9;

    // Collect what to change first: changing a format splits and merges the
    // fragments being walked.
    struct Change {
        int start, end;
        QTextCharFormat format;
    };
    QList<Change> changes;
    QList<QPair<int, QTextBlockFormat>> blocks;
    // Code is highlighted line by line, each line carrying on from the last
    // of the same fence.
    const bool highlight = style.syntax.keyword.isValid();
    Highlighter highlighter;
    KSH::State state;
    int fence = 0;
    bool highlighting = false;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        QTextBlockFormat blockFormat = block.blockFormat();
        const bool code = isCode(blockFormat);
        const bool quote = quoteLevel(blockFormat) > 0;
        const int heading = blockFormat.headingLevel();
        if (code || blockFormat.boolProperty(DiagramProperty)) {
            blockFormat.setLineHeight(100, QTextBlockFormat::ProportionalHeight);
        } else {
            blockFormat.setLineHeight(135, QTextBlockFormat::ProportionalHeight);
            if (heading > 0) {
                blockFormat.setTopMargin(heading <= 2 ? 22 : 16);
                blockFormat.setBottomMargin(heading <= 2 ? 10 : 6);
            } else if (block.textList() == nullptr) {
                blockFormat.setBottomMargin(10);
            }
        }
        if (quote) {
            // The quote's frame pads it; the importer's indent would double it.
            blockFormat.setLeftMargin(0);
            blockFormat.setIndent(0);
        }
        blocks.append({block.position(), blockFormat});

        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            const QTextCharFormat current = fragment.charFormat();
            QTextCharFormat change;
            if (code || current.fontFixedPitch()) {
                change.setFontFamilies({mono.family(), "monospace"});
                change.setFontFixedPitch(true);
                change.setFontPointSize(codeSize);
                if (!code)
                    change.setBackground(style.codeBackground);
            }
            if (current.isAnchor()) {
                change.setForeground(style.accent);
                change.setFontUnderline(false);
            } else if (quote) {
                change.setForeground(style.muted);
            } else if (heading > 0) {
                change.setFontWeight(QFont::DemiBold);
            }
            if (current.isImageFormat() && style.maxImageWidth > 0) {
                // Scale a wide local image down to the reading width.
                QTextImageFormat image = current.toImageFormat();
                const QUrl url(image.name());
                const QString path = url.isLocalFile() ? url.toLocalFile()
                                     : url.isRelative() ? QDir(baseFolder).filePath(url.path())
                                                        : QString();
                const QSize size = path.isEmpty() ? QSize() : QImageReader(path).size();
                if (size.isValid() && size.width() > style.maxImageWidth) {
                    image.setWidth(style.maxImageWidth);
                    image.setHeight(qreal(size.height()) * style.maxImageWidth / size.width());
                    change = image;
                }
            }
            if (change.propertyCount() > 0)
                changes.append({fragment.position(), fragment.position() + fragment.length(), change});
        }

        const int blockFence = code && highlight ? blockFormat.intProperty(FenceProperty) : 0;
        if (blockFence != fence) {
            fence = blockFence;
            state = KSH::State();
            const KSH::Definition definition = fence > 0 ? definitionFor(language(blockFormat)) : KSH::Definition();
            highlighter.setDefinition(definition);
            highlighting = definition.isValid();
        }
        if (highlighting) {
            state = highlighter.line(block.text(), state);
            for (const Highlighter::Span &span : highlighter.spans()) {
                const QColor color = colorFor(span.style, style.syntax);
                if (!color.isValid())
                    continue;
                QTextCharFormat format;
                format.setForeground(color);
                if (isComment(span.style))
                    format.setFontItalic(true);
                changes.append({block.position() + span.offset, block.position() + span.offset + span.length, format});
            }
        }
    }

    QTextCursor cursor(document);
    cursor.beginEditBlock();
    for (const auto &[position, format] : blocks) {
        cursor.setPosition(position);
        cursor.setBlockFormat(format);
    }
    for (const Change &change : changes) {
        cursor.setPosition(change.start);
        cursor.setPosition(change.end, QTextCursor::KeepAnchor);
        cursor.mergeCharFormat(change.format);
    }
    cursor.endEditBlock();

    // Code and quotes go in frames, from the end so earlier positions hold.
    QTextFrameFormat codeFrame;
    codeFrame.setBackground(style.codeBackground);
    codeFrame.setPadding(12);
    codeFrame.setTopMargin(4);
    codeFrame.setBottomMargin(14);
    codeFrame.setBorder(0);
    const auto codeRuns = runs(document, isCode, true);
    for (auto it = codeRuns.rbegin(); it != codeRuns.rend(); ++it)
        frame(document, *it, codeFrame);

    // Rich text has no one-sided border, so a quote is a lighter shaded box.
    QTextFrameFormat quoteFrame;
    QColor quoteShade = style.codeBackground;
    quoteShade.setAlphaF(0.55);
    quoteFrame.setBackground(quoteShade);
    quoteFrame.setPadding(10);
    quoteFrame.setBorder(0);
    quoteFrame.setTopMargin(2);
    quoteFrame.setBottomMargin(12);
    const auto quoteRuns = runs(document, [](const QTextBlockFormat &f) { return quoteLevel(f) > 0; });
    for (auto it = quoteRuns.rbegin(); it != quoteRuns.rend(); ++it)
        frame(document, *it, quoteFrame);

    styleTables(document->rootFrame(), style);
}

} // namespace Markdown
