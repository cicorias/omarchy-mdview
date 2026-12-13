// omarchy-mdview: reads a folder of Markdown files, rendered GitHub-style, with a
// navigator on the left and the files one click from the apps that edit them.

#include <QGuiApplication>
#include <QIcon>
#include <QKeySequence>
#include <QLoggingCategory>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

#include "backend.h"
#include "portalfilepicker.h"
#include "theme.h"
#include "translator.h"

#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace {

// Started from a terminal, the app gives the shell its prompt back: it forks
// before Qt starts any threads, the parent exits, and the child carries on in
// its own session with stdio on /dev/null, so closing the terminal leaves the
// window open. --foreground (-f) stays attached, to see warnings while debugging;
// it is taken out of argv either way. The launcher's start (no terminal) and
// `omarchy agent look` (which waits for the screenshot) are not detached.
void detachFromTerminal(int &argc, char *argv[]) {
    bool foreground = false;
    int kept = 1;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--foreground") == 0 || std::strcmp(argv[i], "-f") == 0)
            foreground = true;
        else
            argv[kept++] = argv[i];
    }
    argc = kept;
    argv[argc] = nullptr;

    if (foreground || qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT"))
        return;
    if (!isatty(STDIN_FILENO) && !isatty(STDOUT_FILENO) && !isatty(STDERR_FILENO))
        return;

    const pid_t pid = fork();
    if (pid < 0)
        return; // Could not fork: run attached rather than not at all.
    if (pid > 0)
        _exit(0);

    setsid();
    if (const int null = open("/dev/null", O_RDWR); null >= 0) {
        dup2(null, STDIN_FILENO);
        dup2(null, STDOUT_FILENO);
        dup2(null, STDERR_FILENO);
        if (null > STDERR_FILENO)
            close(null);
    }
}

} // namespace

int main(int argc, char *argv[]) {
    detachFromTerminal(argc, argv);

    // Matches the window to omarchy-mdview.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. Set before the application is
    // constructed, so Qt registers the app ID with the portal before anything else
    // talks to it (otherwise qt.qpa.services warns the ID is already associated).
    QGuiApplication::setDesktopFileName("omarchy-mdview");
    // The portal can still win that race (it then derives the same app ID from the
    // systemd scope), so the harmless "Failed to register with host portal" line
    // from that one category is not printed.
    QLoggingCategory::setFilterRules(QStringLiteral("qt.qpa.services.warning=false"));
    // Mermaid diagrams are drawn in a hidden Qt WebEngine page, which has to be
    // allowed to share the window's graphics context before the app exists.
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    QGuiApplication app(argc, argv);
    app.setApplicationName("omarchy-mdview");
    app.setApplicationVersion("0.2.0");

    // The compiled-in icon covers a run from build/, and needs qt6-svg's icon engine.
    app.setWindowIcon(QIcon::fromTheme("omarchy-mdview", QIcon(":/omarchy-mdview.svg")));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    PortalFilePicker picker;
    Backend backend(&theme, &picker);
    // `omarchy-mdview path` opens a folder or a file; with none, what was open last.
    const QStringList arguments = app.arguments().mid(1);
    if (!arguments.isEmpty())
        backend.open(arguments.first());
    else
        backend.restore();

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
