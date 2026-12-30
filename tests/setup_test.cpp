// The setup window's model, inside the sandbox: a fake nemo-speech, a fake
// installer and a web server of its own. Nothing real is installed or fetched.
#include "common/sandbox.h"
#include "desktop.h"
#include "runtime.h"
#include "setup.h"
#include <QCryptographicHash>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

namespace {
const QString repo = "models/nvidia/nemotron-speech-streaming-en-0.6b/";

QByteArray sha(const QByteArray &data) { return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex(); }

// Serves `files`; can stop in the middle, or ignore a Range.
class Server : public QTcpServer {
public:
    QHash<QByteArray, QByteArray> files;
    QList<QByteArray> requests;
    qsizetype cutAfter = -1;  // once
    bool ignoreRange = false;
    Server() {
        connect(this, &QTcpServer::newConnection, this, [this] {
            auto *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] { answer(socket); });
        });
        if (!listen(QHostAddress::LocalHost)) qFatal("no port");
    }
    QUrl url(const QString &path) const { return QUrl(QString("http://127.0.0.1:%1%2").arg(serverPort()).arg(path)); }
private:
    void answer(QTcpSocket *socket) {
        const auto request = socket->peek(65536);
        if (!request.contains("\r\n\r\n")) return;
        socket->readAll();
        requests << request;
        const auto path = request.split(' ').value(1);
        if (!files.contains(path)) {
            socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\nConnection: close\r\n\r\nnot here\n");
            socket->disconnectFromHost();
            return;
        }
        const auto body = files.value(path);
        qsizetype from = 0;
        const auto range = request.indexOf("Range: bytes=");
        if (range >= 0 && !ignoreRange) from = request.mid(range + 13).split('-').first().toLongLong();
        if (from > 0 && from >= body.size()) {
            socket->write("HTTP/1.1 416 Range Not Satisfiable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            socket->disconnectFromHost();
            return;
        }
        QByteArray head = from ? "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes " + QByteArray::number(from) + '-'
                + QByteArray::number(body.size() - 1) + '/' + QByteArray::number(body.size()) + "\r\n"
            : QByteArray("HTTP/1.1 200 OK\r\n");
        head += "Content-Length: " + QByteArray::number(body.size() - from) + "\r\nConnection: close\r\n\r\n";
        auto send = body.mid(from);
        if (cutAfter >= 0) { send = send.left(cutAfter); cutAfter = -1; }
        socket->write(head + send);
        socket->disconnectFromHost();
    }
};
}

class SetupTest : public QObject {
    Q_OBJECT
    Sandbox &box = Sandbox::instance();
    std::unique_ptr<Server> web;
    const QByteArray model = QByteArray(300000, 'm') + "end";
    QByteArray installer;

    void script(const QString &name, const QByteArray &body) {
        box.write("bin/" + name, "#!/bin/sh\n" + body);
        QFile::setPermissions(box.path("bin/" + name), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }
    QByteArray t() const { return box.root().toUtf8(); }
    // nemo-speech as far as Setup knows it. Files in the box change what it does.
    QByteArray nemo() const {
        return "t='" + t() + "'\n"
            "if [ \"$1\" = --json ]; then echo '{\"models\":[{\"aliases\":[\"nemotron-en\"],\"revision\":\"abc\"}]}'; exit 0; fi\n"
            "echo \"nemo-speech $*\" >> $t/argv.log\n"
            "[ -f $t/pull.fail ] && { echo 'error: no space left on device' >&2; exit 1; }\n"
            "d=$t/" + repo.toUtf8() + "abc\n"
            "/bin/mkdir -p $d\n"
            "echo '[model] downloading x@abc (asr, 0.5 MiB)' >&2\n"
            "/usr/bin/head -c 262144 /dev/zero > $d/model.gguf.partial\n"
            "if [ -f $t/pull.hang ]; then /bin/sleep 30 & echo $! > $t/grandchild; wait; fi\n"
            "/bin/sleep 0.6\n"
            "/bin/mv $d/model.gguf.partial $d/model.gguf\n";
    }
    void installNemo() { script("nemo-speech", nemo()); }
    void putSpeech(const QString &revision = "abc", const QString &name = "model.gguf") {
        QDir().mkpath(box.path(repo + revision));
        box.write(repo + revision + '/' + name, "x");
    }
    Setup::Sources sources() {
        Setup::Sources s;
        s.installer = web->url("/install.sh");
        s.installerHash = sha(installer);
        s.model = web->url("/model");
        s.modelHash = sha(model);
        return s;
    }
    static QVariantMap item(const Setup &setup, const QString &id) {
        for (const auto &entry : setup.items())
            if (entry.toMap().value("id") == id) return entry.toMap();
        return {};
    }
    static QString state(const Setup &setup, const QString &id) { return item(setup, id).value("state").toString(); }
    static QString detail(const Setup &setup, const QString &id) { return item(setup, id).value("detail").toString(); }
    static std::unique_ptr<Setup> looked(const Setup::Sources &sources) {
        auto setup = std::make_unique<Setup>(nullptr, sources);
        setup->refresh();
        return setup;
    }
    static bool finishes(Setup &setup) { return QTest::qWaitFor([&setup] { return !setup.busy(); }, 20000); }
    static QString modelPath() { return Setup::languageModelPath(); }
    static void writeModel(const QString &path, const QByteArray &body) {
        QDir().mkpath(QFileInfo(path).path());
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) qFatal("cannot write %s", qPrintable(path));
        file.write(body);
    }

private slots:
    void init() {
        box.reset(); box.guard();
        QFile::remove(box.path("bin/nemo-speech"));
        for (const auto *name : {"models", "home", "config", "data"}) QDir(box.path(name)).removeRecursively();
        for (const auto *name : {"pull.fail", "pull.hang", "grandchild", "installer.args", "installer.fail",
                                 "bin/gsettings", "bin/ydotool"})
            QFile::remove(box.path(name));
        QDir().mkpath(box.path("home"));
        QFile::link("/bin/sh", box.path("bin/sh"));
        QFile::link("/bin/bash", box.path("bin/bash"));
        script("curl", "exit 0\n");
        script("tar", "exit 0\n");
        qputenv("NEMO_SPEECH_MODEL_DIR", box.path("models").toUtf8());
        qputenv("SAYLINE_DESKTOP", "other");
        qunsetenv("WAYLAND_DISPLAY"); qunsetenv("XDG_CURRENT_DESKTOP"); qunsetenv("SAYLINE_LM");
        web = std::make_unique<Server>();
        installer = "echo \"$@\" > '" + t() + "/installer.args'\n"
            "[ -f '" + t() + "/installer.fail' ] && { echo 'release artifact or checksum is unavailable' >&2; exit 1; }\n"
            "/bin/mkdir -p \"$HOME/.local/bin\"\n"
            "/bin/cp '" + t() + "/nemo.template' \"$HOME/.local/bin/nemo-speech\"\n"
            "/bin/chmod 755 \"$HOME/.local/bin/nemo-speech\"\n";
        box.write("nemo.template", "#!/bin/sh\n" + nemo());
        web->files["/install.sh"] = installer;
        web->files["/model"] = model;
    }

    void pinnedSources() {
        const auto s = Setup::pinned();
        QVERIFY(s.installer.toString().contains("/NeMo-Speech.cpp/v0.3.0/scripts/install."));
        QCOMPARE(s.installerHash.size(), 64);
        QCOMPARE(s.model.scheme(), QString("https"));
        // The same model as the AppImage's --fetch-model.
        QFile file(SAYLINE_SOURCE_DIR "/packaging/appimage/integration.sh");
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto integration = file.readAll();
        QVERIFY(integration.contains("model_sha256=" + s.modelHash));
        QVERIFY(integration.contains(s.model.toString().section('/', -2, -2).toUtf8()));
    }
    void nothingThereYet() {
        Setup setup(nullptr, sources());
        setup.refresh();
        QStringList ids;
        for (const auto &entry : setup.items()) ids << entry.toMap().value("id").toString();
        QCOMPARE(ids, (QStringList{"engine", "speech", "language"}));
        for (const auto &id : ids) QCOMPARE(state(setup, id), QString("missing"));
        QVERIFY(!item(setup, "language").value("required").toBool());
        QCOMPARE(item(setup, "engine").value("progress").toDouble(), -1.0);
        QVERIFY(!setup.ready() && !setup.complete() && !setup.busy() && !setup.canDictate());
        QVERIFY(web->requests.isEmpty());  // looking downloads nothing
    }
    void installsAllInOrder() {
        Setup setup(nullptr, sources());
        QStringList order;
        connect(&setup, &Setup::changed, this, [&] {
            for (const auto *id : {"engine", "speech", "language"})
                if (state(setup, id) == "installing" && !order.contains(id)) order << id;
        });
        setup.install();
        QVERIFY(setup.busy());
        QCOMPARE(state(setup, "speech"), QString("waiting"));
        QVERIFY(finishes(setup));
        QCOMPARE(order, (QStringList{"engine", "speech", "language"}));
        QVERIFY2(setup.complete(), qPrintable(detail(setup, "engine") + detail(setup, "speech") + detail(setup, "language")));
        QVERIFY(setup.ready() && setup.canDictate() && !setup.languageMissing());
        QCOMPARE(box.read("installer.args"), QByteArray("--version 0.3.0 --backend cpu --binary-only --no-modify-path\n"));
        QCOMPARE(desktop::speechServer(), box.path("home/.local/bin/nemo-speech"));
        QVERIFY(box.read("argv.log").contains("nemo-speech pull nemotron-en"));
        QFile file(modelPath());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), model);
        QVERIFY(!QFile::exists(modelPath() + ".partial"));
    }
    void anyInstalledEngineCounts() {
        script("nemo-speech", "exit 1\n");  // no version, no model list
        Setup setup(nullptr, sources());
        setup.refresh();
        QCOMPARE(state(setup, "engine"), QString("ready"));
    }
    void speechModelNeedsTheWholeFile() {
        installNemo();
        putSpeech("abc", "model.gguf.partial");
        QVERIFY(!Setup::speechModelPresent());
        putSpeech("older");  // not the revision this nemo-speech serves
        QVERIFY(!Setup::speechModelPresent());
        putSpeech("abc");
        QVERIFY(Setup::speechModelPresent());
        QVERIFY(!box.read("argv.log").contains("pull"));
    }
    void wrongInstallerIsNotRun() {
        auto s = sources();
        s.installerHash = sha("something else");
        Setup setup(nullptr, s);
        setup.install();
        QVERIFY(finishes(setup));
        QCOMPARE(state(setup, "engine"), QString("failed"));
        QVERIFY(detail(setup, "engine").contains("checksum"));
        QVERIFY(!QFile::exists(box.path("installer.args")));
        QCOMPARE(state(setup, "speech"), QString("missing"));
        QVERIFY(detail(setup, "speech").contains("speech engine"));
        QCOMPARE(state(setup, "language"), QString("ready"));  // the rest goes on
    }
    void installerFailureShowsItsLastLine() {
        box.write("installer.fail", "");
        Setup setup(nullptr, sources());
        setup.install();
        QVERIFY(finishes(setup));
        QCOMPARE(detail(setup, "engine"), QString("release artifact or checksum is unavailable"));
    }
    void curlIsNeeded() {
        QFile::remove(box.path("bin/curl"));
        Setup setup(nullptr, sources());
        setup.install();
        QVERIFY(finishes(setup));
        QVERIFY(detail(setup, "engine").startsWith("Needs curl."));
    }
    void noNetwork() {
        auto s = sources();
        s.installer = QUrl("http://127.0.0.1:1/install.sh");
        s.model = QUrl("http://127.0.0.1:1/model");
        Setup setup(nullptr, s);
        setup.install();
        QVERIFY(finishes(setup));
        QCOMPARE(state(setup, "engine"), QString("failed"));
        QVERIFY(detail(setup, "engine").startsWith("Cannot download the installer:"));
        QCOMPARE(state(setup, "language"), QString("failed"));
        QVERIFY(detail(setup, "language").startsWith("The download failed:"));
        QVERIFY(!QFile::exists(modelPath()));
    }
    void pullFailure() {
        installNemo();
        box.write("pull.fail", "");
        Setup setup(nullptr, sources());
        setup.install();
        QVERIFY(finishes(setup));
        QCOMPARE(state(setup, "speech"), QString("failed"));
        QCOMPARE(detail(setup, "speech"), QString("no space left on device"));
        QFile::remove(box.path("pull.fail"));
        setup.install();  // again: only what failed
        QVERIFY(finishes(setup));
        QCOMPARE(state(setup, "speech"), QString("ready"));
    }
    void speechProgressFollowsTheFile() {
        installNemo();
        Setup setup(nullptr, sources());
        QList<double> seen;
        connect(&setup, &Setup::changed, this, [&] {
            const auto p = item(setup, "speech").value("progress").toDouble();
            if (p >= 0) seen << p;
        });
        setup.install();
        QVERIFY(finishes(setup));
        QVERIFY(!seen.isEmpty());
        QCOMPARE(seen.first(), 0.5);  // 256 KiB of the 0.5 MiB it announced
    }
    void cancelStopsAllItStarted() {
        installNemo();
        box.write("pull.hang", "");
        Setup setup(nullptr, sources());
        setup.install();
        QVERIFY(QTest::qWaitFor([this] { return !box.read("grandchild").trimmed().isEmpty(); }, 10000));
        setup.cancel();
        QVERIFY(!setup.busy());
        QCOMPARE(state(setup, "speech"), QString("missing"));
        QCOMPARE(detail(setup, "speech"), QString("Stopped."));
        QCOMPARE(state(setup, "language"), QString("missing"));
        const QString stat = "/proc/" + box.read("grandchild").trimmed() + "/stat";
        QVERIFY(QTest::qWaitFor([&] {
            QFile file(stat);
            return !file.open(QIODevice::ReadOnly) || file.readAll().contains(") Z ");
        }, 5000));
        QVERIFY(QFile::exists(box.path(repo + "abc/model.gguf.partial")));  // continued next time
    }
    void cancelledDownloadLeavesNothingBusy() {
        installNemo(); putSpeech();
        Setup setup(nullptr, sources());
        setup.install();
        setup.cancel();
        QVERIFY(!setup.busy());
        QCOMPARE(state(setup, "language"), QString("missing"));
    }
    void brokenDownloadIsContinued() {
        installNemo(); putSpeech();
        web->cutAfter = 100000;
        Setup setup(nullptr, sources());
        setup.install();
        QVERIFY(finishes(setup));
        QCOMPARE(state(setup, "language"), QString("failed"));
        QCOMPARE(QFileInfo(modelPath() + ".partial").size(), 100000);
        QVERIFY(!QFile::exists(modelPath()));
        setup.install();
        QVERIFY(finishes(setup));
        QCOMPARE(state(setup, "language"), QString("ready"));
        QVERIFY(web->requests.last().contains("Range: bytes=100000-"));
        QCOMPARE(QFileInfo(modelPath()).size(), model.size());
    }
    void serverWithoutRangesStartsOver() {
        installNemo(); putSpeech();
        writeModel(modelPath() + ".partial", "rubbish");
        web->ignoreRange = true;
        Setup setup(nullptr, sources());
        setup.install();
        QVERIFY(finishes(setup));
        QCOMPARE(state(setup, "language"), QString("ready"));
    }
    void wholePartialIsJustVerified() {
        installNemo(); putSpeech();
        writeModel(modelPath() + ".partial", model);
        Setup setup(nullptr, sources());
        setup.install();
        QVERIFY(finishes(setup));
        QCOMPARE(state(setup, "language"), QString("ready"));
    }
    void wrongModelChecksum() {
        installNemo(); putSpeech();
        web->files["/model"] = "not the model";
        Setup setup(nullptr, sources());
        setup.install();
        QVERIFY(finishes(setup));
        QCOMPARE(state(setup, "language"), QString("failed"));
        QVERIFY(detail(setup, "language").contains("checksum"));
        QVERIFY(!QFile::exists(modelPath()) && !QFile::exists(modelPath() + ".partial"));
        QVERIFY(setup.ready() && !setup.complete());
    }
    void errorPageIsNotSaved() {
        installNemo(); putSpeech();
        web->files.remove("/model");
        Setup setup(nullptr, sources());
        setup.install();
        QVERIFY(finishes(setup));
        QCOMPARE(state(setup, "language"), QString("failed"));
        QCOMPARE(QFileInfo(modelPath() + ".partial").size(), 0);
    }
    void finishIsRemembered() {
        QVERIFY(!Setup::finished());
        Setup(nullptr, sources()).finish();
        QVERIFY(Setup::finished());
    }
    void lookingIsLeftToTheWindow() {
        script("ydotool", "echo \"ydotool $*\" >> '" + t() + "/argv.log'\n");
        installNemo();
        qputenv("SAYLINE_DESKTOP", "kde");
        Setup setup(nullptr, sources());
        QVERIFY(box.read("argv.log").isEmpty());
        setup.refresh();
        QVERIFY(box.read("argv.log").contains("ydotool"));
    }
    void closingTheWindowFinishesOnceADictationCanRun() {
        Setup setup(nullptr, sources());
        setup.windowClosed();
        QVERIFY(!Setup::finished());
        installNemo(); putSpeech();
        setup.setRecording(true);
        setup.windowClosed();
        QVERIFY(Setup::finished() && !setup.recording());
    }
    void recordingEndsByItself() {
        Setup setup(nullptr, sources());
        QSignalSpy changed(&setup, &Setup::changed);
        setup.setRecording(true);
        QVERIFY(setup.recording());
        QCOMPARE(changed.size(), 1);
        setup.setRecording(false);
        QVERIFY(!setup.recording());
    }
    void pasteSetting() {
        Setup setup(nullptr, sources());
        setup.refresh();
        QVERIFY(setup.paste());
        setup.setPaste(false);
        QVERIFY(!setup.paste() && !pasteEnabled());
        setup.setPaste(true);
        QVERIFY(pasteEnabled());
        QVERIFY(setup.pasteNote().contains("KDE"));
    }
    void pasteNoteOnKde() {
        qputenv("SAYLINE_DESKTOP", "kde");
        QVERIFY(looked(sources())->pasteNote().contains("not installed"));
        script("ydotool", "exit 2\n");
        QVERIFY(looked(sources())->pasteNote().contains("daemon"));
        script("ydotool", "echo 'plus (+)'\n");
        QVERIFY(looked(sources())->pasteNote().contains("older"));
        script("ydotool", "exit 0\n");
        QCOMPARE(looked(sources())->pasteNote(), QString());
    }
    void shortcutIsKeptInSettings() {
        Setup setup(nullptr, sources());
        setup.refresh();
        QCOMPARE(setup.shortcut(), QString("Ctrl+Space"));
        QVERIFY(setup.shortcutEditable());
        QVERIFY(setup.setShortcut("Ctrl+Alt+D"));
        QCOMPARE(setup.shortcut(), QString("Ctrl+Alt+D"));
        QCOMPARE(setup.shortcutError(), QString());
        QCOMPARE(shortcutSetting(), QString("Ctrl+Alt+D"));
    }
    void badShortcutsKeepTheOldOne_data() {
        QTest::addColumn<QString>("keys");
        for (const auto *keys : {"D", "Shift+D", "", "Ctrl+Shift", "Ctrl+D, Ctrl+E", "F5", "Ctrl+Escape"})
            QTest::newRow(keys) << QString(keys);
    }
    void badShortcutsKeepTheOldOne() {
        QFETCH(QString, keys);
        Setup setup(nullptr, sources());
        setup.refresh();
        QVERIFY(!setup.setShortcut(keys));
        QVERIFY(!setup.shortcutError().isEmpty());
        QCOMPARE(setup.shortcut(), QString("Ctrl+Space"));
        QCOMPARE(shortcutSetting(), QString("Ctrl+Space"));
    }
    void portalShortcutIsFixed() {
        qputenv("WAYLAND_DISPLAY", "wayland-test");
        Setup setup(nullptr, sources());
        setup.refresh();
        QVERIFY(!setup.shortcutEditable());
        QVERIFY(!setup.shortcutNote().isEmpty());
        QVERIFY(!setup.setShortcut("Ctrl+Alt+D"));
        QVERIFY(!setup.shortcutError().isEmpty());
    }
    void gnomeShortcut() {
        qputenv("XDG_CURRENT_DESKTOP", "ubuntu:GNOME");
        box.write("binding", "'<Primary>space'\n");
        script("gsettings", "t='" + t() + "'\n"
            "case \"$1 $2 $3\" in\n"
            "  'get '*'keybinding:'*'/sayline/ binding') /bin/cat $t/binding ;;\n"
            "  'set '*'keybinding:'*'/sayline/ binding') echo \"$4\" > $t/binding ;;\n"
            "  'list-recursively org.gnome.desktop.wm.keybindings '*) echo \"x close ['<Alt>F4']\" ;;\n"
            "  'get org.gnome.settings-daemon.plugins.media-keys custom-keybindings') echo \"['/o/']\" ;;\n"
            "  'get '*':/o/ binding') echo \"'<Super>t'\" ;;\n"
            "esac\n");
        Setup setup(nullptr, sources());
        setup.refresh();
        QCOMPARE(setup.shortcut(), QString("Ctrl+Space"));
        QVERIFY(setup.shortcutEditable());
        QVERIFY(!setup.setShortcut("Alt+F4"));
        QVERIFY(!setup.setShortcut("Meta+T"));
        QCOMPARE(setup.shortcut(), QString("Ctrl+Space"));
        QVERIFY2(setup.setShortcut("Ctrl+Alt+D"), qPrintable(setup.shortcutError()));
        QCOMPARE(box.read("binding"), QByteArray("'<Control><Alt>d'\n"));
        QCOMPARE(setup.shortcut(), QString("Ctrl+Alt+D"));
    }
    void menuEntryOnlyFromAnAppImage() {
        installNemo(); putSpeech();
        writeModel(modelPath(), model);
        auto s = sources();
        s.appImage = box.path("Sayline.AppImage");
        box.write("Sayline.AppImage", "");
        QDir().mkpath(box.path("app/usr/share/sayline"));
        s.integration = box.path("app/usr/share/sayline/integration.sh");
        box.write("app/usr/share/sayline/integration.sh",
            "echo \"$* $APPDIR $APPIMAGE\" > '" + t() + "/integration.args'\n"
            "[ -f '" + t() + "/installer.fail' ] && { echo 'Sayline: KWin did not load the script.'; exit 1; }\n"
            "/bin/mkdir -p \"$XDG_DATA_HOME/applications\" \"$XDG_DATA_HOME/dbus-1/services\"\n"
            "echo \"Exec=\\\"$APPIMAGE\\\"\" > \"$XDG_DATA_HOME/applications/org.sayline.Sayline.desktop\"\n"
            "echo \"Exec=\\\"$APPIMAGE\\\" --background\" > \"$XDG_DATA_HOME/dbus-1/services/org.sayline.Sayline.service\"\n");
        box.write("installer.fail", "");
        Setup setup(nullptr, s);
        setup.refresh();
        QCOMPARE(setup.items().size(), 4);
        QCOMPARE(state(setup, "desktop"), QString("missing"));
        QVERIFY(setup.ready() && !setup.complete());
        setup.install();
        QVERIFY(finishes(setup));
        QCOMPARE(detail(setup, "desktop"), QString("KWin did not load the script."));
        QFile::remove(box.path("installer.fail"));
        setup.install();
        QVERIFY(finishes(setup));
        QCOMPARE(state(setup, "desktop"), QString("ready"));
        QVERIFY(setup.complete());
        QCOMPARE(box.read("integration.args"),
                 ("--install --keep-running " + box.path("app") + ' ' + s.appImage + '\n').toUtf8());
        // Another copy of the file: the entry points at the first one.
        box.write("Other.AppImage", "");
        s.appImage = box.path("Other.AppImage");
        QCOMPARE(state(*looked(s), "desktop"), QString("missing"));
    }
};

int main(int argc, char **argv) {
    Sandbox::instance();
    QGuiApplication app(argc, argv);
    app.setOrganizationName("Sayline");
    app.setApplicationName("sayline");
    SetupTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "setup_test.moc"
