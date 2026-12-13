#include "backend.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QQuickTextDocument>
#include <QStandardPaths>
#include <QTextDocument>
#include <QUrl>

#include "filepicker.h"
#include "markdown.h"
#include "theme.h"

namespace {

// Markdown files are small; anything this big is not one meant for reading.
constexpr qint64 largestFile = 20 * 1024 * 1024;

QColor mix(const QColor &a, const QColor &b, qreal amount) {
    return QColor::fromRgbF(a.redF() * amount + b.redF() * (1 - amount), a.greenF() * amount + b.greenF() * (1 - amount),
                            a.blueF() * amount + b.blueF() * (1 - amount));
}

} // namespace

Backend::Backend(Theme *theme, FilePicker *picker, const QString &settingsFile, const DesktopApps &apps,
                 QObject *parent)
    : QObject(parent), m_theme(theme), m_picker(picker),
      m_settings(settingsFile.isEmpty() ? std::make_unique<QSettings>("omarchy-mdview", "omarchy-mdview")
                                        : std::make_unique<QSettings>(settingsFile, QSettings::IniFormat)),
      m_apps(apps) {
    m_zoom = qBound(0.5, m_settings->value("zoom", 1.0).toReal(), 3.0);
    m_navigatorVisible = m_settings->value("navigatorVisible", true).toBool();
    m_navigatorWidth = qBound(160, m_settings->value("navigatorWidth", 280).toInt(), 800);

    m_launch = [](const QString &program, const QStringList &arguments, const QString &folder) {
        return QProcess::startDetached(program, arguments, folder);
    };
    m_openUrl = [](const QUrl &url) { return QDesktopServices::openUrl(url); };

    // Editors save by writing a new file over the old one, often in several
    // steps; read it again once they settle.
    m_reloadDebounce.setSingleShot(true);
    m_reloadDebounce.setInterval(120);
    connect(&m_fileWatcher, &QFileSystemWatcher::fileChanged, this, [this] { m_reloadDebounce.start(); });
    connect(&m_reloadDebounce, &QTimer::timeout, this, &Backend::reload);

    m_widthDebounce.setSingleShot(true);
    m_widthDebounce.setInterval(150);
    connect(&m_widthDebounce, &QTimer::timeout, this, [this] { render(true); });

    connect(&m_tree, &FileTree::rootChanged, this, &Backend::rootChanged);
    if (m_theme)
        connect(m_theme, &Theme::changed, this, [this] { render(true); });
    // A diagram drawn shows in place of its code.
    connect(&m_diagrams, &Diagrams::ready, this, [this] { render(true); });
    connect(&m_codeColors, &CodeColors::ready, this, [this] { render(true); });
}

Backend::~Backend() = default;

QString Backend::rootName() const {
    const QString root = m_tree.root();
    if (root.isEmpty())
        return {};
    return root == QDir::homePath() ? QStringLiteral("~") : QFileInfo(root).fileName();
}

QString Backend::currentName() const {
    return QFileInfo(m_currentFile).fileName();
}

QString Backend::relativePath() const {
    if (m_currentFile.isEmpty())
        return {};
    if (!m_tree.root().isEmpty() && m_currentFile.startsWith(m_tree.root() + '/'))
        return m_currentFile.mid(m_tree.root().size() + 1);
    QString path = m_currentFile;
    if (path.startsWith(QDir::homePath() + '/'))
        path.replace(0, QDir::homePath().size(), "~");
    return path;
}

QUrl Backend::baseUrl() const {
    return m_currentFile.isEmpty() ? QUrl() : QUrl::fromLocalFile(QFileInfo(m_currentFile).absolutePath() + '/');
}

void Backend::setNavigatorVisible(bool visible) {
    if (visible == m_navigatorVisible)
        return;
    m_navigatorVisible = visible;
    m_settings->setValue("navigatorVisible", visible);
    emit navigatorVisibleChanged();
}

void Backend::setNavigatorWidth(int width) {
    width = qBound(160, width, 800);
    if (width == m_navigatorWidth)
        return;
    m_navigatorWidth = width;
    m_settings->setValue("navigatorWidth", width);
    emit navigatorWidthChanged();
}

void Backend::attach(QQuickTextDocument *document) {
    attachDocument(document ? document->textDocument() : nullptr);
}

void Backend::attachDocument(QTextDocument *document) {
    m_document = document;
    render(false);
}

void Backend::setReadingWidth(int width) {
    if (width == m_readingWidth)
        return;
    m_readingWidth = width;
    // Only images depend on the width; text reflows by itself.
    if (m_hasImages)
        m_widthDebounce.start();
}

void Backend::setRoot(const QString &folder) {
    m_tree.setRoot(folder);
    m_settings->setValue("root", m_tree.root());
}

void Backend::open(const QString &path) {
    const QFileInfo info(path);
    if (!info.exists()) {
        setError(tr("%1 doesn't exist.").arg(path));
        return;
    }
    if (info.isDir()) {
        setRoot(info.absoluteFilePath());
        const QString first = m_tree.firstFile();
        if (!first.isEmpty()) {
            show(first, true);
        } else {
            m_currentFile.clear();
            m_markdown.clear();
            m_fileWatcher.removePaths(m_fileWatcher.files());
            setError({});
            emit currentFileChanged();
            render(false);
        }
        return;
    }
    const QString file = QDir::cleanPath(info.absoluteFilePath());
    if (m_tree.root().isEmpty() || !file.startsWith(m_tree.root() + '/'))
        setRoot(info.absolutePath());
    show(file, true);
}

bool Backend::restore() {
    const QString root = m_settings->value("root").toString();
    if (root.isEmpty() || !QFileInfo(root).isDir())
        return false;
    const QString file = m_settings->value("file").toString();
    setRoot(root);
    if (!file.isEmpty() && QFileInfo(file).isFile() && file.startsWith(m_tree.root() + '/'))
        show(file, false);
    else if (const QString first = m_tree.firstFile(); !first.isEmpty())
        show(first, false);
    return true;
}

void Backend::chooseFolder() {
    if (!m_picker)
        return;
    m_picker->disconnect(this);
    connect(m_picker, &FilePicker::openSelected, this, [this](const QUrl &url) { open(url.toLocalFile()); });
    connect(m_picker, &FilePicker::failed, this, &Backend::setNotice);
    m_picker->openFolder(m_tree.root().isEmpty() ? QDir::homePath() : m_tree.root());
}

void Backend::chooseFile() {
    if (!m_picker)
        return;
    m_picker->disconnect(this);
    connect(m_picker, &FilePicker::openSelected, this, [this](const QUrl &url) { open(url.toLocalFile()); });
    connect(m_picker, &FilePicker::failed, this, &Backend::setNotice);
    m_picker->openMarkdownFile(m_tree.root().isEmpty() ? QDir::homePath() : m_tree.root());
}

void Backend::select(int row) {
    m_tree.setCurrent(row);
    const QString path = m_tree.pathAt(row);
    if (!path.isEmpty() && !m_tree.isDirAt(row) && path != m_currentFile)
        show(path, true);
}

void Backend::activate(int row) {
    if (m_tree.isDirAt(row)) {
        m_tree.setCurrent(row);
        m_tree.toggle(row);
    } else {
        select(row);
    }
}

void Backend::show(const QString &file, bool remember, const QString &fragment) {
    if (file != m_currentFile) {
        if (remember && !m_currentFile.isEmpty()) {
            m_back.append(m_currentFile);
            m_forward.clear();
            emit historyChanged();
        }
        m_currentFile = file;
        m_settings->setValue("file", file);
        watchCurrent();
        if (file.startsWith(m_tree.root() + '/'))
            m_tree.select(file);
        emit currentFileChanged();
    }

    QFile in(file);
    if (in.size() > largestFile) {
        m_markdown.clear();
        setError(tr("%1 is too large to show.").arg(QFileInfo(file).fileName()));
    } else if (!in.open(QIODevice::ReadOnly)) {
        m_markdown.clear();
        setError(QFileInfo::exists(file) ? tr("%1 can't be read: %2").arg(QFileInfo(file).fileName(), in.errorString())
                                         : tr("%1 has been moved or deleted.").arg(QFileInfo(file).fileName()));
    } else {
        m_markdown = QString::fromUtf8(in.readAll());
        setError({});
    }
    render(false);

    if (!fragment.isEmpty() && m_document) {
        const int position = Markdown::anchorPosition(m_document, fragment);
        if (position >= 0)
            emit scrollRequested(position);
    }
}

void Backend::reload() {
    if (m_currentFile.isEmpty())
        return;
    // A file replaced on save is a new file the watcher no longer follows.
    watchCurrent();
    QFile in(m_currentFile);
    if (!in.open(QIODevice::ReadOnly)) {
        setError(QFileInfo::exists(m_currentFile) ? tr("%1 can't be read: %2").arg(currentName(), in.errorString())
                                                  : tr("%1 has been moved or deleted.").arg(currentName()));
        m_markdown.clear();
        render(true);
        return;
    }
    const QString markdown = QString::fromUtf8(in.readAll());
    if (markdown == m_markdown && m_error.isEmpty())
        return;
    m_markdown = markdown;
    setError({});
    render(true);
}

void Backend::watchCurrent() {
    if (!m_fileWatcher.files().isEmpty())
        m_fileWatcher.removePaths(m_fileWatcher.files());
    if (!m_currentFile.isEmpty() && QFileInfo::exists(m_currentFile))
        m_fileWatcher.addPath(m_currentFile);
}

void Backend::render(bool samePlace) {
    if (!m_document)
        return;
    Markdown::Style style;
    style.font = QGuiApplication::font();
    style.font.setPointSizeF(QGuiApplication::font().pointSizeF() * 1.15 * m_zoom);
    const QColor background = m_theme ? m_theme->background() : QColor("#0e0e10");
    style.foreground = m_theme ? m_theme->foreground() : QColor("#e6e6e9");
    style.accent = m_theme ? m_theme->accent() : QColor("#FFD60A");
    style.muted = mix(style.foreground, background, 0.68);
    style.codeBackground = mix(style.foreground, background, 0.08);
    style.border = mix(style.foreground, background, 0.22);
    style.maxImageWidth = m_readingWidth;

    // Code in the theme's 16 terminal colors, as bat shows it in the
    // terminal: black is too dark to read on the page, so it is muted.
    const QVariantMap colors = m_theme ? m_theme->colors() : QVariantMap();
    const auto color = [&colors](const QString &name, const QColor &fallback) {
        const QColor value = colors.value(name).value<QColor>();
        return value.isValid() ? value : fallback;
    };
    static const char *names[] = {"muted", "red", "green", "yellow", "blue", "magenta", "cyan", "foreground"};
    static const char *fallbacks[] = {"#5c5c66", "#f7768e", "#9ece6a", "#e0af68", "#7aa2f7", "#bb9af7", "#7dcfff", "#e6e6e9"};
    QList<QColor> terminal(16);
    for (int i = 0; i < 8; ++i) {
        terminal[i] = i == 7 ? style.foreground : color(names[i], QColor(fallbacks[i]));
        // The bright ones are the theme's own when it has them.
        terminal[i + 8] = color(QStringLiteral("color%1").arg(i + 8), terminal[i]);
    }
    terminal[8] = color("muted", terminal[0]);
    style.terminal = terminal;
    style.highlight = [this](const QString &language, const QString &code) {
        return m_codeColors.spans(language, code);
    };

    const Diagrams::Look look{background, style.foreground, style.muted, style.accent,
                              style.codeBackground,  style.border,     style.font.family()};
    style.diagram = [this, look](const QString &source) { return m_diagrams.diagram(source, look); };

    emit aboutToRender();
    m_hasImages = m_markdown.contains("![") || m_markdown.contains("<img", Qt::CaseInsensitive)
                  || m_markdown.contains("mermaid", Qt::CaseInsensitive);
    Markdown::render(m_document, m_markdown, style, QFileInfo(m_currentFile).absolutePath());
    emit rendered(samePlace);
}

void Backend::followLink(const QString &link) {
    const QUrl url(link);
    if (link.startsWith('#')) {
        if (m_document) {
            const int position = Markdown::anchorPosition(m_document, link.mid(1));
            if (position >= 0)
                emit scrollRequested(position);
        }
        return;
    }
    if (!url.isRelative() && !url.isLocalFile()) {
        if (!m_openUrl(url))
            setNotice(tr("No app opens %1").arg(link));
        return;
    }
    const QString path = url.isLocalFile() ? url.toLocalFile()
                                           : QDir(QFileInfo(m_currentFile).absolutePath()).filePath(url.path());
    const QString clean = QDir::cleanPath(path);
    const QFileInfo info(clean);
    if (info.isFile() && FileTree::isMarkdown(clean)) {
        show(clean, true, url.fragment());
    } else if (info.isDir()) {
        open(clean);
    } else if (info.exists()) {
        if (!m_openUrl(QUrl::fromLocalFile(clean)))
            setNotice(tr("No app opens %1").arg(info.fileName()));
    } else {
        setNotice(tr("%1 doesn't exist.").arg(url.path()));
    }
}

void Backend::back() {
    if (m_back.isEmpty())
        return;
    m_forward.append(m_currentFile);
    const QString file = m_back.takeLast();
    emit historyChanged();
    show(file, false);
}

void Backend::forward() {
    if (m_forward.isEmpty())
        return;
    m_back.append(m_currentFile);
    const QString file = m_forward.takeLast();
    emit historyChanged();
    show(file, false);
}

void Backend::zoomIn() {
    m_zoom = qMin(3.0, m_zoom + 0.1);
    m_settings->setValue("zoom", m_zoom);
    emit zoomChanged();
    render(true);
}

void Backend::zoomOut() {
    m_zoom = qMax(0.5, m_zoom - 0.1);
    m_settings->setValue("zoom", m_zoom);
    emit zoomChanged();
    render(true);
}

void Backend::zoomReset() {
    m_zoom = 1.0;
    m_settings->setValue("zoom", m_zoom);
    emit zoomChanged();
    render(true);
}

QVariantList Backend::markdownApps() const {
    QVariantList apps;
    const QString preferred = m_apps.defaultId();
    for (const DesktopApp &app : m_apps.markdownApps())
        apps.append(QVariantMap{{"id", app.id}, {"name", app.name}, {"isDefault", app.id == preferred}});
    return apps;
}

bool Backend::launch(const DesktopApp &app, const QString &path) {
    const QStringList command = DesktopApps::command(app, path);
    if (app.terminal && QStandardPaths::findExecutable(command.first()).isEmpty()) {
        setNotice(tr("%1 runs in a terminal, and there is no xdg-terminal-exec to start one.").arg(app.name));
        return false;
    }
    const QFileInfo info(path);
    if (!m_launch(command.first(), command.mid(1), info.isDir() ? path : info.absolutePath())) {
        setNotice(tr("%1 couldn't be started.").arg(app.name));
        return false;
    }
    return true;
}

void Backend::openWith(const QString &appId, const QString &path) {
    for (const DesktopApp &app : m_apps.markdownApps())
        if (app.id == appId) {
            launch(app, path);
            return;
        }
    setNotice(tr("That app is no longer installed."));
}

void Backend::openWithDefault(const QString &path) {
    const QString preferred = m_apps.defaultId();
    for (const DesktopApp &app : m_apps.markdownApps())
        if (app.id == preferred) {
            launch(app, path);
            return;
        }
    if (!m_openUrl(QUrl::fromLocalFile(path)))
        setNotice(tr("No app is set to open Markdown files."));
}

void Backend::showInFileManager(const QString &path) {
    const QFileInfo info(path);
    const QString folder = info.isDir() ? info.absoluteFilePath() : info.absolutePath();
    if (!m_openUrl(QUrl::fromLocalFile(folder)))
        setNotice(tr("No file manager is set to open folders."));
}

void Backend::copyPath(const QString &path) {
    QGuiApplication::clipboard()->setText(path);
    setNotice(tr("Copied %1").arg(path));
}

void Backend::clearNotice() {
    setNotice({});
}

void Backend::setError(const QString &error) {
    if (error == m_error)
        return;
    m_error = error;
    emit errorChanged();
}

void Backend::setNotice(const QString &notice) {
    // The same notice again still deserves to be seen again.
    m_notice = notice;
    emit noticeChanged();
}
