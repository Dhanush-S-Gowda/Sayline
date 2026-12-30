// The controller against docs/NOTCH_SPEC.md: "Stages", "Finishing", "Files".
// No microphone, speech server or language model: recogniser events go into
// handleMessage(), and the formatting engine is a fake behind the factory seam.
#include <QtTest>
#include <QClipboard>
#include <QGuiApplication>
#include <QWindow>
#include <QScopeGuard>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaClassInfo>
#include <QSemaphore>
#include <QTimeZone>
#include <QSettings>
#include <atomic>
#include <mutex>
#include <stdexcept>
#include "common/sandbox.h"
#include "controller.h"
#include "setup.h"
#include "runtime.h"

using Words = std::vector<std::string>;

// The real language model named by the environment, noted before any test unsets it.
static QByteArray g_realModel;

// What the fake engine does, set by each test.
struct Plan {
    std::atomic<bool> factoryThrows{false}, factoryNull{false}, stepThrows{false}, finishThrows{false};
    std::atomic<bool> blockFinish{false};  // finish() waits for `gate`
    std::atomic<int> blockStepOn{0};       // step() waits for `gate` when the text has this many words
    std::atomic<int> created{0}, finishes{0}, reports{0}, blocked{0};
    QSemaphore gate;
    std::mutex mutex;
    Words listed;
};

// formatted() is "Fmt: <all but the last word>", pending() the last word,
// finish() "Final: <text>." -- so each source of a published text is visible.
class FakeEngine : public FormatterEngine {
public:
    explicit FakeEngine(std::shared_ptr<Plan> p) : plan(std::move(p)) {}
    void reset() override { text.clear(); }
    void setTranscript(const std::string &t, bool) override { text = t; asked = false; }
    bool step() override {
        if (plan->stepThrows) throw std::runtime_error("step failed");
        if (plan->blockStepOn && int(split().size()) == plan->blockStepOn && !asked) {
            asked = true; ++plan->blocked; plan->gate.acquire(); return true;
        }
        return false;
    }
    std::string finish() override {
        ++plan->finishes;
        if (plan->finishThrows) throw std::runtime_error("finish failed");
        if (plan->blockFinish.exchange(false)) { ++plan->blocked; plan->gate.acquire(); }
        return "Final: " + text + ".";
    }
    std::string formatted() const override {
        ++plan->reports;
        const auto w = split();
        std::string out = "Fmt:";
        for (size_t i = 0; i + 1 < w.size(); ++i) out += " " + w[i];
        return text.empty() ? "" : out;
    }
    std::string pending() const override { const auto w = split(); return w.empty() ? "" : w.back(); }
private:
    Words split() const {
        Words out;
        for (const auto &w : QString::fromStdString(text).split(' ', Qt::SkipEmptyParts)) out.push_back(w.toStdString());
        return out;
    }
    std::shared_ptr<Plan> plan;
    std::string text;
    bool asked = false;
};

static FormatterFactory factoryFor(const std::shared_ptr<Plan> &plan) {
    return [plan](const Words &words) -> std::unique_ptr<FormatterEngine> {
        ++plan->created;
        { std::lock_guard<std::mutex> lock(plan->mutex); plan->listed = words; }
        if (plan->factoryThrows) throw std::runtime_error("cannot load");
        if (plan->factoryNull) return nullptr;
        return std::make_unique<FakeEngine>(plan);
    };
}

class ControllerTest : public QObject {
    Q_OBJECT
    Sandbox &box = Sandbox::instance();
    std::shared_ptr<Plan> plan;
    std::unique_ptr<Controller> c;
    QStringList stages;

    const QByteArray kCopied = "Copied, press Ctrl+V";

    template <class T = Controller> static void noMicrophone(T &controller) {
        if constexpr (requires { controller.m_noMicrophone = true; }) controller.m_noMicrophone = true;
    }
    void make(FormatterFactory factory) {
        c = std::make_unique<Controller>(nullptr, std::move(factory));
        noMicrophone(*c);
        disconnect(c.get(), &Controller::shortcutSoundRequested, c.get(), nullptr);
        connect(c.get(), &Controller::changed, this, [this] {
            if (stages.isEmpty() || stages.last() != c->stage()) stages << c->stage();
        });
    }
    // Toggle, then stand in for the microphone and speech server connecting.
    // The bridge is left "not ready" so that no backend or port is ever touched.
    void listen(const QString &window = "editor", const QString &app = "firefox") {
        c->Toggle();
        c->m_focusDeadline.stop();
        c->m_focusId = window; c->m_focusClass = app;
        c->m_listenTime.start(); c->m_elapsedTimer.start();
        c->setPhase(Controller::Listening, "Listening…");
    }
    void server(const QJsonObject &o) { c->handleMessage(QString::fromUtf8(QJsonDocument(o).toJson())); }
    void delta(const QString &text) { server({{"type", "conversation.item.input_audio_transcription.delta"}, {"delta", text}}); }
    void completed(const QString &text) { server({{"type", "conversation.item.input_audio_transcription.completed"}, {"transcript", text}}); }
    void committed() { server({{"type", "input_audio_buffer.committed"}}); }
    void say(const QString &text) { delta(text); completed(text); }
    void stop() { c->Toggle(); committed(); }

    QByteArray clipboard() const { return box.read("selection"); }
    // The key events of every paste, as "29:1 47:1 47:0 29:0".
    QStringList keysSent() const {
        QStringList out;
        for (const auto &line : QString::fromUtf8(box.read("keys.log")).split('\n', Qt::SkipEmptyParts))
            for (const auto &word : line.split(' ', Qt::SkipEmptyParts))
                if (word.contains(':')) out << word;
        return out;
    }
    static QStringList keys(const char *s) { return QString(s).split(' '); }
    // Done, the clipboard holds `text`, copied once; `paste` sent once (null: no keys).
    bool published(const QByteArray &text, const QByteArray &status, const char *paste = "29:1 47:1 47:0 29:0") {
        if (!QTest::qWaitFor([this] { return c->stage() == "done"; }, 6000)) { qWarning() << "stage" << c->stage() << c->status(); return false; }
        QTest::qWait(250);  // anything sent a second time would arrive by now
        if (clipboard() != text) { qWarning() << "clipboard" << clipboard() << "expected" << text; return false; }
        if (c->status().toUtf8() != status) { qWarning() << "status" << c->status(); return false; }
        if (box.lines("copy.log") != 1) { qWarning() << "copies" << box.lines("copy.log"); return false; }
        if (!paste) return box.lines("keys.log") == 0;
        if (box.lines("keys.log") != 1 || keysSent() != keys(paste)) { qWarning() << "keys" << box.read("keys.log"); return false; }
        if (box.read("selection.at-paste") != text) { qWarning() << "pasted before the clipboard held the text"; return false; }
        return true;
    }
    QJsonObject history() const {
        const QDir dir(box.path("state/sayline/transcripts"));
        QFile file(dir.filePath("session-" + c->m_sessionId + ".json"));
        if (!file.open(QIODevice::ReadOnly)) return {};
        if (file.permissions() & (QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther | QFile::WriteOther)) {
            qWarning() << "history is readable by others"; return {};
        }
        return QJsonDocument::fromJson(file.readAll()).object();
    }

private slots:
    void init() {
        box.reset(); box.guard();
        qunsetenv("SAYLINE_WORDS"); qunsetenv("SAYLINE_LM");
        qputenv("SAYLINE_DESKTOP", "kde");
        QSettings().clear(); QSettings().sync();
        QDir(box.path("config/sayline")).removeRecursively();
        stages.clear();
        plan = std::make_shared<Plan>();
        make(factoryFor(plan));
    }
    void cleanup() {
        plan->gate.release(100);
        c.reset();
        QVERIFY2(!box.read("argv.log").contains("nemo-speech"), "a speech server was started");
    }

    // --- the interface QML and D-Bus rely on ---
    void propertiesAllNotifyWithChanged() {
        const QMetaObject &m = Controller::staticMetaObject;
        const QList<QPair<QByteArray, QByteArray>> wanted{{"stage", "QString"}, {"status", "QString"}, {"heard", "QString"},
            {"formatted", "QString"}, {"pending", "QString"}, {"level", "double"}, {"elapsed", "int"}};
        for (const auto &[name, type] : wanted) {
            const int i = m.indexOfProperty(name);
            QVERIFY2(i >= 0, name.constData());
            QCOMPARE(QByteArray(m.property(i).typeName()), type);
            QCOMPARE(m.property(i).notifySignal().methodSignature(), QByteArray("changed()"));
        }
        QVERIFY(m.indexOfMethod("Toggle()") >= 0);
    }
    void dbusInterfaceUnchanged() {
        const QMetaObject &m = Controller::staticMetaObject;
        const int info = m.indexOfClassInfo("D-Bus Interface");
        QVERIFY(info >= 0);
        QCOMPARE(QByteArray(m.classInfo(info).value()), QByteArray("org.sayline.Sayline"));
        for (const auto *slot : {"Toggle()", "ToggleOnWindow(QString)", "PlacementTarget()", "Quit()",
                                 "Focus(QString,QString,QString)", "BridgeEvent(QString,QString,QString)", "Words()", "Settings()"}) {
            const int i = m.indexOfSlot(slot);
            QVERIFY2(i >= 0, slot);
            QCOMPARE(m.method(i).access(), QMetaMethod::Public);
        }
    }

    // --- what a dictation needs ---
    // A Setup that finds its files in the box. The engine is silent, so that asking
    // it for its models leaves no trace.
    std::unique_ptr<Setup> needs(bool engine, bool speech, bool language) {
        QDir(box.path("models")).removeRecursively();
        QFile::remove(box.path("bin/nemo-speech"));
        if (engine) {
            box.write("bin/nemo-speech", "#!/bin/sh\nexit 1\n");
            QFile::setPermissions(box.path("bin/nemo-speech"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        }
        qputenv("NEMO_SPEECH_MODEL_DIR", box.path("models").toUtf8());
        if (speech) {
            const auto revision = box.path("models/nvidia/nemotron-speech-streaming-en-0.6b/abc");
            QDir().mkpath(revision);
            box.write("models/nvidia/nemotron-speech-streaming-en-0.6b/abc/model.gguf", "x");
        }
        box.write("language.gguf", "x");
        qputenv("SAYLINE_LM", box.path(language ? "language.gguf" : "none.gguf").toUtf8());
        auto setup = std::make_unique<Setup>();
        QFile::remove(box.path("keys.log"));  // it asked ydotool whether it works
        c->setSetup(setup.get());
        return setup;
    }
    void nothingStartsWithoutTheEngineAndTheModel_data() {
        QTest::addColumn<bool>("engine");
        QTest::addColumn<bool>("speech");
        QTest::newRow("no engine") << false << true;
        QTest::newRow("no speech model") << true << false;
    }
    void nothingStartsWithoutTheEngineAndTheModel() {
        QFETCH(bool, engine);
        QFETCH(bool, speech);
        const auto setup = needs(engine, speech, true);
        QSignalSpy asked(c.get(), &Controller::settingsRequested);
        c->Toggle();
        QCOMPARE(asked.size(), 1);
        QCOMPARE(c->stage(), QString("hidden"));
        QCOMPARE(c->m_backend.state(), QProcess::NotRunning);
        QVERIFY(c->m_sessionId.isEmpty());
        QVERIFY(!c->startBackend());  // nor when a lost connection is taken up again
        QCOMPARE(c->m_backend.state(), QProcess::NotRunning);
        c->setSetup(nullptr);
    }
    void withBothADictationStarts() {
        const auto setup = needs(true, true, true);
        QSignalSpy asked(c.get(), &Controller::settingsRequested);
        c->Toggle();
        QCOMPARE(asked.size(), 0);
        QCOMPARE(c->stage(), QString("preparing"));
        c->Toggle();
        c->setSetup(nullptr);
    }
    void toggleIsIgnoredWhileAShortcutIsRecorded() {
        const auto setup = needs(true, true, true);
        setup->setRecording(true);
        QSignalSpy asked(c.get(), &Controller::settingsRequested);
        c->Toggle();
        c->ToggleOnWindow("editor");
        QCOMPARE(c->stage(), QString("hidden"));
        QCOMPARE(asked.size(), 0);
        QVERIFY(c->m_sessionId.isEmpty());
        setup->setRecording(false);
        c->setSetup(nullptr);
    }
    void theMissingLanguageModelIsMentionedOnce() {
        plan->factoryThrows = true;
        auto setup = needs(true, true, false);
        listen(); say("first"); stop();
        QVERIFY(published("first", "Pasted. Basic punctuation only: see Settings"));
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("hidden"), 5000);
        box.reset();
        setup = needs(true, true, false);
        listen(); say("second"); stop();
        QVERIFY(published("second", "Pasted"));
        c->setSetup(nullptr);
    }

    // --- spoken punctuation is gone ---
    void spokenPunctuationHasNoInterface() {
        const QMetaObject &m = Controller::staticMetaObject;
        QCOMPARE(m.indexOfProperty("punctuationEnabled"), -1);
        for (int i = 0; i < m.methodCount(); ++i)
            QVERIFY2(!m.method(i).methodSignature().toLower().contains("punctuation"), m.method(i).methodSignature().constData());
    }
    void commandPhrasesAreOrdinaryWords() {
        // A preference stored by an older version must not bring the mode back.
        QSettings().setValue("dictation/punctuationEnabled", true);
        QSettings().sync();
        make(factoryFor(plan));
        const QString words = "hello comma world full stop new line caps lock on backspace";
        listen(); delta(words);
        QCOMPARE(c->heard(), words);
        completed(words); stop();
        QVERIFY(published("Final: " + words.toUtf8() + ".", "Pasted"));
        QCOMPARE(plan->finishes.load(), 1);  // the model formats, not a command table
        QCOMPARE(c->heard(), words);
    }
    void commandPhrasesSurviveWithoutTheModel() {
        plan->factoryThrows = true;
        const QString words = "hello comma world full stop new line literal comma";
        listen(); say(words);
        QCOMPARE(c->heard(), words);
        stop();
        QVERIFY(published(words.toUtf8(), "Pasted"));
    }
    void historyHasNoPunctuationFields() {
        listen(); say("hello comma world full stop"); stop();
        QVERIFY(published("Final: hello comma world full stop.", "Pasted"));
        const auto record = history();
        QCOMPARE(record["transcript"].toString(), QString("hello comma world full stop"));
        QCOMPARE(record["rendered_transcript"].toString(), QString("Final: hello comma world full stop."));
        for (const auto &key : record.keys()) QVERIFY2(!key.startsWith("punctuation"), qPrintable(key));
    }

    // --- stages and the normal path ---
    void stagesFromHiddenToDoneToHidden() {
        QCOMPARE(c->stage(), QString("hidden"));
        c->Toggle();
        QCOMPARE(c->stage(), QString("preparing"));
        QVERIFY(!c->status().isEmpty());
        c->m_focusDeadline.stop(); c->m_focusId = "editor"; c->m_focusClass = "firefox";
        c->setPhase(Controller::Listening, "Listening…");
        QCOMPARE(c->stage(), QString("listening"));
        say("hello world");
        c->Toggle();
        QCOMPARE(c->stage(), QString("finishing"));
        QVERIFY(!c->status().isEmpty());
        QElapsedTimer done;
        committed();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("done"), 5000);
        done.start();
        QCOMPARE(c->status(), QString("Pasted"));
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("hidden"), 3000);
        // `done` lasts 1400 ms, and the window is told when it ends.
        QVERIFY2(done.elapsed() >= 1250 && done.elapsed() <= 2200, qPrintable(QString::number(done.elapsed())));
        QCOMPARE(stages.last(), QString("hidden"));
        stages.removeDuplicates();
        QCOMPARE(stages, (QStringList{"preparing", "listening", "finishing", "done", "hidden"}));
    }
    void finalTextIsTheEnginesAndIsCopiedAndPastedOnce() {
        listen(); say("alpha beta gamma"); stop();
        QVERIFY(published("Final: alpha beta gamma.", "Pasted"));
        QCOMPARE(plan->finishes.load(), 1);
        QCOMPARE(c->formatted(), QString("Final: alpha beta gamma."));
        QCOMPARE(c->pending(), QString());
        QCOMPARE(c->heard(), QString("alpha beta gamma"));
    }
    void nothingIsTypedOrCopiedBeforeStop() {
        listen();
        const QStringList words{"one", " more", " word", " and", " another", " revision"};
        for (const auto &w : words) { delta(w); QTest::qWait(120); }
        completed("one more word and another revision");
        delta("then some more"); QTest::qWait(1500);  // past the engine's pause flush
        QCOMPARE(box.lines("copy.log"), 0);
        QCOMPARE(box.lines("keys.log"), 0);
        QVERIFY(clipboard().isEmpty());
        QCOMPARE(c->stage(), QString("listening"));
    }
    void heardFormattedAndPendingWhileListening() {
        listen(); delta("alpha beta gamma");
        QCOMPARE(c->heard(), QString("alpha beta gamma"));
        QTRY_COMPARE(c->formatted(), QString("Fmt: alpha beta"));
        QCOMPARE(c->pending(), QString("gamma"));
        delta(" delta");
        QTRY_COMPARE(c->formatted(), QString("Fmt: alpha beta gamma"));
        QCOMPARE(c->pending(), QString("delta"));
        QCOMPARE(c->heard(), QString("alpha beta gamma delta"));
    }
    void changedIsEmittedForNewWordsAndEngineResults() {
        listen();
        QSignalSpy changed(c.get(), &Controller::changed);
        plan->blockStepOn = 2;
        delta("alpha beta");
        QVERIFY(changed.count() >= 1);
        QTRY_COMPARE(plan->blocked.load(), 1);
        changed.clear();
        plan->gate.release();
        QTRY_VERIFY(changed.count() >= 1);  // the engine's answer arrived
    }
    void theLastWordsReachTheFinalText() {
        listen(); delta("alpha beta");
        c->Toggle();
        delta(" gamma");  // arrives after stop, before the server commits
        completed("alpha beta gamma delta");
        committed();
        QVERIFY(published("Final: alpha beta gamma delta.", "Pasted"));
    }
    void serverThatNeverCommitsStillPublishes() {
        listen(); say("alpha beta"); c->Toggle();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("done"), 15000);
        QCOMPARE(clipboard(), QByteArray("Final: alpha beta."));
        QCOMPARE(box.lines("keys.log"), 1);
    }
    void pasteKeysFollowTheAppFocusedAtThatMoment_data() {
        QTest::addColumn<QString>("app"); QTest::addColumn<QByteArray>("paste");
        QTest::newRow("browser") << "firefox" << QByteArray("29:1 47:1 47:0 29:0");
        QTest::newRow("terminal") << "org.kde.konsole" << QByteArray("29:1 42:1 47:1 47:0 42:0 29:0");
        QTest::newRow("zed") << "dev.zed.Zed" << QByteArray("42:1 110:1 110:0 42:0");
    }
    void pasteKeysFollowTheAppFocusedAtThatMoment() {
        QFETCH(QString, app); QFETCH(QByteArray, paste);
        listen("first-window", app == "firefox" ? "org.kde.konsole" : "firefox");
        say("some words");
        plan->blockFinish = true;
        stop();
        QTRY_COMPARE(plan->blocked.load(), 1);
        c->acceptFocus("another-window", app);  // the user moves on while it finishes
        plan->gate.release();
        QVERIFY(published("Final: some words.", "Pasted", paste.constData()));
        QVERIFY2(!keysSent().contains("14:1"), "backspace sent");
    }
    void transcriptNeverAppearsInProcessArguments() {
        listen(); say("zorvane secretphrase"); stop();
        QVERIFY(published("Final: zorvane secretphrase.", "Pasted"));
        const auto argv = box.read("argv.log");
        QVERIFY(argv.contains("wl-copy"));
        QVERIFY2(!argv.contains("zorvane") && !argv.contains("secretphrase"), argv.constData());
    }

    // --- nothing said ---
    // Ends in `hidden`, whatever the server answers; `finishing` for at most 10 s.
    void stoppingBeforeAnythingWasSaid_data() {
        QTest::addColumn<QString>("heard");
        QTest::addColumn<QString>("answer");
        for (const auto *answer : {"commits", "never answers", "commits an empty transcript", "reports an error",
                                   "commits, then an empty transcript"}) {
            QTest::addRow("silence, server %s", answer) << "" << answer;
        }
        QTest::newRow("blank words") << "   " << "commits";
    }
    void stoppingBeforeAnythingWasSaid() {
        QFETCH(QString, heard);
        QFETCH(QString, answer);
        listen();
        if (!heard.isEmpty()) say(heard);
        stages.clear();
        QElapsedTimer t; t.start();
        c->Toggle();
        if (answer == "commits") committed();
        else if (answer == "commits an empty transcript") { completed(""); committed(); }
        else if (answer == "commits, then an empty transcript") { committed(); completed(""); }
        else if (answer == "reports an error")
            server({{"type", "error"}, {"error", QJsonObject{{"message", "buffer too small"}}}});
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("hidden"), 13000);
        QVERIFY2(t.elapsed() <= 11500, qPrintable(QString("hidden only after %1 ms (at most 10 s)").arg(t.elapsed())));
        QTest::qWait(400);
        QCOMPARE(c->stage(), QString("hidden"));
        QCOMPARE(box.lines("copy.log"), 0);
        QCOMPARE(box.lines("keys.log"), 0);
        QVERIFY2(!stages.contains("done") && !stages.contains("error"), qPrintable(stages.join(' ')));
    }
    void aShortWordStillOnItsWayIsNotLost() {
        listen();
        c->Toggle();
        // Going to `hidden` at once is allowed; passing through `finishing` is for this word.
        if (c->stage() != "finishing") QSKIP("stopping with nothing heard hides at once");
        delta("yes");
        completed("yes");
        committed();
        QVERIFY(published("Final: yes.", "Pasted"));
    }
    void stoppingWhilePreparingHides() {
        c->Toggle();
        QCOMPARE(c->stage(), QString("preparing"));
        c->Toggle();
        QCOMPARE(c->stage(), QString("hidden"));
        QCOMPARE(box.lines("copy.log"), 0);
    }

    // --- the clipboard is the fallback; only an unverified clipboard is an error ---
    void missingPasteToolLeavesTheTextCopied() {
        QVERIFY(QFile::remove(box.tools() + "/ydotool"));
        listen();
        QCOMPARE(c->stage(), QString("listening"));  // dictation still starts
        say("keep these words"); stop();
        QVERIFY(published("Final: keep these words.", kCopied, nullptr));
        QVERIFY(!stages.contains("error"));
    }
    void failingPasteToolLeavesTheTextCopied() {
        box.write("keys.fail", "");
        listen(); say("keep these words"); stop();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("done"), 5000);
        QCOMPARE(c->status().toUtf8(), kCopied);
        QCOMPARE(clipboard(), QByteArray("Final: keep these words."));
        QTest::qWait(300);
        QCOMPARE(box.lines("keys.log"), 1);  // not retried
        QVERIFY(!stages.contains("error"));
    }
    void noFocusedAppLeavesTheTextCopied() {
        listen(); say("keep these words");
        c->acceptFocus("", "");
        stop();
        QVERIFY(published("Final: keep these words.", kCopied, nullptr));
    }
    // --- pasting is optional (settings.ini, [output] paste) ---
    void setting(const QByteArray &body) {
        QDir().mkpath(box.path("config/sayline"));
        box.write("config/sayline/settings.ini", body);
    }
    bool pasteToolStarted() const {
        for (const auto &line : box.read("argv.log").split('\n'))
            if (line.startsWith("ydotool")) return true;
        return false;
    }
    void pasteNeverOnlyCopies_data() {
        QTest::addColumn<QString>("tool");
        for (const auto *tool : {"works", "fails", "missing"}) QTest::newRow(tool) << tool;
    }
    void pasteNeverOnlyCopies() {
        QFETCH(QString, tool);
        if (tool == "fails") box.write("keys.fail", "");
        if (tool == "missing") QVERIFY(QFile::remove(box.tools() + "/ydotool"));
        setting("[output]\npaste=never\n");
        listen(); say("keep these words"); stop();
        QVERIFY(published("Final: keep these words.", kCopied, nullptr));
        QVERIFY2(!pasteToolStarted(), "ydotool was started although paste=never");
        QVERIFY(!stages.contains("error"));
    }
    void anyOtherSettingPastes_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("auto") << QByteArray("[output]\npaste=auto\n");
        QTest::newRow("empty file") << QByteArray("");
        QTest::newRow("no such key") << QByteArray("[output]\nother=never\n");
        QTest::newRow("key in another section") << QByteArray("[input]\npaste=never\n");
        QTest::newRow("unknown value") << QByteArray("[output]\npaste=sometimes\n");
        QTest::newRow("empty value") << QByteArray("[output]\npaste=\n");
        QTest::newRow("not an ini file") << QByteArray("\x01\x02 [[[ never");
    }
    void anyOtherSettingPastes() {
        QFETCH(QByteArray, body);
        setting(body);
        listen(); say("some words"); stop();
        QVERIFY(published("Final: some words.", "Pasted"));
    }
    void thePasteSettingIsReadAtEverySessionStart() {
        const auto session = [this](const QByteArray &body, bool paste) {
            box.reset();
            setting(body);
            listen(); say("some words"); stop();
            return paste ? published("Final: some words.", "Pasted")
                         : published("Final: some words.", kCopied, nullptr) && !pasteToolStarted();
        };
        QVERIFY(session("[output]\npaste=auto\n", true));
        QVERIFY(session("[output]\npaste=never\n", false));
        QVERIFY(session("[output]\npaste=auto\n", true));
        QVERIFY(session("[output]\npaste=never\n", false));
    }
    // --- any other desktop: no bridge, no wl-clipboard, no keys ---
    void anotherDesktopOnlyCopies() {
        qputenv("SAYLINE_DESKTOP", "other");
        make(factoryFor(plan));
        QVERIFY(QFile::remove(box.tools() + "/wl-copy"));
        QVERIFY(QFile::remove(box.tools() + "/wl-paste"));
        QVERIFY(harmlessBackend());
        c->Toggle();
        QVERIFY(c->m_phase != Controller::WaitingForFocus);
        c->setPhase(Controller::Listening, "Listening\u2026");
        say("some words"); stop();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("done"), 5000);
        QCOMPARE(c->status().toUtf8(), kCopied);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("Final: some words."));
        QCOMPARE(box.lines("keys.log"), 0);
    }
    // There it holds the shortcut and the clipboard: idling frees the server only.
    void anotherDesktopStaysRunningWhenIdle() {
        qputenv("SAYLINE_DESKTOP", "other");
        make(factoryFor(plan));
        QVERIFY(harmlessBackend());
        c->m_idle.start(30);
        QTRY_COMPARE(c->m_backend.state(), QProcess::NotRunning);
        QCOMPARE(c->m_phase, Controller::Idle);
        QCOMPARE(c->stage(), QString("hidden"));
    }

    // --- editing the words ---
    void editWordsIsForTheWindowNotForDBus() {
        const QMetaObject &m = Controller::staticMetaObject;
        const int i = m.indexOfMethod("EditWords()");
        QVERIFY2(i >= 0, "no EditWords()");
        QCOMPARE(m.method(i).methodType(), QMetaMethod::Method);  // Q_INVOKABLE, not an exported slot
        QVERIFY(m.indexOfSlot("Words()") >= 0);  // `sayline --words`
    }
    void editWordsAsksForTheWindowAndKeepsTheFile_data() {
        QTest::addColumn<bool>("environment");
        QTest::newRow("default location") << false;
        QTest::newRow("$SAYLINE_WORDS") << true;
    }
    void editWordsAsksForTheWindowAndKeepsTheFile() {
        QFETCH(bool, environment);
        const QString name = environment ? "mine.txt" : "config/sayline/words.txt";
        QDir().mkpath(box.path("config/sayline"));
        const QByteArray body = "# mine\nZorvane";
        box.write(name, body);
        if (environment) qputenv("SAYLINE_WORDS", box.path(name).toUtf8());
        QCOMPARE(Controller::wordsFile(), box.path(name));
        QSignalSpy asked(c.get(), &Controller::wordsRequested);
        c->EditWords();
        c->Words();
        QCOMPARE(asked.count(), 2);
        QCOMPARE(box.read(name), body);
        if (environment) QVERIFY(!QFile::exists(box.path("config/sayline/words.txt")));
    }
    void editWordsCreatesAMissingFileWithSayline() {
        c->EditWords();
        QCOMPARE(entries(box.read("config/sayline/words.txt")), QList<QByteArray>{"Sayline"});
    }
    void aDictationGoesOnWhileTheWordsAreEdited() {
        QDir().mkpath(box.path("config/sayline"));
        box.write("config/sayline/words.txt", "Zorvane\n");
        listen(); say("first part");
        c->EditWords();
        QCOMPARE(c->stage(), QString("listening"));
        box.write("config/sayline/words.txt", "Zorvane\nQuillmere\n");
        say("second part"); stop();
        QVERIFY(published("Final: first part second part.", "Pasted"));  // the window is not in front
        box.reset();
        listen(); say("next"); stop();
        QVERIFY(published("Final: next.", "Pasted"));
        std::lock_guard<std::mutex> l(plan->mutex);
        QCOMPARE(plan->listed, (Words{"Zorvane", "Quillmere"}));
    }
    void nothingIsPastedIntoTheWordsWindow() {
        QWindow window;
        window.setObjectName("wordsWindow");
        window.show(); window.requestActivate();
        QTRY_COMPARE(QGuiApplication::focusWindow(), &window);
        listen(); say("keep these words"); stop();
        QVERIFY(published("Final: keep these words.", kCopied, nullptr));
    }
    void theAppDoesNotIdleAwayUnderTheWordsWindow() {
        QWindow window;
        window.setObjectName("wordsWindow");
        window.show();
        c->m_idle.start(30);
        QTest::qWait(200);
        QVERIFY(c->m_phase != Controller::Exiting);
    }

    void unverifiedClipboardIsAnErrorAndSendsNoKeys_data() {
        QTest::addColumn<QString>("fault");
        QTest::newRow("copy fails") << "copy.fail";
        QTest::newRow("clipboard holds other text") << "paste.stale";
        QTest::newRow("clipboard has an extra newline") << "paste.newline";
    }
    void unverifiedClipboardIsAnErrorAndSendsNoKeys() {
        QFETCH(QString, fault);
        box.write(fault, "");
        listen(); say("some words"); stop();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("error"), 8000);
        QVERIFY(!c->status().isEmpty());
        QTest::qWait(1800);  // longer than `done`: an error stays
        QCOMPARE(c->stage(), QString("error"));
        QCOMPARE(box.lines("keys.log"), 0);
        c->Toggle();
        QCOMPARE(c->stage(), QString("hidden"));
    }
    void aFailureStaysUntilToggle() {
        listen(); delta("unfinished words");
        c->fail("backend broke");
        QCOMPARE(c->stage(), QString("error"));
        QVERIFY(c->status().contains("backend broke"));
        QTest::qWait(1800);
        QCOMPARE(c->stage(), QString("error"));
        QCOMPARE(box.lines("keys.log"), 0);
        c->Toggle();
        QCOMPARE(c->stage(), QString("hidden"));
    }

    // --- a failure never loses the words ---
    void aFailureCopiesTheHeardWordsAndSendsNoKeys_data() {
        QTest::addColumn<QString>("when");
        QTest::addColumn<QString>("source");
        for (const auto *when : {"listening", "stopping, not yet committed", "finishing"})
            for (const auto *source : {"microphone"})
                QTest::addRow("%s, %s failure", when, source) << when << source;
    }
    void aFailureCopiesTheHeardWordsAndSendsNoKeys() {
        QFETCH(QString, when);
        QFETCH(QString, source);
        listen(); say("zorvane first phrase"); delta("and unfinished words");
        const auto heard = c->heard();
        QCOMPARE(heard, QString("zorvane first phrase and unfinished words"));
        if (when == "stopping, not yet committed") {
            c->Toggle();
            QCOMPARE(c->stage(), QString("finishing"));
        } else if (when == "finishing") {
            plan->blockFinish = true;
            c->Toggle();
            completed("and unfinished words");
            committed();
            QTRY_COMPARE(plan->blocked.load(), 1);
            QCOMPARE(c->stage(), QString("finishing"));
        }
        c->fail(source + " unplugged");
        QCOMPARE(c->stage(), QString("error"));
        QTRY_VERIFY2_WITH_TIMEOUT(c->status().endsWith("Text copied."), qPrintable(c->status()), 5000);
        QCOMPARE(clipboard(), heard.toUtf8());
        plan->gate.release();  // a late engine answer changes nothing
        QTest::qWait(1800);
        QCOMPARE(c->stage(), QString("error"));
        QCOMPARE(clipboard(), heard.toUtf8());
        QCOMPARE(box.lines("keys.log"), 0);
        QVERIFY(!box.read("argv.log").contains("zorvane"));
        c->Toggle();
        QCOMPARE(c->stage(), QString("hidden"));
    }
    void aServerErrorAfterTheLastWordsChangesNothing_data() {
        QTest::addColumn<bool>("completedAfterCommit");
        QTest::newRow("completed, then committed") << false;
        QTest::newRow("committed, then completed") << true;
    }
    void aServerErrorAfterTheLastWordsChangesNothing() {
        QFETCH(bool, completedAfterCommit);
        listen(); delta("some words");
        plan->blockFinish = true;
        c->Toggle();
        if (completedAfterCommit) { committed(); completed("some words"); }
        else { completed("some words"); committed(); }
        QTRY_COMPARE(plan->blocked.load(), 1);  // the last words are with the engine
        server({{"type", "error"}, {"error", QJsonObject{{"message", "backend broke"}}}});
        QCOMPARE(c->stage(), QString("finishing"));
        plan->gate.release();
        QVERIFY(published("Final: some words.", "Pasted"));
        QVERIFY(!stages.contains("error"));
    }
    void aFailureWithNothingHeardCopiesNothing() {
        listen();
        box.write("selection", "what the user had");
        c->fail("microphone unplugged");
        QTest::qWait(600);
        QCOMPARE(c->stage(), QString("error"));
        QCOMPARE(box.lines("copy.log"), 0);
        QCOMPARE(box.lines("keys.log"), 0);
        QCOMPARE(clipboard(), QByteArray("what the user had"));
        QVERIFY2(!c->status().contains("Text copied"), qPrintable(c->status()));
    }
    void anUnverifiedCopyAfterAFailureIsNotClaimed_data() { unverifiedClipboardIsAnErrorAndSendsNoKeys_data(); }
    void anUnverifiedCopyAfterAFailureIsNotClaimed() {
        QFETCH(QString, fault);
        box.write(fault, "");
        listen(); delta("some words");
        c->fail("microphone unplugged");
        QTest::qWait(3500);
        QCOMPARE(c->stage(), QString("error"));
        QVERIFY2(!c->status().contains("Text copied"), qPrintable(c->status()));
        QCOMPARE(box.lines("keys.log"), 0);
    }
    void anErrorSurvivesTheIdleShutdown() {
        c->m_probePending = true;
        c->m_backend.start("/usr/bin/sleep", {"60"});
        QVERIFY(c->m_backend.waitForStarted());
        c->m_idle.setInterval(60);
        listen(); delta("some words");
        c->m_idle.setInterval(60);
        c->fail("speech server gone");
        QCOMPARE(c->stage(), QString("error"));
        QTest::qWait(900);  // far past the idle time
        QCOMPARE(c->stage(), QString("error"));
        QVERIFY(!c->status().isEmpty());
        c->Toggle();
        QCOMPARE(c->stage(), QString("hidden"));
    }
    void statusIsOneShortLine() {
        const auto check = [this] {
            const auto s = c->status();
            const bool ok = !s.isEmpty() && s.size() <= 200 && !s.contains('\n') && !s.contains('\r');
            if (!ok) qWarning() << c->stage() << "status" << s.left(300);
            return ok;
        };
        c->Toggle();
        QCOMPARE(c->stage(), QString("preparing"));
        QVERIFY(check());
        c->Toggle();
        listen(); say("words");
        plan->blockFinish = true;
        stop();
        QCOMPARE(c->stage(), QString("finishing"));
        QVERIFY(check());
        plan->gate.release();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("done"), 5000);
        QVERIFY(check());
        listen(); delta("more words");
        c->fail("The microphone stopped.");
        QCOMPARE(c->stage(), QString("error"));
        QVERIFY(check());
        QTRY_VERIFY_WITH_TIMEOUT(c->status().endsWith("Text copied."), 5000);
        QVERIFY(check());
    }
    void heardIsAllOfTheRecognisersText() {
        listen();
        QStringList all;
        for (int i = 0; i < 120; ++i) {
            all << QString("phrase number %1 caf\u00e9").arg(i);
            say(all.last());
        }
        QCOMPARE(c->heard(), all.join(' '));
        stop();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("done"), 5000);
        QCOMPARE(QString::fromUtf8(clipboard()), "Final: " + all.join(' ') + ".");
        QCOMPARE(box.lines("copy.log"), 1);
        QCOMPARE(box.lines("keys.log"), 1);
    }
    void theTargetIsTheAppFocusedWhenTheKeysAreSent() {
        // The clipboard tool is slow; the user changes windows while it runs.
        const auto t = box.root();
        QFile::remove(box.path("release.copy"));
        QFile tool(box.tools() + "/wl-copy");
        QVERIFY(tool.open(QIODevice::WriteOnly | QIODevice::Truncate));
        tool.write(("#!/bin/sh\n/bin/cat > '" + t + "/selection.new'\n: > '" + t + "/copy.started'\n"
                    "i=0\nwhile [ ! -f '" + t + "/release.copy' ] && [ $i -lt 40 ]; do /bin/sleep 0.02; i=$((i+1)); done\n"
                    "/bin/cp '" + t + "/selection.new' '" + t + "/selection'\nprintf 'copy\\n' >> '" + t + "/copy.log'\n").toUtf8());
        tool.close();
        QFile::remove(box.path("copy.started"));
        listen("first", "firefox"); say("some words"); stop();
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(box.path("copy.started")), 5000);
        c->acceptFocus("second", "org.kde.konsole");
        box.write("release.copy", "");
        QVERIFY(published("Final: some words.", "Pasted", "29:1 42:1 47:1 47:0 42:0 29:0"));
    }

    // --- every new session is placed where the user is ---
    void aNewSessionIsPlacedOnTheWindowInUseAtItsStart_data() {
        QTest::addColumn<QString>("from");
        QTest::addColumn<bool>("shortcut");
        for (const auto *from : {"hidden", "done", "finishing", "error"})
            for (bool shortcut : {true, false})
                QTest::addRow("after %s, %s", from, shortcut ? "shortcut" : "Toggle") << from << shortcut;
    }
    void aNewSessionIsPlacedOnTheWindowInUseAtItsStart() {
        QFETCH(QString, from);
        QFETCH(bool, shortcut);
        c->ToggleOnWindow("window-a");
        c->m_focusDeadline.stop();
        c->m_focusId = "window-a"; c->m_focusClass = "firefox";
        c->setPhase(Controller::Listening, "Listening\u2026");
        QCOMPARE(c->PlacementTarget(), QString("window-a"));
        say("words");
        if (from == "error") {
            c->fail("broken");
            c->Toggle();  // dismiss
            QCOMPARE(c->stage(), QString("hidden"));
        } else {
            if (from == "finishing") plan->blockFinish = true;
            stop();
            if (from != "finishing") QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("done"), 5000);
            if (from == "hidden") QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("hidden"), 4000);
        }
        c->acceptFocus("window-b", "firefox");
        if (shortcut) c->ToggleOnWindow("window-b"); else c->Toggle();
        if (from == "finishing") plan->gate.release();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("preparing"), 5000);
        QCOMPARE(c->PlacementTarget(), QString("window-b"));
    }

    // --- the language model never makes dictation fail ---
    void brokenEngineFallsBackToTheRecognisersText_data() {
        QTest::addColumn<QString>("fault");
        for (const auto *f : {"factory throws", "factory returns nothing", "step throws", "finish throws"}) QTest::newRow(f) << f;
    }
    void brokenEngineFallsBackToTheRecognisersText() {
        QFETCH(QString, fault);
        plan->factoryThrows = fault == "factory throws";
        plan->factoryNull = fault == "factory returns nothing";
        plan->stepThrows = fault == "step throws";
        plan->finishThrows = fault == "finish throws";
        listen(); say("Words from the recogniser."); QTest::qWait(100); stop();
        QVERIFY(published("Words from the recogniser.", "Pasted"));
        QVERIFY(!stages.contains("error"));
        // The next dictation tries the model again.
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("hidden"), 3000);
        plan->factoryThrows = plan->factoryNull = plan->stepThrows = plan->finishThrows = false;
        box.reset();
        listen(); say("second try"); stop();
        QVERIFY(published("Final: second try.", "Pasted"));
    }
    void missingModelFileFallsBackToTheRecognisersText_data() {
        QTest::addColumn<QByteArray>("model");
        QTest::newRow("path that does not exist") << QByteArray("/nonexistent/model.gguf");
        QTest::newRow("default location, empty") << QByteArray();
        QTest::newRow("not a model") << QByteArray("garbage");
        QTest::newRow("empty file") << QByteArray("empty");
        QTest::newRow("a directory") << QByteArray("directory");
        QTest::newRow("truncated model") << QByteArray("truncated");
    }
    void missingModelFileFallsBackToTheRecognisersText() {
        QFETCH(QByteArray, model);
        if (model == "garbage") { box.write("broken.gguf", "not a model"); model = box.path("broken.gguf").toUtf8(); }
        if (model == "empty") { box.write("empty.gguf", ""); model = box.path("empty.gguf").toUtf8(); }
        if (model == "directory") model = box.tools().toUtf8();
        if (model == "truncated") {
            // A download that stopped half way: a valid header, then nothing.
            QFile real(QString::fromLocal8Bit(g_realModel));
            if (!real.open(QIODevice::ReadOnly)) QSKIP("no language model to truncate");
            box.write("half.gguf", real.read(3 * 1024 * 1024));
            model = box.path("half.gguf").toUtf8();
        }
        if (!model.isEmpty()) qputenv("SAYLINE_LM", model);
        make({});  // the real factory
        listen(); say("Words from the recogniser."); stop();
        QVERIFY(published("Words from the recogniser.", "Pasted"));
    }
    void correctionsWorkWithoutTheModel_data() {
        QTest::addColumn<QString>("fault");
        for (const auto *f : {"factory throws", "finish throws"}) QTest::newRow(f) << f;
    }
    void correctionsWorkWithoutTheModel() {
        QFETCH(QString, fault);
        plan->factoryThrows = fault == "factory throws";
        plan->finishThrows = fault == "finish throws";
        box.write("words.txt", "saline = Sayline\n");
        qputenv("SAYLINE_WORDS", box.path("words.txt").toUtf8());
        listen(); say("open saline now"); QTest::qWait(100); stop();
        QVERIFY(published("open Sayline now", "Pasted"));
    }
    void aStepFailingLateFallsBackToAllTheRecognisersText() {
        listen(); delta("alpha beta");
        QTRY_COMPARE(c->formatted(), QString("Fmt: alpha"));
        plan->stepThrows = true;
        delta(" gamma delta");
        QTest::qWait(150);
        stop();
        QVERIFY(published("alpha beta gamma delta", "Pasted"));
        QVERIFY(!stages.contains("error"));
    }
    // $SAYLINE_LM, else <GenericDataLocation>/sayline/models/...; the real engine,
    // recognisable because it punctuates and capitalises.
    void theModelIsFoundWhereTheSpecSays_data() {
        QTest::addColumn<QString>("where");
        QTest::addColumn<bool>("used");
        QTest::newRow("$SAYLINE_LM") << "environment" << true;
        QTest::newRow("default location") << "default" << true;
        QTest::newRow("$SAYLINE_LM wins over the default") << "environment missing, default present" << false;
    }
    void theModelIsFoundWhereTheSpecSays() {
        QFETCH(QString, where);
        QFETCH(bool, used);
        if (!QFile::exists(QString::fromLocal8Bit(g_realModel))) {
            if (qgetenv("SAYLINE_REQUIRE_ALL") == "1") QFAIL("SAYLINE_LM must name the model");
            QSKIP("no language model");
        }
        const auto directory = box.path("data/sayline/models");
        const auto link = directory + "/SmolLM2-135M-Q8_0.gguf";
        QVERIFY(QDir().mkpath(directory));
        const auto remove = qScopeGuard([&] { QFile::remove(link); });
        QFile::remove(link);
        if (where != "environment") QVERIFY(QFile::link(QString::fromLocal8Bit(g_realModel), link));
        if (where == "environment") qputenv("SAYLINE_LM", g_realModel);
        if (where.startsWith("environment missing")) qputenv("SAYLINE_LM", "/nonexistent/model.gguf");
        make({});
        const QString words = "what time is it";
        listen(); say(words); stop();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("done"), 25000);
        const auto got = QString::fromUtf8(clipboard());
        if (used) QVERIFY2(got != words && got.startsWith("What") && got.endsWith('?'), qPrintable(got));
        else QCOMPARE(got, words);
    }
    void slowEngineIsGivenFifteenSeconds() {
        listen(); delta("alpha beta gamma");
        QTRY_COMPARE(c->formatted(), QString("Fmt: alpha beta"));
        plan->blockFinish = true;
        QElapsedTimer t;
        stop(); t.start();
        QTest::qWait(13500);
        QCOMPARE(c->stage(), QString("finishing"));
        QCOMPARE(box.lines("copy.log"), 0);
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("done"), 4000);
        QVERIFY2(t.elapsed() >= 14500 && t.elapsed() <= 17500, qPrintable(QString::number(t.elapsed())));
        QVERIFY(published("Fmt: alpha beta gamma", "Pasted"));  // formatted + pending
        plan->gate.release();  // the engine answers late
        QTest::qWait(400);
        QCOMPARE(box.lines("copy.log"), 1);
        QCOMPARE(box.lines("keys.log"), 1);
        QCOMPARE(c->formatted(), QString("Fmt: alpha beta gamma"));
    }
    void timeoutNeverDropsWordsTheEngineHasNotSeen() {
        c->m_engineDeadline.setInterval(400);
        listen(); delta("alpha beta");
        QTRY_COMPARE(c->formatted(), QString("Fmt: alpha"));
        plan->blockStepOn = 3;  // the engine hangs on the next words
        delta(" gamma");
        QTRY_COMPARE(plan->blocked.load(), 1);
        delta(" delta epsilon");
        completed("alpha beta gamma delta epsilon");
        stop();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("done"), 4000);
        // formatted and pending are older than the transcript: `heard` is used.
        QCOMPARE(clipboard(), QByteArray("alpha beta gamma delta epsilon"));
        QCOMPARE(box.lines("keys.log"), 1);
    }
    void lateResultOfAnOldSessionIsIgnored() {
        c->m_engineDeadline.setInterval(150);
        listen(); say("old session words");
        plan->blockFinish = true;
        stop();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("done"), 4000);  // gave up on the engine
        QTRY_COMPARE(box.lines("keys.log"), 1);
        QTest::qWait(200);
        box.reset();
        c->m_engineDeadline.setInterval(10000);
        listen(); say("new words"); stop();
        QCOMPARE(c->stage(), QString("finishing"));
        plan->gate.release();  // the old answer arrives while the new session finishes
        QVERIFY(published("Final: new words.", "Pasted"));
    }
    void staleUpdateNeverShowsInTheNextSession() {
        listen();
        const int before = plan->reports;
        delta("oldsecret words");
        // Let the engine answer without the main thread handling the answer yet.
        for (int i = 0; i < 200 && plan->reports == before; ++i) QThread::msleep(10);
        QVERIFY(plan->reports > before);
        QThread::msleep(50);
        c->fail("end of the first session");
        c->Toggle();  // dismiss
        listen();
        QTest::qWait(300);  // the queued answer is delivered now
        QVERIFY2(!c->formatted().contains("oldsecret"), qPrintable(c->formatted()));
        QVERIFY(!c->pending().contains("oldsecret"));
        QVERIFY(c->heard().isEmpty());
    }
    void newSessionStartsEmpty() {
        listen(); say("first session"); stop();
        QVERIFY(published("Final: first session.", "Pasted"));
        c->Toggle();
        QCOMPARE(c->heard(), QString());
        QCOMPARE(c->formatted(), QString());
        QCOMPARE(c->pending(), QString());
        QCOMPARE(c->elapsed(), 0);
    }

    // --- toggle during finishing ---
    void aRememberedToggleAlsoWorksWhenNothingCouldBePasted() {
        box.write("keys.fail", "");
        listen(); say("first words");
        plan->blockFinish = true;
        stop();
        c->Toggle();
        plan->gate.release();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("preparing"), 5000);
        QCOMPARE(clipboard(), QByteArray("Final: first words."));
    }
    void toggleDuringFinishingStartsANewSessionAfterThePaste_data() {
        QTest::addColumn<bool>("beforeCommit");
        QTest::newRow("while the engine finishes") << false;
        QTest::newRow("before the server committed") << true;
    }
    void toggleDuringFinishingStartsANewSessionAfterThePaste() {
        QFETCH(bool, beforeCommit);
        listen(); say("first words");
        plan->blockFinish = true;
        c->Toggle();
        if (beforeCommit) c->Toggle();
        committed();
        if (!beforeCommit) c->Toggle();
        QCOMPARE(c->stage(), QString("finishing"));
        QCOMPARE(box.lines("copy.log"), 0);
        plan->gate.release();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("preparing"), 5000);
        QCOMPARE(box.lines("copy.log"), 1);
        QCOMPARE(box.lines("keys.log"), 1);
        QCOMPARE(box.read("selection.at-paste"), QByteArray("Final: first words."));
        QCOMPARE(c->heard(), QString());
    }

    // --- the user's words ---
    void listedWordsAreReadAtEverySessionStart() {
        box.write("words.txt", "# comment\nZorvane\n  Velmora Prime  \n\n");
        qputenv("SAYLINE_WORDS", box.path("words.txt").toUtf8());
        listen(); say("one"); stop();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("done"), 5000);
        { std::lock_guard<std::mutex> l(plan->mutex); QCOMPARE(plan->listed, (Words{"Zorvane", "Velmora Prime"})); }
        box.write("words.txt", "Quillmere\n");
        listen(); say("two"); stop();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("done"), 5000);
        std::lock_guard<std::mutex> l(plan->mutex);
        QCOMPARE(plan->listed, Words{"Quillmere"});
    }
    void listedWordsDefaultToTheConfigDirectory() {
        QDir().mkpath(box.path("config/sayline"));
        box.write("config/sayline/words.txt", "Quillmere\n");
        listen(); say("one");
        QTRY_VERIFY(plan->created >= 1);
        std::lock_guard<std::mutex> l(plan->mutex);
        QCOMPARE(plan->listed, Words{"Quillmere"});
    }

    // --- the default word file is created once, and never touched again ---
    // The entries of a word file: what is neither blank nor a comment.
    static QList<QByteArray> entries(const QByteArray &file) {
        QList<QByteArray> out;
        for (auto line : file.split('\n')) {
            line = line.trimmed();
            if (!line.isEmpty() && !line.startsWith('#')) out << line;
        }
        return out;
    }
    // One whole dictation; returns the list of the engine in use. An engine may be
    // kept while the list is unchanged.
    Words listedInASession() {
        listen(); say("one");
        if (!QTest::qWaitFor([&] { return plan->created > 0; }, 5000)) return {"<no engine>"};
        stop();
        if (!QTest::qWaitFor([this] { return c->stage() == "done"; }, 5000)) return {"<not done>"};
        std::lock_guard<std::mutex> l(plan->mutex);
        return plan->listed;
    }
    void aMissingDefaultWordFileIsCreatedWithSayline() {
        const auto path = box.path("config/sayline/words.txt");
        QVERIFY(!QDir(box.path("config/sayline")).exists());
        QCOMPARE(listedInASession(), Words{"Sayline"});  // already in the first session
        const auto created = box.read("config/sayline/words.txt");
        QVERIFY2(QFile::exists(path), "no default words.txt was created");
        QCOMPARE(entries(created), QList<QByteArray>{"Sayline"});
        QVERIFY2(created.trimmed().startsWith('#'), created.constData());
        QVERIFY2(created.size() < 2048, "not a short explanation");
        QCOMPARE(listedInASession(), Words{"Sayline"});
        QCOMPARE(box.read("config/sayline/words.txt"), created);
    }
    void anExistingWordFileIsNeverChanged_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QStringList>("words");
        QTest::newRow("empty") << QByteArray("") << QStringList{};
        QTest::newRow("comments only") << QByteArray("# mine\n#Sayline\n") << QStringList{};
        QTest::newRow("blank lines") << QByteArray("\n\n  \n") << QStringList{};
        QTest::newRow("own words, no final newline") << QByteArray("Zorvane\r\nQuillmere") << QStringList{"Zorvane", "Quillmere"};
    }
    void anExistingWordFileIsNeverChanged() {
        QFETCH(QByteArray, body);
        QFETCH(QStringList, words);
        QDir().mkpath(box.path("config/sayline"));
        box.write("config/sayline/words.txt", body);
        const auto path = box.path("config/sayline/words.txt");
        const QDateTime old(QDate(2001, 1, 1), QTime(12, 0), QTimeZone::UTC);
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::ReadWrite));
            QVERIFY(f.setFileTime(old, QFileDevice::FileModificationTime));
        }
        Words expected;
        for (const auto &w : words) expected.push_back(w.toStdString());
        for (int session = 0; session < 2; ++session) {
            QCOMPARE(listedInASession(), expected);
            QCOMPARE(box.read("config/sayline/words.txt"), body);
            QCOMPARE(QFileInfo(path).lastModified().toUTC(), old);
        }
        QCOMPARE(QDir(box.path("config/sayline")).entryList(QDir::Files | QDir::Hidden), QStringList{"words.txt"});
    }
    void nothingIsCreatedWhenTheEnvironmentNamesTheWordFile_data() { theEnvironmentVariableReplacesTheDefaultWordFile_data(); }
    void nothingIsCreatedWhenTheEnvironmentNamesTheWordFile() {
        QFETCH(bool, exists);
        QFile::remove(box.path("mine.txt"));
        if (exists) box.write("mine.txt", "Zorvane\n");
        qputenv("SAYLINE_WORDS", box.path("mine.txt").toUtf8());
        QCOMPARE(listedInASession(), exists ? Words{"Zorvane"} : Words{});
        QVERIFY2(!QFile::exists(box.path("config/sayline/words.txt")), "a default file was created");
        QCOMPARE(QFile::exists(box.path("mine.txt")), exists);
        if (exists) QCOMPARE(box.read("mine.txt"), QByteArray("Zorvane\n"));
    }
    void theEnvironmentVariableReplacesTheDefaultWordFile_data() {
        QTest::addColumn<bool>("exists");
        QTest::newRow("file exists") << true;
        QTest::newRow("file is missing") << false;
    }
    void theEnvironmentVariableReplacesTheDefaultWordFile() {
        QFETCH(bool, exists);
        QDir().mkpath(box.path("config/sayline"));
        box.write("config/sayline/words.txt", "Quillmere\n");
        QFile::remove(box.path("mine.txt"));
        if (exists) box.write("mine.txt", "Zorvane\n");
        qputenv("SAYLINE_WORDS", box.path("mine.txt").toUtf8());
        listen(); say("one");
        QTRY_VERIFY(plan->created >= 1);
        std::lock_guard<std::mutex> l(plan->mutex);
        QCOMPARE(plan->listed, exists ? Words{"Zorvane"} : Words{});
    }
    void aHashInsideAWordIsNotAComment() {
        box.write("words.txt", "  # my names\nC#\n\t#no\nF# minor\n");
        qputenv("SAYLINE_WORDS", box.path("words.txt").toUtf8());
        listen(); say("one");
        QTRY_VERIFY(plan->created >= 1);
        std::lock_guard<std::mutex> l(plan->mutex);
        QCOMPARE(plan->listed, (Words{"C#", "F# minor"}));
    }
    void aWordFileOfOneMebibyteIsReadCompletely() {
        const QByteArray head = "Zorvane\n", tail = "Quillmere\n";
        QByteArray file = head;
        const QByteArray comment = "# " + QByteArray(125, 'c') + "\n";
        while (file.size() + comment.size() + tail.size() <= 1024 * 1024) file += comment;
        file += QByteArray(1024 * 1024 - file.size() - tail.size(), '\n') + tail;
        QCOMPARE(file.size(), qsizetype(1024 * 1024));
        box.write("words.txt", file);
        qputenv("SAYLINE_WORDS", box.path("words.txt").toUtf8());
        listen(); say("one");
        QTRY_VERIFY(plan->created >= 1);
        std::lock_guard<std::mutex> l(plan->mutex);
        QCOMPARE(plan->listed, (Words{"Zorvane", "Quillmere"}));
    }
    void theWordListIsLimitedAndOnlyCountsAreLogged() {
        QByteArray file = "# mine\n\n";
        for (int i = 1; i <= 205; ++i) file += "Zorvane" + QByteArray::number(i) + "\n";
        file += "Quillmere" + QByteArray(70, 'q') + "\n";  // too long
        box.write("words.txt", file);
        qputenv("SAYLINE_WORDS", box.path("words.txt").toUtf8());
        const auto log = box.path("state/sayline/sayline.log");
        initializeRuntimeLog();
        const auto restore = qScopeGuard([] { qInstallMessageHandler(nullptr); });
        QFile::remove(log);
        listen(); say("one");
        QTRY_VERIFY(plan->created >= 1);
        {
            std::lock_guard<std::mutex> l(plan->mutex);
            QCOMPARE(plan->listed.size(), size_t(200));
            QCOMPARE(QString::fromStdString(plan->listed.back()), QString("Zorvane200"));
        }
        QFile f(log);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const auto everything = f.readAll();
        QVERIFY2(!everything.contains("Zorvane") && !everything.contains("Quillmere") && !everything.contains("qqqq"),
                 "listed words reached the log");
        int records = 0;
        for (const auto &line : everything.split('\n')) {
            const auto record = QJsonDocument::fromJson(line).object();
            if (record["event"].toString() != "words.limit") continue;
            ++records;
            QList<int> counts;
            for (const auto &key : record.keys()) {
                if (key == "event" || key == "time" || key == "pid") continue;
                QVERIFY2(record[key].isDouble(), qPrintable("not a count: " + key));
                counts << record[key].toInt();
            }
            QVERIFY2(counts.contains(6), line.constData());  // 5 past the limit + 1 too long
        }
        QCOMPARE(records, 1);
    }
    void aListWithinTheLimitsIsNotReported() {
        box.write("words.txt", "Zorvane\nQuillmere\n");
        qputenv("SAYLINE_WORDS", box.path("words.txt").toUtf8());
        const auto log = box.path("state/sayline/sayline.log");
        initializeRuntimeLog();
        const auto restore = qScopeGuard([] { qInstallMessageHandler(nullptr); });
        QFile::remove(log);
        listen(); say("one");
        QTRY_VERIFY(plan->created >= 1);
        QFile f(log);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const auto everything = f.readAll();
        QVERIFY(everything.contains("session.start"));
        QVERIFY(!everything.contains("words.limit"));
    }

    // --- timers ---
    void elapsedCountsWholeSecondsAndStopsAtFinishing() {
        listen(); say("words");
        QCOMPARE(c->elapsed(), 0);
        QTest::qWait(2400);
        QCOMPARE(c->elapsed(), 2);
        plan->blockFinish = true;
        stop();
        QCOMPARE(c->stage(), QString("finishing"));
        QCOMPARE(c->level(), 0.0);
        QTest::qWait(1400);
        QCOMPARE(c->elapsed(), 2);
        plan->gate.release();
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("done"), 5000);
    }

    // --- kept from 0.4: still promised ---
    void shortcutRequestsSoundForStartAndStop() {
        QSignalSpy sound(c.get(), &Controller::shortcutSoundRequested);
        c->Toggle(); c->Toggle();
        QCOMPARE(sound.count(), 2);
    }
    void partialTranscriptSurvivesFailure() {
        listen(); delta("Unfinished sentence");
        c->fail("Test failure");
        const auto record = history();
        QCOMPARE(record.value("transcript").toString(), QString("Unfinished sentence"));
        QCOMPARE(record.value("partial").toString(), QString("Unfinished sentence"));
        QCOMPARE(record.value("status").toString(), QString("error"));
    }
    void failureReleasesClipboardBusyState() {
        box.write("paste.stale", "");
        listen(); say("words"); stop();
        QTRY_VERIFY_WITH_TIMEOUT(box.lines("copy.log") == 1, 3000);
        c->fail("interrupted during clipboard publication");
        c->Toggle();  // dismiss
        QFile::remove(box.path("paste.stale"));
        c->Toggle();
        QCOMPARE(c->stage(), QString("preparing"));
        QTest::qWait(3500);  // the cancelled publication must not come back
        QCOMPARE(box.lines("keys.log"), 0);
    }
    // A running "backend" is a harmless sleep; m_probePending keeps the
    // controller from asking port 18080 anything.
    void idleShutdownStopsBoth() {
        QCOMPARE(c->m_idle.interval(), 300000);
        c->m_probePending = true;
        c->m_backend.start("/usr/bin/sleep", {"60"});
        QVERIFY(c->m_backend.waitForStarted());
        c->m_phase = Controller::Loading;
        c->m_shown = true;
        c->m_idle.setInterval(40);
        c->Toggle();
        QCOMPARE(c->stage(), QString("hidden"));
        QVERIFY(c->m_idle.isActive());
        QTRY_COMPARE(c->m_phase, Controller::Exiting);
        QTRY_COMPARE(c->m_backend.state(), QProcess::NotRunning);
    }
    void reopeningCancelsIdleShutdown() {
        c->m_probePending = true;
        c->m_backend.start("/usr/bin/sleep", {"60"});
        QVERIFY(c->m_backend.waitForStarted());
        const auto pid = c->m_backend.processId();
        c->m_phase = Controller::Loading;
        c->m_shown = true;
        c->m_idle.setInterval(50);
        c->Toggle();
        QVERIFY(c->m_idle.isActive());
        c->m_bridgeReady = true;
        c->m_focusId = "test-window";
        c->Toggle();
        QCOMPARE(c->stage(), QString("preparing"));
        QVERIFY(!c->m_idle.isActive());
        QTest::qWait(100);
        QCOMPARE(c->m_backend.state(), QProcess::Running);
        QCOMPARE(c->m_backend.processId(), pid);
    }
    // --- "Focus": a session needs the bridge, not a focused app ---
    // A sleeping "backend" and a pending probe: nothing is started or asked.
    bool harmlessBackend() {
        c->m_probePending = true;
        c->m_backend.start("/usr/bin/sleep", {"60"});
        return c->m_backend.waitForStarted();
    }
    void aConnectedBridgeWithoutAnAppStartsAndEndsCopied_data() {
        QTest::addColumn<bool>("connectedBefore");
        QTest::newRow("bridge already connected") << true;
        // Cold start, as far as the harness can stand in for the helper's reports.
        QTest::newRow("bridge connects while waiting") << false;
    }
    void aConnectedBridgeWithoutAnAppStartsAndEndsCopied() {
        QFETCH(bool, connectedBefore);
        QVERIFY(harmlessBackend());
        c->m_bridgeReady = connectedBefore;
        c->Toggle();
        QCOMPARE(c->stage(), QString("preparing"));
        if (!connectedBefore) {
            QCOMPARE(c->m_phase, Controller::WaitingForFocus);
            c->acceptFocus("", "");  // "no app is in use", sent before `ready`
            c->m_bridgeReady = true;
            c->acceptFocus("", "");
        }
        QTRY_VERIFY2_WITH_TIMEOUT(c->m_phase != Controller::WaitingForFocus, "still waiting for an app", 7000);
        QVERIFY2(c->stage() == "preparing" || c->stage() == "listening", qPrintable(c->stage() + ": " + c->status()));
        c->m_listenTime.start(); c->m_elapsedTimer.start();
        c->setPhase(Controller::Listening, "Listening\u2026");
        say("keep these words");
        QTest::qWait(5500);  // the 5 s limit is for the bridge only
        QCOMPARE(c->stage(), QString("listening"));
        stop();
        QVERIFY(published("Final: keep these words.", kCopied, nullptr));
        QVERIFY(!stages.contains("error"));
    }
    void aSessionStartedWithoutAnAppPastesIntoTheOneInUseAtTheEnd() {
        QVERIFY(harmlessBackend());
        c->m_bridgeReady = true;
        c->Toggle();
        QVERIFY(c->m_phase != Controller::WaitingForFocus);
        c->setPhase(Controller::Listening, "Listening\u2026");
        say("some words");
        c->acceptFocus("editor", "firefox");
        stop();
        QVERIFY(published("Final: some words.", "Pasted"));
    }
    void aBridgeThatDoesNotConnectIsAnErrorAfterFiveSeconds_data() {
        QTest::addColumn<bool>("focusReported");
        QTest::newRow("silent") << false;
        QTest::newRow("a focus report but no ready") << true;
    }
    void aBridgeThatDoesNotConnectIsAnErrorAfterFiveSeconds() {
        QFETCH(bool, focusReported);
        QVERIFY(harmlessBackend());
        QElapsedTimer t; t.start();
        c->Toggle();
        QCOMPARE(c->stage(), QString("preparing"));
        if (focusReported) c->acceptFocus("editor", "firefox");
        QTest::qWait(4000);
        QCOMPARE(c->stage(), QString("preparing"));
        QTRY_COMPARE_WITH_TIMEOUT(c->stage(), QString("error"), 4000);
        QVERIFY2(t.elapsed() >= 4500 && t.elapsed() <= 7500, qPrintable(QString::number(t.elapsed())));
        QVERIFY(!c->status().isEmpty());
        QCOMPARE(box.lines("copy.log"), 0);
        QCOMPARE(box.lines("keys.log"), 0);
    }
    void missingFocusWaitsBeforeStartingModel() {
        c->Toggle();
        QCOMPARE(c->m_phase, Controller::WaitingForFocus);
        QCOMPARE(c->m_backend.state(), QProcess::NotRunning);
        QVERIFY(c->m_focusDeadline.isActive());
        c->Toggle();
        QVERIFY(!c->m_focusDeadline.isActive());
    }
    void shortcutTargetSurvivesLaterFocusChanges() {
        c->ToggleOnWindow("pressed-window");
        QCOMPARE(c->PlacementTarget(), QString("pressed-window"));
        c->acceptFocus("later-focused-window", "dev.zed.Zed");
        QCOMPARE(c->PlacementTarget(), QString("pressed-window"));
        c->Toggle();
        c->ToggleOnWindow("other-monitor-window");
        QCOMPARE(c->PlacementTarget(), QString("other-monitor-window"));
    }
    void dbusCallsAreRecognised() {
#ifdef Q_OS_LINUX
        // QtDBus finds the context by this name; without it every KWin report is rejected.
        QVERIFY(c->qt_metacast("QDBusContext"));
#endif
    }
    void focusReportsOutsideDBusAreRejected() {
        c->acceptFocus("real-window", "firefox");
        c->Focus("forged", "evil", "guessed-token");
        c->Focus("", "", "guessed-token");  // nor may a stranger clear it
        c->BridgeEvent("ready", "", "guessed-token");
        QCOMPARE(c->m_focusId, QString("real-window"));
        QVERIFY(!c->m_bridgeReady);
    }
    void explicitQuitStopsOwnedBackend() {
        c->m_backend.start("/usr/bin/sleep", {"60"});
        QVERIFY(c->m_backend.waitForStarted());
        c->Quit();
        QCOMPARE(c->m_phase, Controller::Exiting);
        QTRY_COMPARE(c->m_backend.state(), QProcess::NotRunning);
        QVERIFY(!c->m_idle.isActive());
        QCOMPARE(c->stage(), QString("hidden"));
    }
};

int main(int argc, char **argv) {
    g_realModel = qgetenv("SAYLINE_LM");
    Sandbox::instance();  // before anything reads the environment
    QGuiApplication app(argc, argv);
    app.setOrganizationName("SaylineTest");
    app.setApplicationName("sayline");
    ControllerTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "controller_test.moc"
