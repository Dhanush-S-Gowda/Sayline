#include "desktop_x11.h"
#include "runtime.h"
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
bool grabToggle(QObject *context, std::function<void()> toggle) {
    auto *d = display();
    if (!d) return false;
    const auto key = XKeysymToKeycode(d, XK_space);
    const auto previous = XSetErrorHandler(noteRefusal);
    refused = false;
    // Caps Lock and Num Lock count as modifiers: take every combination.
    for (unsigned locks : {0u, unsigned(LockMask), unsigned(Mod2Mask), unsigned(LockMask | Mod2Mask)})
        XGrabKey(d, key, ControlMask | locks, DefaultRootWindow(d), False, GrabModeAsync, GrabModeAsync);
    XSync(d, False);
    XSetErrorHandler(previous);
    if (refused) { runtimeEvent("shortcut.taken"); return false; }
    auto *notifier = new QSocketNotifier(ConnectionNumber(d), QSocketNotifier::Read, context);
    QObject::connect(notifier, &QSocketNotifier::activated, context, [d, toggle] {
        static Time released = 0;
        while (XPending(d)) {
            XEvent event;
            XNextEvent(d, &event);
            if (event.type == KeyRelease) released = event.xkey.time;
            // A held key repeats as release and press at the same moment.
            else if (event.type == KeyPress && event.xkey.time != released) toggle();
        }
    });
    XFlush(d);
    return true;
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
bool grabToggle(QObject *, std::function<void()>) { return false; }
void inputShape(WId, const QRect &) {}
#endif
}
