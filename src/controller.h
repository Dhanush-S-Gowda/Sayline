#pragma once
#include <QObject>
#include <QAudioSource>
#include <QAudioOutput>
#include <QMediaPlayer>
#include <QAudioFormat>
#ifdef Q_OS_LINUX
#include <QDBusContext>
#endif
#include <QElapsedTimer>
#include <QDateTime>
#include <QNetworkAccessManager>
#include <QProcess>
#include <QTemporaryFile>
#include <QThread>
#include <QTimer>
#include <QWebSocket>
#include <memory>
#include "desktop.h"
#include "transcript.h"
#include "clipboardwriter.h"
#include "formatterworker.h"

class Setup;

// moc must read the name QDBusContext here: an alias leaves calledFromDBus() false.
#ifdef Q_OS_LINUX
class Controller : public QObject, protected QDBusContext {
#else
struct NoBus { bool calledFromDBus() const { return false; } };
class Controller : public QObject, protected NoBus {
#endif
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.sayline.Sayline")
    Q_PROPERTY(QString stage READ stage NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString heard READ heard NOTIFY changed)
    Q_PROPERTY(QString formatted READ formatted NOTIFY changed)
    Q_PROPERTY(QString pending READ pending NOTIFY changed)
    Q_PROPERTY(double level READ level NOTIFY changed)
    Q_PROPERTY(int elapsed READ elapsed NOTIFY changed)
public:
    // An empty factory means the real language model.
    explicit Controller(QObject *parent = nullptr, FormatterFactory factory = {});
    ~Controller() override;
    bool shown() const { return m_shown; }
    QString stage() const;
    QString status() const { return m_status; }
    QString heard() const { return m_transcript.display(); }
    QString formatted() const;
    QString pending() const;
    QString transcript() const;  // formatted and pending as one string
    double level() const { return m_level; }
    int elapsed() const { return m_elapsed; }
    void initializeFocusBridge();  // does nothing off KDE
    void shutdown();
    // For the window only. Not a slot: slots are exported on D-Bus.
    Q_INVOKABLE void EditWords();
    // Without one nothing is checked before a dictation.
    void setSetup(Setup *setup) { m_setup = setup; }
    // The user's words file. `create` makes the default one if it is missing.
    static QString wordsFile(bool create = true);
public slots:
    void Words();  // opens the words window
    void Settings();  // opens the setup window
    void Toggle();
    void ToggleOnWindow(const QString &windowId);
    QString PlacementTarget() const;
    void Quit();
    void Focus(const QString &id, const QString &resourceClass, const QString &token);
    void BridgeEvent(const QString &event, const QString &details, const QString &token);
signals:
    void changed();
    void shortcutSoundRequested();
    void wordsRequested();
    void settingsRequested();
private:
    friend class ControllerTest;
    // The numbers are logged: add new phases at the end.
    enum Phase { Idle, WaitingForFocus, Loading, Connecting, Listening, Finalizing, Failed, Exiting, Formatting, Pasting };
    void startSession();
    void toggleForWindow(const QString &windowId);
    void acceptFocus(const QString &id, const QString &resourceClass);
    void stopSession();
    void ensureBackend();
    void pollReady();
    void openSocket();
    void openStream();    // one connection; a later one repeats the audio from the start
    bool startBackend();
    void reconnect();
    void connectionLost(const QString &reason);
    void pump();          // sends the kept audio as fast as the socket takes it
    void sendText(QByteArray json);
    void takeAudio(const QByteArray &pcm16);
    void catchUp(bool final);
    void adoptLonger();
    void endStream();     // no more connections, and the audio is dropped
    void handleMessage(const QString &message);
    void startAudio();
    void readAudio();
    void stopAudio();
    void finishSession();
    // keepWords: copy what was heard, without pasting it.
    void fail(const QString &message, bool keepWords = true);
    void copyHeard(const QString &text);
    bool finishing() const { return m_phase == Finalizing || m_phase == Formatting || m_phase == Pasting; }
    FormatterWorker &formatter();
    void stopFormatter();
    void feedFormatter();
    void publishText(const QString &text);
    // The recogniser's text with the user's corrections, for when the model has no say.
    QString corrected(const QString &text) const;
    void sendPasteKeys();
    void release();  // idle: free the models, keep running
    void endSession(const QString &status);
    void saveHistory();
    void beginExit();
    void setPhase(Phase phase, const QString &status);

    Setup *m_setup = nullptr;
    bool m_toldLanguage = false;  // said once that there is no language model
    std::unique_ptr<QAudioOutput> m_soundOutput;
    std::unique_ptr<QMediaPlayer> m_soundPlayer;
    Phase m_phase = Idle;
    const bool m_kde = desktop::kde();
    bool m_releasing = false;
    bool m_shown = false, m_ready = false, m_probePending = false;
    bool m_restart = false, m_injecting = false;
    bool m_paste = true;  // the user's setting, read at every session start
    QString m_status = "Ready", m_focusId, m_focusClass;
    QString m_lastError, m_backendLog;
    Transcript m_transcript;
    double m_level = 0;
    int m_elapsed = 0;
    // Formatting engine: its latest answer for the current session.
    FormatterFactory m_factory;
    FormatterWorker *m_formatter = nullptr;
    QThread m_formatterThread;
    quint64 m_sessionNumber = 1;  // 0 tells the worker to abandon
    std::vector<std::string> m_words;
    bool m_engineFailed = false, m_final = false;
    QString m_engineSource, m_engineText, m_enginePending, m_finalText;
    QDateTime m_started;
    QString m_sessionId, m_bridgeToken;
    QString m_placementTarget;
    bool m_bridgeReady = false;
    qint64 m_audioBytes = 0;
    QElapsedTimer m_audioLogTime;
    QProcess m_backend, m_keys;
    ClipboardWriter m_clipboard;
    std::unique_ptr<ClipboardWriter> m_recovery;  // the copy made after a failure
    QWebSocket m_socket;
    QNetworkAccessManager m_network;
    QTimer m_poll, m_deadline, m_idle, m_keyDeadline, m_killTimer, m_focusDeadline, m_snapshotTimer, m_historyTimer;
    QTimer m_engineDeadline, m_doneTimer, m_elapsedTimer;
    QElapsedTimer m_listenTime;
    QElapsedTimer m_loadTime;
    std::unique_ptr<QAudioSource> m_audio;
    QIODevice *m_audioDevice = nullptr;
    QAudioFormat m_format;
    QByteArray m_audioRemainder;
    bool m_noMicrophone = false;  // tests: never open one
    // All of the session's audio, so that a lost connection loses nothing.
    QByteArray m_pcm;
    qsizetype m_sent = 0;         // how much of it this connection has
    bool m_streaming = false, m_commitSent = false, m_reloading = false;
    // What a repeating connection has said; shown once it has got as far.
    Transcript m_repeat;
    bool m_replaying = false;
    double m_processed = 0;       // seconds of audio, this connection
    double m_reached = 0;         // where the shown text stands
    double m_furthest = 0, m_markPosition = 0;
    qsizetype m_longest = 0, m_markLength = 0;
    int m_failures = 0;           // connections in a row that got no further
    QTimer m_retry, m_tail, m_emptyCap;
    QTemporaryFile m_focusScript;
    int m_scriptId = -1;
};
