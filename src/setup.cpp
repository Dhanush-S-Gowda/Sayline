#include "setup.h"
#include "desktop.h"
#include "runtime.h"
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSslSocket>
#include <QStandardPaths>
#include <filesystem>

namespace {
constexpr auto engineVersion = "0.3.0";
constexpr auto speechRepo = "nvidia/nemotron-speech-streaming-en-0.6b";
constexpr qint64 speechBytes = 699872960;
constexpr auto modelName = "SmolLM2-135M-Q8_0.gguf";

// Where nemo-speech keeps its models (its own rules).
QString speechCache() {
    const auto chosen = qEnvironmentVariable("NEMO_SPEECH_MODEL_DIR");
    if (!chosen.isEmpty()) return chosen;
#if defined(Q_OS_WIN)
    return qEnvironmentVariable("LOCALAPPDATA") + "/NeMoSpeech/models";
#elif defined(Q_OS_MACOS)
    return QDir::homePath() + "/Library/Caches/NeMoSpeech/models";
#else
    const auto cache = qEnvironmentVariable("XDG_CACHE_HOME");
    return (cache.isEmpty() ? QDir::homePath() + "/.cache" : cache) + "/nemo-speech/models";
#endif
}
// The revision the installed nemo-speech wants. Asking downloads nothing. Empty
// when it cannot say; asked once for each program file.
QString speechRevision() {
    static QString program, revision;
    static QDateTime changed;
    const auto found = desktop::speechServer();
    if (found.isEmpty()) return {};
    const auto modified = QFileInfo(found).lastModified();
    if (found == program && modified == changed) return revision;
    program = found; changed = modified; revision.clear();
    QProcess list;
    list.start(found, {"--json", "model", "list"});
    if (!list.waitForFinished(3000)) { list.kill(); list.waitForFinished(500); return {}; }
    const auto models = QJsonDocument::fromJson(list.readAllStandardOutput()).object().value("models").toArray();
    for (const auto &model : models)
        if (model.toObject().value("aliases").toArray().contains("nemotron-en"))
            revision = model.toObject().value("revision").toString();
    return revision;
}
}

Setup::Sources Setup::pinned() {
    const QString tag = QString("https://raw.githubusercontent.com/NVIDIA/NeMo-Speech.cpp/v%1/scripts/")
        .arg(engineVersion);
    Sources sources;
#ifdef Q_OS_WIN
    sources.installer = QUrl(tag + "install.ps1");
    sources.installerHash = "206967f84360d55b8ce61e3868d9e556f72aaceae33a6d64553f339a66fc3937";
#else
    sources.installer = QUrl(tag + "install.sh");
    sources.installerHash = "c364c26ba45fb61b772dc75e9d9d2cb7373cddcda20d6f4a3a1347823c31fc9b";
#endif
    sources.model = QUrl(QString("https://huggingface.co/ggml-org/SmolLM2-135M-GGUF/resolve/"
                                 "1076b85d135017971845b19b8d07df1479155988/") + modelName);
    sources.modelHash = "813966e2b5e5aba261f6f198849a13b815db3c77bf4e389e72aa1e0f35a0d455";
    return sources;
}

QString Setup::languageModelPath() {
    const auto chosen = qEnvironmentVariable("SAYLINE_LM");
    if (!chosen.isEmpty()) return chosen;
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/sayline/models/" + modelName;
}
// The file gets its name only once it is whole and verified.
bool Setup::speechModelPresent() {
    const QDir repo(speechCache() + '/' + speechRepo);
    const auto wanted = speechRevision();
    const auto revisions = wanted.isEmpty() ? repo.entryList(QDir::Dirs | QDir::NoDotAndDotDot) : QStringList{wanted};
    for (const auto &revision : revisions)
        if (!QDir(repo.filePath(revision)).entryList({"*.gguf"}, QDir::Files).isEmpty()) return true;
    return false;
}
bool Setup::finished() { return setupDone(); }

Setup::Setup(QObject *parent, const Sources &sources) : QObject(parent), m_sources(sources) {
    m_items = {
        {"engine", "Speech engine", "nemo-speech turns your voice into text.", "about 10 MB", true},
        {"speech", "Speech model", "Nemotron, which understands English.", "668 MB", true},
        {"language", "Language model", "Better punctuation, lists and names.", "145 MB", false},
    };
    if (!m_sources.appImage.isEmpty())
        m_items << Item{"desktop", "Menu entry and shortcut", "Starts Sayline from the menu and by a key.", "", false};
    m_watch.setInterval(300);
    connect(&m_watch, &QTimer::timeout, this, &Setup::watchSpeech);
    m_recording.setSingleShot(true);
    m_recording.setInterval(30000);
    connect(&m_recording, &QTimer::timeout, this, &Setup::changed);
}  // cheap: what is there is asked when the window opens (refresh)
Setup::~Setup() { stopWork(); }

QVariantList Setup::items() const {
    QVariantList list;
    for (const auto &item : m_items)
        list << QVariantMap{{"id", item.id}, {"name", item.name}, {"purpose", item.purpose}, {"size", item.size},
                            {"required", item.required}, {"state", item.state}, {"progress", item.progress},
                            {"detail", item.detail}};
    return list;
}
bool Setup::ready() const {
    for (const auto &item : m_items)
        if (item.required && item.state != "ready") return false;
    return true;
}
bool Setup::complete() const {
    for (const auto &item : m_items)
        if (item.state != "ready") return false;
    return true;
}
Setup::Item &Setup::item(const QString &id) {
    for (auto &item : m_items)
        if (item.id == id) return item;
    Q_UNREACHABLE_RETURN(m_items.first());
}
bool Setup::present(const QString &id) {
    if (id == "engine") return !desktop::speechServer().isEmpty();
    if (id == "speech") return speechModelPresent();
    if (id == "language") return QFileInfo::exists(languageModelPath());
    return desktopInstalled();
}
bool Setup::canDictate() { return present("engine") && present("speech"); }
bool Setup::languageMissing() { return !present("language"); }

void Setup::refresh() {
    for (auto &item : m_items) {
        if (item.state == "installing" || item.state == "waiting") continue;
        if (present(item.id)) { item.state = "ready"; item.detail.clear(); }
        else if (item.state == "ready") { item.state = "missing"; item.detail.clear(); }
    }
    const auto shortcut = desktop::shortcut();
    m_shortcut = shortcut.keys;
#ifdef Q_OS_MACOS
    m_shortcut.replace("Meta+", "Control+").replace("Ctrl+", "Cmd+").replace("Alt+", "Option+");
#endif
    m_shortcutEditable = shortcut.editable;
    m_shortcutNote = shortcut.note;
    m_pasteNote = desktop::pasteNote();
    emit changed();
}

bool Setup::paste() const { return pasteEnabled(); }
void Setup::setPaste(bool paste) {
    QString error;
    if (!setPasteSetting(paste ? "auto" : "never", &error)) runtimeEvent("setup.settings", {{"message", error}});
    emit changed();
}
void Setup::finish() { setSetupDone(); }
void Setup::windowClosed() {
    setRecording(false);
    if (canDictate()) finish();
}
void Setup::setRecording(bool recording) {
    if (recording == m_recording.isActive()) return;
    if (recording) m_recording.start();
    else m_recording.stop();
    emit changed();
}

bool Setup::setShortcut(const QString &portableText) {
    const QKeySequence keys(portableText, QKeySequence::PortableText);
    const auto key = keys.count() == 1 ? keys[0].key() : Qt::Key_unknown;
    if (keys.count() != 1 || key == Qt::Key_unknown || (key >= Qt::Key_Shift && key <= Qt::Key_ScrollLock))
        m_shortcutError = "Press a key together with Ctrl, Alt or the Meta key.";
    else if (!(keys[0].keyboardModifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
        m_shortcutError = "A shortcut needs Ctrl, Alt or the Meta key.";
    else {
        QString error;
        const bool ok = desktop::setShortcut(keys.toString(QKeySequence::PortableText), &error);
        m_shortcutError = ok ? QString() : error;
        runtimeEvent("setup.shortcut", {{"ok", ok}, {"message", error}});
    }
    const bool ok = m_shortcutError.isEmpty();
    refresh();
    return ok;
}
void Setup::openShortcutSettings() { desktop::openShortcutSettings(); }

void Setup::install() {
    if (busy()) return;
    refresh();
    for (auto &item : m_items)
        if (item.state == "missing" || item.state == "failed") {
            item.state = "waiting"; item.detail.clear(); item.progress = -1;
            m_queue << item.id;
        }
    next();
}
void Setup::cancel() {
    if (!busy()) return;
    for (const auto &id : m_queue) item(id).state = "missing";
    m_queue.clear();
    const auto current = m_current;
    stopWork();
    m_current.clear();
    auto &stopped = item(current);
    stopped.state = "missing"; stopped.progress = -1; stopped.detail = "Stopped.";
    if (current == "desktop") desktop::reclaimShortcut();
    runtimeEvent("setup.cancelled", {{"item", current}});
    refresh();
}
void Setup::next() {
    m_current.clear();
    if (m_queue.isEmpty()) { refresh(); return; }
    m_current = m_queue.takeFirst();
    auto &now = item(m_current);
    if (present(m_current)) { done(true); return; }
    now.state = "installing"; now.progress = -1; now.detail = "Starting…";
    runtimeEvent("setup.install", {{"item", m_current}});
    emit changed();
    if (m_current == "engine") installEngine();
    else if (m_current == "speech") installSpeech();
    else if (m_current == "language") installLanguage();
    else installDesktop();
}
void Setup::done(bool ok, const QString &detail) {
    const auto id = m_current;
    if (id.isEmpty()) return;
    m_watch.stop();
    auto &finished = item(id);
    finished.progress = -1;
    if (ok && !present(id)) { finished.state = "failed"; finished.detail = "It finished, but it is still not there."; }
    else { finished.state = ok ? "ready" : "failed"; finished.detail = ok ? QString() : detail; }
    runtimeEvent("setup.done", {{"item", id}, {"state", finished.state}, {"message", finished.detail}});
    if (id == "desktop") desktop::reclaimShortcut();
    if (id == "engine" && finished.state == "failed" && m_queue.removeOne("speech")) {
        item("speech").state = "missing";
        item("speech").detail = "Needs the speech engine first.";
    }
    next();
}

// ---------------------------------------------------------------- engine
void Setup::installEngine() {
#ifndef Q_OS_WIN
    for (const char *tool : {"curl", "tar"})
        if (QStandardPaths::findExecutable(tool).isEmpty()) {
            done(false, QString("Needs %1. Install it with your package manager.").arg(tool));
            return;
        }
#endif
    if (m_sources.installer.scheme() == "https" && !QSslSocket::supportsSsl()) {
        done(false, "This system offers no secure connections (OpenSSL is missing).");
        return;
    }
    item("engine").detail = "Getting the installer…";
    emit changed();
    QNetworkRequest request(m_sources.installer);
    request.setTransferTimeout(30000);
    m_reply = m_network.get(request);
    connect(m_reply.data(), &QNetworkReply::finished, this, [this] {
        auto *reply = m_reply.data();
        m_reply = nullptr;
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            done(false, "Cannot download the installer: " + reply->errorString());
            return;
        }
        runInstaller(reply->readAll());
    });
}
void Setup::runInstaller(const QByteArray &script) {
    if (QCryptographicHash::hash(script, QCryptographicHash::Sha256).toHex() != m_sources.installerHash) {
        done(false, "The installer is not the expected one (wrong checksum). Nothing was run.");
        return;
    }
    m_scratch = std::make_unique<QTemporaryDir>();
#ifdef Q_OS_WIN
    const auto path = m_scratch->filePath("install.ps1");
#else
    const auto path = m_scratch->filePath("install.sh");
#endif
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(script) != script.size()) {
        done(false, "Cannot write the installer to the temporary folder.");
        return;
    }
    file.close();
    item("engine").detail = "Installing…";
    emit changed();
#ifdef Q_OS_WIN
    start("powershell", {"-NoProfile", "-ExecutionPolicy", "Bypass", "-File", path, "-Version", engineVersion,
                         "-Backend", "cpu", "-BinaryOnly", "-NoModifyPath"});
#else
    start("sh", {path, "--version", engineVersion, "--backend", "cpu", "--binary-only", "--no-modify-path"});
#endif
}

// ---------------------------------------------------------------- speech
void Setup::installSpeech() {
    const auto program = desktop::speechServer();
    if (program.isEmpty()) { done(false, "Needs the speech engine first."); return; }
    m_speechSize = speechBytes;
    start(program, {"pull", "nemotron-en"});
    m_watch.start();
}
// nemo-speech says nothing while it downloads: the growing file is measured.
void Setup::watchSpeech() {
    qint64 size = -1;
    QDirIterator files(speechCache() + '/' + speechRepo, {"*.gguf.partial"}, QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) size = std::max(size, QFileInfo(files.next()).size());
    if (size < 0 || m_current != "speech") return;
    auto &speech = item("speech");
    speech.progress = std::min(1.0, double(size) / double(m_speechSize));
    speech.detail = speech.progress < 1
        ? QString("Downloading, %1 of %2 MB").arg(size >> 20).arg(qRound64(m_speechSize / 1048576.0))
        : QString("Checking the file…");
    emit changed();
}

// ---------------------------------------------------------------- language
void Setup::installLanguage() {
    if (m_sources.model.scheme() == "https" && !QSslSocket::supportsSsl()) {
        done(false, "This system offers no secure connections (OpenSSL is missing).");
        return;
    }
    const auto target = languageModelPath();
    m_partial.setFileName(target + ".partial");
    if (!QDir().mkpath(QFileInfo(target).absolutePath()) || !m_partial.open(QIODevice::ReadWrite)) {
        done(false, "Cannot write to " + QFileInfo(target).absolutePath());
        return;
    }
    QNetworkRequest request(m_sources.model);
    request.setTransferTimeout(30000);  // without any data
    if (m_partial.size() > 0) request.setRawHeader("Range", "bytes=" + QByteArray::number(m_partial.size()) + '-');
    m_accepted = false;
    item("language").detail = "Downloading…";
    emit changed();
    m_reply = m_network.get(request);
    connect(m_reply.data(), &QNetworkReply::readyRead, this, &Setup::receiveLanguage);
    connect(m_reply.data(), &QNetworkReply::finished, this, &Setup::languageFinished);
}
void Setup::receiveLanguage() {
    const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status != 200 && status != 206) return;  // an error page is not the model
    if (!m_accepted) {
        m_accepted = true;
        // 200: the server sends the whole file again.
        const bool resumed = status == 206
            && m_reply->rawHeader("Content-Range").startsWith("bytes " + QByteArray::number(m_partial.size()) + '-');
        if (!resumed) m_partial.resize(0);
        m_partial.seek(m_partial.size());
        const auto length = m_reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        m_reply->setProperty("total", length > 0 ? m_partial.size() + length : 0);
    }
    const auto data = m_reply->readAll();
    if (m_partial.write(data) != data.size()) {
        const auto reason = m_partial.errorString();
        stopWork();
        done(false, "Cannot save the download: " + reason);
        return;
    }
    const auto total = m_reply->property("total").toLongLong();
    auto &language = item("language");
    language.progress = total > 0 ? std::min(1.0, double(m_partial.size()) / double(total)) : -1;
    language.detail = QString("Downloading, %1 MB").arg(m_partial.size() / 1000000);
    emit changed();
}
void Setup::languageFinished() {
    if (m_reply->bytesAvailable()) receiveLanguage();
    if (!m_reply) return;
    auto *reply = m_reply.data();
    m_reply = nullptr;
    reply->deleteLater();
    m_partial.flush();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool nothingLeft = status == 416;  // all of it was here already
    if (reply->error() != QNetworkReply::NoError && !nothingLeft) {
        m_partial.close();  // what has arrived is kept and continued next time
        done(false, "The download failed: " + reply->errorString());
        return;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    m_partial.seek(0);
    hash.addData(&m_partial);
    m_partial.close();
    if (hash.result().toHex() != m_sources.modelHash) {
        m_partial.remove();
        done(false, "The downloaded file was damaged (wrong checksum). Try again.");
        return;
    }
    std::error_code error;
    std::filesystem::rename(QFileInfo(m_partial.fileName()).filesystemFilePath(),
                            QFileInfo(languageModelPath()).filesystemFilePath(), error);
    done(!error, error ? "Cannot move the file in place: " + QString::fromStdString(error.message()) : QString());
}

// ---------------------------------------------------------------- desktop
bool Setup::desktopInstalled() const {
    if (m_sources.appImage.isEmpty()) return false;
    const auto file = QFileInfo(m_sources.appImage).canonicalFilePath();
    const auto wanted = ('"' + (file.isEmpty() ? m_sources.appImage : file) + '"').toUtf8();
    const auto data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    for (const char *name : {"/applications/org.sayline.Sayline.desktop", "/dbus-1/services/org.sayline.Sayline.service"}) {
        QFile installed(data + name);
        if (!installed.open(QIODevice::ReadOnly) || !installed.readAll().contains(wanted)) return false;
    }
    return true;
}
void Setup::installDesktop() {
    desktop::releaseShortcut();  // the desktop's own shortcut needs the key free
    item("desktop").detail = "Adding the menu entry and shortcut…";
    emit changed();
    start("bash", {m_sources.integration, "--install", "--keep-running"});
}

// ---------------------------------------------------------------- processes
void Setup::start(const QString &program, const QStringList &arguments) {
    m_output.clear();
    m_process = new QProcess(this);
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    desktop::bindTree(*m_process);
    if (m_current == "desktop") {
        // What the AppImage's script expects; no other program gets these.
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("APPDIR", QDir::cleanPath(QFileInfo(m_sources.integration).absolutePath() + "/../../.."));
        environment.insert("APPIMAGE", m_sources.appImage);
        m_process->setProcessEnvironment(environment);
    }
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
        m_output = (m_output + m_process->readAllStandardOutput()).right(8000);
        static const QRegularExpression size("downloading .*, ([0-9.]+) MiB\\)");
        const auto match = size.match(QString::fromUtf8(m_output));
        if (m_current == "speech" && match.hasMatch() && match.captured(1).toDouble() > 0)
            m_speechSize = qint64(match.captured(1).toDouble() * 1048576);
    });
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) processDone(-1, true);
    });
    connect(m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        processDone(code, status != QProcess::NormalExit);
    });
    m_process->start(program, arguments);
}
void Setup::processDone(int code, bool crashed) {
    auto *process = m_process;
    if (!process) return;
    m_process = nullptr;
    m_output = (m_output + process->readAll()).right(8000);
    const auto reason = process->error() == QProcess::FailedToStart ? "Cannot start " + process->program() + "."
        : lastLine();
    process->disconnect(this);
    process->deleteLater();
    m_scratch.reset();
    const bool ok = !crashed && code == 0;
    if (!ok) runtimeEvent("setup.output", {{"item", m_current}, {"code", code}, {"output", QString::fromUtf8(m_output).right(4000)}});
    done(ok, reason.isEmpty() ? QString("It failed (code %1).").arg(code) : reason);
}
QString Setup::lastLine() const {
    const auto lines = QString::fromUtf8(m_output).split(QRegularExpression("[\r\n]+"), Qt::SkipEmptyParts);
    for (auto line = lines.crbegin(); line != lines.crend(); ++line) {
        auto text = line->simplified();
        if (text.isEmpty()) continue;
        text.remove(QRegularExpression("^(error|Sayline): ", QRegularExpression::CaseInsensitiveOption));
        return text.size() > 160 ? text.left(159) + QChar(0x2026) : text;
    }
    return {};
}
void Setup::stopWork() {
    m_watch.stop();
    if (m_reply) {
        auto *reply = m_reply.data();
        m_reply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    m_partial.close();
    if (m_process) {
        auto *process = m_process;
        m_process = nullptr;
        process->disconnect(this);
        desktop::stopTree(*process);
        process->deleteLater();
    }
    m_scratch.reset();
}
