#include "desktop.h"
#include "runtime.h"
#include <QGuiApplication>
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
// Option+Space: Ctrl+Space switches the input source on macOS.
bool globalShortcut(QObject *, std::function<void()> toggle) {
    pressed = std::move(toggle);
    const EventTypeSpec type{kEventClassKeyboard, kEventHotKeyPressed};
    InstallApplicationEventHandler(&hotKey, 1, &type, nullptr, nullptr);
    EventHotKeyRef reference = nullptr;
    if (RegisterEventHotKey(kVK_Space, optionKey, EventHotKeyID{'Sayl', 1}, GetApplicationEventTarget(), 0, &reference) != noErr) {
        runtimeEvent("shortcut.taken");
        return false;
    }
    return true;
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
