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
#include <QProcess>
#include <QQuickWindow>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <csignal>
#include <sys/prctl.h>
#include <sys/signalfd.h>
#include <unistd.h>

struct Shortcut { QString id; QVariantMap options; };
Q_DECLARE_METATYPE(Shortcut)
QDBusArgument &operator<<(QDBusArgument &out, const Shortcut &s) {
    out.beginStructure(); out << s.id << s.options; out.endStructure();
    return out;
}
const QDBusArgument &operator>>(const QDBusArgument &in, Shortcut &s) {
    in.beginStructure(); in >> s.id >> s.options; in.endStructure();
    return in;
}

namespace {
int signalFd = -1;
bool wayland() { return !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"); }
bool gnome() { return qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("GNOME", Qt::CaseInsensitive); }

// The one that the AppImage's --install sets. With a second one a key press
// would start a dictation and stop it at once.
bool gnomeShortcutInstalled() {
    if (!gnome()) return false;
    QProcess gsettings;
    gsettings.start("gsettings", {"get", "org.gnome.settings-daemon.plugins.media-keys.custom-keybinding:"
        "/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/sayline/", "binding"});
    return gsettings.waitForFinished(2000) && gsettings.exitCode() == 0
        && gsettings.readAllStandardOutput().trimmed().size() > 2;  // more than ''
}

// The XDG GlobalShortcuts portal: the only way to a global key on other Wayland desktops.
class Portal : public QObject {
    Q_OBJECT
public:
    Portal(QObject *parent, std::function<void()> toggle) : QObject(parent), m_toggle(std::move(toggle)) {
        qDBusRegisterMetaType<Shortcut>();
        qDBusRegisterMetaType<QList<Shortcut>>();
        QDBusConnection::sessionBus().connect(service, path, iface, "Activated", this,
                                              SLOT(activated(QDBusObjectPath,QString,qulonglong,QVariantMap)));
        request("CreateSession", "create", {}, {{"session_handle_token", "sayline"}});
    }
private slots:
    void created(uint code, const QVariantMap &results) {
        if (code) { runtimeEvent("shortcut.portal_refused", {{"code", int(code)}}); return; }
        const QDBusObjectPath session(results.value("session_handle").toString());
        const QList<Shortcut> keys{{"toggle", {{"description", "Start or stop dictation"},
                                               {"preferred_trigger", "CTRL+space"}}}};
        request("BindShortcuts", "bind", {QVariant::fromValue(session), QVariant::fromValue(keys), QString()}, {});
    }
    void bound(uint code, const QVariantMap &) { runtimeEvent("shortcut.portal", {{"code", int(code)}}); }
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
};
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
    if (kde()) return false;  // KWin holds it
    if (gnomeShortcutInstalled()) { runtimeEvent("shortcut.gnome"); return true; }
    if (wayland()) { new Portal(context, std::move(toggle)); return true; }
    return x11::grabToggle(context, std::move(toggle));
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
