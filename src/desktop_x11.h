#pragma once
#include <QRect>
#include <qwindowdefs.h>
#include <functional>
class QObject;

namespace x11 {
bool grabToggle(QObject *context, std::function<void()> toggle);  // Ctrl+Space
void inputShape(WId window, const QRect &rect);
}
