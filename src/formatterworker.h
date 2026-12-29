#pragma once
#include <QElapsedTimer>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QTimer>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// The part of sayline::LiveFormatter the worker uses, so tests can fake it.
// Created, called and destroyed on the worker thread only; anything may throw.
class FormatterEngine {
public:
    virtual ~FormatterEngine() = default;
    virtual void reset() = 0;
    virtual void setTranscript(const std::string &text, bool flush) = 0;
    virtual bool step() = 0;
    virtual std::string finish() = 0;
    virtual std::string formatted() const = 0;
    virtual std::string pending() const = 0;
};
// Gets the user's listed words. Throwing or returning null means "no engine".
using FormatterFactory = std::function<std::unique_ptr<FormatterEngine>(const std::vector<std::string> &words)>;
FormatterFactory liveFormatterFactory();  // the language model on disk

// Lives in its own thread. Only the newest input matters: it replaces whatever
// has not been looked at yet, and is picked up between two engine steps.
class FormatterWorker : public QObject {
    Q_OBJECT
public:
    explicit FormatterWorker(FormatterFactory factory);
    // These three may be called from any thread. Session 0 means "abandon".
    void post(quint64 session, const std::vector<std::string> &words, const QString &text, bool finish = false);
    void cancel() { post(0, {}, {}); }
    void stop() { m_stop = true; }
signals:
    // `source` is the transcript that `formatted` and `pending` were made from.
    void updated(quint64 session, const QString &source, const QString &formatted, const QString &pending);
    void finished(quint64 session, const QString &text);
    void unavailable(quint64 session);
private:
    struct Input {
        quint64 session = 0;
        std::vector<std::string> words;
        QString text;
        bool finish = false;
    };
    void process();
    void run(const Input &input);
    void flushAfterPause();
    bool drain();
    void report();
    void giveUp(const char *reason);
    bool hasInput();

    FormatterFactory m_factory;
    QMutex m_mutex;
    Input m_input;                       // guarded by m_mutex, like the two flags
    bool m_dirty = false, m_queued = false;
    std::atomic<bool> m_stop = false;
    std::unique_ptr<FormatterEngine> m_engine;
    std::vector<std::string> m_words;
    quint64 m_session = 0;
    QString m_text;
    bool m_over = false;                 // finished or failed: ignore the session
    QTimer m_pause{this};
    QElapsedTimer m_reported;
};
