#include "desktop.h"
#include <QDir>
#include <QGuiApplication>
#include <QHash>
#include <QMetaProperty>
#include <QQuickWindow>
#include <QStandardPaths>

namespace desktop {
QString speechServer() {
    const QString name = "nemo-speech";
    const auto found = QStandardPaths::findExecutable(name);
    if (!found.isEmpty()) return found;
    // Where its installer puts it; a graphical start may not have that in PATH.
    QStringList usual{QDir::homePath() + "/.local/bin"};
    const auto local = qEnvironmentVariable("LOCALAPPDATA");
    if (!local.isEmpty()) usual << local + "/Programs/NeMoSpeech/bin";
    return QStandardPaths::findExecutable(name, usual);
}
QString keysymName(int key) {
    if (key >= Qt::Key_A && key <= Qt::Key_Z) return QString(QChar('a' + key - Qt::Key_A));
    if (key >= Qt::Key_0 && key <= Qt::Key_9) return QString(QChar('0' + key - Qt::Key_0));
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) return "F" + QString::number(key - Qt::Key_F1 + 1);
    static const QHash<int, QString> names{
        {Qt::Key_Space, "space"}, {Qt::Key_Return, "Return"}, {Qt::Key_Tab, "Tab"},
        {Qt::Key_Insert, "Insert"}, {Qt::Key_Delete, "Delete"}, {Qt::Key_Backspace, "BackSpace"},
        {Qt::Key_Home, "Home"}, {Qt::Key_End, "End"}, {Qt::Key_PageUp, "Page_Up"}, {Qt::Key_PageDown, "Page_Down"},
        {Qt::Key_Left, "Left"}, {Qt::Key_Right, "Right"}, {Qt::Key_Up, "Up"}, {Qt::Key_Down, "Down"},
        {Qt::Key_Comma, "comma"}, {Qt::Key_Period, "period"}, {Qt::Key_Slash, "slash"},
        {Qt::Key_Semicolon, "semicolon"}, {Qt::Key_Apostrophe, "apostrophe"}, {Qt::Key_Minus, "minus"},
        {Qt::Key_Equal, "equal"}, {Qt::Key_BracketLeft, "bracketleft"}, {Qt::Key_BracketRight, "bracketright"},
        {Qt::Key_Backslash, "backslash"}, {Qt::Key_QuoteLeft, "grave"}, {Qt::Key_Pause, "Pause"},
        {Qt::Key_Print, "Print"}};
    return names.value(key);
}
QString copiedStatus() {
#ifdef Q_OS_MACOS
    return "Copied, press Cmd+V";
#else
    return "Copied, press Ctrl+V";
#endif
}

namespace {
// The surface is larger than what is drawn: only root.inputRect takes clicks.
class InputMask : public QObject {
    Q_OBJECT
public:
    explicit InputMask(QQuickWindow *window) : QObject(window), m_window(window) {
        const int index = window->metaObject()->indexOfProperty("inputRect");
        if (index < 0 || QGuiApplication::platformName() == "offscreen") return;
        const auto property = window->metaObject()->property(index);
        connect(window, property.notifySignal(), this, metaObject()->method(metaObject()->indexOfSlot("apply()")));
        connect(window, &QWindow::visibleChanged, this, &InputMask::apply);
        apply();
    }
public slots:
    void apply() {
        inputRegion(m_window, m_window->property("inputRect").toRectF().toAlignedRect());
    }
private:
    QQuickWindow *m_window;
};
}

void setupNotch(QQuickWindow *window) {
    // Qt's xdg-shell mapping disables keyboard focus for this flag.
    window->setFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
    platformNotch(window);
    // KWin's script places it; elsewhere the window does: top of the screen under the pointer.
    const auto place = [window] {
        auto *screen = kde() ? nullptr : QGuiApplication::screenAt(QCursor::pos());
        if (!screen) screen = QGuiApplication::primaryScreen();
        if (!screen) return;
        const auto area = screen->availableGeometry();
        window->setScreen(screen);
        window->setPosition(area.x() + (area.width() - window->width()) / 2, area.y());
    };
    place();
    if (!kde()) QObject::connect(window, &QWindow::visibleChanged, window, [place](bool visible) { if (visible) place(); });
    new InputMask(window);
}
}

#include "desktop.moc"
