#pragma once

#include <QColor>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QString>

#include "markdown.h"

class QWebEnginePage;
class QWebEngineProfile;
class QWebEngineUrlRequestInterceptor;

// Draws ```mermaid blocks with the Mermaid library in a hidden, offline web
// page, started the first time a diagram is asked for. Drawing is
// asynchronous: diagram() answers from what is already drawn and queues the
// rest, and ready() tells when there is more to show.
class Diagrams : public QObject {
    Q_OBJECT

public:
    // The colors and font a diagram is drawn in; a change draws it again.
    struct Look {
        QColor background;
        QColor foreground;
        QColor muted;
        QColor accent;
        QColor surface;
        QColor border;
        QString fontFamily;
    };

    explicit Diagrams(QObject *parent = nullptr);
    ~Diagrams() override;

    // The diagram for this source, drawn or failed; neither while it is
    // being drawn.
    Markdown::Diagram diagram(const QString &source, const Look &look);

    // How many diagrams are waiting to be drawn.
    int pending() const { return int(m_waiting.size()); }

signals:
    // Diagrams asked for earlier have been drawn (or failed).
    void ready();

private:
    void start();
    void drawQueued();
    void take();
    void failAll(const QString &error);

    struct Job {
        int id;
        QString key;
        QString source;
        QString config;
    };
    QHash<QString, Markdown::Diagram> m_done;
    QHash<int, QString> m_drawing;
    QList<Job> m_queued;
    QSet<QString> m_waiting;
    QTimer m_timeout;
    int m_nextId = 1;
    bool m_loaded = false;
    QWebEngineProfile *m_profile = nullptr;
    QWebEnginePage *m_page = nullptr;
    QWebEngineUrlRequestInterceptor *m_interceptor = nullptr;
};
