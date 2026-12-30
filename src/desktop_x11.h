#pragma once
#include <QRect>
#include <qwindowdefs.h>
#include <functional>
class QObject;

namespace x11 {
// The key is X11's name for it. A second call replaces the key; false: taken, the old one stays.
bool grabToggle(QObject *context, std::function<void()> toggle, const char *key, unsigned modifiers);
void releaseToggle();
enum Modifier : unsigned { Shift = 1, Control = 4, Alt = 8, Super = 64 };  // as in X.h
void inputShape(WId window, const QRect &rect);
}
