#include "desktop.h"
#include "runtime.h"
#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QProcess>
#include <QQuickWindow>
#include <windows.h>

namespace {
constexpr int toggleId = 1;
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
    if (!RegisterHotKey(nullptr, toggleId, MOD_CONTROL | MOD_NOREPEAT, VK_SPACE)) {
        runtimeEvent("shortcut.taken");
        return false;
    }
    new Hotkey(context, std::move(toggle));
    return true;
}
void platformNotch(QQuickWindow *window) { window->setFlags(window->flags() | Qt::Tool); }  // no taskbar entry
void inputRegion(QQuickWindow *window, const QRect &rect) {
    window->setMask(rect.isEmpty() ? QRegion(-1, -1, 1, 1) : QRegion(rect));
}
}
