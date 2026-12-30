// NOTCH_SPEC "Audio": nothing said is lost when the recogniser is slow or hangs up.
// The controller talks to a fake speech server in this process, on a free port
// ($SAYLINE_PORT). Audio is generated; no microphone, no real nemo-speech.
// The app refuses a server it did not start, so the fake `nemo-speech` is the
// process it starts, and the test opens the port on its behalf.
//
// No audio is given to the controller before the fake server has its connection,
// so none can reach a real server even if $SAYLINE_PORT were ignored.
#include <QtTest>
#include <QDirIterator>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QWebSocket>
#include <QWebSocketServer>
#include <csignal>
#include "common/sandbox.h"
#include "controller.h"

static constexpr int kMessage = 2040;          // bytes of every binary message
static constexpr int kBlock = 4 * kMessage;    // the fake recogniser hears one word per block
static constexpr int kWords = 16;
static constexpr double kBytesPerSecond = 32000;

// Never silent: each 16-bit sample says where it is (sign = which session).
static QByteArray speech(int bytes, int sign = 1) {
    QByteArray out(bytes, '\0');
    for (int i = 0; i < bytes / 2; ++i) {
        const qint16 v = qint16(sign * (1 + i / 3));
        out[2 * i] = char(v & 0xff);
        out[2 * i + 1] = char((v >> 8) & 0xff);
    }
    return out;
}
static int sampleAt(const QByteArray &b, int byte) {
    return qint16(quint8(b[byte]) | (quint16(quint8(b[byte + 1])) << 8));
}
static QString words(int n) {
    QStringList out;
    for (int i = 0; i < n; ++i) out << QString("w%1").arg(i);
    return out.join(' ');
}

// What one connection of the fake server does; the defaults behave well.
struct Behaviour {
    int endAfter = -1;          // bytes of audio after which it goes wrong
    bool endOnCommit = false;   // ...or when the commit arrives
    bool error = false;         // report an error instead of just hanging up
    bool keepOpen = false;      // with `error`: do not close afterwards
    bool silentOnCommit = false;
    int lagMs = 0;              // recognise nothing until the commit, then one word every lagMs
    int lagWords = 0;
};

class FakeServer : public QObject {
    Q_OBJECT
public:
    struct Connection {
        QPointer<QWebSocket> socket;
        Behaviour how;
        QByteArray audio;
        QList<int> binarySizes, badTextFrames;
        QStringList heard;
        int emitted = 0;
        bool ended = false, committed = false;
    };
    QList<Behaviour> plan;          // by connection; further ones use `otherwise`
    Behaviour otherwise;
    QList<std::shared_ptr<Connection>> connections;
    QString errorMessage = "backend broke";

    FakeServer() : ws("fake", QWebSocketServer::NonSecureMode) {
        connect(&tcp, &QTcpServer::newConnection, this, [this] {
            while (auto *s = tcp.nextPendingConnection()) route(s);
        });
        connect(&ws, &QWebSocketServer::newConnection, this, [this] {
            while (auto *s = ws.nextPendingConnection()) accept(s);
        });
    }
    ~FakeServer() override {
        stopListening();
        for (const auto &s : std::as_const(accepted)) delete s.data();  // QWebSocketServer leaves them to us
    }
    bool listen(quint16 port = 0) { return tcp.listen(QHostAddress::LocalHost, port); }
    bool listening() const { return tcp.isListening(); }
    void stopListening() {
        tcp.close();
        for (auto &c : connections) if (c->socket) { c->socket->disconnect(this); c->socket->abort(); }
    }

private:
    // One port serves the readiness probe and the WebSocket.
    void route(QTcpSocket *s) {
        auto handle = [this, s] {
            const QByteArray head = s->peek(65536);
            if (!head.contains("\r\n\r\n") || s->property("routed").toBool()) return;
            s->setProperty("routed", true);
            if (head.toLower().contains("upgrade: websocket")) {
                QObject::disconnect(s, &QTcpSocket::readyRead, this, nullptr);
                ws.handleConnection(s);
                return;
            }
            s->readAll();
            const QByteArray body = "{\"ready\":true}";
            const bool ready = head.startsWith("GET /ready");
            s->write(QByteArray("HTTP/1.1 ") + (ready ? "200 OK" : "404 Not Found")
                     + "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                     + QByteArray::number(body.size()) + "\r\n\r\n" + body);
            s->disconnectFromHost();
        };
        connect(s, &QTcpSocket::readyRead, this, handle);
        handle();
    }
    static void send(Connection &c, const QJsonObject &o) {
        if (c.socket && !c.ended) c.socket->sendTextMessage(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
    }
    void goWrong(const std::shared_ptr<Connection> &c) {
        if (c->how.error) send(*c, {{"type", "error"}, {"error", QJsonObject{{"message", errorMessage}}}});
        c->ended = true;
        if (c->how.keepOpen) return;
        const auto socket = c->socket;
        const bool afterError = c->how.error;
        // Not from inside the socket's own signal; what was sent gets time to leave.
        if (socket) socket->flush();
        QTimer::singleShot(50, this, [socket, afterError] {
            if (!socket) return;
            if (afterError) socket->close(); else socket->abort();
        });
    }
    void word(Connection &c, const QString &w) {
        const QString fragment = c.heard.isEmpty() ? w : ' ' + w;
        c.heard << w;
        send(c, {{"type", "conversation.item.input_audio_transcription.delta"}, {"delta", fragment},
                 {"audio_processed", c.audio.size() / kBytesPerSecond}});
    }
    void finishUp(const std::shared_ptr<Connection> &c) {
        send(*c, {{"type", "conversation.item.input_audio_transcription.completed"}, {"transcript", c->heard.join(' ')}});
        send(*c, {{"type", "input_audio_buffer.committed"}});
    }
    void lag(const std::shared_ptr<Connection> &c, int next) {
        QTimer::singleShot(c->how.lagMs, this, [this, c, next] {
            if (!c->socket || c->ended) return;
            if (next < c->how.lagWords) { word(*c, QString("w%1").arg(next)); lag(c, next + 1); }
            else finishUp(c);
        });
    }
    void recognise(const std::shared_ptr<Connection> &c) {
        while (!c->how.lagMs && !c->ended && c->audio.size() >= (c->emitted + 1) * kBlock) {
            const int at = c->emitted++ * kBlock;
            const int first = std::abs(sampleAt(c->audio, at)), last = std::abs(sampleAt(c->audio, at + kBlock - 2));
            if (!first || !last) continue;  // silence
            word(*c, QString("w%1").arg(qRound((first - 1) * 3.0 / (kBlock / 2))));
        }
    }
    QList<QPointer<QWebSocket>> accepted;
    void accept(QWebSocket *socket) {
        accepted << socket;
        auto c = std::make_shared<Connection>();
        c->socket = socket;
        c->how = connections.size() < plan.size() ? plan[connections.size()] : otherwise;
        connections << c;
        connect(socket, &QWebSocket::binaryMessageReceived, this, [this, c](const QByteArray &m) {
            if (c->ended) return;
            c->binarySizes << int(m.size());
            c->audio += m;
            recognise(c);
            if (c->how.endAfter >= 0 && c->audio.size() >= c->how.endAfter) goWrong(c);
        });
        connect(socket, &QWebSocket::textMessageReceived, this, [this, c](const QString &text) {
            const int n = int(text.toUtf8().size());
            // header (2, or 4 from 126 payload bytes) + 4 mask bytes + payload
            if (!c->binarySizes.isEmpty() && ((n < 126 ? 2 : 4) + 4 + n) % 8) c->badTextFrames << n;
            const auto type = QJsonDocument::fromJson(text.toUtf8()).object()["type"].toString();
            if (type == "session.update") send(*c, {{"type", "session.updated"}});
            if (type != "input_audio_buffer.commit" || c->ended) return;
            c->committed = true;
            if (c->how.endOnCommit) goWrong(c);
            else if (c->how.silentOnCommit) return;
            else if (c->how.lagMs) lag(c, 0);
            else finishUp(c);
        });
        send(*c, {{"type", "session.created"}});
    }
    QTcpServer tcp;
    QWebSocketServer ws;
};

// Shows and returns the transcript as it is, so the clipboard is the recogniser's text.
class EchoEngine : public FormatterEngine {
public:
    void reset() override { text.clear(); }
    void setTranscript(const std::string &t, bool) override { text = t; }
    bool step() override { return false; }
    std::string finish() override { return text; }
    std::string formatted() const override { return text; }
    std::string pending() const override { return {}; }
private:
    std::string text;
};

static int wordCount(const QString &s) { return int(s.simplified().split(' ', Qt::SkipEmptyParts).size()); }

class ControllerTest : public QObject {
    Q_OBJECT
    Sandbox &box = Sandbox::instance();
    std::unique_ptr<FakeServer> server;
    std::unique_ptr<Controller> c;
    QStringList shrank;
    QString lastShown;
    quint16 port = 0;
    int shownHeard = 0, shownText = 0;

    // The seams of INTERFACE.md, probed so that the program builds without them.
    template <class T = Controller> bool noMicrophone(T &controller) {
        if constexpr (requires { controller.m_noMicrophone = true; }) { controller.m_noMicrophone = true; return true; }
        else return false;
    }
    template <class T = Controller> void take(const QByteArray &pcm, T *controller) {
        if constexpr (requires { controller->takeAudio(pcm); }) controller->takeAudio(pcm);
        else qFatal("no takeAudio()");
    }

    void makeController() {
        c = std::make_unique<Controller>(nullptr, [](const std::vector<std::string> &) -> std::unique_ptr<FormatterEngine> {
            return std::make_unique<EchoEngine>();
        });
        disconnect(c.get(), &Controller::shortcutSoundRequested, c.get(), nullptr);
        connect(c.get(), &Controller::changed, this, [this] {
            const auto stage = c->stage();
            if (stage != "listening" && stage != "finishing") return;
            const int heard = wordCount(c->heard()), text = wordCount(c->formatted() + ' ' + c->pending());
            if (heard < shownHeard) shrank << QString("heard %1 -> %2 words").arg(shownHeard).arg(heard);
            if (text < shownText)
                shrank << QString("shown %1 -> %2 words: [%3] then [%4|%5], heard [%6], %7")
                              .arg(shownText).arg(text).arg(lastShown, c->formatted(), c->pending(), c->heard(), stage);
            lastShown = c->formatted() + "|" + c->pending();
            shownHeard = heard; shownText = text;
        });
    }
    void installServerProcess() {
        QFile tool(box.tools() + "/nemo-speech");
        QVERIFY(tool.open(QIODevice::WriteOnly | QIODevice::Truncate));
        tool.write(("#!/bin/sh\necho $$ >> '" + box.path("nemo.log") + "'\nexec /bin/sleep 120\n").toUtf8());
    }
    // Toggle and wait until the fake server has the session. False: nothing may be fed.
    bool start() {
        shownHeard = shownText = 0;
        shrank.clear();
        if (!noMicrophone(*c)) { qWarning("the seam m_noMicrophone is missing"); return false; }
        c->m_bridgeReady = true;
        c->m_focusId = "editor"; c->m_focusClass = "firefox";
        const int before = int(server->connections.size());
        c->Toggle();
        if (!server->listening()) {
            if (!QTest::qWaitFor([this] { return box.lines("nemo.log") >= 1; }, 8000) || !server->listen(port)) {
                qWarning() << "nemo-speech was not started; stage" << c->stage() << c->status();
                return false;
            }
        }
        if (!QTest::qWaitFor([&] { return c->stage() == "listening" && server->connections.size() > before; }, 10000)) {
            qWarning() << "no session with the fake server ($SAYLINE_PORT); stage" << c->stage() << c->status();
            return false;
        }
        return true;
    }
    void feed(const QByteArray &audio, int chunk = 3000, int pause = 12) {
        for (int at = 0; at < audio.size(); at += chunk) {
            take(audio.mid(at, chunk), c.get());
            QTest::qWait(pause);
        }
    }
    // Every message has the right size; what a connection got is the audio from
    // its beginning, then only silence.
    QString wireFault(const QByteArray &audio, int from = 0) const {
        for (int i = from; i < server->connections.size(); ++i) {
            const auto &k = *server->connections[i];
            for (int size : k.binarySizes)
                if (size != kMessage) return QString("connection %1: a binary message of %2 bytes").arg(i).arg(size);
            if (!k.badTextFrames.isEmpty())
                return QString("connection %1: unpadded text message of %2 bytes").arg(i).arg(k.badTextFrames.first());
            const int n = int(std::min(k.audio.size(), audio.size()));
            if (k.audio.left(n) != audio.left(n))
                return QString("connection %1: not the session's audio from the beginning").arg(i);
            if (k.audio.mid(n).count('\0') != k.audio.size() - n)
                return QString("connection %1: something else than silence after the audio").arg(i);
        }
        return {};
    }
    QByteArray clipboard() const { return box.read("selection"); }
    bool pastedOnce(const QString &text) {
        if (!QTest::qWaitFor([this] { return c->stage() == "done" || c->stage() == "error"; }, 25000)
            || c->stage() != "done") { qWarning() << "stage" << c->stage() << c->status() << c->heard(); return false; }
        QTest::qWait(300);
        if (QString::fromUtf8(clipboard()).simplified() != text) { qWarning() << "clipboard" << clipboard(); return false; }
        if (c->status() != "Pasted") { qWarning() << c->status(); return false; }
        if (box.lines("copy.log") != 1 || box.lines("keys.log") != 1) {
            qWarning() << "copies" << box.lines("copy.log") << "pastes" << box.lines("keys.log"); return false;
        }
        return true;
    }
    bool failedKeeping(const QString &text) {
        if (!QTest::qWaitFor([this] { return c->stage() == "error"; }, 25000)) {
            qWarning() << "stage" << c->stage() << c->status(); return false;
        }
        QTest::qWait(1500);
        if (c->stage() != "error" || box.lines("keys.log")) { qWarning() << c->stage() << box.read("keys.log"); return false; }
        if (text.isEmpty()) return box.lines("copy.log") == 0 && !c->status().contains("Text copied");
        if (QString::fromUtf8(clipboard()).simplified() != text) { qWarning() << "copied" << clipboard(); return false; }
        if (!c->status().endsWith("Text copied.")) { qWarning() << c->status(); return false; }
        return true;
    }

private slots:
    void init() {
        box.reset();
        QFile::remove(box.path("nemo.log"));
        QDir(box.path("config/sayline")).removeRecursively();
        {
            QTcpServer free;  // a port that nothing uses, released at once
            QVERIFY(free.listen(QHostAddress::LocalHost, 0));
            port = free.serverPort();
        }
        QVERIFY(port != 18080);
        qputenv("SAYLINE_PORT", QByteArray::number(port));
        installServerProcess();
        server = std::make_unique<FakeServer>();
        box.guard();
        makeController();
    }
    void cleanup() {
        c.reset();
        server.reset();
    }

    void theAudioArrivesAsGivenInMessagesOf2040Bytes_data() {
        QTest::addColumn<int>("bytes");
        QTest::addColumn<int>("chunk");
        QTest::newRow("odd-sized pieces") << kWords * kBlock + 1000 << 3000;
        QTest::newRow("tiny pieces") << kWords * kBlock + 2 << 614;
        QTest::newRow("all at once") << kWords * kBlock + 1000 << 1000000;
        QTest::newRow("an exact number of messages") << kWords * kBlock << 4096;
    }
    void theAudioArrivesAsGivenInMessagesOf2040Bytes() {
        QFETCH(int, bytes); QFETCH(int, chunk);
        QVERIFY(start());
        const auto audio = speech(bytes);
        feed(audio, chunk, chunk < 1000 ? 1 : 12);
        QTRY_COMPARE_WITH_TIMEOUT(c->heard().simplified(), words(kWords), 5000);
        c->Toggle();
        QVERIFY(pastedOnce(words(kWords)));
        QCOMPARE(server->connections.size(), 1);
        QCOMPARE(wireFault(audio), QString());
        QVERIFY2(server->connections[0]->audio.size() >= bytes, "the last samples were not sent");
        QVERIFY(server->connections[0]->committed);
    }

    void aLostConnectionLosesNothing_data() {
        QTest::addColumn<QString>("fault");
        for (const auto *fault : {"drop at the start", "drop in the middle", "drop twice", "drop three times, each further",
                                  "drop right after stop", "drop twice after stop", "error in the middle",
                                  "error, connection left open", "error right after stop"})
            QTest::newRow(fault) << fault;
    }
    void aLostConnectionLosesNothing() {
        QFETCH(QString, fault);
        const auto at = [](int blocks) { Behaviour b; b.endAfter = blocks * kBlock; return b; };
        Behaviour onCommit; onCommit.endOnCommit = true;
        if (fault == "drop at the start") { Behaviour b; b.endAfter = kMessage; server->plan = {b}; }
        if (fault == "drop in the middle") server->plan = {at(8)};
        if (fault == "drop twice") server->plan = {at(4), at(9)};
        if (fault == "drop three times, each further") server->plan = {at(3), at(6), at(9)};
        if (fault == "drop right after stop") server->plan = {onCommit};
        if (fault == "drop twice after stop") server->plan = {onCommit, onCommit};
        if (fault.startsWith("error")) {
            Behaviour b = fault == "error right after stop" ? onCommit : at(8);
            b.error = true;
            b.keepOpen = fault == "error, connection left open";
            server->plan = {b};
        }
        const int expected = int(server->plan.size()) + 1;
        QVERIFY(start());
        const auto audio = speech(kWords * kBlock + 1000);
        feed(audio);
        if (!fault.contains("after stop")) {
            // Caught up again while still listening: live audio went on meanwhile.
            QTRY_COMPARE_WITH_TIMEOUT(c->heard().simplified(), words(kWords), 10000);
            QCOMPARE(c->stage(), QString("listening"));
        }
        c->Toggle();
        QVERIFY(pastedOnce(words(kWords)));
        QCOMPARE(int(server->connections.size()), expected);
        QCOMPARE(wireFault(audio), QString());
        QVERIFY(server->connections.last()->audio.size() >= audio.size());
        QVERIFY2(shrank.isEmpty(), qPrintable(shrank.join("; ")));
    }

    // --- giving up: three connections in a row that get no further ---
    void threeConnectionsWithoutProgressFailAndKeepTheLongestText_data() {
        QTest::addColumn<bool>("error");
        QTest::addColumn<bool>("afterStop");
        QTest::newRow("dropped while listening") << false << false;
        QTest::newRow("errors while listening") << true << false;
        QTest::newRow("dropped while finishing") << false << true;
    }
    void threeConnectionsWithoutProgressFailAndKeepTheLongestText() {
        QFETCH(bool, error); QFETCH(bool, afterStop);
        Behaviour first;
        if (afterStop) first.endOnCommit = true; else first.endAfter = 8 * kBlock;
        first.error = error;
        Behaviour dead; dead.endAfter = 1; dead.error = error;
        server->plan = {first};
        server->otherwise = dead;
        server->errorMessage = "first line\nsecond line " + QString(2000, 'x');
        QVERIFY(start());
        const auto audio = speech(kWords * kBlock);
        feed(audio);
        if (afterStop) c->Toggle();
        const int heard = afterStop ? kWords : 8;
        QVERIFY(failedKeeping(words(heard)));
        QCOMPARE(server->connections.size(), 4);  // the good one, then three that got nowhere
        QCOMPARE(wireFault(audio), QString());
        QVERIFY2(!c->status().contains('\n') && c->status().size() <= 200, qPrintable(c->status().left(300)));
        const int after = int(server->connections.size());
        QTest::qWait(1500);
        QCOMPARE(server->connections.size(), after);
    }
    void threeConnectionsThatNeverHearAnythingFail() {
        server->otherwise.endAfter = 1;
        QVERIFY(start());
        feed(speech(4 * kBlock));
        QVERIFY(failedKeeping(QString()));
        QCOMPARE(server->connections.size(), 3);
    }
    void progressInBetweenStartsTheCountAgain() {
        const auto at = [](int blocks) { Behaviour b; b.endAfter = std::max(1, blocks * kBlock); return b; };
        // 4 words, twice nothing new, 8 words, twice nothing new, then well.
        server->plan = {at(4), at(0), at(0), at(8), at(0), at(0)};
        QVERIFY(start());
        const auto audio = speech(kWords * kBlock);
        feed(audio);
        QTRY_COMPARE_WITH_TIMEOUT(c->heard().simplified(), words(kWords), 15000);
        QCOMPARE(c->stage(), QString("listening"));
        c->Toggle();
        QVERIFY(pastedOnce(words(kWords)));
        QCOMPARE(server->connections.size(), 7);
        QCOMPARE(wireFault(audio), QString());
        QVERIFY2(shrank.isEmpty(), qPrintable(shrank.join("; ")));
    }

    // --- a slow recogniser ---
    void aSlowServerThatKeepsAnsweringIsWaitedFor() {
        server->otherwise.lagMs = 2500;
        server->otherwise.lagWords = 5;  // 15 s in all, never 10 s without a message
        QVERIFY(start());
        const auto audio = speech(kWords * kBlock);
        feed(audio);
        QElapsedTimer t; t.start();
        c->Toggle();
        QTest::qWait(11000);
        QCOMPARE(c->stage(), QString("finishing"));
        QCOMPARE(box.lines("copy.log"), 0);
        QVERIFY(pastedOnce(words(5)));
        QCOMPARE(server->connections.size(), 1);
        QCOMPARE(wireFault(audio), QString());
    }
    void tenSecondsWithoutAMessageEndWithTheLongestText() {
        server->otherwise.silentOnCommit = true;
        QVERIFY(start());
        feed(speech(kWords * kBlock));
        QTRY_COMPARE_WITH_TIMEOUT(c->heard().simplified(), words(kWords), 5000);
        QElapsedTimer t; t.start();
        c->Toggle();
        QTest::qWait(8500);
        QCOMPARE(c->stage(), QString("finishing"));
        QVERIFY(pastedOnce(words(kWords)));
        QVERIFY2(t.elapsed() <= 15000, qPrintable(QString::number(t.elapsed())));
    }

    // --- memory only ---
    bool audioOnDisk(const QByteArray &audio) const {
        const QByteArray needle = audio.mid(20000, 64);
        QDirIterator it(box.root(), QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            QFile f(it.next());
            if (f.open(QIODevice::ReadOnly)) {
                const auto body = f.readAll();
                if (body.contains(needle) || body.contains(needle.toBase64().left(60))) {
                    qWarning() << "audio found in" << f.fileName();
                    return true;
                }
            }
        }
        return false;
    }
    void theAudioIsNeverWrittenToDisk() {
        server->plan = {Behaviour{8 * kBlock}};
        QVERIFY(start());
        const auto audio = speech(kWords * kBlock);
        feed(audio);
        QVERIFY2(!audioOnDisk(audio), "while listening");
        c->Toggle();
        QVERIFY(pastedOnce(words(kWords)));
        QVERIFY2(!audioOnDisk(audio), "after the session");
    }
    void theNextSessionStartsWithEmptyAudio() {
        QVERIFY(start());
        const auto first = speech(kWords * kBlock + 1000, 1);
        feed(first);
        c->Toggle();
        QVERIFY(pastedOnce(words(kWords)));
        const int used = int(server->connections.size());
        box.reset();
        installServerProcess();
        QVERIFY(start());
        const auto second = speech(4 * kBlock, -1);
        feed(second);
        QTRY_COMPARE_WITH_TIMEOUT(c->heard().simplified(), words(4), 5000);
        c->Toggle();
        QVERIFY(pastedOnce(words(4)));
        const int from = server->connections.size() > used ? used : used - 1;
        auto &k = *server->connections.last();
        // A connection kept open carries both sessions; a new one only the second.
        const QByteArray got = from == used ? k.audio : k.audio.mid(k.audio.indexOf(second.left(64)));
        QVERIFY2(got.startsWith(second.left(int(std::min(got.size(), second.size())))), "old audio was sent again");
        QVERIFY(got.size() >= second.size());
    }

    // --- the server ends: it is started again ---
    void aServerThatEndsIsStartedAgain() {
        QVERIFY(noMicrophone(*c));
        c->m_bridgeReady = true;
        c->m_focusId = "editor"; c->m_focusClass = "firefox";
        c->Toggle();
        QTRY_VERIFY2_WITH_TIMEOUT(box.lines("nemo.log") == 1, "nemo-speech was not started", 8000);
        QVERIFY(server->listen(port));
        QTRY_VERIFY2_WITH_TIMEOUT(c->stage() == "listening" && server->connections.size() == 1, qPrintable(c->stage()), 10000);
        const auto audio = speech(kWords * kBlock);
        feed(audio.left(8 * kBlock));
        QTRY_COMPARE_WITH_TIMEOUT(c->heard().simplified(), words(8), 5000);
        const int pid = box.read("nemo.log").trimmed().toInt();
        QVERIFY(pid > 1);
        QCOMPARE(::kill(pid, SIGKILL), 0);  // our own fake
        server->stopListening();
        feed(audio.mid(8 * kBlock));
        QTRY_VERIFY2_WITH_TIMEOUT(box.lines("nemo.log") == 2, "the server was not started again", 10000);
        QVERIFY(server->listen(port));
        QTRY_COMPARE_WITH_TIMEOUT(c->heard().simplified(), words(kWords), 10000);
        c->Toggle();
        QVERIFY(pastedOnce(words(kWords)));
        QCOMPARE(wireFault(audio), QString());
    }
};

int main(int argc, char **argv) {
    Sandbox &box = Sandbox::instance();
    QDir().mkpath(box.path("tmp"));
    qputenv("TMPDIR", box.path("tmp").toUtf8());  // temporary files are scanned too
    QGuiApplication app(argc, argv);
    app.setOrganizationName("SaylineTest");
    app.setApplicationName("sayline");
    ControllerTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "audio_test.moc"
