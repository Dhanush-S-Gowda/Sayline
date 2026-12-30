#include "desktop.h"
#include "runtime.h"
#include <QGuiApplication>
#include <QHash>
#include <QKeySequence>
#include <QProcess>
#include <QQuickWindow>
#include <QSocketNotifier>
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#import <Carbon/Carbon.h>
#include <csignal>
#include <unistd.h>

namespace {
int signalPipe[2] = {-1, -1};
void onSignal(int) { const char byte = 1; (void)!write(signalPipe[1], &byte, 1); }
std::function<void()> pressed;
OSStatus hotKey(EventHandlerCallRef, EventRef, void *) { if (pressed) pressed(); return noErr; }
EventHotKeyRef held = nullptr;
bool listening = false;
int virtualKey(int key) {  // macOS numbers its keys by their place, not their letter
    static const QHash<int, int> keys{
        {Qt::Key_A, kVK_ANSI_A}, {Qt::Key_B, kVK_ANSI_B}, {Qt::Key_C, kVK_ANSI_C}, {Qt::Key_D, kVK_ANSI_D},
        {Qt::Key_E, kVK_ANSI_E}, {Qt::Key_F, kVK_ANSI_F}, {Qt::Key_G, kVK_ANSI_G}, {Qt::Key_H, kVK_ANSI_H},
        {Qt::Key_I, kVK_ANSI_I}, {Qt::Key_J, kVK_ANSI_J}, {Qt::Key_K, kVK_ANSI_K}, {Qt::Key_L, kVK_ANSI_L},
        {Qt::Key_M, kVK_ANSI_M}, {Qt::Key_N, kVK_ANSI_N}, {Qt::Key_O, kVK_ANSI_O}, {Qt::Key_P, kVK_ANSI_P},
        {Qt::Key_Q, kVK_ANSI_Q}, {Qt::Key_R, kVK_ANSI_R}, {Qt::Key_S, kVK_ANSI_S}, {Qt::Key_T, kVK_ANSI_T},
        {Qt::Key_U, kVK_ANSI_U}, {Qt::Key_V, kVK_ANSI_V}, {Qt::Key_W, kVK_ANSI_W}, {Qt::Key_X, kVK_ANSI_X},
        {Qt::Key_Y, kVK_ANSI_Y}, {Qt::Key_Z, kVK_ANSI_Z}, {Qt::Key_0, kVK_ANSI_0}, {Qt::Key_1, kVK_ANSI_1},
        {Qt::Key_2, kVK_ANSI_2}, {Qt::Key_3, kVK_ANSI_3}, {Qt::Key_4, kVK_ANSI_4}, {Qt::Key_5, kVK_ANSI_5},
        {Qt::Key_6, kVK_ANSI_6}, {Qt::Key_7, kVK_ANSI_7}, {Qt::Key_8, kVK_ANSI_8}, {Qt::Key_9, kVK_ANSI_9},
        {Qt::Key_F1, kVK_F1}, {Qt::Key_F2, kVK_F2}, {Qt::Key_F3, kVK_F3}, {Qt::Key_F4, kVK_F4},
        {Qt::Key_F5, kVK_F5}, {Qt::Key_F6, kVK_F6}, {Qt::Key_F7, kVK_F7}, {Qt::Key_F8, kVK_F8},
        {Qt::Key_F9, kVK_F9}, {Qt::Key_F10, kVK_F10}, {Qt::Key_F11, kVK_F11}, {Qt::Key_F12, kVK_F12},
        {Qt::Key_Space, kVK_Space}, {Qt::Key_Return, kVK_Return}, {Qt::Key_Tab, kVK_Tab}};
    return keys.value(key, -1);
}
// The new key is taken before the old one is given up. Qt's Ctrl is Command here.
bool take(const QString &keys) {
    const auto combination = QKeySequence(keys, QKeySequence::PortableText)[0];
    const auto modifiers = combination.keyboardModifiers();
    UInt32 flags = 0;
    if (modifiers & Qt::ControlModifier) flags |= cmdKey;
    if (modifiers & Qt::AltModifier) flags |= optionKey;
    if (modifiers & Qt::ShiftModifier) flags |= shiftKey;
    if (modifiers & Qt::MetaModifier) flags |= controlKey;
    const int key = virtualKey(combination.key());
    EventHotKeyRef reference = nullptr;
    static UInt32 serial = 0;
    if (key < 0 || RegisterEventHotKey(UInt32(key), flags, EventHotKeyID{'Sayl', ++serial},
                                       GetApplicationEventTarget(), 0, &reference) != noErr) return false;
    if (held) UnregisterEventHotKey(held);
    held = reference;
    return true;
}
}

namespace desktop {
bool kde() { return false; }
bool wlClipboard() { return false; }
void beforeApplication() {
    if (pipe(signalPipe) != 0) return;
    std::signal(SIGTERM, onSignal);
    std::signal(SIGINT, onSignal);
}
void onTerminate(QObject *context, std::function<void()> quit) {
    if (signalPipe[0] < 0) return;
    auto *notifier = new QSocketNotifier(signalPipe[0], QSocketNotifier::Read, context);
    QObject::connect(notifier, &QSocketNotifier::activated, context, [quit] {
        char byte;
        if (read(signalPipe[0], &byte, 1) == 1) quit();
    });
}
void bindChild(QProcess &) {}  // macOS has no such tie; the app ends it on every normal exit
// Cmd+V, only if the user has already allowed it under Accessibility.
bool paste() {
    if (!AXIsProcessTrusted()) return false;
    bool sent = true;
    for (bool down : {true, false}) {
        CGEventRef event = CGEventCreateKeyboardEvent(nullptr, kVK_ANSI_V, down);
        if (!event) { sent = false; continue; }
        CGEventSetFlags(event, kCGEventFlagMaskCommand);
        CGEventPost(kCGHIDEventTap, event);
        CFRelease(event);
    }
    return sent;
}
// Option+Space by default: Ctrl+Space switches the input source on macOS.
bool globalShortcut(QObject *, std::function<void()> toggle) {
    pressed = std::move(toggle);
    const EventTypeSpec type{kEventClassKeyboard, kEventHotKeyPressed};
    InstallApplicationEventHandler(&hotKey, 1, &type, nullptr, nullptr);
    listening = true;
    if (held || take(shortcutSetting())) return true;
    runtimeEvent("shortcut.taken");
    return false;
}
Shortcut shortcut() {
    return {shortcutSetting(), true, listening && !held
        ? QString("Another program holds this shortcut: choose a different one.") : QString()};
}
bool setShortcut(const QString &keys, QString *error) {
    if (virtualKey(QKeySequence(keys, QKeySequence::PortableText)[0].key()) < 0) {
        *error = "That key cannot be used.";
        return false;
    }
    if (keys == shortcutSetting() && held) return true;
    if (listening && !take(keys)) { *error = "Another program already uses that shortcut."; return false; }
    if (!setShortcutSetting(keys)) { *error = "Cannot save the setting."; return false; }
    return true;
}
void openShortcutSettings() {
    [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.keyboard"]];
}
bool holdsShortcut() { return true; }
void releaseShortcut() {}
void reclaimShortcut() {}
QString pasteNote() {
    return AXIsProcessTrusted() ? QString()
        : QString("Allow Sayline under Privacy & Security, Accessibility, to paste by itself. Until then it copies.");
}
void bindTree(QProcess &child) { child.setChildProcessModifier([] { setpgid(0, 0); }); }
void stopTree(QProcess &child) {
    const auto pid = pid_t(child.processId());
    if (pid <= 0) return;
    kill(-pid, SIGTERM);
    if (!child.waitForFinished(2000)) { kill(-pid, SIGKILL); child.waitForFinished(1000); }
}
// A panel that takes clicks without bringing the app forward, on every space.
void platformNotch(QQuickWindow *window) {
    window->setFlags(window->flags() | Qt::Tool);
    window->setProperty("_q_macAlwaysShowToolWindow", true);
    if (QGuiApplication::platformName() != "cocoa") return;  // offscreen: no NSView
    NSView *view = (__bridge NSView *)reinterpret_cast<void *>(window->winId());
    NSWindow *panel = view.window;
    panel.styleMask |= NSWindowStyleMaskNonactivatingPanel;
    panel.hidesOnDeactivate = NO;
    panel.level = NSStatusWindowLevel;
    panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
}
void inputRegion(QQuickWindow *window, const QRect &rect) {
    window->setMask(rect.isEmpty() ? QRegion(-1, -1, 1, 1) : QRegion(rect));
}
}
