#pragma once

#include <QColor>
#include <QFont>
#include <QString>

class QTextDocument;

// Renders GitHub-flavored Markdown into a QTextDocument with Qt's own parser
// (tables, task lists, strikethrough, autolinks), then styles what it made
// in the theme's colors: code in shaded boxes, quotes muted, tables ruled.
namespace Markdown {

struct Style {
    QFont font;
    QColor foreground;
    QColor muted;
    QColor accent;
    QColor codeBackground;
    QColor border;
    // Images wider than this are scaled down to fit; 0 leaves them be.
    int maxImageWidth = 0;
};

void render(QTextDocument *document, const QString &markdown, const Style &style, const QString &baseFolder = {});

// GitHub's anchor for a heading: lower case, punctuation dropped, spaces as
// hyphens, so `[see](#getting-started)` finds "Getting Started".
QString slug(const QString &heading);

// The text position of the heading an in-page link points at, or -1.
int anchorPosition(const QTextDocument *document, const QString &fragment);

} // namespace Markdown
