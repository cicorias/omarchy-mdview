#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

#include "markdown.h"

// Highlights fenced code with bat, which every Omarchy install has, in its
// "base16" theme: code comes back in the 16 terminal colors (comments in
// bright black), which the viewer shows in the Omarchy theme's. bat runs in the
// background; spans() answers from what it has already highlighted and
// queues the rest, and ready() tells when there is more. Without bat, code
// stays plain.
class CodeColors : public QObject {
    Q_OBJECT

public:
    // Tests pass their own program in place of bat; empty finds bat.
    explicit CodeColors(const QString &program = {}, QObject *parent = nullptr);
    ~CodeColors() override;

    // The colored spans of this code in this language, by offset into the
    // source; none while it is being highlighted, or when it can't be.
    QList<Markdown::CodeSpan> spans(const QString &language, const QString &source);

    bool available() const { return !m_program.isEmpty(); }
    // How many blocks are waiting to be highlighted.
    int pending() const { return int(m_waiting.size()); }

    // bat's colored output as plain text and the spans its escape codes
    // color; text is null when the output isn't text bat could have written.
    static QList<Markdown::CodeSpan> parse(const QByteArray &output, QString *text);

signals:
    // Code asked for earlier has been highlighted (or couldn't be).
    void ready();

private:
    struct Job {
        QString key;
        QString language;
        QString source;
    };
    void runQueued();
    void finish(const QString &key, const QList<Markdown::CodeSpan> &spans);

    QString m_program;
    QHash<QString, QList<Markdown::CodeSpan>> m_done;
    QSet<QString> m_waiting;
    QList<Job> m_queued;
    int m_running = 0;
    QTimer m_notify;
};
