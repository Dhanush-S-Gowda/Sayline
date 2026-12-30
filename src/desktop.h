#pragma once
// What differs between desktops and systems.
#include <QString>
#include <functional>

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
// The shortcut as Qt portable text ("Ctrl+Space"); `note` says why it is fixed here.
struct Shortcut { QString keys; bool editable = false; QString note; };
Shortcut shortcut();
bool setShortcut(const QString &keys, QString *error);  // one key with a modifier
void openShortcutSettings();
bool holdsShortcut();    // the app itself takes the key, not the desktop
void releaseShortcut();  // while the desktop's own shortcut is being installed
void reclaimShortcut();
QString pasteNote();     // why the text is only copied; empty when it is pasted
void bindTree(QProcess &child);  // before start: stopTree() also ends what it starts
void stopTree(QProcess &child);
QString keysymName(int key);     // X11's name of a Qt::Key; empty: not usable
void setupNotch(QQuickWindow *window);  // placement and click-through

// Parts of setupNotch and globalShortcut.
void platformNotch(QQuickWindow *window);
void inputRegion(QQuickWindow *window, const QRect &rect);  // empty: nothing takes clicks
}
