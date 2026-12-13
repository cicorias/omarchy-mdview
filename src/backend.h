#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QPointer>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <functional>
#include <memory>

#include "codecolors.h"
#include "desktopapps.h"
#include "diagrams.h"
#include "filetree.h"

class FilePicker;
class QQuickTextDocument;
class QTextDocument;
class Theme;

// The app's state: the folder in the navigator, the file being read, and
// what can be done with either. The document itself is the viewer's own
// QTextDocument, which the Backend renders into.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(FileTree *tree READ tree CONSTANT)
    Q_PROPERTY(QString rootPath READ rootPath NOTIFY rootChanged)
    Q_PROPERTY(QString rootName READ rootName NOTIFY rootChanged)
    Q_PROPERTY(QString currentFile READ currentFile NOTIFY currentFileChanged)
    Q_PROPERTY(QString currentName READ currentName NOTIFY currentFileChanged)
    Q_PROPERTY(QString relativePath READ relativePath NOTIFY currentFileChanged)
    Q_PROPERTY(QUrl baseUrl READ baseUrl NOTIFY currentFileChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged)
    Q_PROPERTY(qreal zoom READ zoom NOTIFY zoomChanged)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY historyChanged)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY historyChanged)
    Q_PROPERTY(bool navigatorVisible READ navigatorVisible WRITE setNavigatorVisible NOTIFY navigatorVisibleChanged)
    Q_PROPERTY(int navigatorWidth READ navigatorWidth WRITE setNavigatorWidth NOTIFY navigatorWidthChanged)

public:
    using Launcher = std::function<bool(const QString &program, const QStringList &arguments, const QString &folder)>;
    using UrlOpener = std::function<bool(const QUrl &url)>;

    // Tests pass a temp settings file, a fake picker, and their own apps.
    explicit Backend(Theme *theme = nullptr, FilePicker *picker = nullptr, const QString &settingsFile = {},
                     const DesktopApps &apps = DesktopApps(), QObject *parent = nullptr);
    ~Backend() override;

    FileTree *tree() { return &m_tree; }
    QString rootPath() const { return m_tree.root(); }
    QString rootName() const;
    QString currentFile() const { return m_currentFile; }
    QString currentName() const;
    QString relativePath() const;
    QUrl baseUrl() const;
    QString error() const { return m_error; }
    QString notice() const { return m_notice; }
    qreal zoom() const { return m_zoom; }
    bool canGoBack() const { return !m_back.isEmpty(); }
    bool canGoForward() const { return !m_forward.isEmpty(); }
    bool navigatorVisible() const { return m_navigatorVisible; }
    void setNavigatorVisible(bool visible);
    int navigatorWidth() const { return m_navigatorWidth; }
    void setNavigatorWidth(int width);

    // The viewer's document, which every render goes into.
    Q_INVOKABLE void attach(QQuickTextDocument *document);
    void attachDocument(QTextDocument *document);
    // Draws the document's Mermaid diagrams; tests wait on it.
    Diagrams *diagrams() { return &m_diagrams; }
    // Highlights the document's code; tests wait on it.
    CodeColors *codeColors() { return &m_codeColors; }
    // The width the text is laid out in, which wide images are scaled to.
    Q_INVOKABLE void setReadingWidth(int width);

    // A folder shows in the navigator with its README open; a file opens
    // with its folder in the navigator, unless it is already in there.
    Q_INVOKABLE void open(const QString &path);
    // Opens what was open last time; false when there is nothing to reopen.
    bool restore();
    Q_INVOKABLE void chooseFolder();
    Q_INVOKABLE void chooseFile();

    // The navigator: select a row (opening a file), or activate it (a folder
    // opens or closes).
    Q_INVOKABLE void select(int row);
    Q_INVOKABLE void activate(int row);

    // A link clicked in the document: another Markdown file opens here, a
    // heading scrolls to it, anything else goes to its own app.
    Q_INVOKABLE void followLink(const QString &link);
    Q_INVOKABLE void back();
    Q_INVOKABLE void forward();
    Q_INVOKABLE void reload();

    Q_INVOKABLE void zoomIn();
    Q_INVOKABLE void zoomOut();
    Q_INVOKABLE void zoomReset();

    // The context menu's actions.
    Q_INVOKABLE QVariantList markdownApps() const;
    Q_INVOKABLE void openWith(const QString &appId, const QString &path);
    Q_INVOKABLE void openWithDefault(const QString &path);
    Q_INVOKABLE void showInFileManager(const QString &path);
    Q_INVOKABLE void copyPath(const QString &path);
    Q_INVOKABLE void clearNotice();

    void setLauncher(Launcher launcher) { m_launch = std::move(launcher); }
    void setUrlOpener(UrlOpener opener) { m_openUrl = std::move(opener); }

signals:
    void rootChanged();
    void currentFileChanged();
    void errorChanged();
    void noticeChanged();
    void zoomChanged();
    void historyChanged();
    void navigatorVisibleChanged();
    void navigatorWidthChanged();
    // The document is about to be drawn again, so the viewer can keep its place.
    void aboutToRender();
    // The document was drawn again; a reload of the same file keeps its place.
    void rendered(bool samePlace);
    // Scroll the document to show this text position.
    void scrollRequested(int position);

private:
    void setRoot(const QString &folder);
    void show(const QString &file, bool remember, const QString &fragment = {});
    void render(bool samePlace);
    void setError(const QString &error);
    void setNotice(const QString &notice);
    void watchCurrent();
    bool launch(const DesktopApp &app, const QString &path);

    Theme *m_theme;
    FilePicker *m_picker;
    std::unique_ptr<QSettings> m_settings;
    DesktopApps m_apps;
    FileTree m_tree;
    Diagrams m_diagrams;
    CodeColors m_codeColors;
    QPointer<QTextDocument> m_document;
    QString m_currentFile;
    QString m_markdown;
    QString m_error;
    QString m_notice;
    qreal m_zoom = 1.0;
    int m_readingWidth = 0;
    bool m_hasImages = false;
    bool m_navigatorVisible = true;
    int m_navigatorWidth = 280;
    QStringList m_back;
    QStringList m_forward;
    QFileSystemWatcher m_fileWatcher;
    QTimer m_reloadDebounce;
    QTimer m_widthDebounce;
    Launcher m_launch;
    UrlOpener m_openUrl;
};
