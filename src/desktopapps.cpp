#include "desktopapps.h"

#include <QCollator>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QSet>
#include <QTextStream>
#include <QUrl>

namespace {

const QStringList markdownTypes{"text/markdown", "text/x-markdown"};

QStringList xdgDirs(const char *homeVariable, const QString &homeFallback, const char *dirsVariable,
                    const QString &dirsFallback) {
    QString home = qEnvironmentVariable(homeVariable);
    if (home.isEmpty())
        home = QDir::homePath() + homeFallback;
    QStringList dirs{home};
    const QString more = qEnvironmentVariable(dirsVariable, dirsFallback);
    for (const QString &dir : more.split(':', Qt::SkipEmptyParts))
        dirs << dir;
    return dirs;
}

// The general escapes of a desktop entry's string values.
QString unescape(const QString &value) {
    QString out;
    for (int i = 0; i < value.size(); ++i) {
        if (value[i] == '\\' && i + 1 < value.size()) {
            const QChar c = value[++i];
            out += c == 's' ? QChar(' ') : c == 'n' ? QChar('\n') : c == 't' ? QChar('\t') : c == 'r' ? QChar('\r') : c;
        } else {
            out += value[i];
        }
    }
    return out;
}

QStringList list(const QString &value) {
    QStringList items;
    for (const QString &item : value.split(';', Qt::SkipEmptyParts))
        items << item.trimmed();
    return items;
}

} // namespace

DesktopApps::DesktopApps(const QStringList &dataDirs, const QStringList &configDirs)
    : m_dataDirs(!dataDirs.isEmpty() ? dataDirs : xdgDirs("XDG_DATA_HOME", "/.local/share", "XDG_DATA_DIRS", "/usr/local/share:/usr/share")),
      m_configDirs(!configDirs.isEmpty() ? configDirs : xdgDirs("XDG_CONFIG_HOME", "/.config", "XDG_CONFIG_DIRS", "/etc/xdg")) {}

bool DesktopApps::parse(const QString &path, const QString &id, DesktopApp *app) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    // Names in the Omarchy language when the entry has them.
    const QString locale = QLocale().name();
    const QString language = locale.section('_', 0, 0);
    QString name, localName, languageName, type;
    bool hidden = false;
    bool inEntry = false;
    QTextStream in(&file);
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.startsWith('[')) {
            // Actions come after the main group; stop there.
            if (inEntry)
                break;
            inEntry = line == "[Desktop Entry]";
            continue;
        }
        if (!inEntry || line.startsWith('#'))
            continue;
        const int eq = line.indexOf('=');
        if (eq < 0)
            continue;
        const QString key = line.left(eq).trimmed();
        const QString value = unescape(line.mid(eq + 1).trimmed());
        if (key == "Name")
            name = value;
        else if (key == "Name[" + locale + "]")
            localName = value;
        else if (key == "Name[" + language + "]")
            languageName = value;
        else if (key == "Exec")
            app->exec = value;
        else if (key == "Icon")
            app->icon = value;
        else if (key == "Type")
            type = value;
        else if (key == "Terminal")
            app->terminal = value == "true";
        else if (key == "NoDisplay")
            app->noDisplay = value == "true";
        else if (key == "Hidden")
            hidden = value == "true";
        else if (key == "MimeType")
            app->mimeTypes = list(value);
        else if (key == "Categories")
            app->categories = list(value);
    }
    app->id = id;
    app->file = path;
    app->name = !localName.isEmpty() ? localName : !languageName.isEmpty() ? languageName : name;
    return !hidden && type == "Application" && !app->exec.isEmpty() && !app->name.isEmpty();
}

QString DesktopApps::defaultId() const {
    // mimeapps.list, in the order the specification gives: config folders,
    // then the applications folders.
    QStringList files;
    for (const QString &dir : m_configDirs)
        files << dir + "/mimeapps.list";
    for (const QString &dir : m_dataDirs)
        files << dir + "/applications/mimeapps.list";
    for (const QString &type : markdownTypes) {
        for (const QString &path : files) {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
                continue;
            bool inDefaults = false;
            QTextStream in(&file);
            while (!in.atEnd()) {
                const QString line = in.readLine().trimmed();
                if (line.startsWith('[')) {
                    inDefaults = line == "[Default Applications]";
                } else if (inDefaults && line.startsWith(type + '=')) {
                    const QStringList ids = list(line.mid(type.size() + 1));
                    if (!ids.isEmpty())
                        return ids.first();
                }
            }
        }
    }
    return {};
}

QList<DesktopApp> DesktopApps::markdownApps() const {
    QList<DesktopApp> apps;
    QSet<QString> seen;
    for (const QString &dir : m_dataDirs) {
        const QString applications = dir + "/applications";
        QDirIterator it(applications, {"*.desktop"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            // The desktop id: the path under applications/, with / as -.
            QString id = path.mid(applications.size() + 1);
            id.replace('/', '-');
            // The first folder that has an id wins, even when it hides it.
            if (seen.contains(id))
                continue;
            seen.insert(id);
            DesktopApp app;
            if (!parse(path, id, &app) || id == "omarchy-mdview.desktop")
                continue;
            bool opens = false;
            for (const QString &type : app.mimeTypes)
                opens = opens || markdownTypes.contains(type) || type == "text/plain";
            // An editor that registers no text type (VS Code) still opens
            // Markdown; but a hidden entry that only calls itself an editor
            // is a helper, such as a URL handler.
            if (opens || (!app.noDisplay && app.categories.contains("TextEditor")))
                apps << app;
        }
    }
    const QString preferred = defaultId();
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(apps.begin(), apps.end(), [&](const DesktopApp &a, const DesktopApp &b) {
        if ((a.id == preferred) != (b.id == preferred))
            return a.id == preferred;
        return collator.compare(a.name, b.name) < 0;
    });
    return apps;
}

QStringList DesktopApps::splitExec(const QString &exec) {
    QStringList args;
    QString current;
    bool inQuotes = false, started = false;
    for (int i = 0; i < exec.size(); ++i) {
        const QChar c = exec[i];
        if (inQuotes) {
            if (c == '\\' && i + 1 < exec.size()) {
                current += exec[++i];
            } else if (c == '"') {
                inQuotes = false;
            } else {
                current += c;
            }
        } else if (c == '"') {
            inQuotes = true;
            started = true;
        } else if (c.isSpace()) {
            if (started)
                args << current;
            current.clear();
            started = false;
        } else {
            current += c;
            started = true;
        }
    }
    if (started)
        args << current;
    return args;
}

QStringList DesktopApps::command(const DesktopApp &app, const QString &file, const QString &terminal) {
    QStringList args;
    bool gaveFile = false;
    for (const QString &arg : splitExec(app.exec)) {
        // A field code alone is an argument of its own, or none at all.
        if (arg == "%f" || arg == "%F") {
            args << file;
            gaveFile = true;
        } else if (arg == "%u" || arg == "%U") {
            args << QUrl::fromLocalFile(file).toString();
            gaveFile = true;
        } else if (arg == "%i") {
            if (!app.icon.isEmpty())
                args << "--icon" << app.icon;
        } else if (arg.size() == 2 && arg[0] == '%' && arg[1] != '%') {
            continue;
        } else {
            QString expanded;
            for (int i = 0; i < arg.size(); ++i) {
                if (arg[i] != '%' || i + 1 >= arg.size()) {
                    expanded += arg[i];
                    continue;
                }
                const QChar code = arg[++i];
                if (code == '%') {
                    expanded += '%';
                } else if (code == 'f' || code == 'F') {
                    expanded += file;
                    gaveFile = true;
                } else if (code == 'u' || code == 'U') {
                    expanded += QUrl::fromLocalFile(file).toString();
                    gaveFile = true;
                } else if (code == 'c') {
                    expanded += app.name;
                } else if (code == 'k') {
                    expanded += app.file;
                }
            }
            args << expanded;
        }
    }
    // An entry that takes no file is given one anyway; that is what was asked.
    if (!gaveFile)
        args << file;
    if (app.terminal && !terminal.isEmpty())
        args.prepend(terminal);
    return args;
}
