#include "controller.h"
#include "desktop.h"
#include "runtime.h"
#include "setup.h"
#include "wordlist.h"
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QDir>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickStyle>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTimer>
#ifdef Q_OS_LINUX
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#else
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QThread>
#endif

#ifndef Q_OS_LINUX
// One Sayline at a time: later ones hand their request to the first and end.
static QString instanceName() { return "sayline-" + QString::number(qHash(QDir::homePath(), 0)); }
static bool askRunning(const QByteArray &request) {
    QLocalSocket socket;
    for (int attempt = 0; attempt < 20; ++attempt) {  // it may only just be starting
        socket.connectToServer(instanceName());
        if (socket.waitForConnected(250)) {
            socket.write(request);
            socket.waitForBytesWritten(1000);
            socket.disconnectFromServer();
            return true;
        }
        QThread::msleep(100);
    }
    return false;
}
static void serve(QLocalServer &server, Controller &controller) {
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(instanceName());  // left by a crash
    if (!server.listen(instanceName())) runtimeEvent("instance.unreachable");
    QObject::connect(&server, &QLocalServer::newConnection, &controller, [&server, &controller] {
        while (auto *socket = server.nextPendingConnection()) {
            QObject::connect(socket, &QLocalSocket::disconnected, &controller, [socket, &controller] {
                const auto request = socket->readAll();
                if (request == "Toggle") controller.Toggle();
                else if (request == "Words") controller.Words();
                else if (request == "Settings") controller.Settings();
                else if (request == "Quit") controller.Quit();
                socket->deleteLater();
            });
        }
    });
}
#endif

int main(int argc, char **argv) {
    // Timer-driven retention must not initialize a GUI, microphone, or model.
    if (argc == 2 && (QByteArray(argv[1]) == "--prune-history" || QByteArray(argv[1]) == "--migrate-state")) {
        QString error;
        if (!migrateLegacyState(&error)) { fprintf(stderr, "%s\n", qPrintable(error)); return 1; }
        if (QByteArray(argv[1]) == "--prune-history") pruneSessionHistory();
        return 0;
    }
    // A setting is written and nothing else is started.
    for (int i = 1; i < argc; ++i) {
        const QByteArray argument(argv[i]);
        if (argument != "--paste" && !argument.startsWith("--paste=")) continue;
        const QString value = argument == "--paste" ? QString::fromLocal8Bit(i + 1 < argc ? argv[i + 1] : "")
                                                    : QString::fromLocal8Bit(argument.mid(8));
        QString error;
        if (!setPasteSetting(value, &error)) { fprintf(stderr, "%s\n", qPrintable(error)); return 1; }
        return 0;
    }
    desktop::beforeApplication();
#ifdef Q_OS_LINUX
    // These show no window, so they must also work without a display.
    for (int i = 1; i < argc; ++i)
        for (const char *name : {"--quit", "--shortcut", "-h", "--help", "--help-all"})
            if (QByteArray(argv[i]) == name || QByteArray(argv[i]).startsWith("--shortcut="))
                qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    // Set by the AppImage's AppRun; no child is to see it.
    const auto appImage = qEnvironmentVariable("SAYLINE_APPIMAGE");
    qunsetenv("SAYLINE_APPIMAGE");
    QGuiApplication app(argc, argv);
    app.setOrganizationName("Sayline");
    app.setApplicationName("sayline");
    app.setApplicationVersion("0.5.0");
    app.setDesktopFileName("org.sayline.Sayline");
    app.setWindowIcon(QIcon(":/sayline-icon.ico"));
    app.setQuitOnLastWindowClosed(false);
    QCommandLineParser parser;
    parser.setApplicationDescription("Sayline: local dictation");
    parser.addHelpOption();
    parser.addOption({"migrate-state", "Move previous-version logs and sessions to Sayline's state directory."});
    parser.addOption({"prune-history", "Remove session files older than 24 hours and exit."});
    parser.addOption({"paste", "auto: paste the text (needs ydotool). never: only copy it. Saves and exits.", "mode"});
    parser.addOption({"toggle", "Toggle the overlay and microphone (also starts the app)."});
    parser.addOption({"words", "Open the words window (also starts the app)."});
    parser.addOption({"settings", "Open the setup window (also starts the app)."});
    parser.addOption({"shortcut", "Change the shortcut, for example Ctrl+Alt+D, and exit.", "keys"});
    parser.addOption({"quit", "Stop the running app and its owned speech process."});
    parser.addOption({"background", "Start hidden for D-Bus shortcut activation."});
    parser.addOption({"preview", "Show only the overlay; do not record, type, or start the model."});
    parser.addOption({"smoke-test", "Run a short overlay-only startup check and exit."});
    parser.process(app);
    if (parser.isSet("shortcut")) {
        Setup setup;
        const bool ok = setup.setShortcut(parser.value("shortcut"));
        if (!ok) fprintf(stderr, "%s\n", qPrintable(setup.shortcutError()));
        else if (desktop::holdsShortcut()) printf("Saved. A running Sayline takes it after a restart.\n");
        return ok ? 0 : 1;
    }
    const bool preview = parser.isSet("preview") || parser.isSet("smoke-test");
    if (parser.isSet("smoke-test"))  // the setup window's downloads need both
        fprintf(stderr, "secure connections: %s, %d certificates\n", QSslSocket::supportsSsl() ? "yes" : "no",
                int(QSslConfiguration::systemCaCertificates().size()));
    // A running Sayline's KWin script would take the preview for its own window.
    if (preview) app.setDesktopFileName("org.sayline.Preview");
    // Started by the user, and never set up: the setup window, not a dictation.
    const bool welcome = !parser.isSet("toggle") && !parser.isSet("background") && !Setup::finished();
    const char *request = parser.isSet("quit") ? "Quit" : parser.isSet("words") ? "Words"
        : parser.isSet("settings") || welcome ? "Settings" : "Toggle";
#ifdef Q_OS_LINUX
    auto bus = QDBusConnection::sessionBus();
    if (!preview) {
        if (!bus.isConnected()) { qCritical("A session D-Bus connection is required."); return 1; }
        if (!bus.registerService("org.sayline.Sayline")) {
            QDBusInterface running("org.sayline.Sayline", "/Sayline", "org.sayline.Sayline", bus);
            auto result = running.call(request);
            if (result.type() == QDBusMessage::ErrorMessage) {
                qCritical().noquote() << result.errorMessage(); return 1;
            }
            return 0;
        }
        if (parser.isSet("quit")) return 0;
    }
#else
    QLockFile lock(QDir::temp().filePath(instanceName() + ".lock"));
    lock.setStaleLockTime(0);
    if (!preview) {
        if (!lock.tryLock()) return askRunning(request) ? 0 : 1;
        if (parser.isSet("quit")) return 0;
    }
#endif
    if (!preview) initializeRuntimeLog();
    Controller controller;
    auto sources = Setup::pinned();
    sources.appImage = appImage;
    sources.integration = QDir::cleanPath(QCoreApplication::applicationDirPath() + "/../share/sayline/integration.sh");
    Setup setup(nullptr, sources);
    if (!preview) controller.setSetup(&setup);
#ifdef Q_OS_LINUX
    if (!preview && !bus.registerObject("/Sayline", &controller, QDBusConnection::ExportAllSlots)) {
        qCritical("Cannot register the dictation control object."); return 1;
    }
#else
    QLocalServer server;
    if (!preview) serve(server, controller);
#endif
    QQuickWindow::setDefaultAlphaBuffer(true);
    WordList words(Controller::wordsFile(!preview));  // outlives the windows that show it
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("dictation", &controller);
    engine.rootContext()->setContextProperty("previewMode", preview);
    engine.rootContext()->setContextProperty("words", &words);
    engine.rootContext()->setContextProperty("setup", &setup);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    if (engine.rootObjects().isEmpty()) return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    if (!window) return 1;
    QObject::connect(window, &QWindow::visibleChanged, &controller, [window](bool visible) {
        runtimeEvent("overlay.visibility", {{"visible", visible}, {"state", int(window->windowState())}});
    });
    QObject::connect(window, &QWindow::windowStateChanged, &controller, [window, &controller](Qt::WindowState state) {
        runtimeEvent("overlay.window_state", {{"state", int(state)}});
        if (state == Qt::WindowMinimized && controller.stage() != "hidden") window->setWindowState(Qt::WindowNoState);
    });
    desktop::setupNotch(window);
    engine.load(QUrl("qrc:/qml/WordsWindow.qml"));
    auto *wordsWindow = engine.rootObjects().constLast();
    if (wordsWindow->objectName() != "wordsWindow") return 1;
    QObject::connect(&controller, &Controller::wordsRequested, wordsWindow, [wordsWindow] {
        QMetaObject::invokeMethod(wordsWindow, "open");
    });
    engine.load(QUrl("qrc:/qml/SetupWindow.qml"));
    auto *setupWindow = engine.rootObjects().constLast();
    if (setupWindow->objectName() != "setupWindow") return 1;
    QObject::connect(&controller, &Controller::settingsRequested, &setup, [setupWindow] {
        QMetaObject::invokeMethod(setupWindow, "open");  // which refreshes first
    });
    if (auto *shown = qobject_cast<QQuickWindow *>(setupWindow))
        QObject::connect(shown, &QWindow::visibleChanged, &setup, [&setup](bool visible) {
            if (!visible) setup.windowClosed();
        });
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &setup, &Setup::cancel);
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &controller, &Controller::shutdown);
    desktop::onTerminate(&controller, [&controller] { controller.Quit(); });
    if (!preview) {
        controller.initializeFocusBridge();
        desktop::globalShortcut(&controller, [&controller] { controller.Toggle(); });
        // Give the focus bridge time to report the target before recording begins.
        if (parser.isSet("words")) controller.EditWords();
        else if (parser.isSet("settings") || welcome) controller.Settings();
        else if (!parser.isSet("background")) QTimer::singleShot(200, &controller, &Controller::Toggle);
    }
    if (parser.isSet("smoke-test")) QTimer::singleShot(700, &app, &QCoreApplication::quit);
    const int result = app.exec();
    runtimeEvent("application.exit", {{"code", result}});
    return result;
}
