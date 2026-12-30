#pragma once
// What differs between desktops and systems.
#include <QString>
#include <functional>

#ifdef Q_OS_LINUX
#include <QDBusContext>
using BusContext = QDBusContext;
#else
struct BusContext { bool calledFromDBus() const { return false; } };
#endif

class QObject;
class QProcess;
class QQuickWindow;
class QRect;

namespace desktop {
bool kde();          // Plasma on Wayland: KWin bridge, wl-copy, ydotool
bool wlClipboard();  // wl-copy and wl-paste carry the text; else Qt's clipboard
void beforeApplication();
void onTerminate(QObject *context, std::function<void()> quit);
void bindChild(QProcess &child);  // it ends when the app does
QString speechServer();           // empty: not installed
bool paste();                     // the system's own paste keys; false: only copied
QString copiedStatus();
bool globalShortcut(QObject *context, std::function<void()> toggle);
void setupNotch(QQuickWindow *window);  // placement and click-through

// Parts of setupNotch and globalShortcut.
void platformNotch(QQuickWindow *window);
void inputRegion(QQuickWindow *window, const QRect &rect);  // empty: nothing takes clicks
}
