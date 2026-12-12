#include "markdown.h"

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

bool isCode(const QTextBlockFormat &format) {
    return format.hasProperty(QTextFormat::BlockCodeFence) || format.hasProperty(QTextFormat::BlockCodeLanguage)
           || format.nonBreakableLines();
}

int quoteLevel(const QTextBlockFormat &format) {
    return format.property(QTextFormat::BlockQuoteLevel).toInt();
}

// The runs of consecutive blocks that pass test, as [first, last] positions,
// within the document's top frame only (not inside tables or lists' frames
// made earlier).
template<typename Test>
QList<QPair<int, int>> runs(QTextDocument *document, Test test) {
    QList<QPair<int, int>> found;
    int start = -1, end = -1;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        const bool inRoot = document->frameAt(block.position()) == document->rootFrame();
        if (inRoot && test(block.blockFormat())) {
            if (start < 0)
                start = block.position();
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
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        QTextBlockFormat blockFormat = block.blockFormat();
        const bool code = isCode(blockFormat);
        const bool quote = quoteLevel(blockFormat) > 0;
        const int heading = blockFormat.headingLevel();
        if (code) {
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
    const auto codeRuns = runs(document, isCode);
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
