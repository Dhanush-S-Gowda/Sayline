#include "formatterworker.h"
#include "live_formatter.h"
#include "runtime.h"
#include <QFile>
#include <QStandardPaths>
#include <stdexcept>

namespace {
class LiveEngine : public FormatterEngine {
public:
    LiveEngine(const std::string &model, const std::vector<std::string> &words) : m_formatter(model, words) {}
    void reset() override { m_formatter.reset(); }
    void setTranscript(const std::string &text, bool flush) override { m_formatter.setTranscript(text, flush); }
    bool step() override { return m_formatter.step(); }
    std::string finish() override { return m_formatter.finish(); }
    std::string formatted() const override { return m_formatter.formatted(); }
    std::string pending() const override { return m_formatter.pending(); }
private:
    sayline::LiveFormatter m_formatter;
};
}

FormatterFactory liveFormatterFactory() {
    return [](const std::vector<std::string> &words) -> std::unique_ptr<FormatterEngine> {
        auto path = qEnvironmentVariable("SAYLINE_LM");
        if (path.isEmpty())
            path = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                + "/sayline/models/SmolLM2-135M-Q8_0.gguf";
        if (!QFile::exists(path)) throw std::runtime_error("The language model file is missing.");
        return std::make_unique<LiveEngine>(QFile::encodeName(path).toStdString(), words);
    };
}

FormatterWorker::FormatterWorker(FormatterFactory factory) : m_factory(std::move(factory)) {
    m_pause.setSingleShot(true);
    m_pause.setInterval(1200);
    connect(&m_pause, &QTimer::timeout, this, &FormatterWorker::flushAfterPause);
    m_reported.start();
}

void FormatterWorker::post(quint64 session, const std::vector<std::string> &words, const QString &text, bool finish) {
    QMutexLocker lock(&m_mutex);
    m_input = {session, words, text, finish};
    m_dirty = true;
    if (m_queued) return;
    m_queued = true;
    QMetaObject::invokeMethod(this, &FormatterWorker::process, Qt::QueuedConnection);
}

bool FormatterWorker::hasInput() {
    QMutexLocker lock(&m_mutex);
    return m_dirty;
}

void FormatterWorker::process() {
    for (;;) {
        Input input;
        {
            QMutexLocker lock(&m_mutex);
            if (!m_dirty || m_stop) { m_queued = false; return; }
            m_dirty = false;
            input = m_input;
        }
        run(input);
    }
}

void FormatterWorker::run(const Input &input) {
    if (!input.session) { m_pause.stop(); m_over = true; return; }
    try {
        if (input.session != m_session) {
            m_session = input.session; m_text.clear(); m_over = false; m_pause.stop();
            if (!m_engine || input.words != m_words) {
                m_engine.reset();
                m_words = input.words;
                m_engine = m_factory(m_words);
                if (!m_engine) throw std::runtime_error("No formatting engine.");
            }
            m_engine->reset();
        }
        if (m_over) return;
        if (input.finish) {
            m_pause.stop();
            m_text = input.text;
            m_engine->setTranscript(m_text.toStdString(), true);
            report();  // before the slow part, so a time limit has all the words
            if (!drain()) return;
            const auto text = QString::fromStdString(m_engine->finish());
            m_over = true;
            emit finished(m_session, text);
            return;
        }
        if (input.text != m_text) {
            m_text = input.text;
            m_engine->setTranscript(m_text.toStdString(), false);
            m_pause.start();
            if (m_reported.elapsed() >= 30) report();
        }
        drain();
    } catch (const std::exception &error) {
        giveUp(error.what());
    } catch (...) {
        giveUp("unknown error");
    }
}

void FormatterWorker::flushAfterPause() {
    if (m_over || hasInput()) return;
    try {
        m_engine->setTranscript(m_text.toStdString(), true);
        drain();
    } catch (const std::exception &error) {
        giveUp(error.what());
    } catch (...) {
        giveUp("unknown error");
    }
}

// False if it was interrupted by newer input or shutdown.
bool FormatterWorker::drain() {
    while (!m_stop && !hasInput()) {
        if (!m_engine->step()) { report(); return true; }
        if (m_reported.elapsed() >= 30) report();
    }
    return false;
}

void FormatterWorker::report() {
    emit updated(m_session, m_text, QString::fromStdString(m_engine->formatted()),
                 QString::fromStdString(m_engine->pending()));
    m_reported.restart();
}

void FormatterWorker::giveUp(const char *reason) {
    // The engine's errors name the model or llama.cpp call, never the text.
    runtimeEvent("formatter.unavailable", {{"message", QString::fromUtf8(reason)}});
    m_engine.reset(); m_over = true; m_pause.stop();
    emit unavailable(m_session);
}
