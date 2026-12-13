#include "codecolors.h"

#include <QProcess>
#include <QStandardPaths>

namespace {

// bat processes at once; a page of code blocks shouldn't start a hundred.
constexpr int parallel = 4;
// Highlighted blocks kept; a long session of edits would otherwise keep all.
constexpr int kept = 1024;
// Bigger blocks stay plain: highlighting them isn't worth the wait.
constexpr int largestBlock = 256 * 1024;
constexpr int timeoutMs = 5000;

// A fence's language as bat knows it: its own names and extensions cover
// most, and a few common fence names are spelled otherwise.
QString batLanguage(const QString &language) {
    static const QHash<QString, QString> aliases{
        {"shell", "sh"},      {"console", "sh"},   {"shellsession", "sh"}, {"zsh", "sh"},  {"c++", "cpp"},
        {"golang", "go"},     {"jsonc", "json"},   {"objc", "m"},          {"objective-c", "m"},
        {"terraform", "tf"},  {"hcl", "tf"},       {"docker", "Dockerfile"}, {"dockerfile", "Dockerfile"},
        {"makefile", "make"}, {"vue", "html"},     {"jsx", "js"},          {"tsx", "ts"},
    };
    return aliases.value(language, language);
}

} // namespace

CodeColors::CodeColors(const QString &program, QObject *parent) : QObject(parent), m_program(program) {
    if (m_program.isEmpty()) {
        m_program = QStandardPaths::findExecutable("bat");
        // Debian and Ubuntu call it batcat.
        if (m_program.isEmpty())
            m_program = QStandardPaths::findExecutable("batcat");
    }
    // Many blocks finish together; they show in one go.
    m_notify.setSingleShot(true);
    m_notify.setInterval(30);
    connect(&m_notify, &QTimer::timeout, this, &CodeColors::ready);
}

CodeColors::~CodeColors() {
    // Processes still running are children and stop with this.
    for (QProcess *process : findChildren<QProcess *>()) {
        process->disconnect(this);
        process->kill();
        process->waitForFinished(500);
    }
}

QList<Markdown::CodeSpan> CodeColors::spans(const QString &language, const QString &source) {
    if (m_program.isEmpty() || language.isEmpty() || source.size() > largestBlock)
        return {};
    const QString key = language + QChar(0) + source;
    if (const auto it = m_done.constFind(key); it != m_done.constEnd())
        return *it;
    if (!m_waiting.contains(key)) {
        m_waiting.insert(key);
        m_queued.append({key, batLanguage(language), source});
        runQueued();
    }
    return {};
}

void CodeColors::runQueued() {
    while (m_running < parallel && !m_queued.isEmpty()) {
        const Job job = m_queued.takeFirst();
        auto *process = new QProcess(this);
        ++m_running;
        // Its own settings, not the user's bat config: plain output, nothing
        // wrapped, tabs left as they are, in the terminal's colors.
        process->setProgram(m_program);
        process->setArguments({"--no-config", "--color=always", "--theme=base16", "--style=plain", "--paging=never",
                               "--wrap=never", "--tabs=0", "--italic-text=always", "--language", job.language});
        auto *timeout = new QTimer(process);
        timeout->setSingleShot(true);
        connect(timeout, &QTimer::timeout, process, [process] { process->kill(); });
        const auto done = [this, process, job](bool ok) {
            QList<Markdown::CodeSpan> found;
            if (ok) {
                QString text;
                found = parse(process->readAllStandardOutput(), &text);
                // Only spans over exactly the code that went in.
                if (text != job.source + '\n')
                    found.clear();
            }
            process->deleteLater();
            --m_running;
            finish(job.key, found);
            runQueued();
        };
        connect(process, &QProcess::finished, this, [process, done](int code, QProcess::ExitStatus status) {
            done(status == QProcess::NormalExit && code == 0);
            Q_UNUSED(process);
        });
        connect(process, &QProcess::errorOccurred, this, [process, done](QProcess::ProcessError error) {
            // A crash or kill also ends in finished(); only a failed start doesn't.
            if (error == QProcess::FailedToStart)
                done(false);
            Q_UNUSED(process);
        });
        process->start();
        // Ended by a newline, as a file is, so the last line ends as others do.
        process->write((job.source + '\n').toUtf8());
        process->closeWriteChannel();
        timeout->start(timeoutMs);
    }
}

void CodeColors::finish(const QString &key, const QList<Markdown::CodeSpan> &spans) {
    m_waiting.remove(key);
    if (m_done.size() >= kept)
        m_done.clear();
    m_done.insert(key, spans);
    m_notify.start();
}

QList<Markdown::CodeSpan> CodeColors::parse(const QByteArray &output, QString *text) {
    const QString in = QString::fromUtf8(output);
    QList<Markdown::CodeSpan> spans;
    Markdown::CodeSpan current;
    text->clear();
    const auto close = [&] {
        const int end = int(text->size());
        if (end > current.offset && (current.color >= 0 || current.bold || current.italic || current.underline))
            spans.append({current.offset, end - current.offset, current.color, current.bold, current.italic,
                          current.underline});
        current.offset = end;
    };
    for (qsizetype i = 0; i < in.size(); ++i) {
        if (in[i] != QChar(0x1b)) {
            *text += in[i];
            continue;
        }
        // ESC [ params m: anything else isn't what bat writes.
        const qsizetype end = in.indexOf('m', i);
        if (i + 1 >= in.size() || in[i + 1] != '[' || end < 0) {
            *text = QString();
            return {};
        }
        close();
        const QStringList params = in.mid(i + 2, end - i - 2).split(';');
        for (int p = 0; p < params.size(); ++p) {
            const int code = params[p].isEmpty() ? 0 : params[p].toInt();
            if (code == 0) {
                current = Markdown::CodeSpan{current.offset, 0, -1, false, false, false};
            } else if (code == 1) {
                current.bold = true;
            } else if (code == 3) {
                current.italic = true;
            } else if (code == 4) {
                current.underline = true;
            } else if (code == 22) {
                current.bold = false;
            } else if (code == 23) {
                current.italic = false;
            } else if (code == 24) {
                current.underline = false;
            } else if (code >= 30 && code <= 37) {
                current.color = code - 30;
            } else if (code >= 90 && code <= 97) {
                current.color = code - 90 + 8;
            } else if (code == 39) {
                current.color = -1;
            } else if (code == 38 && p + 2 < params.size() && params[p + 1] == QLatin1String("5")) {
                const int index = params[p + 2].toInt();
                current.color = index < 16 ? index : -1;
                p += 2;
            } else if (code == 38 && p + 4 < params.size() && params[p + 1] == QLatin1String("2")) {
                p += 4; // a 24-bit color: not one of the theme's, left plain
            }
        }
        i = end;
    }
    close();
    return spans;
}
