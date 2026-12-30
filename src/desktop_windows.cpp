#include "desktop.h"
#include "runtime.h"
#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QHash>
#include <QKeySequence>
#include <QPointer>
#include <QProcess>
#include <QQuickWindow>
#include <windows.h>

namespace {
int toggleId = 1;
QPointer<QObject> hotkey;
bool held = false;
UINT virtualKey(int key) {
    if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9)) return UINT(key);
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) return VK_F1 + UINT(key - Qt::Key_F1);
    static const QHash<int, UINT> keys{{Qt::Key_Space, VK_SPACE}, {Qt::Key_Return, VK_RETURN}, {Qt::Key_Tab, VK_TAB},
        {Qt::Key_Insert, VK_INSERT}, {Qt::Key_Delete, VK_DELETE}, {Qt::Key_Home, VK_HOME}, {Qt::Key_End, VK_END},
        {Qt::Key_PageUp, VK_PRIOR}, {Qt::Key_PageDown, VK_NEXT}, {Qt::Key_Left, VK_LEFT}, {Qt::Key_Right, VK_RIGHT},
        {Qt::Key_Up, VK_UP}, {Qt::Key_Down, VK_DOWN}, {Qt::Key_Comma, VK_OEM_COMMA}, {Qt::Key_Period, VK_OEM_PERIOD},
        {Qt::Key_Minus, VK_OEM_MINUS}, {Qt::Key_Equal, VK_OEM_PLUS}, {Qt::Key_Pause, VK_PAUSE}};
    return keys.value(key);
}
// The new key is taken before the old one is given up.
bool take(const QString &keys) {
    const auto combination = QKeySequence(keys, QKeySequence::PortableText)[0];
    const auto modifiers = combination.keyboardModifiers();
    UINT flags = MOD_NOREPEAT;
    if (modifiers & Qt::ControlModifier) flags |= MOD_CONTROL;
    if (modifiers & Qt::AltModifier) flags |= MOD_ALT;
    if (modifiers & Qt::ShiftModifier) flags |= MOD_SHIFT;
    if (modifiers & Qt::MetaModifier) flags |= MOD_WIN;
    const auto key = virtualKey(combination.key());
    const int id = toggleId == 1 ? 2 : 1;
    if (!key || !RegisterHotKey(nullptr, id, flags, key)) return false;
    if (held) UnregisterHotKey(nullptr, toggleId);
    toggleId = id;
    held = true;
    return true;
}
class Hotkey : public QObject, public QAbstractNativeEventFilter {
public:
    Hotkey(QObject *parent, std::function<void()> toggle) : QObject(parent), m_toggle(std::move(toggle)) {
        qApp->installNativeEventFilter(this);
    }
    ~Hotkey() override { UnregisterHotKey(nullptr, toggleId); }
    bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override {
        const auto *msg = static_cast<MSG *>(message);
        if (msg->message != WM_HOTKEY || msg->wParam != toggleId) return false;
        m_toggle();
        return true;
    }
private:
    std::function<void()> m_toggle;
};
// Closing the last handle, also by a crash, ends every process in the job.
HANDLE job() {
    static const HANDLE handle = [] {
        HANDLE h = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(h, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        return h;
    }();
    return handle;
}
}

namespace desktop {
bool kde() { return false; }
bool wlClipboard() { return false; }
void beforeApplication() {}
void onTerminate(QObject *, std::function<void()>) {}
void bindChild(QProcess &child) {
    QObject::connect(&child, &QProcess::started, &child, [&child] {
        HANDLE process = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(child.processId()));
        if (!process || !AssignProcessToJobObject(job(), process)) runtimeEvent("backend.unbound");
        if (process) CloseHandle(process);
    });
}
bool paste() {
    INPUT keys[4] = {};
    const WORD codes[4] = {VK_CONTROL, 'V', 'V', VK_CONTROL};
    for (int i = 0; i < 4; ++i) {
        keys[i].type = INPUT_KEYBOARD;
        keys[i].ki.wVk = codes[i];
        if (i > 1) keys[i].ki.dwFlags = KEYEVENTF_KEYUP;
    }
    return SendInput(4, keys, sizeof(INPUT)) == 4;
}
bool globalShortcut(QObject *context, std::function<void()> toggle) {
    hotkey = new Hotkey(context, std::move(toggle));
    if (held || take(shortcutSetting())) return true;
    runtimeEvent("shortcut.taken");
    return false;
}
Shortcut shortcut() {
    return {shortcutSetting(), true, hotkey && !held
        ? QString("Another program holds this shortcut: choose a different one.") : QString()};
}
bool setShortcut(const QString &keys, QString *error) {
    if (!virtualKey(QKeySequence(keys, QKeySequence::PortableText)[0].key())) {
        *error = "That key cannot be used.";
        return false;
    }
    const auto before = shortcutSetting();
    if (keys == before && held) return true;
    if (hotkey && !take(keys)) { *error = "Another program already uses that shortcut."; return false; }
    if (!setShortcutSetting(keys)) { *error = "Cannot save the setting."; return false; }
    return true;
}
void openShortcutSettings() {}
bool holdsShortcut() { return true; }
void releaseShortcut() {}
void reclaimShortcut() {}
QString pasteNote() { return {}; }
void bindTree(QProcess &child) {
    // A job of its own, so that stopTree() reaches what the child starts.
    QObject::connect(&child, &QProcess::started, &child, [&child] {
        HANDLE group = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(group, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        HANDLE process = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(child.processId()));
        if (!process || !AssignProcessToJobObject(group, process)) runtimeEvent("install.unbound");
        if (process) CloseHandle(process);
        child.setProperty("job", qulonglong(group));
    });
    QObject::connect(&child, &QProcess::finished, &child, [&child] {
        const auto group = reinterpret_cast<HANDLE>(child.property("job").toULongLong());
        if (group) { CloseHandle(group); child.setProperty("job", 0); }
    });
}
void stopTree(QProcess &child) {
    const auto group = reinterpret_cast<HANDLE>(child.property("job").toULongLong());
    if (group) { TerminateJobObject(group, 1); CloseHandle(group); child.setProperty("job", 0); }
    else child.kill();
    child.waitForFinished(2000);
}
void platformNotch(QQuickWindow *window) { window->setFlags(window->flags() | Qt::Tool); }  // no taskbar entry
void inputRegion(QQuickWindow *window, const QRect &rect) {
    window->setMask(rect.isEmpty() ? QRegion(-1, -1, 1, 1) : QRegion(rect));
}
}
