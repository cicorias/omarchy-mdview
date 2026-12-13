#pragma once

#include <QColor>
#include <QFont>
#include <QImage>
#include <QList>
#include <QString>
#include <functional>

class QTextDocument;

// Renders GitHub-flavored Markdown into a QTextDocument with Qt's own parser
// (tables, task lists, strikethrough, autolinks), then styles what it made
// in the theme's colors: code in shaded boxes and highlighted by language,
// Mermaid diagrams drawn, quotes muted, tables ruled.
namespace Markdown {

// A drawn ```mermaid block: its image, with `scale` device pixels to each of
// the diagram's own, or why it couldn't be drawn. Neither while it is drawn.
struct Diagram {
    QImage image;
    qreal scale = 1;
    QString error;
};

// A run of highlighted code: its offset and length in the code, and how it
// shows; color is one of the 16 terminal colors, or -1 for the code's own.
struct CodeSpan {
    int offset = 0;
    int length = 0;
    int color = -1;
    bool bold = false;
    bool italic = false;
    bool underline = false;
};

struct Style {
    QFont font;
    QColor foreground;
    QColor muted;
    QColor accent;
    QColor codeBackground;
    QColor border;
    // Images wider than this are scaled down to fit; 0 leaves them be.
    int maxImageWidth = 0;
    // The theme's 16 terminal colors, which highlighted code is shown in.
    QList<QColor> terminal;
    // Highlights a fence's code in its language, as spans over the code;
    // none leaves it plain, as does no function at all.
    std::function<QList<CodeSpan>(const QString &language, const QString &code)> highlight;
    // Draws a ```mermaid block; without it the block shows as code.
    std::function<Diagram(const QString &source)> diagram;
};

void render(QTextDocument *document, const QString &markdown, const Style &style, const QString &baseFolder = {});

// GitHub's anchor for a heading: lower case, punctuation dropped, spaces as
// hyphens, so `[see](#getting-started)` finds "Getting Started".
QString slug(const QString &heading);

// The text position of the heading an in-page link points at, or -1.
int anchorPosition(const QTextDocument *document, const QString &fragment);

} // namespace Markdown
