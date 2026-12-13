#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextTable>
#include <QtTest>

#include "backend.h"
#include "codecolors.h"
#include "desktopapps.h"
#include "diagrams.h"
#include "filetree.h"
#include "markdown.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

bool put(const QString &path, const QByteArray &contents) {
    return QDir().mkpath(QFileInfo(path).absolutePath()) && write(path, contents);
}

// A folder of notes to read: a README linking into a docs folder, a folder
// with nothing to read, and one nobody reads in.
void makeNotes(const QString &root) {
    put(root + "/README.md", "# Notes\n\nSee [the guide](docs/guide.md#usage) and [intro](#intro).\n\n## Intro\n\nHello.\n");
    put(root + "/alpha.md", "# Alpha\n");
    put(root + "/notes.txt", "not markdown");
    put(root + "/docs/guide.md", "# Guide\n\n## Install\n\ntext\n\n## Usage\n\nmore\n");
    put(root + "/docs/deeper/more.markdown", "# More\n");
    put(root + "/images/logo.txt", "nothing to read");
    put(root + "/node_modules/pkg/README.md", "# skipped\n");
    put(root + "/.git/notes.md", "# hidden\n");
}

QStringList names(const FileTree &tree) {
    QStringList out;
    for (int i = 0; i < tree.count(); ++i)
        out << QString(tree.data(tree.index(i), FileTree::DepthRole).toInt() * 2, ' ')
                   + tree.data(tree.index(i), FileTree::NameRole).toString();
    return out;
}

QString appEntry(const QString &name, const QString &exec, const QString &extra) {
    return "[Desktop Entry]\nType=Application\nName=" + name + "\nExec=" + exec + "\n" + extra
           + "\n[Desktop Action new]\nName=New Window\nExec=other\n";
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class MarkdownViewerTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void treeListsFoldersWithMarkdownAndMarkdownFiles() {
        QTemporaryDir dir;
        makeNotes(dir.path());
        FileTree tree;
        tree.setRoot(dir.path());
        QCOMPARE(names(tree), (QStringList{"docs", "alpha.md", "README.md"}));
        QVERIFY(tree.isDirAt(0));

        tree.expand(0);
        QCOMPARE(names(tree), (QStringList{"docs", "  deeper", "  guide.md", "alpha.md", "README.md"}));
        tree.expand(1);
        QCOMPARE(names(tree), (QStringList{"docs", "  deeper", "    more.markdown", "  guide.md", "alpha.md", "README.md"}));
        QCOMPARE(tree.parentRow(2), 1);
        QCOMPARE(tree.parentRow(1), 0);
        QCOMPARE(tree.parentRow(0), -1);

        // Collapsing hides what is below, and reopening remembers it.
        tree.collapse(0);
        QCOMPARE(names(tree), (QStringList{"docs", "alpha.md", "README.md"}));
        tree.expand(0);
        QCOMPARE(tree.count(), 6);
        QCOMPARE(tree.firstFile(), dir.path() + "/README.md");
    }

    void treeSelectsThroughFolders() {
        QTemporaryDir dir;
        makeNotes(dir.path());
        FileTree tree;
        tree.setRoot(dir.path());
        tree.select(dir.path() + "/docs/deeper/more.markdown");
        QCOMPARE(tree.currentPath(), dir.path() + "/docs/deeper/more.markdown");
        QCOMPARE(tree.current(), 2);
        // Collapsing a folder around the selection selects the folder.
        tree.collapse(0);
        QCOMPARE(tree.current(), 0);
        QCOMPARE(tree.currentPath(), dir.path() + "/docs");
    }

    void treeFollowsTheDisk() {
        QTemporaryDir dir;
        makeNotes(dir.path());
        FileTree tree;
        tree.setRoot(dir.path());
        tree.expand(0);
        QCOMPARE(tree.count(), 5);
        QVERIFY(put(dir.path() + "/beta.md", "# Beta\n"));
        QTRY_COMPARE(tree.count(), 6);
        QVERIFY(put(dir.path() + "/docs/zeta.md", "# Zeta\n"));
        QTRY_COMPARE(tree.count(), 7);
        QVERIFY(QFile::remove(dir.path() + "/alpha.md"));
        QTRY_COMPARE(tree.count(), 6);
    }

    void headingsHaveGitHubAnchors() {
        QCOMPARE(Markdown::slug("Getting Started!"), QString("getting-started"));
        QCOMPARE(Markdown::slug("What's new in v2.0?"), QString("whats-new-in-v20"));
        QCOMPARE(Markdown::slug("snake_case and-dash"), QString("snake_case-and-dash"));

        QTextDocument document;
        Markdown::render(&document, "# Intro\n\ntext\n\n## Intro\n\nmore\n\n## Getting Started\n", {});
        QVERIFY(Markdown::anchorPosition(&document, "intro") >= 0);
        QVERIFY(Markdown::anchorPosition(&document, "intro-1") > Markdown::anchorPosition(&document, "intro"));
        QVERIFY(Markdown::anchorPosition(&document, "getting-started") > 0);
        QCOMPARE(Markdown::anchorPosition(&document, "missing"), -1);
    }

    void rendersGitHubFlavoredMarkdown() {
        QTextDocument document;
        Markdown::Style style;
        style.font.setPointSizeF(11);
        style.codeBackground = QColor("#222222");
        style.accent = QColor("#58a6ff");
        Markdown::render(&document,
                         "# Title\n\n"
                         "| Name | Value |\n|------|-------|\n| a | 1 |\n\n"
                         "- [x] done\n- [ ] todo\n\n"
                         "~~gone~~ and `code` and https://example.com\n\n"
                         "```cpp\nint main() {}\nreturn 0;\n```\n\n"
                         "> quoted\n",
                         style);
        const QString text = document.toPlainText();
        QVERIFY(text.contains("Title"));
        QVERIFY(text.contains("int main() {}"));

        bool table = false, code = false, quote = false;
        for (QTextFrame *frame : document.rootFrame()->childFrames()) {
            if (auto *t = qobject_cast<QTextTable *>(frame)) {
                table = t->rows() == 2 && t->columns() == 2;
            } else if (frame->frameFormat().background().color() == style.codeBackground) {
                code = QTextCursor(frame->firstCursorPosition()).block().text().contains("int main");
            } else if (frame->frameFormat().hasProperty(QTextFormat::BackgroundBrush)) {
                quote = QTextCursor(frame->firstCursorPosition()).block().text().contains("quoted");
            }
        }
        QVERIFY2(table, "a two by two table");
        QVERIFY2(code, "the code block in a shaded frame");
        QVERIFY2(quote, "the quote in a frame");

        bool checked = false, strike = false, link = false;
        for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
            checked = checked || block.blockFormat().marker() == QTextBlockFormat::MarkerType::Checked;
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QTextCharFormat format = it.fragment().charFormat();
                strike = strike || (format.fontStrikeOut() && it.fragment().text() == "gone");
                link = link || (format.isAnchor() && format.foreground().color() == style.accent);
            }
        }
        QVERIFY2(checked, "a checked task");
        QVERIFY2(strike, "strikethrough");
        QVERIFY2(link, "an autolink in the accent");
    }

    void highlightsCodeByItsLanguage() {
        QTextDocument document;
        Markdown::Style style;
        style.font.setPointSizeF(11);
        style.foreground = QColor("#eeeeee");
        for (int i = 0; i < 16; ++i)
            style.terminal << QColor::fromHsv(i * 20, 200, 200);
        // Colors "return" magenta and a span over two lines green, and says
        // what it was asked.
        QStringList asked;
        style.highlight = [&asked](const QString &language, const QString &code) {
            asked << language + ":" + code;
            QList<Markdown::CodeSpan> spans;
            if (const int at = int(code.indexOf("return")); at >= 0)
                spans.append({at, 6, 5, true, false, false});
            if (const int at = int(code.indexOf("\"\"\"")); at >= 0)
                spans.append({at, int(code.lastIndexOf("\"\"\"")) + 3 - at, 2, false, true, false});
            return spans;
        };
        Markdown::render(&document,
                         "```Python title=\"x\"\ndef f():\n    return 1\n```\n"
                         "```py\n\"\"\"one\ntwo\"\"\"\n```\n\n"
                         "```\nreturn plain\n```\n\n"
                         "`return` inline\n",
                         style);
        // A fence's lines joined as in the source, in its language; not a
        // fence without one, nor inline code.
        QCOMPARE(asked, (QStringList{"python:def f():\n    return 1", "py:\"\"\"one\ntwo\"\"\""}));

        const auto formatAt = [&document](const QString &word, int nth = 0) {
            int seen = 0;
            for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
                const int at = int(block.text().indexOf(word));
                if (at < 0 || seen++ < nth)
                    continue;
                QTextCursor cursor(&document);
                cursor.setPosition(block.position() + at + 1);
                return cursor.charFormat();
            }
            return QTextCharFormat();
        };
        QCOMPARE(formatAt("return").foreground().color(), style.terminal.at(5));
        QCOMPARE(formatAt("return").fontWeight(), int(QFont::Bold));
        QVERIFY(formatAt("def").foreground().color() != style.terminal.at(5));
        // Both lines of the span, and not past it.
        QCOMPARE(formatAt("one").foreground().color(), style.terminal.at(2));
        QCOMPARE(formatAt("two").foreground().color(), style.terminal.at(2));
        QVERIFY(formatAt("two").fontItalic());
        QVERIFY(formatAt("return", 1).foreground().color() != style.terminal.at(5));
        QVERIFY(formatAt("return", 2).foreground().color() != style.terminal.at(5));
    }

    void readsBatsColors() {
        QString text;
        auto spans = CodeColors::parse("\x1b[35mdef\x1b[0m f\x1b[1;34m(x)\x1b[0m \x1b[3;90m# c\x1b[0m\n", &text);
        QCOMPARE(text, QString("def f(x) # c\n"));
        QCOMPARE(spans.size(), 3);
        QCOMPARE(spans[0].offset, 0);
        QCOMPARE(spans[0].length, 3);
        QCOMPARE(spans[0].color, 5);
        QCOMPARE(spans[1].offset, 5);
        QCOMPARE(spans[1].color, 4);
        QVERIFY(spans[1].bold);
        QCOMPARE(spans[2].color, 8);
        QVERIFY(spans[2].italic);
        // 256-color indexes past the 16, and 24-bit colors, stay plain.
        spans = CodeColors::parse("\x1b[38;5;200ma\x1b[38;2;1;2;3mb\x1b[38;5;3mc\x1b[0m", &text);
        QCOMPARE(text, QString("abc"));
        QCOMPARE(spans.size(), 1);
        QCOMPARE(spans[0].offset, 2);
        QCOMPARE(spans[0].color, 3);
        // Not what bat writes: nothing.
        CodeColors::parse("a\x1b]0;title\x07", &text);
        QVERIFY(text.isNull());
    }

    void highlightsWithTheRealBat() {
        CodeColors colors;
        if (!colors.available())
            QSKIP("bat isn't installed");
        QSignalSpy ready(&colors, &CodeColors::ready);
        const QString code = "def greet(name):\n\treturn f\"hi {name}\"  # ünïcode";
        QVERIFY(colors.spans("python", code).isEmpty());
        QVERIFY(colors.spans("no-such-language", code).isEmpty());
        QCOMPARE(colors.pending(), 2);
        QTRY_COMPARE_WITH_TIMEOUT(colors.pending(), 0, 10000);
        QTRY_VERIFY(ready.count() >= 1);
        const QList<Markdown::CodeSpan> spans = colors.spans("python", code);
        QVERIFY(!spans.isEmpty());
        bool keyword = false;
        for (const Markdown::CodeSpan &span : spans) {
            QVERIFY(span.offset >= 0 && span.offset + span.length <= code.size() + 1);
            keyword = keyword || (code.mid(span.offset, span.length) == "def" && span.color >= 0);
        }
        QVERIFY2(keyword, "def colored");
        QVERIFY(colors.spans("no-such-language", code).isEmpty());
        QCOMPARE(colors.pending(), 0);
        // Fence names bat spells otherwise.
        QVERIFY(colors.spans("shell", "if true; then echo; fi").isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(colors.pending(), 0, 10000);
        QVERIFY(!colors.spans("shell", "if true; then echo; fi").isEmpty());
    }

    void drawsMermaidBlocksAsTheyArrive() {
        QTextDocument document;
        Markdown::Style style;
        style.font.setPointSizeF(12);
        style.muted = QColor("#777777");
        style.maxImageWidth = 300;
        Markdown::Diagram answer;
        QStringList asked;
        style.diagram = [&](const QString &source) {
            asked << source;
            return answer;
        };
        const QString markdown = "# Flow\n\n```mermaid\ngraph TD\nA-->B\n```\n\nafter\n";
        const auto images = [&document] {
            int count = 0;
            for (QTextBlock block = document.begin(); block.isValid(); block = block.next())
                for (auto it = block.begin(); !it.atEnd(); ++it)
                    count += it.fragment().charFormat().isImageFormat();
            return count;
        };

        // Still being drawn: the source shows as code.
        Markdown::render(&document, markdown, style);
        QCOMPARE(asked, QStringList{"graph TD\nA-->B\n"});
        QVERIFY(document.toPlainText().contains("A-->B"));
        QCOMPARE(images(), 0);

        // Drawn: an image in its place, scaled to the reading width.
        answer.image = QImage(1200, 600, QImage::Format_ARGB32);
        answer.image.fill(Qt::red);
        answer.scale = 2;
        Markdown::render(&document, markdown, style);
        QVERIFY(!document.toPlainText().contains("A-->B"));
        QVERIFY(document.toPlainText().contains("after"));
        QCOMPARE(images(), 1);
        for (QTextBlock block = document.begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it)
                if (it.fragment().charFormat().isImageFormat()) {
                    const QTextImageFormat image = it.fragment().charFormat().toImageFormat();
                    QCOMPARE(image.width(), 300.0);
                    QCOMPARE(image.height(), 150.0);
                    QVERIFY(!document.resource(QTextDocument::ImageResource, QUrl(image.name())).isNull());
                }

        // Failed: the code stays, with why below it.
        answer = Markdown::Diagram();
        answer.error = "Parse error on line 2";
        Markdown::render(&document, markdown, style);
        QVERIFY(document.toPlainText().contains("A-->B"));
        QVERIFY(document.toPlainText().contains("Parse error on line 2"));
    }

    void keepsFencesOneAfterAnotherApart() {
        // Qt's parser leaves nothing between two fences that touch, so each
        // is told apart by its lines in the source: in a list, in a quote,
        // with tildes, and empty.
        QTextDocument document;
        Markdown::Style style;
        style.font.setPointSizeF(11);
        style.codeBackground = QColor("#222222");
        QStringList asked;
        style.diagram = [&asked](const QString &source) {
            asked << source;
            return Markdown::Diagram();
        };
        Markdown::render(&document,
                         "```mermaid\ngraph TD\nA-->B\n```\n"
                         "```\n```\n"
                         "~~~mermaid\nsequenceDiagram\n~~~\n"
                         "```python\n\ndef f(): pass\n```\n"
                         "- item\n\n  ```sh\n  ls\n  ```\n\n"
                         "> ```c\n> int x;\n> ```\n",
                         style);
        // From the end, so earlier positions hold.
        QCOMPARE(asked, (QStringList{"sequenceDiagram\n", "graph TD\nA-->B\n"}));
        int codeFrames = 0;
        for (QTextFrame *frame : document.rootFrame()->childFrames())
            codeFrames += frame->frameFormat().background().color() == style.codeBackground;
        // Both diagrams still drawing, so code, and python, sh and c.
        QCOMPARE(codeFrames, 5);
    }

    void drawsMermaidWithTheRealRenderer() {
        Diagrams diagrams;
        QSignalSpy ready(&diagrams, &Diagrams::ready);
        const Diagrams::Look look{QColor("#101010"), QColor("#eeeeee"), QColor("#999999"), QColor("#ffcc00"),
                                  QColor("#222222"), QColor("#444444"), QString()};
        QVERIFY(diagrams.diagram("graph LR\n  A[Start] --> B[\"100%1 done\"]\n", look).image.isNull());
        QVERIFY(diagrams.diagram("graph LR\n  A[Start] -->\n", look).error.isEmpty());
        QCOMPARE(diagrams.pending(), 2);
        QTRY_COMPARE_WITH_TIMEOUT(diagrams.pending(), 0, 60000);
        QVERIFY(ready.count() >= 1);

        const Markdown::Diagram drawn = diagrams.diagram("graph LR\n  A[Start] --> B[\"100%1 done\"]\n", look);
        QVERIFY2(drawn.error.isEmpty(), qPrintable(drawn.error));
        QVERIFY(!drawn.image.isNull());
        QVERIFY(drawn.image.width() > drawn.image.height());
        // Drawn on a transparent background, in the look's colors.
        QCOMPARE(qAlpha(drawn.image.pixel(0, 0)), 0);
        const Markdown::Diagram broken = diagrams.diagram("graph LR\n  A[Start] -->\n", look);
        QVERIFY(broken.image.isNull());
        QVERIFY(!broken.error.isEmpty());
    }

    void findsTheAppsThatOpenMarkdown() {
        QTemporaryDir user, system, config;
        QVERIFY(put(system.path() + "/applications/omawrite.desktop",
                    appEntry("Omawrite", "omawrite %f", "MimeType=text/markdown;text/plain;").toUtf8()));
        QVERIFY(put(system.path() + "/applications/com.microsoft.VSCode.desktop",
                    appEntry("Visual Studio Code", "code %F", "Categories=TextEditor;Development;").toUtf8()));
        QVERIFY(put(system.path() + "/applications/code-url-handler.desktop",
                    appEntry("Code URL", "code --open-url %U", "NoDisplay=true\nCategories=TextEditor;").toUtf8()));
        QVERIFY(put(system.path() + "/applications/nvim.desktop",
                    appEntry("Neovim", "nvim %F", "Terminal=true\nMimeType=text/plain;").toUtf8()));
        QVERIFY(put(system.path() + "/applications/imv.desktop",
                    appEntry("Image Viewer", "imv %F", "MimeType=image/png;").toUtf8()));
        QVERIFY(put(system.path() + "/applications/obsolete.desktop",
                    appEntry("Obsolete", "old %f", "MimeType=text/markdown;").toUtf8()));
        QVERIFY(put(system.path() + "/applications/omarchy-mdview.desktop",
                    appEntry("Markdown Viewer", "omarchy-mdview %f", "MimeType=text/markdown;").toUtf8()));
        // The user's own entry hides the system's.
        QVERIFY(put(user.path() + "/applications/obsolete.desktop", "[Desktop Entry]\nHidden=true\n"));
        QVERIFY(put(config.path() + "/mimeapps.list",
                    "[Added Associations]\ntext/markdown=nvim.desktop;\n[Default Applications]\ntext/markdown=omawrite.desktop;\n"));

        DesktopApps apps({user.path(), system.path()}, {config.path()});
        QCOMPARE(apps.defaultId(), QString("omawrite.desktop"));
        QStringList found;
        for (const DesktopApp &app : apps.markdownApps())
            found << app.name;
        QCOMPARE(found, (QStringList{"Omawrite", "Neovim", "Visual Studio Code"}));
    }

    void buildsTheCommandForAnApp() {
        DesktopApp app;
        app.name = "Editor";
        app.icon = "editor";
        app.exec = "env \"FOO=a b\" editor --title=%c %i %F";
        QCOMPARE(DesktopApps::command(app, "/tmp/a b.md"),
                 (QStringList{"env", "FOO=a b", "editor", "--title=Editor", "--icon", "editor", "/tmp/a b.md"}));

        app.exec = "viewer %u";
        QCOMPARE(DesktopApps::command(app, "/tmp/a b.md"), (QStringList{"viewer", "file:///tmp/a b.md"}));

        // An entry that takes no file is given one; a terminal app gets a terminal.
        app.exec = "nvim";
        app.terminal = true;
        QCOMPARE(DesktopApps::command(app, "/tmp/x.md", "term"), (QStringList{"term", "nvim", "/tmp/x.md"}));
        QCOMPARE(DesktopApps::splitExec("a \"b \\\"c\\\"\"  d"), (QStringList{"a", "b \"c\"", "d"}));
    }

    void opensAFolderAndFollowsLinks() {
        QTemporaryDir dir, settings;
        makeNotes(dir.path());
        QTextDocument document;
        Backend backend(nullptr, nullptr, settings.filePath("omarchy-mdview.ini"));
        backend.attachDocument(&document);
        QSignalSpy scrolls(&backend, &Backend::scrollRequested);

        backend.open(dir.path());
        QCOMPARE(backend.rootPath(), dir.path());
        QCOMPARE(backend.currentFile(), dir.path() + "/README.md");
        QVERIFY(document.toPlainText().contains("Hello."));

        backend.followLink("#intro");
        QCOMPARE(scrolls.size(), 1);
        QVERIFY(scrolls.last().first().toInt() > 0);

        backend.followLink("docs/guide.md#usage");
        QCOMPARE(backend.currentFile(), dir.path() + "/docs/guide.md");
        QCOMPARE(backend.relativePath(), QString("docs/guide.md"));
        QCOMPARE(backend.tree()->currentPath(), dir.path() + "/docs/guide.md");
        QCOMPARE(scrolls.size(), 2);
        QCOMPARE(scrolls.last().first().toInt(), Markdown::anchorPosition(&document, "usage"));
        QVERIFY(backend.canGoBack());

        backend.back();
        QCOMPARE(backend.currentFile(), dir.path() + "/README.md");
        QVERIFY(backend.canGoForward());
        backend.forward();
        QCOMPARE(backend.currentFile(), dir.path() + "/docs/guide.md");

        // Other links go to their own apps.
        QList<QUrl> opened;
        backend.setUrlOpener([&](const QUrl &url) { opened << url; return true; });
        backend.followLink("https://omarchy.org");
        backend.followLink("../notes.txt");
        QCOMPARE(opened, (QList<QUrl>{QUrl("https://omarchy.org"), QUrl::fromLocalFile(dir.path() + "/notes.txt")}));

        // A file outside the folder opens without changing the navigator.
        QTemporaryDir elsewhere;
        QVERIFY(put(elsewhere.path() + "/away.md", "# Away\n"));
        backend.followLink(QUrl::fromLocalFile(elsewhere.path() + "/away.md").toString());
        QCOMPARE(backend.currentFile(), elsewhere.path() + "/away.md");
        QCOMPARE(backend.rootPath(), dir.path());
    }

    void opensAFileWithItsFolder() {
        QTemporaryDir dir, settings;
        makeNotes(dir.path());
        Backend backend(nullptr, nullptr, settings.filePath("omarchy-mdview.ini"));
        backend.open(dir.path() + "/docs/guide.md");
        QCOMPARE(backend.rootPath(), dir.path() + "/docs");
        QCOMPARE(backend.tree()->current(), backend.tree()->rowOf(dir.path() + "/docs/guide.md"));

        backend.open(dir.path() + "/missing.md");
        QVERIFY(backend.error().contains("missing.md"));
    }

    void reloadsWhenTheFileChanges() {
        QTemporaryDir dir, settings;
        makeNotes(dir.path());
        QTextDocument document;
        Backend backend(nullptr, nullptr, settings.filePath("omarchy-mdview.ini"));
        backend.attachDocument(&document);
        backend.open(dir.path() + "/alpha.md");
        QVERIFY(document.toPlainText().contains("Alpha"));

        // Saved the way editors do: a new file renamed over the old one.
        QVERIFY(write(dir.path() + "/alpha.md.new", "# Changed\n"));
        QVERIFY(QFile::remove(dir.path() + "/alpha.md"));
        QVERIFY(QFile::rename(dir.path() + "/alpha.md.new", dir.path() + "/alpha.md"));
        QTRY_VERIFY(document.toPlainText().contains("Changed"));
        QVERIFY(QFile::remove(dir.path() + "/alpha.md"));
        QTRY_VERIFY(backend.error().contains("moved or deleted"));
        QVERIFY(write(dir.path() + "/alpha.md", "# Back again\n"));
        backend.reload();
        QVERIFY(backend.error().isEmpty());
        QVERIFY(document.toPlainText().contains("Back again"));
    }

    void remembersWhereItWas() {
        QTemporaryDir dir, settings;
        makeNotes(dir.path());
        {
            Backend backend(nullptr, nullptr, settings.filePath("omarchy-mdview.ini"));
            QVERIFY(!backend.restore());
            backend.open(dir.path() + "/docs/guide.md");
            backend.zoomIn();
            backend.setNavigatorVisible(false);
        }
        Backend backend(nullptr, nullptr, settings.filePath("omarchy-mdview.ini"));
        QVERIFY(backend.restore());
        QCOMPARE(backend.rootPath(), dir.path() + "/docs");
        QCOMPARE(backend.currentFile(), dir.path() + "/docs/guide.md");
        QVERIFY(qAbs(backend.zoom() - 1.1) < 0.001);
        QVERIFY(!backend.navigatorVisible());
    }

    void opensFilesInOtherApps() {
        QTemporaryDir dir, settings, data, config;
        makeNotes(dir.path());
        QVERIFY(put(data.path() + "/applications/omawrite.desktop",
                    appEntry("Omawrite", "omawrite %f", "MimeType=text/markdown;").toUtf8()));
        QVERIFY(put(data.path() + "/applications/code.desktop",
                    appEntry("Code", "code --reuse-window %F", "Categories=TextEditor;").toUtf8()));
        QVERIFY(put(config.path() + "/mimeapps.list", "[Default Applications]\ntext/markdown=omawrite.desktop\n"));

        Backend backend(nullptr, nullptr, settings.filePath("omarchy-mdview.ini"), DesktopApps({data.path()}, {config.path()}));
        QStringList launched;
        QString folder;
        backend.setLauncher([&](const QString &program, const QStringList &arguments, const QString &in) {
            launched = QStringList{program} + arguments;
            folder = in;
            return true;
        });
        QList<QUrl> opened;
        backend.setUrlOpener([&](const QUrl &url) { opened << url; return true; });

        const QVariantList apps = backend.markdownApps();
        QCOMPARE(apps.size(), 2);
        QCOMPARE(apps.first().toMap().value("name").toString(), QString("Omawrite"));
        QVERIFY(apps.first().toMap().value("isDefault").toBool());

        const QString file = dir.path() + "/docs/guide.md";
        backend.openWith("code.desktop", file);
        QCOMPARE(launched, (QStringList{"code", "--reuse-window", file}));
        QCOMPARE(folder, dir.path() + "/docs");
        backend.openWithDefault(file);
        QCOMPARE(launched, (QStringList{"omawrite", file}));

        backend.showInFileManager(file);
        backend.showInFileManager(dir.path() + "/docs");
        QCOMPARE(opened, (QList<QUrl>{QUrl::fromLocalFile(dir.path() + "/docs"), QUrl::fromLocalFile(dir.path() + "/docs")}));

        backend.setLauncher([](const QString &, const QStringList &, const QString &) { return false; });
        backend.openWith("code.desktop", file);
        QVERIFY(backend.notice().contains("Code"));
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir, notes, data;
        makeNotes(notes.path());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(&theme, nullptr, dir.filePath("omarchy-mdview.ini"), DesktopApps({data.path()}, {data.path()}));
        backend.setLauncher([](const QString &, const QStringList &, const QString &) { return true; });
        backend.setUrlOpener([](const QUrl &) { return true; });

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Nothing open: the welcome, and no navigator.
        auto *welcome = item(window->contentItem(), "welcome");
        auto *navigator = item(window->contentItem(), "navigator");
        QVERIFY(welcome && navigator);
        QVERIFY(welcome->isVisible());
        QVERIFY(!navigator->isVisible());

        backend.open(notes.path());
        QVERIFY(!welcome->isVisible());
        QVERIFY(navigator->isVisible());
        auto *viewer = item(window->contentItem(), "viewer");
        QVERIFY(viewer);
        QTRY_VERIFY(viewer->property("text").toString().contains("Hello."));
        QCOMPARE(item(window->contentItem(), "rootName")->property("text").toString(), QFileInfo(notes.path()).fileName());

        // The arrows move through the files and open them; Right opens a folder.
        QCOMPARE(backend.tree()->current(), 2);
        QTest::keyClick(window, Qt::Key_Up);
        QCOMPARE(backend.currentFile(), notes.path() + "/alpha.md");
        QTRY_VERIFY(viewer->property("text").toString().contains("Alpha"));
        QTest::keyClick(window, Qt::Key_Up);
        QCOMPARE(backend.tree()->current(), 0);
        QTest::keyClick(window, Qt::Key_Right);
        QCOMPARE(backend.tree()->count(), 5);
        QTest::keyClick(window, Qt::Key_Right);
        QCOMPARE(backend.tree()->current(), 1);
        QTest::keyClick(window, Qt::Key_Left);
        QCOMPARE(backend.tree()->current(), 0);
        QTest::keyClick(window, Qt::Key_Left);
        QCOMPARE(backend.tree()->count(), 3);

        // B hides the navigator and brings it back.
        QTest::keyClick(window, Qt::Key_B);
        QTRY_VERIFY(!navigator->isVisible());
        QTest::keyClick(window, Qt::Key_B);
        QTRY_VERIFY(navigator->isVisible());

        // The context menu for the selected row.
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(backend.currentFile(), notes.path() + "/alpha.md");
        auto *fileMenu = window->findChild<QObject *>("fileMenu");
        QVERIFY(fileMenu);
        QTest::keyClick(window, Qt::Key_Menu);
        QTRY_VERIFY(fileMenu->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!fileMenu->property("visible").toBool());

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // A file that goes away says so where the document was.
        QVERIFY(QFile::remove(notes.path() + "/alpha.md"));
        QTRY_VERIFY(item(window->contentItem(), "placeholder")->isVisible());
        QVERIFY(item(window->contentItem(), "placeholder")->property("text").toString().contains("alpha.md"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

// QTEST_MAIN, with the attribute the app sets for Qt WebEngine first.
int main(int argc, char *argv[]) {
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    QGuiApplication app(argc, argv);
    app.setAttribute(Qt::AA_Use96Dpi, true);
    QTEST_SET_MAIN_SOURCE_PATH
    MarkdownViewerTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "omarchy-mdview_tests.moc"
