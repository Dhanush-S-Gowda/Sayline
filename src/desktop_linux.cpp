#include "desktop.h"
#include "desktop_x11.h"
#include "runtime.h"
#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QGuiApplication>
#include <QDBusReply>
#include <QKeySequence>
#include <QPointer>
#include <QRegularExpression>
#include <QProcess>
#include <QQuickWindow>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <csignal>
#include <sys/prctl.h>
#include <sys/signalfd.h>
#include <unistd.h>

struct PortalShortcut { QString id; QVariantMap options; };
Q_DECLARE_METATYPE(PortalShortcut)
QDBusArgument &operator<<(QDBusArgument &out, const PortalShortcut &s) {
    out.beginStructure(); out << s.id << s.options; out.endStructure();
    return out;
}
const QDBusArgument &operator>>(const QDBusArgument &in, PortalShortcut &s) {
    in.beginStructure(); in >> s.id >> s.options; in.endStructure();
    return in;
}

namespace {
int signalFd = -1;
bool wayland() { return !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"); }
bool gnome() { return qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("GNOME", Qt::CaseInsensitive); }

constexpr auto gnomeSchema = "org.gnome.settings-daemon.plugins.media-keys";
constexpr auto gnomeKey = "/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/sayline/";
QString gnomeEntry(const QString &path) { return QString("%1.custom-keybinding:%2").arg(gnomeSchema, path); }
QByteArray gsettings(const QStringList &arguments, bool *ok = nullptr) {
    QProcess process;
    process.start("gsettings", arguments);
    const bool done = process.waitForFinished(2000) && process.exitStatus() == QProcess::NormalExit
        && process.exitCode() == 0;
    if (ok) *ok = done;
    return done ? process.readAllStandardOutput().trimmed() : QByteArray();
}
QString unquoted(QByteArray value) {
    if (value.size() >= 2 && value.startsWith('\'') && value.endsWith('\'')) value = value.mid(1, value.size() - 2);
    return QString::fromUtf8(value);
}
// The one that the AppImage's --install sets. With a second one a key press
// would start a dictation and stop it at once.
bool gnomeShortcutInstalled() {
    if (!gnome()) return false;
    return gsettings({"get", gnomeEntry(gnomeKey), "binding"}).size() > 2;  // more than ''
}

// GNOME writes <Primary><Shift>space; <Control> and <Primary> are the same.
QString normalized(const QString &accelerator) {
    static const QRegularExpression modifier("<([^>]*)>");
    QStringList modifiers;
    for (auto match = modifier.globalMatch(accelerator); match.hasNext();) {
        auto name = match.next().captured(1).toLower();
        if (name == "primary" || name == "ctrl") name = "control";
        modifiers << name;
    }
    modifiers.sort();
    modifiers.removeDuplicates();
    return modifiers.join('+') + '+' + accelerator.mid(accelerator.lastIndexOf('>') + 1).toLower();
}
QString gnomeAccelerator(const QKeyCombination &keys) {
    QString text;
    const auto modifiers = keys.keyboardModifiers();
    if (modifiers & Qt::ControlModifier) text += "<Control>";
    if (modifiers & Qt::AltModifier) text += "<Alt>";
    if (modifiers & Qt::ShiftModifier) text += "<Shift>";
    if (modifiers & Qt::MetaModifier) text += "<Super>";
    return text + desktop::keysymName(keys.key());
}
QString fromAccelerator(const QString &accelerator) {
    const auto name = accelerator.mid(accelerator.lastIndexOf('>') + 1);
    int key = 0;
    for (int candidate = 0x20; !key && candidate <= 0x7e; ++candidate)
        if (desktop::keysymName(candidate).compare(name, Qt::CaseInsensitive) == 0) key = candidate;
    for (int candidate = Qt::Key_Escape; !key && candidate <= Qt::Key_F24; ++candidate)
        if (desktop::keysymName(candidate).compare(name, Qt::CaseInsensitive) == 0) key = candidate;
    if (!key) return accelerator;
    const auto lower = normalized(accelerator);
    Qt::KeyboardModifiers modifiers;
    if (lower.contains("control")) modifiers |= Qt::ControlModifier;
    if (lower.contains("alt")) modifiers |= Qt::AltModifier;
    if (lower.contains("shift")) modifiers |= Qt::ShiftModifier;
    if (lower.contains("super")) modifiers |= Qt::MetaModifier;
    return QKeySequence(QKeyCombination(modifiers, Qt::Key(key))).toString(QKeySequence::PortableText);
}
bool gnomeTaken(const QString &accelerator) {
    static const QRegularExpression binding("'(<[^']*)'");
    QByteArray all;
    for (const char *schema : {"org.gnome.desktop.wm.keybindings", "org.gnome.shell.keybindings",
                               "org.gnome.mutter.keybindings", "org.gnome.mutter.wayland.keybindings", gnomeSchema})
        all += gsettings({"list-recursively", schema}) + '\n';
    static const QRegularExpression path("'([^']*)'");
    const auto paths = QString::fromUtf8(gsettings({"get", gnomeSchema, "custom-keybindings"}));
    for (auto match = path.globalMatch(paths); match.hasNext();) {
        const auto one = match.next().captured(1);
        if (one != gnomeKey) all += gsettings({"get", gnomeEntry(one), "binding"}) + '\n';
    }
    for (auto match = binding.globalMatch(QString::fromUtf8(all)); match.hasNext();)
        if (normalized(match.next().captured(1)) == normalized(accelerator)) return true;
    return false;
}

// KWin holds the key, kglobalaccel keeps it, System Settings shows it.
const QStringList kwinAction{"kwin", "SaylineToggle", "KWin", "Sayline: toggle dictation"};
QDBusMessage accel(const char *method, const QVariantList &arguments) {
    auto call = QDBusMessage::createMethodCall("org.kde.kglobalaccel", "/kglobalaccel", "org.kde.KGlobalAccel", method);
    call.setArguments(arguments);
    return QDBusConnection::sessionBus().call(call, QDBus::Block, 2000);
}
QList<int> kwinKeys() {
    QDBusReply<QList<int>> reply = accel("shortcut", {kwinAction});
    auto keys = reply.isValid() ? reply.value() : QList<int>();
    keys.removeAll(0);
    return keys;
}
bool kwinScriptLoaded() {
    auto call = QDBusMessage::createMethodCall("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "isScriptLoaded");
    call << QString("sayline-shortcut");
    QDBusReply<bool> reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 2000);
    return reply.isValid() && reply.value();
}

unsigned x11Modifiers(Qt::KeyboardModifiers modifiers) {
    unsigned result = 0;
    if (modifiers & Qt::ShiftModifier) result |= x11::Shift;
    if (modifiers & Qt::ControlModifier) result |= x11::Control;
    if (modifiers & Qt::AltModifier) result |= x11::Alt;
    if (modifiers & Qt::MetaModifier) result |= x11::Super;
    return result;
}

// The XDG GlobalShortcuts portal: the only way to a global key on other Wayland desktops.
class Portal : public QObject {
    Q_OBJECT
public:
    Portal(QObject *parent, std::function<void()> toggle) : QObject(parent), m_toggle(std::move(toggle)) {
        qDBusRegisterMetaType<PortalShortcut>();
        qDBusRegisterMetaType<QList<PortalShortcut>>();
        QDBusConnection::sessionBus().connect(service, path, iface, "Activated", this,
                                              SLOT(activated(QDBusObjectPath,QString,qulonglong,QVariantMap)));
        request("CreateSession", "create", {}, {{"session_handle_token", "sayline"}});
    }
private slots:
    void created(uint code, const QVariantMap &results) {
        if (code) { runtimeEvent("shortcut.portal_refused", {{"code", int(code)}}); return; }
        const QDBusObjectPath session(results.value("session_handle").toString());
        m_session = session.path();
        const QList<PortalShortcut> keys{{"toggle", {{"description", "Start or stop dictation"},
                                               {"preferred_trigger", "CTRL+space"}}}};
        request("BindShortcuts", "bind", {QVariant::fromValue(session), QVariant::fromValue(keys), QString()}, {});
    }
    void bound(uint code, const QVariantMap &) { runtimeEvent("shortcut.portal", {{"code", int(code)}}); }
public:
    ~Portal() override {
        if (!m_session.isEmpty()) QDBusConnection::sessionBus().call(QDBusMessage::createMethodCall(
            service, m_session, "org.freedesktop.portal.Session", "Close"), QDBus::NoBlock);
    }
private slots:
    void activated(const QDBusObjectPath &, const QString &id, qulonglong, const QVariantMap &) {
        if (id == "toggle") m_toggle();
    }
private:
    static constexpr auto service = "org.freedesktop.portal.Desktop";
    static constexpr auto path = "/org/freedesktop/portal/desktop";
    static constexpr auto iface = "org.freedesktop.portal.GlobalShortcuts";
    void request(const char *method, const QString &kind, QVariantList arguments, QVariantMap options) {
        auto bus = QDBusConnection::sessionBus();
        const QString token = "sayline_" + kind;
        auto sender = bus.baseService().mid(1);
        sender.replace('.', '_');
        // Listen before asking: the answer comes on a path known in advance.
        bus.connect(service, QString("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token),
                    "org.freedesktop.portal.Request", "Response", this,
                    kind == "create" ? SLOT(created(uint,QVariantMap)) : SLOT(bound(uint,QVariantMap)));
        options.insert("handle_token", token);
        arguments << options;
        auto call = QDBusMessage::createMethodCall(service, path, iface, method);
        call.setArguments(arguments);
        auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [](QDBusPendingCallWatcher *done) {
            if (done->isError()) runtimeEvent("shortcut.portal_missing", {{"message", done->error().message()}});
            done->deleteLater();
        });
    }
    std::function<void()> m_toggle;
    QString m_session;
};

// What globalShortcut() was given, to take the key again later.
struct Holder {
    QPointer<QObject> context;
    std::function<void()> toggle;
    QPointer<Portal> portal;
    bool x11Held = false;
} holder;

bool grabX11(const QString &keys) {
    const auto combination = QKeySequence(keys, QKeySequence::PortableText)[0];
    const auto name = desktop::keysymName(combination.key()).toLatin1();
    return !name.isEmpty() && x11::grabToggle(holder.context, holder.toggle, name.constData(),
                                              x11Modifiers(combination.keyboardModifiers()));
}
}

namespace desktop {
bool kde() {
    const auto forced = qEnvironmentVariable("SAYLINE_DESKTOP");  // "kde" or "other"; for tests
    if (!forced.isEmpty()) return forced == "kde";
    return wayland() && qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("KDE", Qt::CaseInsensitive);
}
bool wlClipboard() {
    if (kde()) return true;
    // GNOME gives a program without focus no clipboard: XWayland's is used there.
    if (!qEnvironmentVariable("SAYLINE_DESKTOP").isEmpty() || !wayland()) return false;
    if (qEnvironmentVariableIsEmpty("DISPLAY")) return true;
    return !gnome() && !QStandardPaths::findExecutable("wl-copy").isEmpty()
        && !QStandardPaths::findExecutable("wl-paste").isEmpty();
}
void beforeApplication() {
    // Elsewhere on Wayland, XWayland lets the notch place itself and copy without focus.
    if (!kde() && wayland() && !qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "xcb");
    // Route process termination into the Qt event loop so owned children are reaped.
    sigset_t mask;
    sigemptyset(&mask); sigaddset(&mask, SIGTERM); sigaddset(&mask, SIGINT);
    sigprocmask(SIG_BLOCK, &mask, nullptr);
    signalFd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
}
void onTerminate(QObject *context, std::function<void()> quit) {
    if (signalFd < 0) return;
    auto *notifier = new QSocketNotifier(signalFd, QSocketNotifier::Read, context);
    QObject::connect(notifier, &QSocketNotifier::activated, context, [quit] {
        signalfd_siginfo info{};
        if (read(signalFd, &info, sizeof(info)) == sizeof(info)) quit();
    });
}
void bindChild(QProcess &child) {
    const auto parentPid = getpid();
    child.setChildProcessModifier([parentPid] {
        sigset_t empty;
        sigemptyset(&empty);
        sigprocmask(SIG_SETMASK, &empty, nullptr);
        // Also release the model if the Qt process crashes or is killed.
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        if (getppid() != parentPid) _exit(1);
    });
}
bool paste() { return false; }  // off KDE nothing sends keys
bool globalShortcut(QObject *context, std::function<void()> toggle) {
    holder.context = context;
    holder.toggle = std::move(toggle);
    if (kde()) return false;  // KWin holds it
    if (gnomeShortcutInstalled()) { runtimeEvent("shortcut.gnome"); return true; }
    if (wayland()) { holder.portal = new Portal(context, holder.toggle); return true; }
    return holder.x11Held = grabX11(shortcutSetting());
}
bool holdsShortcut() { return !kde() && !gnomeShortcutInstalled() && !wayland(); }
void releaseShortcut() {
    delete holder.portal;
    if (holder.x11Held) x11::releaseToggle();
    holder.x11Held = false;
}
void reclaimShortcut() {
    if (holder.context && !holder.portal && !holder.x11Held)
        globalShortcut(holder.context, std::function<void()>(holder.toggle));
}
Shortcut shortcut() {
    if (kde()) {
        const auto keys = kwinKeys();
        if (keys.isEmpty() && !kwinScriptLoaded())
            return {{}, false, "The shortcut is not installed yet."};
        return {keys.isEmpty() ? QString() : QKeySequence(keys.first()).toString(QKeySequence::PortableText), true, {}};
    }
    if (gnomeShortcutInstalled())
        return {fromAccelerator(unquoted(gsettings({"get", gnomeEntry(gnomeKey), "binding"}))), true, {}};
    if (wayland())
        return {shortcutSetting(), false, "Your desktop holds this shortcut: change it in its keyboard settings."};
    return {shortcutSetting(), true, holder.context && !holder.x11Held
        ? QString("Another program holds this shortcut: choose a different one.") : QString()};
}
bool setShortcut(const QString &keys, QString *error) {
    const auto combination = QKeySequence(keys, QKeySequence::PortableText)[0];
    if (keysymName(combination.key()).isEmpty()) { *error = "That key cannot be used."; return false; }
    const QString taken = "Another program already uses that shortcut.";
    if (kde()) {
        QDBusReply<QStringList> owner = accel("action", {combination.toCombined()});
        if (owner.isValid() && owner.value().size() >= 2 && !owner.value().first().isEmpty()
            && (owner.value().at(0) != "kwin" || owner.value().at(1) != "SaylineToggle")) {
            *error = "Already used by " + owner.value().value(2) + ": " + owner.value().value(3) + ".";
            return false;
        }
        accel("setForeignShortcut", {kwinAction, QVariant::fromValue(QList<int>{combination.toCombined()})});
        if (!kwinKeys().contains(combination.toCombined())) { *error = "KDE did not accept that shortcut."; return false; }
        return true;
    }
    if (gnomeShortcutInstalled()) {
        const auto accelerator = gnomeAccelerator(combination);
        if (gnomeTaken(accelerator)) { *error = taken; return false; }
        bool ok = false;
        gsettings({"set", gnomeEntry(gnomeKey), "binding", "'" + accelerator + "'"}, &ok);
        if (!ok) *error = "GNOME did not accept that shortcut.";
        return ok;
    }
    if (wayland()) { *error = "Change it in your desktop's keyboard settings."; return false; }
    if (holder.context && !(holder.x11Held = grabX11(keys))) {
        *error = taken;
        holder.x11Held = grabX11(shortcutSetting());
        return false;
    }
    if (!setShortcutSetting(keys)) { *error = "Cannot save the setting."; return false; }
    return true;
}
void openShortcutSettings() {
    if (qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("KDE", Qt::CaseInsensitive)) {
        if (!QProcess::startDetached("systemsettings", {"kcm_keys"}))
            QProcess::startDetached("kcmshell6", {"kcm_keys"});
    } else if (gnome()) {
        QProcess::startDetached("gnome-control-center", {"keyboard"});
    } else if (!QProcess::startDetached("xfce4-keyboard-settings", {})) {
        QProcess::startDetached("cinnamon-settings", {"keyboard"});
    }
}
QString pasteNote() {
    if (!kde()) return "Pasting by itself works on KDE Plasma only. Here the text is copied: press Ctrl+V.";
    if (QStandardPaths::findExecutable("ydotool").isEmpty())
        return "ydotool is not installed, so the text is only copied: press Ctrl+V.";
    QProcess help;
    help.setProcessChannelMode(QProcess::MergedChannels);
    help.start("ydotool", {"key", "--help"});
    if (!help.waitForFinished(2000) || help.exitCode() != 0)
        return "ydotool's daemon is not running, so the text is only copied: press Ctrl+V.";
    if (help.readAll().contains("plus (+)"))  // before 1.0: other key names
        return "ydotool is older than 1.0, so the text is only copied: press Ctrl+V.";
    return {};
}
void bindTree(QProcess &child) {
    const auto parentPid = getpid();
    child.setChildProcessModifier([parentPid] {
        sigset_t empty;
        sigemptyset(&empty);
        sigprocmask(SIG_SETMASK, &empty, nullptr);
        setpgid(0, 0);
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (getppid() != parentPid) _exit(1);
    });
}
void stopTree(QProcess &child) {
    const auto pid = pid_t(child.processId());
    if (pid <= 0) return;
    kill(-pid, SIGTERM);
    if (!child.waitForFinished(2000)) { kill(-pid, SIGKILL); child.waitForFinished(1000); }
}
void platformNotch(QQuickWindow *window) {
    // Above everything, where it puts itself, and never focused.
    if (!kde() && QGuiApplication::platformName() == "xcb")
        window->setFlags(window->flags() | Qt::BypassWindowManagerHint);
}
void inputRegion(QQuickWindow *window, const QRect &rect) {
    const auto platform = QGuiApplication::platformName();
    if (platform == "xcb") {
        // A mask would also clip the painting here: only the input shape is set.
        const auto ratio = window->devicePixelRatio();
        if (window->handle())
            x11::inputShape(window->winId(), QRect((QPointF(rect.topLeft()) * ratio).toPoint(), rect.size() * ratio));
    } else if (platform.startsWith("wayland")) {
        // Sets the input region and nothing else. Empty would mean "everything".
        window->setMask(rect.isEmpty() ? QRegion(-1, -1, 1, 1) : QRegion(rect));
        window->requestUpdate();  // the region takes effect with the next frame
    }
}
}

#include "desktop_linux.moc"
