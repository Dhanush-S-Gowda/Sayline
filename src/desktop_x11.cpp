#include "desktop_x11.h"
#include "runtime.h"
#include <QPointer>
#include <QSocketNotifier>
// Last: these define None, Bool and Status.
#ifdef SAYLINE_X11
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/shape.h>
#endif

namespace x11 {
#ifdef SAYLINE_X11
namespace {
bool refused = false;
int noteRefusal(Display *, XErrorEvent *) { refused = true; return 0; }
// A connection of our own, so Qt's is left alone.
Display *display() {
    static Display *d = XOpenDisplay(nullptr);
    return d;
}
}
namespace {
KeyCode grabbedKey = 0;
unsigned grabbedModifiers = 0;
QPointer<QSocketNotifier> listener;
std::function<void()> pressed;
// Caps Lock and Num Lock count as modifiers: take every combination.
constexpr unsigned lockStates[] = {0u, unsigned(LockMask), unsigned(Mod2Mask), unsigned(LockMask | Mod2Mask)};
void ungrab(Display *d, KeyCode key, unsigned modifiers) {
    for (unsigned locks : lockStates) XUngrabKey(d, key, modifiers | locks, DefaultRootWindow(d));
}
}
bool grabToggle(QObject *context, std::function<void()> toggle, const char *name, unsigned modifiers) {
    auto *d = display();
    if (!d) return false;
    pressed = std::move(toggle);
    if (!listener) {
        listener = new QSocketNotifier(ConnectionNumber(d), QSocketNotifier::Read, context);
        QObject::connect(listener.data(), &QSocketNotifier::activated, context, [d] {
            static Time released = 0;
            while (XPending(d)) {
                XEvent event;
                XNextEvent(d, &event);
                if (event.type == KeyRelease) released = event.xkey.time;
                // A held key repeats as release and press at the same moment.
                else if (event.type == KeyPress && event.xkey.time != released && pressed) pressed();
            }
        });
    }
    const auto key = XKeysymToKeycode(d, XStringToKeysym(name));
    if (!key) return false;
    if (key == grabbedKey && modifiers == grabbedModifiers) return true;
    const auto previous = XSetErrorHandler(noteRefusal);
    refused = false;
    for (unsigned locks : lockStates)
        XGrabKey(d, key, modifiers | locks, DefaultRootWindow(d), False, GrabModeAsync, GrabModeAsync);
    XSync(d, False);
    if (refused) ungrab(d, key, modifiers);
    else if (grabbedKey) ungrab(d, grabbedKey, grabbedModifiers);
    XSync(d, False);
    XSetErrorHandler(previous);
    if (refused) { runtimeEvent("shortcut.taken"); return false; }
    grabbedKey = key; grabbedModifiers = modifiers;
    return true;
}
void releaseToggle() {
    auto *d = display();
    if (!d || !grabbedKey) return;
    ungrab(d, grabbedKey, grabbedModifiers);
    XFlush(d);
    grabbedKey = 0;
}
void inputShape(WId window, const QRect &rect) {
    auto *d = display();
    if (!d) return;
    XRectangle area{short(rect.x()), short(rect.y()), static_cast<unsigned short>(rect.width()),
                    static_cast<unsigned short>(rect.height())};
    XShapeCombineRectangles(d, window, ShapeInput, 0, 0, &area, rect.isEmpty() ? 0 : 1, ShapeSet, Unsorted);
    XFlush(d);
}
#else
bool grabToggle(QObject *, std::function<void()>, const char *, unsigned) { return false; }
void releaseToggle() {}
void inputShape(WId, const QRect &) {}
#endif
}
