#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// The apps installed on this desktop that can open a Markdown file, read from
// their .desktop entries the way the freedesktop specifications describe,
// and how to launch one on a file.
struct DesktopApp {
    QString id;      // "omawrite.desktop"
    QString name;    // "Omawrite"
    QString exec;
    QString icon;
    QString file;    // where the entry was read from
    bool terminal = false;
    bool noDisplay = false;
    QStringList mimeTypes;
    QStringList categories;
};

class DesktopApps {
public:
    // Tests pass their own data and config folders; empty means the XDG ones.
    explicit DesktopApps(const QStringList &dataDirs = {}, const QStringList &configDirs = {});

    // Every app that opens Markdown or plain text, or calls itself a text
    // editor (VS Code registers no text type), the default one first.
    QList<DesktopApp> markdownApps() const;
    // The desktop id of the default app for Markdown, or empty.
    QString defaultId() const;

    // The command line that opens file with app, as program and arguments.
    // A terminal app runs inside terminal.
    static QStringList command(const DesktopApp &app, const QString &file, const QString &terminal = "xdg-terminal-exec");
    static bool parse(const QString &path, const QString &id, DesktopApp *app);
    // Splits an Exec value into arguments, undoing its quoting.
    static QStringList splitExec(const QString &exec);

private:
    QStringList m_dataDirs;
    QStringList m_configDirs;
};
