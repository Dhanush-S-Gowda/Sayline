#include "controller.h"
#include "pastekeys.h"
#include "runtime.h"
#include "setup.h"
#include "words.h"
#include <QUuid>
#include <QAudioDevice>
#include <QCoreApplication>
#ifdef Q_OS_LINUX
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#endif
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMediaDevices>
#include <QNetworkReply>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QWindow>
#include <QtEndian>
#include <algorithm>
#include <cmath>

namespace {
constexpr auto host = "127.0.0.1";
int serverPort() {
    const int port = qEnvironmentVariableIntValue("SAYLINE_PORT");
    return port > 0 && port < 65536 ? port : 18080;
}
// With its 8 header bytes a frame is 2048 bytes. nemo-speech drops the connection
// when a frame header straddles its 4096-byte read buffer.
constexpr qsizetype chunkBytes = 2040;
constexpr int quietLimit = 10000;  // ms without any message from the server
QString historyPath() {
    return stateDirectory() + "/transcripts";
}
void pruneHistory() { pruneSessionHistory(); }
// The app's own windows take no dictation.
bool ownWindow(const QWindow *window) {
    return window && (window->objectName() == "wordsWindow" || window->objectName() == "setupWindow");
}
// Read at every session start.
std::vector<std::string> readWords() {
    QFile file(Controller::wordsFile());
    if (!file.open(QIODevice::ReadOnly)) return {};
    constexpr qsizetype limit = 1 << 20;
    auto text = file.read(limit + 1);
    if (text.size() > limit) text.truncate(text.lastIndexOf('\n') + 1);  // no half a word
    int ignored = 0;
    auto words = sayline::parseWordList(text.toStdString(), &ignored);
    if (ignored) runtimeEvent("words.limit", {{"used", int(words.size())}, {"ignored", ignored}});
    return words;
}
QString joinText(const QString &formatted, const QString &pending) {
    const bool space = !formatted.isEmpty() && !pending.isEmpty() && !formatted.back().isSpace();
    return formatted + (space ? " " : "") + pending;
}
}

QString Controller::wordsFile(bool create) {
    auto path = qEnvironmentVariable("SAYLINE_WORDS");
    const bool standard = path.isEmpty();  // only the default file is ever created
    if (standard)
        path = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/sayline/words.txt";
    QFile file(path);
    if (create && standard && !file.exists()) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        if (file.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFile::ReadOwner | QFile::WriteOwner)) {
            file.write("# Names and terms Sayline should spell your way, one per line.\n"
                       "# Lines starting with # are ignored. At most 200 entries of 64 bytes are used.\n"
                       "Sayline\n");
            file.close();
        }
    }
    return path;
}

Controller::Controller(QObject *parent, FormatterFactory factory)
    : QObject(parent), m_factory(factory ? std::move(factory) : liveFormatterFactory()) {
    connect(this, &Controller::shortcutSoundRequested, this, [this] {
        if (!m_soundPlayer) {
            m_soundOutput = std::make_unique<QAudioOutput>();
            m_soundPlayer = std::make_unique<QMediaPlayer>();
            m_soundPlayer->setAudioOutput(m_soundOutput.get());
            connect(m_soundPlayer.get(), &QMediaPlayer::errorOccurred, this,
                [](QMediaPlayer::Error, const QString &error) { runtimeEvent("sound.error", {{"message", error}}); });
            m_soundPlayer->setSource(QUrl("qrc:/sound.mp3"));
        }
        m_soundPlayer->stop();
        m_soundPlayer->play();
    });
    m_bridgeToken = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_focusDeadline.setSingleShot(true);
    m_snapshotTimer.setSingleShot(true);
    m_snapshotTimer.setInterval(750);
    m_historyTimer.setInterval(60000);
    connect(&m_snapshotTimer, &QTimer::timeout, this, &Controller::saveHistory);
    connect(&m_historyTimer, &QTimer::timeout, this, [] { pruneHistory(); });
    m_historyTimer.start();
    connect(&m_focusDeadline, &QTimer::timeout, this, [this] {
        if (m_phase == WaitingForFocus)
            fail("KWin integration did not connect. See sayline.log for bridge diagnostics.");
    });
    connect(&m_clipboard, &ClipboardWriter::ready, this, [this] {
        if (m_phase != Pasting) { m_injecting = false; return; }
        runtimeEvent("clipboard.verified", {{"characters", m_finalText.size()}});
        sendPasteKeys();
    });
    connect(&m_clipboard, &ClipboardWriter::failed, this, [this](const QString &message) {
        m_injecting = false;
        runtimeEvent("clipboard.failed", {{"message", message}});
        fail(message, false);  // the clipboard itself failed: do not try again
    });
    m_poll.setInterval(250);
    m_idle.setSingleShot(true);
    m_idle.setInterval(300000);
    m_deadline.setSingleShot(true);
    m_retry.setSingleShot(true);
    m_retry.setInterval(300);  // time for a dying server to be seen as gone
    m_tail.setSingleShot(true);
    m_tail.setInterval(250);
    m_emptyCap.setSingleShot(true);
    m_emptyCap.setInterval(quietLimit);
    connect(&m_retry, &QTimer::timeout, this, &Controller::reconnect);
    connect(&m_tail, &QTimer::timeout, this, [this] { readAudio(); stopAudio(); pump(); });
    connect(&m_emptyCap, &QTimer::timeout, this, [this] {
        if (m_phase == Finalizing && heard().trimmed().isEmpty()) finishSession();
    });
    m_keyDeadline.setSingleShot(true);
    m_keyDeadline.setInterval(5000);
    m_killTimer.setSingleShot(true);
    m_killTimer.setInterval(3000);
    m_engineDeadline.setSingleShot(true);
    m_engineDeadline.setInterval(15000);
    m_engineDeadline.setTimerType(Qt::PreciseTimer);  // a coarse one may fire 750 ms early
    m_doneTimer.setSingleShot(true);
    m_doneTimer.setInterval(1400);
    m_elapsedTimer.setInterval(200);
    connect(&m_doneTimer, &QTimer::timeout, this, &Controller::changed);
    connect(&m_elapsedTimer, &QTimer::timeout, this, [this] {
        const int seconds = int(m_listenTime.elapsed() / 1000);
        if (seconds != m_elapsed) { m_elapsed = seconds; emit changed(); }
    });
    connect(&m_engineDeadline, &QTimer::timeout, this, [this] {
        if (m_phase != Formatting) return;
        runtimeEvent("formatter.timeout");
        if (m_formatter) m_formatter->cancel();
        // An answer made from older text would drop words.
        publishText(m_engineSource == heard() ? joinText(m_engineText, m_enginePending) : corrected(heard()));
    });
    connect(&m_poll, &QTimer::timeout, this, &Controller::pollReady);
    connect(&m_idle, &QTimer::timeout, this, [this] {
        // Not while the user is at one of the app's windows, or something is installing.
        if (m_setup && m_setup->busy()) { m_idle.start(); return; }
        const auto windows = QGuiApplication::topLevelWindows();
        for (const auto *window : windows)
            if (ownWindow(window) && window->isVisible()) { m_idle.start(); return; }
        // Off KDE this process holds the shortcut, and on X11 the clipboard: it stays.
        if (m_kde) beginExit();
        else release();
    });
    connect(&m_deadline, &QTimer::timeout, this, [this] {
        if (m_phase == Finalizing) {
            m_lastError = "Finalization timed out; partial text may be incomplete.";
            qWarning().noquote() << m_lastError;
            finishSession();
        } else if (m_phase == Listening) connectionLost("Speech connection timed out.");
        else fail("Speech connection timed out. Press Ctrl+Space to close and retry.");
    });
    connect(&m_killTimer, &QTimer::timeout, this, [this] {
        if (m_backend.state() != QProcess::NotRunning) m_backend.kill();
        else QCoreApplication::quit();
    });
    desktop::bindChild(m_backend);
    m_backend.setProcessChannelMode(QProcess::MergedChannels);
    connect(&m_backend, &QProcess::readyReadStandardOutput, this, [this] {
        // Consume output so a verbose backend cannot grow an unbounded buffer.
        const auto output = m_backend.readAllStandardOutput();
        m_backendLog = (m_backendLog + QString::fromUtf8(output)).right(8000);
        runtimeEvent("backend.output", {{"message", QString::fromUtf8(output).right(4000)}});
        if (m_phase == Loading) {
            m_status = QString("Loading Nemotron… %1 s").arg(m_loadTime.elapsed() / 1000);
            emit changed();
        }
        if (m_backend.state() == QProcess::NotRunning && !output.isEmpty())
            qWarning().noquote() << QString::fromUtf8(output).right(2000);
    });
    connect(&m_backend, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (m_phase != Exiting && error == QProcess::FailedToStart)
            fail("Cannot start nemo-speech. Install it again from its release page.");
    });
    connect(&m_backend, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this](int code, QProcess::ExitStatus) {
        m_ready = false;
        runtimeEvent("backend.exit", {{"code", code}});
        if (m_releasing) return;
        if (m_phase == Exiting) { m_killTimer.stop(); QCoreApplication::quit(); }
        else if (m_phase != Formatting && m_phase != Pasting) {
            qWarning().noquote() << m_backendLog;
            const auto message = QString("nemo-speech exited (%1). Press Ctrl+Space to close and retry.").arg(code);
            // In a dictation it is started again, like any other lost connection.
            if (m_phase == Listening || m_phase == Finalizing) connectionLost(message);
            else fail(message);
        }
    });
    connect(&m_socket, &QWebSocket::textMessageReceived, this, &Controller::handleMessage);
    connect(&m_socket, &QWebSocket::bytesWritten, this, &Controller::pump);
    connect(&m_socket, &QWebSocket::disconnected, this, [this] {
        if (m_phase == Connecting) fail("Speech server disconnected.");
        else connectionLost("Speech server disconnected.");
    });
    connect(&m_socket, &QWebSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        const auto message = "Speech connection failed: " + m_socket.errorString();
        if (m_phase == Connecting) fail(message);
        else connectionLost(message);
    });
    // The text is already in the clipboard, so a paste failure is not an error.
    connect(&m_keyDeadline, &QTimer::timeout, this, [this] {
        runtimeEvent("insertion.timeout");
        m_keys.kill();
        if (m_phase == Pasting) endSession(desktop::copiedStatus());
    });
    connect(&m_keys, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        runtimeEvent("insertion.unavailable");
        if (m_phase == Pasting) endSession(desktop::copiedStatus());
        else m_injecting = false;
    });
    connect(&m_keys, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this](int code, QProcess::ExitStatus exitStatus) {
        runtimeEvent("insertion.finished", {{"code", code}, {"normal_exit", exitStatus == QProcess::NormalExit}});
        if (m_phase != Pasting) { m_injecting = false; return; }
        endSession(code || exitStatus != QProcess::NormalExit ? desktop::copiedStatus() : QString("Pasted"));
    });
    pruneHistory();
    m_idle.start();
}
Controller::~Controller() { shutdown(); }
void Controller::release() {
    if (m_phase != Idle) return;
    runtimeEvent("application.release");
    stopFormatter();
    m_ready = false;
    if (m_backend.state() == QProcess::NotRunning) return;
    m_releasing = true;
    m_backend.terminate();
    if (!m_backend.waitForFinished(3000)) { m_backend.kill(); m_backend.waitForFinished(1000); }
    m_releasing = false;
}
void Controller::setPhase(Phase phase, const QString &status) {
    runtimeEvent("state.change", {{"from", int(m_phase)}, {"to", int(phase)}, {"status", status}});
    m_phase = phase; m_status = status; emit changed();
    saveHistory();
}
void Controller::Toggle() {
    toggleForWindow(m_focusId);
}
void Controller::ToggleOnWindow(const QString &windowId) {
    toggleForWindow(windowId);
}
QString Controller::PlacementTarget() const {
    return m_placementTarget.isEmpty() ? m_focusId : m_placementTarget;
}
void Controller::toggleForWindow(const QString &windowId) {
    runtimeEvent("shortcut.toggle", {{"shown", m_shown}, {"phase", int(m_phase)}});
    if (m_phase == Exiting) return;
    if (m_setup && m_setup->recording()) return;  // the keys are being chosen, not used
    emit shortcutSoundRequested();
    if (!m_shown) {
        m_placementTarget = windowId;
        runtimeEvent("overlay.target", {{"window", windowId}});
    }
    if (m_shown) stopSession();
    else if (finishing() || m_injecting) m_restart = !m_restart;
    else startSession();
}
void Controller::Quit() { beginExit(); }
void Controller::Focus(const QString &id, const QString &resourceClass, const QString &token) {
    // Authenticate the private, per-process script rather than silently dropping
    // reports based on an additional synchronous D-Bus service-owner lookup.
    if (!calledFromDBus() || token != m_bridgeToken) {
        runtimeEvent("focus.rejected", {{"dbus", calledFromDBus()}});
        return;
    }
    acceptFocus(id, resourceClass);
}
void Controller::acceptFocus(const QString &id, const QString &resourceClass) {
    m_focusId = id; m_focusClass = resourceClass;
    runtimeEvent("focus.changed", {{"window", id}, {"class", resourceClass}});
    if (m_phase == WaitingForFocus && m_bridgeReady && m_shown) {
        m_focusDeadline.stop(); ensureBackend();
    }
}
void Controller::BridgeEvent(const QString &event, const QString &details, const QString &token) {
    if (!calledFromDBus() || token != m_bridgeToken) return;
    runtimeEvent("bridge." + event, {{"details", details}});
    if (event == "ready") {
        m_bridgeReady = true;
        if (m_phase == WaitingForFocus && m_shown) {
            m_focusDeadline.stop(); ensureBackend();
        }
    } else if (event == "error") fail("KWin integration failed: " + details);
}
void Controller::initializeFocusBridge() {
#ifdef Q_OS_LINUX
    if (!m_kde) return;
    QFile script(":/packaging/focus.js");
    if (!script.open(QIODevice::ReadOnly) || !m_focusScript.open()) {
        fail("Cannot prepare KWin focus integration."); return;
    }
    auto source = script.readAll();
    source.replace("@DBUS_OWNER@", QDBusConnection::sessionBus().baseService().toUtf8());
    source.replace("@BRIDGE_TOKEN@", m_bridgeToken.toUtf8());
    source.replace("@APP_PID@", QByteArray::number(QCoreApplication::applicationPid()));
    runtimeEvent("bridge.loading", {{"script", m_focusScript.fileName()}});
    m_focusScript.write(source); m_focusScript.flush();
    auto bus = QDBusConnection::sessionBus();
    auto unload = QDBusMessage::createMethodCall("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "unloadScript");
    unload << QString("sayline-focus");
    auto *unloadWatcher = new QDBusPendingCallWatcher(bus.asyncCall(unload), this);
    connect(unloadWatcher, &QDBusPendingCallWatcher::finished, this, [this, bus](QDBusPendingCallWatcher *done) {
        done->deleteLater();
        auto load = QDBusMessage::createMethodCall("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "loadScript");
        load << m_focusScript.fileName() << QString("sayline-focus");
        auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(load), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, bus](QDBusPendingCallWatcher *result) {
            QDBusPendingReply<int> reply = *result; result->deleteLater();
            if (reply.isError() || reply.value() < 0) {
                fail("KWin focus integration failed. Check that KWin scripting is available."); return;
            }
            m_scriptId = reply.value();
            runtimeEvent("bridge.loaded", {{"script_id", m_scriptId}});
            auto run = QDBusMessage::createMethodCall("org.kde.KWin",
                QString("/Scripting/Script%1").arg(m_scriptId), "org.kde.kwin.Script", "run");
            auto *runWatcher = new QDBusPendingCallWatcher(bus.asyncCall(run), this);
            connect(runWatcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *result) {
                QDBusPendingReply<> reply = *result; result->deleteLater();
                if (reply.isError()) fail("Cannot run KWin focus integration: " + reply.error().message());
                else runtimeEvent("bridge.run_completed");
            });
        });
    });
#endif
}
void Controller::EditWords() {
    wordsFile();
    runtimeEvent("words.edit");
    emit wordsRequested();
}
void Controller::Words() { EditWords(); }
void Controller::Settings() { emit settingsRequested(); }
QString Controller::stage() const {
    switch (m_phase) {
    case WaitingForFocus: case Loading: case Connecting: return m_shown ? "preparing" : "hidden";
    case Listening: return "listening";
    case Finalizing: case Formatting: case Pasting: return "finishing";
    case Failed: return m_shown ? "error" : "hidden";
    case Idle: return m_doneTimer.isActive() ? "done" : "hidden";
    case Exiting: break;
    }
    return "hidden";
}
QString Controller::formatted() const {
    if (m_final) return m_finalText;
    return m_engineFailed ? corrected(heard()) : m_engineText;
}
QString Controller::pending() const {
    if (m_final || m_engineFailed) return {};
    if (m_engineSource.isEmpty()) return heard();  // nothing back yet
    // Words heard since that answer was made are shown too: nothing on screen goes away.
    const auto all = heard();
    if (!all.startsWith(m_engineSource)) return m_enginePending;
    const auto newer = all.mid(m_engineSource.size());
    return m_enginePending.isEmpty() ? newer.trimmed() : m_enginePending + newer;
}
QString Controller::corrected(const QString &text) const {
    return QString::fromStdString(sayline::applyCorrections(text.toStdString(), m_words));
}
QString Controller::transcript() const { return joinText(formatted(), pending()); }
FormatterWorker &Controller::formatter() {
    if (m_formatter) return *m_formatter;
    m_formatter = new FormatterWorker(m_factory);
    m_formatter->moveToThread(&m_formatterThread);
    connect(&m_formatterThread, &QThread::finished, m_formatter, &QObject::deleteLater);
    connect(m_formatter, &FormatterWorker::updated, this,
            [this](quint64 session, const QString &source, const QString &text, const QString &rest) {
        if (session != m_sessionNumber || m_final) return;
        m_engineSource = source; m_engineText = text; m_enginePending = rest;
        emit changed();
    });
    connect(m_formatter, &FormatterWorker::finished, this, [this](quint64 session, const QString &text) {
        if (session != m_sessionNumber || m_phase != Formatting) return;
        publishText(text.isEmpty() ? heard() : text);
    });
    connect(m_formatter, &FormatterWorker::unavailable, this, [this](quint64 session) {
        if (session != m_sessionNumber) return;
        m_engineFailed = true;
        if (m_phase == Formatting) publishText(corrected(heard()));
        else emit changed();
    });
    m_formatterThread.start();
    return *m_formatter;
}
void Controller::stopFormatter() {
    if (!m_formatter) return;
    m_formatter->stop();
    m_formatterThread.quit();
    m_formatterThread.wait();  // at most the step in progress
    m_formatter = nullptr;
}
void Controller::feedFormatter() {
    if ((m_phase == Listening || m_phase == Finalizing) && !m_engineFailed)
        formatter().post(m_sessionNumber, m_words, heard());
}
void Controller::startSession() {
    // Never a dictation, and never a silent download, without what it needs.
    if (m_setup && !m_setup->canDictate()) {
        runtimeEvent("session.needs_setup");
        m_restart = false; m_idle.start();
        emit settingsRequested();
        return;
    }
    m_idle.stop(); m_doneTimer.stop(); m_restart = false; m_shown = true;
    m_phase = Idle;  // a quiet earlier failure must not swallow this session's
    m_transcript.clear();
    m_lastError.clear();
    endStream();
    m_failures = 0; m_furthest = m_reached = m_processed = 0; m_longest = 0;
    ++m_sessionNumber; m_engineFailed = m_final = false; m_elapsed = 0;
    m_engineSource.clear(); m_engineText.clear(); m_enginePending.clear(); m_finalText.clear();
    m_words = readWords();
    m_paste = pasteEnabled();
    m_started = QDateTime::currentDateTimeUtc();
    m_sessionId = m_started.toString("yyyyMMdd'T'HHmmsszzz'Z'") + "-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    runtimeEvent("session.start", {{"session", m_sessionId}});
    saveHistory();
    m_level = 0;
    for (const auto &command : {"wl-copy", "wl-paste"}) {
        if (desktop::wlClipboard() && QStandardPaths::findExecutable(command).isEmpty()) {
            fail(QString("Missing %1. Install wl-clipboard before dictating.").arg(command)); return;
        }
    }
    if (m_kde && !m_bridgeReady) {  // no app in use is fine: the text is then only copied
        setPhase(WaitingForFocus, "Connecting to KWin…");
        m_focusDeadline.start(5000);
        return;
    }
    ensureBackend();
}
void Controller::ensureBackend() {
    formatter().post(m_sessionNumber, m_words, {});  // load the model alongside Nemotron
    if (m_ready && m_backend.state() == QProcess::Running) { openSocket(); return; }
    setPhase(Loading, "Loading Nemotron…");
    m_loadTime.start();
    if (!startBackend()) return;
    m_poll.start(); pollReady();
}
bool Controller::startBackend() {
    if (m_backend.state() != QProcess::NotRunning) return true;
    const int port = serverPort();
    // Refuse an unrelated listener: it must never be killed at idle shutdown.
    // Asked by connecting: what a killed server leaves behind blocks bind(), not nemo-speech.
    QTcpSocket probe;
    probe.connectToHost(host, port);
    if (probe.waitForConnected(500)) {
        fail(QString("Port %1 is in use. Stop your separately started nemo-speech server first.").arg(port));
        return false;
    }
    probe.abort();
    const auto program = desktop::speechServer();
    if (program.isEmpty()) {
        fail("nemo-speech not found. Install 0.3.0: github.com/NVIDIA/NeMo-Speech.cpp");
        return false;
    }
    if (m_setup && !m_setup->canDictate()) {
        fail("The speech model is missing. Open Sayline's settings.");
        return false;
    }
    m_backendLog.clear();
    runtimeEvent("backend.start", {{"model", "nemotron-en"}, {"device", "cpu"}, {"port", port}});
    m_backend.start(program, {"serve", "--asr-model", "nemotron-en", "--device", "cpu",
                                   "--host", host, "--port", QString::number(port),
                                   "--asr.streaming.rnnt_right_context", "6"});  // 0.56 s look-ahead
    return true;
}
void Controller::pollReady() {
    if ((m_phase != Loading && !m_reloading) || m_probePending) return;
    if (m_loadTime.elapsed() > 180000) { fail("Model loading exceeded three minutes. Close and retry."); return; }
    if (m_phase == Loading) { m_status = QString("Loading Nemotron… %1 s").arg(m_loadTime.elapsed() / 1000); emit changed(); }
    if (m_backend.state() != QProcess::Running) return;
    m_probePending = true;
    QNetworkRequest request(QUrl(QString("http://127.0.0.1:%1/ready").arg(serverPort())));
    request.setTransferTimeout(1000);
    auto *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        m_probePending = false;
        const bool ready = reply->error() == QNetworkReply::NoError
            && QJsonDocument::fromJson(reply->readAll()).object().value("ready").toBool();
        reply->deleteLater();
        if ((m_phase != Loading && !m_reloading) || !ready) return;
        runtimeEvent("backend.ready", {{"elapsed_ms", m_loadTime.elapsed()}});
        m_ready = true; m_poll.stop();
        if (m_reloading) { m_reloading = false; openStream(); }
        else openSocket();
    });
}
void Controller::openSocket() {
    if (!m_shown) return;
    if (m_noMicrophone) {
        m_format.setSampleRate(16000); m_format.setChannelCount(1); m_format.setSampleFormat(QAudioFormat::Int16);
    } else {
        const auto input = QMediaDevices::defaultAudioInput();
        if (input.isNull()) { fail("No microphone found. Choose an input in your sound settings."); return; }
        m_format = input.preferredFormat();
        QAudioFormat preferred;
        preferred.setSampleRate(16000); preferred.setChannelCount(1); preferred.setSampleFormat(QAudioFormat::Int16);
        if (input.isFormatSupported(preferred)) m_format = preferred;
        if (m_format.sampleRate() < 8000 || m_format.sampleRate() > 96000 || m_format.bytesPerFrame() <= 0) {
            fail("The microphone format is unsupported (requires 8–96 kHz PCM)."); return;
        }
    }
    setPhase(Connecting, "Connecting microphone…");
    openStream();
}
void Controller::openStream() {
    m_sent = 0; m_streaming = m_commitSent = false; m_processed = 0;
    m_repeat.clear();
    m_replaying = !m_transcript.display().isEmpty();
    m_markPosition = m_furthest; m_markLength = m_longest;
    m_deadline.start(quietLimit);
    m_socket.open(QUrl(QString("ws://127.0.0.1:%1/v1/audio/transcriptions/realtime").arg(serverPort())));
}
void Controller::reconnect() {
    if (m_phase != Listening && m_phase != Finalizing) return;
    if (m_ready && m_backend.state() == QProcess::Running) { openStream(); return; }
    m_reloading = true; m_loadTime.start(); m_deadline.stop();  // nothing to hear from yet
    if (!startBackend()) return;
    m_poll.start(); pollReady();
}
// The connection ended in mid-dictation: connect again and repeat the audio.
void Controller::connectionLost(const QString &reason) {
    if ((m_phase != Listening && m_phase != Finalizing) || m_retry.isActive()) return;
    const auto length = std::max(heard().size(), m_replaying ? m_repeat.display().size() : 0);
    const bool further = m_processed > m_markPosition + 0.01 || length > m_markLength;
    m_furthest = std::max(m_furthest, m_processed); m_longest = std::max(m_longest, length);
    runtimeEvent("asr.lost", {{"reason", reason}, {"got_further", further}, {"processed", m_processed},
                              {"kept_bytes", m_pcm.size()}, {"session", m_sessionId}});
    adoptLonger();
    m_streaming = m_reloading = false; m_poll.stop();
    // Nothing heard and nothing to repeat: there is nothing to wait for.
    if (m_phase == Finalizing && m_pcm.isEmpty() && heard().trimmed().isEmpty()) { finishSession(); return; }
    m_failures = further ? 0 : m_failures + 1;
    if (m_failures >= 3) { fail("The speech server keeps failing: " + reason); return; }
    if (m_phase == Listening) m_deadline.stop();
    m_retry.start();  // first: abort() reports the disconnect at once
    m_socket.abort();
}
void Controller::sendText(QByteArray json) {
    // Every frame on the wire is a multiple of 8 bytes: header 6 or 8 bytes.
    while (json.size() < 126 ? json.size() % 8 != 2 : json.size() % 8 != 0) json += ' ';
    m_socket.sendTextMessage(QString::fromUtf8(json));
}
void Controller::pump() {
    if (!m_streaming || (m_phase != Listening && m_phase != Finalizing)) return;
    const bool last = m_phase == Finalizing && !m_tail.isActive();
    // A short queue, so that the backlog stays here where it can be seen.
    while (m_socket.bytesToWrite() < 16 * (chunkBytes + 8) && m_sent < m_pcm.size()) {
        auto chunk = m_pcm.mid(m_sent, chunkBytes);
        if (chunk.size() < chunkBytes) {
            if (!last) break;
            chunk.append(chunkBytes - chunk.size(), '\0');
        }
        m_sent = std::min(m_sent + chunkBytes, m_pcm.size());
        m_socket.sendBinaryMessage(chunk);
    }
    if (last && !m_commitSent && m_sent >= m_pcm.size()) {
        m_commitSent = true;
        sendText("{\"type\":\"input_audio_buffer.commit\"}");
    }
}
void Controller::takeAudio(const QByteArray &pcm16) {
    if (m_phase != Listening && !m_tail.isActive()) return;
    m_pcm += pcm16;
    pump();
}
// The shown text gives way to the repeated one only once that is as far.
void Controller::catchUp(bool final) {
    if (!m_replaying) return;
    const auto repeated = m_repeat.display();
    const bool asFar = m_processed >= m_reached && repeated.size() >= heard().size();
    const bool wellPast = m_reached > 0 && m_processed >= m_reached + 5;  // it just heard it shorter
    if (!(final ? !repeated.isEmpty() : asFar || wellPast)) return;
    m_transcript = m_repeat; m_replaying = false; m_reached = m_processed;
}
void Controller::adoptLonger() {
    if (!m_replaying || m_repeat.display().size() <= heard().size()) return;
    m_transcript = m_repeat; m_replaying = false; m_reached = m_processed;
    feedFormatter();
}
void Controller::endStream() {
    m_retry.stop(); m_emptyCap.stop(); m_tail.stop();
    m_streaming = m_reloading = m_replaying = false;
    m_pcm.clear(); m_sent = 0; m_repeat.clear();
}
void Controller::handleMessage(const QString &message) {
    if (m_phase != Connecting && m_phase != Listening && m_phase != Finalizing) return;
    if (m_retry.isActive()) return;  // that connection is already given up
    QJsonParseError parse;
    const auto document = QJsonDocument::fromJson(message.toUtf8(), &parse);
    if (parse.error != QJsonParseError::NoError || !document.isObject()) { fail("Invalid speech server message."); return; }
    const auto event = document.object();
    const auto type = event.value("type").toString();
    runtimeEvent("asr.event", {{"type", type}});
    if (m_phase == Finalizing) m_deadline.start(quietLimit);  // it is still at work
    if (type == "error") {
        const auto text = event.value("error").toObject().value("message").toString("Speech server error.");
        if (m_phase == Connecting) fail(text);
        else connectionLost(text);
        return;
    }
    if (type == "session.created" && !m_streaming) {
        QJsonObject session{{"sample_rate", m_format.sampleRate()}, {"language", "en-US"}, {"automatic_punctuation", true}};
        sendText(QJsonDocument(QJsonObject{{"type", "session.update"}, {"session", session}}).toJson(QJsonDocument::Compact));
    } else if (type == "session.updated" && !m_streaming) {
        m_streaming = true;
        if (m_phase != Finalizing) m_deadline.stop();
        if (m_phase == Connecting) startAudio();
        pump();
    } else if (type.endsWith(".delta") || type.endsWith(".completed")) {
        Transcript &into = m_replaying ? m_repeat : m_transcript;
        if (type.endsWith(".completed")) {
            if (!event.value("transcript").isString()) { fail("Missing completed transcript."); return; }
            into.complete(event.value("transcript").toString());
        } else if (event.value("transcript").isString()) into.snapshot(event.value("transcript").toString());
        else if (event.value("delta").isString()) into.delta(event.value("delta").toString());
        m_processed = std::max(m_processed, event.value("audio_processed").toDouble());
        if (m_replaying) catchUp(false);
        else m_reached = m_processed;
        if (type.endsWith(".completed")) saveHistory();
        else if (!m_snapshotTimer.isActive()) m_snapshotTimer.start();
        feedFormatter();
        emit changed();
    } else if (type == "input_audio_buffer.committed" && m_phase == Finalizing) {
        catchUp(true);
        finishSession();
    }
}
void Controller::startAudio() {
    if (!m_shown || m_phase != Connecting) return;
    if (m_noMicrophone) {
        m_listenTime.start(); m_elapsedTimer.start();
        setPhase(Listening, "Listening…");
        return;
    }
    m_audio = std::make_unique<QAudioSource>(QMediaDevices::defaultAudioInput(), m_format);
    m_audio->setBufferSize(m_format.bytesForDuration(250000));
    connect(m_audio.get(), &QAudioSource::stateChanged, this, [this] {
        if (m_audio && m_audio->error() != QAudio::NoError && m_phase == Listening)
            fail("Microphone capture failed. Check your sound settings.");
    });
    runtimeEvent("audio.start", {{"rate", m_format.sampleRate()}, {"channels", m_format.channelCount()}, {"sample_format", int(m_format.sampleFormat())}});
    m_audioBytes = 0; m_audioLogTime.start();
    m_audioRemainder.clear();
    m_audioDevice = m_audio->start();
    if (!m_audioDevice || m_audio->error() != QAudio::NoError) { fail("Cannot open the microphone."); return; }
    connect(m_audioDevice, &QIODevice::readyRead, this, &Controller::readAudio);
    m_listenTime.start(); m_elapsedTimer.start();
    setPhase(Listening, "Listening…");
}
void Controller::readAudio() {
    if (!m_audioDevice || (m_phase != Listening && !m_tail.isActive())) return;
    m_audioRemainder += m_audioDevice->readAll();
    const int frameSize = m_format.bytesPerFrame(), sampleSize = m_format.bytesPerSample();
    const auto frames = m_audioRemainder.size() / frameSize;
    if (!frames) return;
    QByteArray pcm(frames * 2, Qt::Uninitialized);
    double sum = 0;
    for (qsizetype i = 0; i < frames; ++i) {
        float value = 0;
        for (int channel = 0; channel < m_format.channelCount(); ++channel)
            value += m_format.normalizedSampleValue(m_audioRemainder.constData() + i * frameSize + channel * sampleSize);
        value /= m_format.channelCount();
        if (!std::isfinite(value)) value = 0;
        sum += std::abs(value);
        const auto sample = qint16(std::clamp(value * 32767.0f, -32768.0f, 32767.0f));
        qToLittleEndian<qint16>(sample, pcm.data() + i * 2);
    }
    m_audioRemainder.remove(0, frames * frameSize);
    takeAudio(pcm);
    m_audioBytes += pcm.size();
    if (m_audioLogTime.elapsed() >= 5000) {
        runtimeEvent("audio.streaming", {{"bytes", m_audioBytes}, {"unsent_bytes", m_pcm.size() - m_sent}});
        m_audioLogTime.restart();
    }
    if (m_phase != Listening) return;
    m_level = std::min(1.0, sum / double(frames) * 10.0); emit changed();
}
void Controller::stopAudio() {
    m_tail.stop();
    if (m_audioDevice) disconnect(m_audioDevice, nullptr, this, nullptr);
    m_audioDevice = nullptr;
    if (m_audio) { m_audio->stop(); m_audio.reset(); }
    m_level = 0;
    m_elapsedTimer.stop();
}
void Controller::stopSession() {
    m_focusDeadline.stop();
    m_shown = false; m_restart = false; m_idle.start();
    runtimeEvent("session.stop", {{"session", m_sessionId}});
    if (m_phase == Listening) {
        m_elapsedTimer.stop(); m_level = 0;
        setPhase(Finalizing, "Finishing…");
        // What the microphone still holds belongs to the dictation.
        if (m_audio) { m_tail.start(); readAudio(); }
        if (!m_reloading) m_deadline.start(quietLimit);
        if (heard().trimmed().isEmpty()) m_emptyCap.start();
        pump();
    } else {
        endStream();
        m_poll.stop(); m_deadline.stop(); m_doneTimer.stop();
        if (m_formatter) m_formatter->cancel();
        setPhase(Idle, "Ready"); m_socket.abort();
        saveHistory();
    }
    emit changed();
}
// The recogniser is done: let the engine finish, then copy and paste.
void Controller::finishSession() {
    m_deadline.stop(); m_poll.stop(); stopAudio();
    adoptLonger();
    endStream();
    const auto text = heard();
    if (text.trimmed().isEmpty()) {
        if (m_formatter) m_formatter->cancel();
        m_injecting = false; setPhase(Idle, "Ready"); m_socket.abort();
        if (m_restart) startSession();
        return;
    }
    setPhase(Formatting, "Finishing…"); m_socket.abort();
    if (m_engineFailed) {
        publishText(corrected(text));
    } else {
        m_engineDeadline.start();
        formatter().post(m_sessionNumber, m_words, text, true);
    }
}
void Controller::publishText(const QString &text) {
    m_engineDeadline.stop();
    m_recovery.reset();  // an older rescue copy must not replace this text
    m_finalText = text; m_final = true; m_injecting = true;
    setPhase(Pasting, "Finishing…");
    runtimeEvent("clipboard.publish", {{"bytes", text.toUtf8().size()}});
    m_clipboard.publish(text);
}
// Only paste keys, once, for the app that has focus now. Never a deletion.
void Controller::sendPasteKeys() {
    if (!m_paste || ownWindow(QGuiApplication::focusWindow()) || (m_kde && m_focusId.isEmpty())) { endSession(desktop::copiedStatus()); return; }
    if (!m_kde) {
        // Windows and macOS send the keys themselves; elsewhere it stays copied.
        const bool sent = desktop::paste();
        runtimeEvent("insertion.finished", {{"native", sent}});
        endSession(sent ? "Pasted" : desktop::copiedStatus());
        return;
    }
    const auto keys = pasteKeysForApp(m_focusClass);
    runtimeEvent("insertion.start", {{"key_events", keys.size()}, {"class", m_focusClass}, {"characters", m_finalText.size()}});
    m_keyDeadline.start();  // first: a failure to start may be reported at once
    m_keys.start("ydotool", QStringList{"key", "--key-delay", "2"} + keys);
}
void Controller::endSession(const QString &status) {
    m_keyDeadline.stop(); m_injecting = false;
    auto shown = status;
    int time = 1400;
    if (m_setup && !m_toldLanguage && m_setup->languageMissing()) {
        m_toldLanguage = true;
        shown += ". Basic punctuation only: see Settings";
        time = 3500;
    }
    m_doneTimer.start(time);
    setPhase(Idle, shown);
    if (m_restart) startSession();
}
void Controller::fail(const QString &message, bool keepWords) {
    if (m_phase == Exiting || m_phase == Failed) return;  // the first error stands
    qWarning().noquote() << message;
    runtimeEvent("session.error", {{"message", message}, {"session", m_sessionId}});
    // Stopped with nothing heard: there is nothing to report.
    if (m_phase == Finalizing && heard().trimmed().isEmpty()) { finishSession(); return; }
    QString words;
    if (m_phase == Listening || m_phase == Finalizing) adoptLonger();
    if (keepWords && (m_phase == Listening || finishing())) words = m_final ? m_finalText : m_engineFailed ? corrected(heard()) : heard();
    // An error with nothing on screen (an idle backend exit, say) stays quiet.
    m_shown = m_shown || finishing();
    m_focusDeadline.stop(); m_engineDeadline.stop(); m_doneTimer.stop(); m_keyDeadline.stop();
    m_clipboard.cancel();
    if (m_formatter) m_formatter->cancel();
    if (m_keys.state() == QProcess::NotRunning) m_injecting = false;
    m_restart = false;
    m_lastError = message; m_poll.stop(); m_deadline.stop(); stopAudio(); endStream();
    // One short line, with room for "Text copied." after it. The log has it all.
    auto reason = message.simplified();
    if (reason.size() > 90) reason = reason.left(89) + QChar(0x2026);
    setPhase(Failed, reason); m_socket.abort();
    saveHistory();
    // A shown error stays until the next toggle, so it must outlast the idle shutdown.
    if (m_shown) m_idle.stop();
    else m_idle.start();
    if (!words.trimmed().isEmpty()) copyHeard(words);
}
// After a failure: the words go to the clipboard, and no keys are sent.
void Controller::copyHeard(const QString &text) {
    // A writer of its own, so that nothing here touches a later session.
    m_recovery = std::make_unique<ClipboardWriter>();
    const auto session = m_sessionNumber;
    connect(m_recovery.get(), &ClipboardWriter::ready, this, [this, session] {
        runtimeEvent("clipboard.rescued");
        if (session != m_sessionNumber || m_phase != Failed) return;
        const bool ended = QStringLiteral(u".!?\u2026").contains(m_status.right(1));
        m_status += ended ? " Text copied." : ". Text copied.";
        emit changed();
    });
    connect(m_recovery.get(), &ClipboardWriter::failed, this, [](const QString &message) {
        runtimeEvent("clipboard.rescue_failed", {{"message", message}});
    });
    m_recovery->publish(text);
}
void Controller::saveHistory() {
    if (!m_started.isValid() || m_sessionId.isEmpty()) return;
    m_snapshotTimer.stop();
    QDir().mkpath(historyPath());
    QFile::setPermissions(historyPath(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QSaveFile file(historyPath() + "/session-" + m_sessionId + ".json");
    if (!file.open(QIODevice::WriteOnly)) { qWarning() << "Cannot save transcript:" << file.errorString(); return; }
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    const QJsonObject payload{{"started_at", m_started.toString(Qt::ISODateWithMs)},
        {"ended_at", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {"transcript", heard()}, {"rendered_transcript", transcript()},
        {"committed", m_transcript.committed},
        {"partial", m_transcript.preview}, {"session", m_sessionId},
        {"status", !m_lastError.isEmpty() ? "error" : m_phase == Idle || m_phase == Exiting ? "closed" : "active"},
        {"error", m_lastError}};
    file.write(QJsonDocument(payload).toJson());
    if (!file.commit()) qWarning() << "Cannot commit transcript history:" << file.errorString();
    pruneHistory();
}
void Controller::beginExit() {
    if (m_phase == Exiting) return;
    m_focusDeadline.stop();
    m_clipboard.cancel();
    m_recovery.reset();
    runtimeEvent("application.shutdown", {{"session", m_sessionId}});
    m_shown = false; m_idle.stop(); m_poll.stop(); m_deadline.stop(); m_engineDeadline.stop();
    m_doneTimer.stop(); m_keyDeadline.stop();
    stopAudio(); endStream(); saveHistory(); setPhase(Exiting, "Closing…"); m_socket.abort();
    if (m_keys.state() != QProcess::NotRunning) m_keys.kill();
    if (m_backend.state() != QProcess::NotRunning) { m_backend.terminate(); m_killTimer.start(); }
    else QCoreApplication::quit();
}
void Controller::shutdown() {
    m_clipboard.cancel();
    m_recovery.reset();
    m_phase = Exiting;
    stopFormatter();
    stopAudio(); m_socket.abort();
    if (m_keys.state() != QProcess::NotRunning) { m_keys.kill(); m_keys.waitForFinished(1000); }
    if (m_backend.state() != QProcess::NotRunning) {
        m_backend.terminate();
        if (!m_backend.waitForFinished(3000)) { m_backend.kill(); m_backend.waitForFinished(1000); }
    }
#ifdef Q_OS_LINUX
    if (m_scriptId >= 0) {
        auto unload = QDBusMessage::createMethodCall("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "unloadScript");
        unload << QString("sayline-focus"); QDBusConnection::sessionBus().call(unload, QDBus::NoBlock);
        m_scriptId = -1;
    }
#endif
}
