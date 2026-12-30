// qml/Main.qml against docs/NOTCH_SPEC.md ("What the user sees", "Window"),
// offscreen with a fake `dictation`. The screen size comes from the platform, so
// the same tests run on two screen heights (see CMakeLists.txt).
#include <QtTest>
#include <QAccessible>
#include <QDesktopServices>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlNetworkAccessManagerFactory>
#include <QNetworkAccessManager>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QScreen>
#include <QTextDocumentFragment>
#include "common/sandbox.h"
#include "wordlist.h"

// --- nothing may be loaded because of transcript text -------------------
static QStringList g_loads;
static QStringList g_warnings;
class NoNetwork : public QNetworkAccessManager {
    using QNetworkAccessManager::QNetworkAccessManager;
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request, QIODevice *data) override {
        g_loads << request.url().toString();
        QNetworkRequest nowhere(QUrl("data:,"));
        return QNetworkAccessManager::createRequest(op, nowhere, data);
    }
};
struct NoNetworkFactory : QQmlNetworkAccessManagerFactory {
    QNetworkAccessManager *create(QObject *parent) override { return new NoNetwork(parent); }
};
struct SpyImages : QQuickImageProvider {
    SpyImages() : QQuickImageProvider(Image) {}
    QImage requestImage(const QString &id, QSize *, const QSize &) override {
        g_loads << "image://leak/" + id;
        return QImage(1, 1, QImage::Format_ARGB32);
    }
};

class Model : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString stage READ stage NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString heard READ heard NOTIFY changed)
    Q_PROPERTY(QString formatted READ formatted NOTIFY changed)
    Q_PROPERTY(QString pending READ pending NOTIFY changed)
    Q_PROPERTY(double level READ level NOTIFY changed)
    Q_PROPERTY(int elapsed READ elapsed NOTIFY changed)
public:
    QString stage() const { ++reads; return s; }
    QString status() const { ++reads; return st; }
    QString heard() const { ++reads; return h; }
    QString formatted() const { ++reads; return f; }
    QString pending() const { ++reads; return p; }
    double level() const { ++reads; return 0.3; }
    int elapsed() const { ++reads; return 3; }
    Q_INVOKABLE void Toggle() { ++toggles; }
    Q_INVOKABLE void EditWords() { ++edits; }
    int edits = 0;
    void set(const QString &stage_, const QString &formatted_ = {}, const QString &pending_ = {}, const QString &status_ = {}) {
        s = stage_; f = formatted_; p = pending_; h = formatted_ + ' ' + pending_; st = status_;
        emit changed();
    }
    mutable int reads = 0;
    int toggles = 0;
    QString s = "hidden", st, h, f, p;
signals:
    void changed();
};

// `n` numbered lines, each short enough never to wrap.
static QString lines(int n) {
    QStringList out;
    for (int i = 1; i <= n; ++i) out << QString("line %1 of the dictation").arg(i);
    return out.join('\n');
}

// Would the user see this item at all?
static bool shown(const QQuickItem *item) {
    if (!item || !item->isVisible() || item->width() <= 0 || item->height() <= 0) return false;
    double opacity = 1;
    QRectF area = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
    for (const QQuickItem *i = item; i; i = i->parentItem()) {
        opacity *= i->opacity();
        if (i != item && i->clip()) area &= i->mapRectToScene(QRectF(0, 0, i->width(), i->height()));
    }
    return opacity > 0.05 && area.width() > 0.5 && area.height() > 0.5;
}

struct Window {
    Model model;
    std::unique_ptr<QQmlApplicationEngine> engine;
    NoNetworkFactory factory;
    QQuickWindow *window = nullptr;
    QQuickItem *shape = nullptr, *view = nullptr, *text = nullptr, *bar = nullptr, *stop = nullptr;
    QSize surface;
    QPoint position;
    bool surfaceChanged = false;
    double tallest = 0;
    QList<double> heights;  // every height the shape ever had, in order

    explicit Window(bool preview = false) {
        engine = std::make_unique<QQmlApplicationEngine>();
        engine->setNetworkAccessManagerFactory(&factory);
        engine->addImageProvider("leak", new SpyImages);
        QObject::connect(engine.get(), &QQmlEngine::warnings, engine.get(), [](const QList<QQmlError> &w) {
            for (const auto &e : w) g_warnings << e.toString();
        });
        engine->rootContext()->setContextProperty("dictation", &model);
        engine->rootContext()->setContextProperty("previewMode", preview);
        engine->load(QUrl::fromLocalFile(SAYLINE_SOURCE_DIR "/qml/Main.qml"));
        if (engine->rootObjects().isEmpty()) return;
        window = qobject_cast<QQuickWindow *>(engine->rootObjects().first());
        if (!window) return;
        shape = find("notchShape"); view = find("transcriptView"); text = find("finalText");
        bar = find("scrollBar"); stop = find("stopButton");
        QTest::qWait(20);
        surface = window->size();
        position = window->position();
        const auto resized = [this] { if (window->size() != surface) surfaceChanged = true; };
        const auto moved = [this] { if (window->isVisible() && window->position() != position) surfaceChanged = true; };
        QObject::connect(window, &QWindow::widthChanged, window, resized);
        QObject::connect(window, &QWindow::heightChanged, window, resized);
        QObject::connect(window, &QWindow::xChanged, window, moved);
        QObject::connect(window, &QWindow::yChanged, window, moved);
        if (shape) QObject::connect(shape, &QQuickItem::heightChanged, window, [this] {
            heights << shape->height();
            tallest = std::max(tallest, shape->height());
        });
    }
    ~Window() { engine.reset(); }
    QQuickItem *find(const char *name) const {
        std::function<QQuickItem *(QQuickItem *)> walk = [&](QQuickItem *item) -> QQuickItem * {
            if (item->objectName() == name) return item;
            for (auto *child : item->childItems()) if (auto *found = walk(child)) return found;
            return nullptr;
        };
        return walk(window->contentItem());
    }
    bool complete() const { return window && shape && view && text && bar && stop; }
    QString viewName() const { return window->property("view").toString(); }
    QRectF inputRect() const { return window->property("inputRect").toRectF(); }
    int maximum() const { return window->property("maximumShapeHeight").toInt(); }
    static QRectF rect(QQuickItem *i) { return i->mapRectToScene(QRectF(0, 0, i->width(), i->height())); }
    QRectF shapeRect() const { return rect(shape); }
    double contentY() const { return view->property("contentY").toDouble(); }
    double contentHeight() const { return view->property("contentHeight").toDouble(); }
    double bottomGap() const { return contentHeight() - contentY() - view->height(); }  // hidden below
    bool barShown() const { return bar->isVisible() && bar->opacity() > 0.05; }
    bool overflowing() const { return contentHeight() > view->height() + 0.5; }
    // Wait until nothing on screen has moved for a while.
    bool settle(int quiet = 450, int limit = 7000) const {
        QElapsedTimer total, still;
        total.start(); still.start();
        QList<double> last;
        while (total.elapsed() < limit) {
            QTest::qWait(16);
            const QList<double> now{shape->width(), shape->height(), contentY(), view->height(), double(window->isVisible())};
            if (now != last) { last = now; still.restart(); }
            else if (still.elapsed() >= quiet) return true;
        }
        return false;
    }
    void listen(const QString &formatted, const QString &pending = {}) { model.set("listening", formatted, pending); }
    void wheel(int angle) {
        const auto at = rect(view).center();
        QWheelEvent e(at, window->mapToGlobal(at), QPoint(), QPoint(0, angle), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &e);
        QTest::qWait(20);
    }
};

// qml/WordsWindow.qml over a real WordList on a file in the box.
struct Words {
    QString path = Sandbox::instance().path("words-window.txt");
    std::unique_ptr<WordList> list;
    std::unique_ptr<QQmlApplicationEngine> engine;
    QQuickWindow *window = nullptr;

    explicit Words(const QByteArray &data = "# mine\nSayline\nsaline = Sayline\n") {
        Sandbox::instance().write("words-window.txt", data);
        list = std::make_unique<WordList>(path);
        engine = std::make_unique<QQmlApplicationEngine>();
        QObject::connect(engine.get(), &QQmlEngine::warnings, engine.get(), [](const QList<QQmlError> &w) {
            for (const auto &e : w) g_warnings << e.toString();
        });
        engine->rootContext()->setContextProperty("words", list.get());
        engine->load(QUrl::fromLocalFile(SAYLINE_SOURCE_DIR "/qml/WordsWindow.qml"));
        if (!engine->rootObjects().isEmpty()) window = qobject_cast<QQuickWindow *>(engine->rootObjects().first());
    }
    ~Words() { engine.reset(); }
    bool open() {
        if (!window || !QMetaObject::invokeMethod(window, "open")) return false;
        return QTest::qWaitForWindowActive(window);
    }
    QList<QQuickItem *> all(const QString &name) const {
        QList<QQuickItem *> out;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
            if (item->objectName() == name && item->isVisible()) out << item;
            for (auto *child : item->childItems()) walk(child);
        };
        walk(window->contentItem());
        std::sort(out.begin(), out.end(), [](QQuickItem *a, QQuickItem *b) {
            return a->mapToScene({}).y() < b->mapToScene({}).y();
        });
        return out;
    }
    QQuickItem *find(const char *name) const { return all(name).value(0); }
    QString textOf(const char *name) const { return find(name) ? find(name)->property("text").toString() : QString(); }
    void click(QQuickItem *item) const {
        QTest::qWait(30);  // rows are laid out on the next frame
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          item->mapToScene({item->width() / 2, item->height() / 2}).toPoint());
        QTest::qWait(30);
    }
    void key(Qt::Key key, Qt::KeyboardModifiers modifiers = {}) const { QTest::keyClick(window, key, modifiers); }
    void type(const QString &text) const { for (const QChar c : text) QTest::keyClick(window, c.toLatin1()); }
    bool focused(const char *name) const { return find(name) && window->activeFocusItem() == find(name); }
    QByteArray file() const { return Sandbox::instance().read("words-window.txt"); }
};

// qml/SetupWindow.qml over a fake `setup`.
class FakeSetup : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList items MEMBER items NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool complete READ complete NOTIFY changed)
    Q_PROPERTY(bool busy MEMBER busy NOTIFY changed)
    Q_PROPERTY(QString shortcut MEMBER shortcut NOTIFY changed)
    Q_PROPERTY(bool shortcutEditable MEMBER editable NOTIFY changed)
    Q_PROPERTY(QString shortcutNote MEMBER note NOTIFY changed)
    Q_PROPERTY(QString shortcutError MEMBER error NOTIFY changed)
    Q_PROPERTY(bool paste MEMBER paste NOTIFY changed)
    Q_PROPERTY(QString pasteNote MEMBER pasteNote NOTIFY changed)
public:
    FakeSetup() {
        add("engine", "Speech engine", "Runs the models on this computer.", "40 MB", true);
        add("speech", "Speech model", "Turns your voice into text.", "1.1 GB", true);
        add("language", "Language model", "Adds punctuation and fixes small mistakes.", "270 MB", false);
    }
    void add(const QString &id, const QString &name, const QString &purpose, const QString &size, bool required) {
        items << QVariantMap{{"id", id}, {"name", name}, {"purpose", purpose}, {"size", size},
                             {"required", required}, {"state", "missing"}, {"progress", -1.0}, {"detail", ""}};
    }
    void set(int i, const QString &state, double progress = -1, const QString &detail = {}) {
        auto item = items[i].toMap();
        item["state"] = state; item["progress"] = progress; item["detail"] = detail;
        items[i] = item;
        emit changed();
    }
    void all(const QString &state) { for (int i = 0; i < items.size(); ++i) set(i, state); }
    bool has(bool required) const {
        for (const auto &v : items) {
            const auto item = v.toMap();
            if ((!required || item["required"].toBool()) && item["state"] != "ready") return false;
        }
        return true;
    }
    bool ready() const { return has(true); }
    bool complete() const { return has(false); }
    Q_INVOKABLE void refresh() { calls << "refresh"; }
    Q_INVOKABLE void install() { calls << "install"; }
    Q_INVOKABLE void cancel() { calls << "cancel"; }
    Q_INVOKABLE void finish() { calls << "finish"; }
    Q_INVOKABLE void openShortcutSettings() { calls << "settings"; }
    Q_INVOKABLE bool setShortcut(const QString &text) {
        asked << text;
        error = refuse ? "Another app already uses " + text + "." : QString();
        if (!refuse) shortcut = text;
        emit changed();
        return !refuse;
    }
    QVariantList items;
    QStringList calls, asked;
    QString shortcut = "Ctrl+Space", note, error, pasteNote = "Sayline always copies the text to the clipboard.";
    bool busy = false, editable = true, paste = true, refuse = false;
signals:
    void changed();
};

struct SetupPage {
    FakeSetup setup;
    Model model;
    std::unique_ptr<QQmlApplicationEngine> engine;
    QQuickWindow *window = nullptr;

    SetupPage() {
        engine = std::make_unique<QQmlApplicationEngine>();
        QObject::connect(engine.get(), &QQmlEngine::warnings, engine.get(), [](const QList<QQmlError> &w) {
            for (const auto &e : w) g_warnings << e.toString();
        });
        engine->rootContext()->setContextProperty("setup", &setup);
        engine->rootContext()->setContextProperty("dictation", &model);
        engine->load(QUrl::fromLocalFile(SAYLINE_SOURCE_DIR "/qml/SetupWindow.qml"));
        if (!engine->rootObjects().isEmpty()) window = qobject_cast<QQuickWindow *>(engine->rootObjects().first());
    }
    ~SetupPage() { engine.reset(); }
    bool open() {
        if (!window || !QMetaObject::invokeMethod(window, "open")) return false;
        const bool active = QTest::qWaitForWindowActive(window);
        QTest::qWait(30);
        return active;
    }
    QList<QQuickItem *> all(const QString &name) const {
        QList<QQuickItem *> out;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
            if (item->objectName() == name && item->isVisible()) out << item;
            for (auto *child : item->childItems()) walk(child);
        };
        walk(window->contentItem());
        return out;
    }
    QQuickItem *find(const char *name) const { return all(name).value(0); }
    QString textOf(const char *name, int i = 0) const {
        const auto found = all(name);
        return i < found.size() ? found[i]->property("text").toString() : QString();
    }
    void click(const char *name) const {
        QTest::qWait(30);
        auto *item = find(name);
        QVERIFY2(item && shown(item), name);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          item->mapToScene({item->width() / 2, item->height() / 2}).toPoint());
        QTest::qWait(30);
    }
    void key(Qt::Key key, Qt::KeyboardModifiers modifiers = {}) const {
        QTest::keyClick(window, key, modifiers);
        QTest::qWait(10);
    }
    bool focused(const char *name) const { return find(name) && window->activeFocusItem() == find(name); }
    bool tabTo(const char *name) const {
        for (int i = 0; i < 12 && !focused(name); ++i) key(Qt::Key_Tab);
        return focused(name);
    }
    bool recording() const { return window->property("recording").toBool(); }
};

// Nothing real is ever opened.
class Opener : public QObject {
    Q_OBJECT
public:
    QList<QUrl> opened;
public slots:
    void open(const QUrl &url) { opened << url; }
};
static Opener g_opener;

class WindowTest : public QObject {
    Q_OBJECT
#define OPEN(w) Window w; QVERIFY2((w).complete(), "Main.qml lacks notchShape, transcriptView, finalText, scrollBar or stopButton")
private slots:
    void init() { g_loads.clear(); g_warnings.clear(); }
    void cleanup() { QVERIFY2(g_warnings.isEmpty(), qPrintable(g_warnings.join('\n'))); }

    void staysOnTopAndNeverTakesFocus() {
        OPEN(w);
        const auto flags = w.window->flags();
        QVERIFY(flags.testFlag(Qt::WindowDoesNotAcceptFocus));
        QVERIFY(flags.testFlag(Qt::WindowStaysOnTopHint));
        QVERIFY(flags.testFlag(Qt::FramelessWindowHint));
        QCOMPARE(w.window->color().alpha(), 0);
        QCOMPARE(w.stop->property("focusPolicy").toInt(), int(Qt::NoFocus));
    }
    void namedItemsExistAndRemovedOnesDoNot() {
        OPEN(w);
        for (const auto *name : {"heardText", "statusText"}) QVERIFY2(w.find(name), name);
        for (const auto *name : {"punctuationToggle", "commandHelp", "commandGuide"}) {
            QVERIFY2(!w.find(name), name);
            QVERIFY2(!w.window->findChild<QObject *>(name), name);
        }
        QVERIFY(w.window->findChildren<QQuickWindow *>().isEmpty());
    }
    void limitIsHalfTheScreenAndTheSurfaceNoTallerThanNeeded() {
        OPEN(w);
        const double screen = w.window->screen()->geometry().height();
        QVERIFY2(std::abs(w.maximum() - screen * 0.5) < 1.0,
                 qPrintable(QString("maximumShapeHeight %1 on a %2 px screen").arg(w.maximum()).arg(screen)));
        QVERIFY(w.window->height() >= w.maximum());
        // The surface may be sized for the tallest monitor, not beyond.
        double tallest = 0;
        for (auto *s : QGuiApplication::screens()) tallest = std::max(tallest, double(s->geometry().height()));
        QVERIFY2(w.window->height() <= tallest * 0.5 + 32, qPrintable(QString::number(w.window->height())));
        QVERIFY(w.window->width() <= w.window->screen()->geometry().width());
    }
    void viewFollowsTheStage() {
        OPEN(w);
        QCOMPARE(w.viewName(), QString("hidden"));
        QVERIFY(!w.window->isVisible());
        w.model.set("preparing", {}, {}, "Loading Nemotron…");
        QCOMPARE(w.viewName(), QString("notch"));
        QVERIFY(w.window->isVisible());
        QVERIFY(w.settle());
        QVERIFY(w.shape->height() >= 24 && w.shape->height() <= 60);
        w.model.set("listening");  // nothing said yet: still only the notch
        QCOMPARE(w.viewName(), QString("notch"));
        QVERIFY(w.settle());
        QVERIFY(w.shape->height() <= 60);
        w.listen({}, "first");  // undecided words open it too
        QCOMPARE(w.viewName(), QString("open"));
        w.listen("First words.");
        QCOMPARE(w.viewName(), QString("open"));
        QVERIFY(w.settle());
        QVERIFY(w.shape->height() > 70);
        const double open = w.shape->height();
        w.model.set("finishing", "First words.", {}, "Finishing…");
        QCOMPARE(w.viewName(), QString("open"));
        w.model.set("done", "First words.", {}, "Pasted");  // text remains, but the panel closes
        QCOMPARE(w.viewName(), QString("notch"));
        QVERIFY(w.settle());
        QVERIFY2(w.shape->height() <= 60 && w.shape->height() < open, qPrintable(QString::number(w.shape->height())));
        QVERIFY(w.window->isVisible());
        w.model.set("error", {}, {}, "Speech server disconnected.");
        QCOMPARE(w.viewName(), QString("notch"));
        w.model.set("preparing", "left over text", {}, "Loading…");
        QCOMPARE(w.viewName(), QString("notch"));
    }
    void closingShrinksIntoTheNotchThenHides() {
        OPEN(w);
        w.listen(lines(5)); QVERIFY(w.settle());
        const double open = w.shape->height();
        QVERIFY(open > 100);
        w.heights.clear();
        w.model.set("hidden");
        QCOMPARE(w.viewName(), QString("hidden"));
        QVERIFY2(w.window->isVisible(), "hidden before the closing animation");
        QTRY_VERIFY_WITH_TIMEOUT(!w.window->isVisible(), 5000);
        QVERIFY2(w.shape->height() <= 1, qPrintable(QString("window hid with %1 px still drawn").arg(w.shape->height())));
        QVERIFY2(w.heights.size() >= 6, "no animation");
        double previous = open;
        for (double h : w.heights) {
            QVERIFY2(h <= previous + 0.5, qPrintable(QString("grew while closing: %1 -> %2").arg(previous).arg(h)));
            // A quarter of the panel in one step would be a jump, not an animation.
            QVERIFY2(previous - h <= open * 0.4 + 4, qPrintable(QString("jump %1 -> %2").arg(previous).arg(h)));
            previous = h;
        }
    }
    void unfoldsOutOfTheNotchWithoutAJump() {
        OPEN(w);
        w.model.set("listening"); QVERIFY(w.settle());
        const double closed = w.shape->height();
        w.heights.clear();
        w.listen(lines(3)); QVERIFY(w.settle());
        const double open = w.shape->height();
        QVERIFY(open > closed + 60);
        QVERIFY2(w.heights.size() >= 6, "no animation");
        double previous = closed;
        for (double h : w.heights) {
            QVERIFY2(std::abs(h - previous) <= (open - closed) * 0.45, qPrintable(QString("jump %1 -> %2").arg(previous).arg(h)));
            previous = h;
        }
    }
    void growsSmoothlyAndOnlyDownwardsWhileTextIsAdded() {
        OPEN(w);
        w.listen(lines(1)); QVERIFY(w.settle());
        const double top = w.shapeRect().top();
        double previous = w.shape->height();
        w.heights.clear();
        for (int n = 2; n <= 30; ++n) {
            w.listen(lines(n), "and more");
            QTest::qWait(n % 3 ? 40 : 300);  // some updates arrive while still moving
            QCOMPARE(w.shapeRect().top(), top);
        }
        QVERIFY(w.settle());
        int steps = 0;
        for (double h : w.heights) {
            QVERIFY2(h >= previous - 0.5, qPrintable(QString("shrank %1 -> %2 while text was added").arg(previous).arg(h)));
            // Several lines can be queued; one rendered step never exceeds one line and a half.
            QVERIFY2(h - previous <= 34, qPrintable(QString("jump %1 -> %2").arg(previous).arg(h)));
            previous = h; ++steps;
        }
        QVERIFY2(steps > 20, "the height did not animate");
    }
    void aSingleNewLineIsAnimated() {
        OPEN(w);
        w.listen(lines(2)); QVERIFY(w.settle());
        const double before = w.shape->height();
        w.heights.clear();
        w.listen(lines(3)); QVERIFY(w.settle());
        const double added = w.shape->height() - before;
        QVERIFY2(added > 14 && added < 40, qPrintable(QString("one line added %1 px").arg(added)));
        QVERIFY2(w.heights.size() >= 4, "the new line snapped into place");
    }
    void surfaceNeverChangesDuringASession() {
        OPEN(w);
        w.model.set("preparing", {}, {}, "Loading…"); QVERIFY(w.settle());
        w.listen("A few words."); QVERIFY(w.settle());
        w.listen(lines(80)); QVERIFY(w.settle());
        w.listen("Short again."); QVERIFY(w.settle(900));
        w.model.set("finishing", lines(80), {}, "Finishing…"); QVERIFY(w.settle());
        w.model.set("done", lines(80), {}, "Copied, press Ctrl+V"); QVERIFY(w.settle());
        w.model.set("hidden");
        QTRY_VERIFY_WITH_TIMEOUT(!w.window->isVisible(), 5000);
        QVERIFY2(!w.surfaceChanged, "the surface was resized or moved");
        QCOMPARE(w.window->size(), w.surface);
    }
    void neverTallerThanTheLimit_data() {
        QTest::addColumn<int>("first");
        QTest::newRow("all at once, with the unfolding overshoot") << 200;
        QTest::newRow("just over the limit at once") << 25;
        QTest::newRow("line by line") << 1;
    }
    void neverTallerThanTheLimit() {
        QFETCH(int, first);
        OPEN(w);
        w.model.set("listening"); QVERIFY(w.settle());
        w.listen(lines(first)); QVERIFY(w.settle());
        for (int n = first + 1; n <= first + 30; ++n) { w.listen(lines(n)); QTest::qWait(30); }
        QVERIFY(w.settle());
        QVERIFY2(w.tallest <= w.maximum() + 0.01, qPrintable(QString("reached %1, limit %2").arg(w.tallest).arg(w.maximum())));
        if (first >= 25) {
            QVERIFY2(w.shape->height() >= w.maximum() - 2, qPrintable(QString::number(w.shape->height())));
            QVERIFY(w.overflowing());
        }
    }
    void everythingIsVisibleUntilTheLimit() {
        OPEN(w);
        int fitted = 0;
        for (int n = 1; n <= 60; ++n) {
            w.listen(lines(n)); QVERIFY(w.settle(250));
            if (w.shape->height() >= w.maximum() - 1 && w.overflowing()) break;
            ++fitted;
            QVERIFY2(!w.overflowing(), qPrintable(QString("%1 lines clipped before the limit").arg(n)));
            QVERIFY2(!w.barShown(), qPrintable(QString("scroll bar although %1 lines fit").arg(n)));
            QCOMPARE(w.contentY(), 0.0);
            const auto t = Window::rect(w.text), s = w.shapeRect();
            QVERIFY2(t.top() >= s.top() && t.bottom() <= s.bottom() + 0.5,
                     qPrintable(QString("line %1: text %2..%3, shape ends %4").arg(n).arg(t.top()).arg(t.bottom()).arg(s.bottom())));
        }
        // Half a screen holds many lines: the limit must not come early.
        QVERIFY2(fitted >= (w.maximum() - 120) / 26, qPrintable(QString("only %1 lines fitted").arg(fitted)));
    }
    void newestLineStaysInViewAfterTheLimit() {
        OPEN(w);
        w.listen(lines(40)); QVERIFY(w.settle());
        QVERIFY(w.overflowing());
        for (int n = 41; n <= 52; n += 1) {
            w.listen(lines(n), "newest words"); QVERIFY(w.settle(300));
            QVERIFY2(std::abs(w.bottomGap()) <= 0.5, qPrintable(QString("%1 px of the newest text is hidden").arg(w.bottomGap())));
            const auto v = Window::rect(w.view), s = w.shapeRect();
            QVERIFY(v.bottom() <= s.bottom() + 0.5 && v.top() >= s.top());
            QVERIFY(Window::rect(w.text).bottom() <= v.bottom() + 0.5);
            QVERIFY(w.barShown());
        }
    }
    void scrollBarAppearsOnlyWhenNeededInsideTheShapeWithoutReflow() {
        OPEN(w);
        w.listen(lines(3)); QVERIFY(w.settle());
        QVERIFY(!w.barShown());
        const double width = w.text->width(), viewWidth = w.view->width(), x = Window::rect(w.text).x();
        const double three = w.text->height();
        w.listen(lines(40)); QVERIFY(w.settle());
        QVERIFY(w.barShown());
        QCOMPARE(w.text->width(), width);
        QCOMPARE(w.view->width(), viewWidth);
        QCOMPARE(Window::rect(w.text).x(), x);
        const auto bar = Window::rect(w.bar), s = w.shapeRect(), t = Window::rect(w.text);
        QVERIFY2(s.contains(bar), "scroll bar outside the shape");
        QVERIFY2(bar.center().x() > s.center().x(), "scroll bar is not at the right");
        QVERIFY2(bar.left() >= t.right() - 0.5, "scroll bar covers text");
        w.listen(lines(3)); QVERIFY(w.settle(900));
        QVERIFY(!w.barShown());
        QCOMPARE(w.text->height(), three);
    }
    void wheelReachesTheFirstLineAndFollowingPausesUntilTheBottom() {
        OPEN(w);
        w.listen(lines(40)); QVERIFY(w.settle());
        const double bottom = w.contentY();
        QVERIFY(bottom > 100);
        w.wheel(120); QVERIFY(w.settle(300));
        QVERIFY2(w.contentY() < bottom - 5, "the wheel does not scroll");
        for (int i = 0; i < 60; ++i) w.wheel(120);
        QVERIFY(w.settle(300));
        QCOMPARE(w.contentY(), 0.0);
        QVERIFY(Window::rect(w.text).top() >= Window::rect(w.view).top() - 0.5);
        // New text must not drag the reader away.
        for (int n = 41; n <= 48; ++n) { w.listen(lines(n)); QTest::qWait(60); }
        QVERIFY(w.settle());
        QCOMPARE(w.contentY(), 0.0);
        QVERIFY(w.barShown());
        for (int i = 0; i < 80; ++i) w.wheel(-120);
        QVERIFY(w.settle(300));
        QVERIFY2(std::abs(w.bottomGap()) <= 0.5, "cannot scroll back to the bottom");
        w.listen(lines(55)); QVERIFY(w.settle());
        QVERIFY2(std::abs(w.bottomGap()) <= 0.5, "following did not resume at the bottom");
    }
    void aSmallScrollUpIsAlsoRespected() {
        OPEN(w);
        w.listen(lines(40)); QVERIFY(w.settle());
        w.wheel(120); QVERIFY(w.settle(300));
        const double held = w.contentY();
        w.listen(lines(45)); QVERIFY(w.settle());
        QVERIFY2(std::abs(w.contentY() - held) <= 0.5, qPrintable(QString("moved from %1 to %2").arg(held).arg(w.contentY())));
    }
    void theScrollBarCanBeDragged() {
        OPEN(w);
        w.listen(lines(40)); QVERIFY(w.settle());
        const auto bar = Window::rect(w.bar);
        const QPoint low(qRound(bar.center().x()), qRound(bar.bottom() - 6));
        const QPoint high(low.x(), qRound(bar.top() + 1));
        QTest::mousePress(w.window, Qt::LeftButton, Qt::NoModifier, low);
        for (int i = 1; i <= 10; ++i) QTest::mouseMove(w.window, low + (high - low) * i / 10, 10);
        QTest::mouseRelease(w.window, Qt::LeftButton, Qt::NoModifier, high);
        QVERIFY(w.settle(300));
        QCOMPARE(w.contentY(), 0.0);
        w.listen(lines(45)); QVERIFY(w.settle());
        QCOMPARE(w.contentY(), 0.0);
        const auto again = Window::rect(w.bar);
        const QPoint top(qRound(again.center().x()), qRound(again.top() + 6));
        const QPoint end(top.x(), qRound(again.bottom() + 40));
        QTest::mousePress(w.window, Qt::LeftButton, Qt::NoModifier, top);
        for (int i = 1; i <= 10; ++i) QTest::mouseMove(w.window, top + (end - top) * i / 10, 10);
        QTest::mouseRelease(w.window, Qt::LeftButton, Qt::NoModifier, end);
        QVERIFY(w.settle(300));
        QVERIFY2(std::abs(w.bottomGap()) <= 0.5, qPrintable(QString::number(w.bottomGap())));
        QCOMPARE(w.model.toggles, 0);
    }
    void aNewSessionFollowsAgain() {
        OPEN(w);
        w.listen(lines(40)); QVERIFY(w.settle());
        for (int i = 0; i < 60; ++i) w.wheel(120);
        QVERIFY(w.settle(300));
        w.model.set("done", lines(40), {}, "Pasted"); QVERIFY(w.settle());
        w.model.set("hidden");
        QTRY_VERIFY_WITH_TIMEOUT(!w.window->isVisible(), 5000);
        w.model.set("preparing", {}, {}, "Loading…"); QTest::qWait(100);
        w.listen(lines(40)); QVERIFY(w.settle());
        QVERIFY2(std::abs(w.bottomGap()) <= 0.5, "the new session starts scrolled up");
    }

    // --- placement inside the surface and what is drawn ---
    void theShapeHangsFromTheTopEdgeCentred() {
        OPEN(w);
        const auto check = [&] {
            const auto s = w.shapeRect();
            if (std::abs(s.top()) > 0.5 || std::abs(s.center().x() - w.window->width() / 2.0) > 1.0) {
                qWarning() << "shape" << s << "surface" << w.window->size();
                return false;
            }
            return true;
        };
        w.model.set("preparing", {}, {}, "Loading\u2026"); QVERIFY(w.settle()); QVERIFY(check());
        w.listen("Words."); QVERIFY(w.settle()); QVERIFY(check());
        w.listen(lines(60)); QVERIFY(w.settle()); QVERIFY(check());
        w.model.set("done", lines(60), {}, "Pasted"); QVERIFY(w.settle()); QVERIFY(check());
    }
    void theNotchSlidesOutOfTheTopEdge() {
        OPEN(w);
        QList<double> bottoms;
        w.model.set("preparing", {}, {}, "Loading\u2026");
        QElapsedTimer t; t.start();
        while (t.elapsed() < 900) { bottoms << w.shapeRect().bottom(); QTest::qWait(8); }
        QVERIFY(w.settle());
        const double end = w.shapeRect().bottom();
        QVERIFY(end >= 24);
        int between = 0;
        for (double b : bottoms) between += b < end - 2;
        QVERIFY2(between >= 2, "the notch appeared at full size at once");
    }
    void viewIsOpenOnlyForTextWhileListeningOrFinishing_data() {
        QTest::addColumn<QString>("stage");
        QTest::addColumn<QString>("formatted");
        QTest::addColumn<QString>("pending");
        QTest::addColumn<QString>("view");
        for (const auto *stage : {"hidden", "preparing", "listening", "finishing", "done", "error"}) {
            const QString s = stage;
            const bool live = s == "listening" || s == "finishing";
            const QString closed = s == "hidden" ? "hidden" : "notch";
            QTest::addRow("%s, no text", stage) << s << "" << "" << closed;
            QTest::addRow("%s, formatted", stage) << s << "Words." << "" << (live ? QString("open") : closed);
            QTest::addRow("%s, pending", stage) << s << "" << "words" << (live ? QString("open") : closed);
        }
    }
    void viewIsOpenOnlyForTextWhileListeningOrFinishing() {
        QFETCH(QString, stage); QFETCH(QString, formatted); QFETCH(QString, pending); QFETCH(QString, view);
        OPEN(w);
        w.model.set("preparing", {}, {}, "Loading\u2026");
        w.model.set(stage, formatted, pending, "Status.");
        QCOMPARE(w.viewName(), view);
    }
    void theNotchShowsNothingElseBeforeTheFirstWords() {
        OPEN(w);
        for (const auto *stage : {"preparing", "listening"}) {
            w.model.set(stage, {}, {}, QString(stage) == "preparing" ? "Loading\u2026" : "");
            QVERIFY(w.settle());
            QVERIFY2(!shown(w.text), "transcript text in the bare notch");
            QVERIFY2(!shown(w.bar), "scroll bar in the bare notch");
            QVERIFY(w.shape->height() <= 60);
        }
    }
    void theNotchShowsTheResult_data() {
        QTest::addColumn<QString>("stage");
        QTest::addColumn<QString>("status");
        QTest::newRow("pasted") << "done" << "Pasted";
        QTest::newRow("copied") << "done" << "Copied, press Ctrl+V";
        QTest::newRow("failed") << "error" << "Speech server gone. Text copied.";
    }
    void theNotchShowsTheResult() {
        QFETCH(QString, stage); QFETCH(QString, status);
        OPEN(w);
        w.listen(lines(10)); QVERIFY(w.settle());
        w.model.set(stage, lines(10), {}, status); QVERIFY(w.settle(700));
        auto *label = w.find("statusText");
        QVERIFY(label);
        QCOMPARE(label->property("text").toString(), status);
        QVERIFY2(shown(label), "the result is not visible");
        QVERIFY2(!label->property("truncated").toBool(), "the result is cut off");
        QVERIFY2(w.shapeRect().adjusted(-0.5, -0.5, 0.5, 0.5).contains(Window::rect(label)), "outside the notch");
        QVERIFY(!shown(w.text));
    }
    void theShapeIsOneContinuousBlackPieceOnATransparentSurface() {
        OPEN(w);
        w.listen(lines(4)); QVERIFY(w.settle(900));
        const QImage image = w.window->grabWindow().convertToFormat(QImage::Format_ARGB32);
        QVERIFY(!image.isNull());
        const double scale = image.width() / double(w.window->width());
        const auto s = w.shapeRect();
        const int left = int(s.left() * scale), right = int(s.right() * scale);
        for (int y = 1; y < int((s.bottom() - 24) * scale); ++y) {
            int solid = 0, black = 0;
            for (int x = left; x < right; ++x) {
                const QRgb p = image.pixel(x, y);
                if (qAlpha(p) >= 250) { ++solid; black += qGray(p) <= 30; }
            }
            QVERIFY2(solid >= 0.6 * (right - left), qPrintable(QString("gap in the shape at row %1").arg(y)));
            QVERIFY2(black >= 0.4 * (right - left), qPrintable(QString("row %1 is not black").arg(y)));
        }
        // Around the shape the surface is see-through.
        const int below = int((s.bottom() + 12) * scale);
        if (below < image.height())
            for (int x = 0; x < image.width(); x += 3) QCOMPARE(qAlpha(image.pixel(x, below)), 0);
        const int middle = int(s.center().y() * scale);
        if (left > 20) QCOMPARE(qAlpha(image.pixel(2, middle)), 0);
        if (right < image.width() - 20) QCOMPARE(qAlpha(image.pixel(image.width() - 3, middle)), 0);
    }
    void theLimitIsAWholeNumberOfPixels() {
        OPEN(w);
        const double v = w.window->property("maximumShapeHeight").toDouble();
        QCOMPARE(v, std::floor(v));
        w.listen(lines(200)); QVERIFY(w.settle(900));
        QVERIFY(w.shape->height() <= v + 0.01);
        QVERIFY(w.shape->height() >= v - 2);
    }
    void theTextAreaIsAFlickableAndTheBarIsSlim() {
        OPEN(w);
        QVERIFY(w.view->inherits("QQuickFlickable"));
        w.listen(lines(40)); QVERIFY(w.settle());
        QVERIFY2(w.bar->width() > 0 && w.bar->width() <= 16, qPrintable(QString::number(w.bar->width())));
        QVERIFY(w.bar->height() > w.bar->width() * 3);
    }
    void followingResumesWhenTheTextFitsAgain() {
        OPEN(w);
        w.listen(lines(40)); QVERIFY(w.settle());
        for (int i = 0; i < 60; ++i) w.wheel(120);
        QVERIFY(w.settle(300));
        w.listen(lines(3)); QVERIFY(w.settle(900));
        QVERIFY(!w.overflowing());
        QCOMPARE(w.contentY(), 0.0);
        w.listen(lines(50)); QVERIFY(w.settle());
        QVERIFY2(std::abs(w.bottomGap()) <= 0.5, qPrintable(QString("%1 px hidden below").arg(w.bottomGap())));
    }
    void followingResumesWhenShorterTextPutsTheViewAtTheBottom() {
        OPEN(w);
        w.listen(lines(50)); QVERIFY(w.settle());
        w.wheel(120); QVERIFY(w.settle(300));
        QVERIFY(w.bottomGap() > 1);
        // So much shorter, yet still overflowing, that the held position is past the end.
        const double held = w.contentY();
        int n = 49;
        for (; n > 10; --n) {
            w.listen(lines(n)); QVERIFY(w.settle(200));
            if (w.contentHeight() - w.view->height() <= held) break;
        }
        QVERIFY(w.settle());
        QVERIFY(w.overflowing());
        QVERIFY2(std::abs(w.bottomGap()) <= 0.5, qPrintable(QString::number(w.bottomGap())));
        w.listen(lines(60)); QVERIFY(w.settle());
        QVERIFY2(std::abs(w.bottomGap()) <= 0.5, qPrintable(QString("%1 px hidden below").arg(w.bottomGap())));
    }
    void aNewSessionWhileTheNotchIsStillThereShowsAFreshNotch() {
        OPEN(w);
        w.listen(lines(10)); QVERIFY(w.settle());
        w.model.set("done", lines(10), {}, "Pasted"); QVERIFY(w.settle());
        w.model.set("preparing", {}, {}, "Loading\u2026");
        QTRY_VERIFY_WITH_TIMEOUT(w.window->isVisible(), 3000);
        QVERIFY(w.settle());
        QVERIFY(w.window->isVisible());
        QCOMPARE(w.viewName(), QString("notch"));
        QVERIFY(w.shape->height() >= 24 && w.shape->height() <= 60);
        QVERIFY(!shown(w.text));
        QVERIFY(!w.inputRect().isEmpty());
    }
    // --- a new session over the previous notch is shown anew, once ---
    void aNewSessionOverTheOldNotchHidesAndShowsOnce_data() {
        QTest::addColumn<QString>("previous");
        QTest::addColumn<int>("closingFor");  // ms in `hidden` before the new session; -1: none
        QTest::addColumn<QString>("next");
        QTest::newRow("done to preparing") << "done" << -1 << "preparing";
        QTest::newRow("done straight to error") << "done" << -1 << "error";
        QTest::newRow("closing just started") << "done" << 0 << "preparing";
        QTest::newRow("during the closing animation") << "done" << 60 << "preparing";
        QTest::newRow("error while closing") << "done" << 60 << "error";
        QTest::newRow("after an error, while closing") << "error" << 60 << "preparing";
    }
    void aNewSessionOverTheOldNotchHidesAndShowsOnce() {
        QFETCH(QString, previous); QFETCH(int, closingFor); QFETCH(QString, next);
        QList<bool> changes;  // outlives the window, which reports once more as it goes
        OPEN(w);
        w.listen(lines(10)); QVERIFY(w.settle());
        w.model.set(previous, lines(10), {}, "Pasted"); QVERIFY(w.settle());
        QObject::connect(w.window, &QWindow::visibleChanged, w.window, [&](bool v) { changes << v; });
        if (closingFor >= 0) {
            w.model.set("hidden");
            if (closingFor) QTest::qWait(closingFor);
            QVERIFY2(w.window->isVisible() && changes.isEmpty(), "the closing animation was already over");
        }
        w.model.set(next, {}, {}, next == "error" ? "Speech server gone." : "Loading\u2026");
        QTRY_VERIFY_WITH_TIMEOUT(changes.size() >= 2, 4000);
        QVERIFY(w.settle(700));
        QCOMPARE(changes, (QList<bool>{false, true}));
        QVERIFY(w.window->isVisible());
        QCOMPARE(w.viewName(), QString("notch"));
        QVERIFY(w.shape->height() >= 24 && w.shape->height() <= 60);
        QVERIFY(!w.inputRect().isEmpty());
    }
    void oneSessionIsShownOnceAndHiddenOnce_data() {
        QTest::addColumn<QStringList>("stages");
        QTest::newRow("pasted") << QStringList{"preparing", "listening", "listening+", "finishing+", "done+"};
        QTest::newRow("failed while listening") << QStringList{"preparing", "listening+", "error+"};
        QTest::newRow("failed while finishing") << QStringList{"preparing", "listening+", "finishing+", "error"};
        QTest::newRow("failed at once") << QStringList{"preparing", "error"};
        QTest::newRow("nothing said") << QStringList{"preparing", "listening", "finishing"};
        QTest::newRow("stopped while preparing") << QStringList{"preparing"};
    }
    void oneSessionIsShownOnceAndHiddenOnce() {
        QFETCH(QStringList, stages);
        QList<bool> changes;  // outlives the window
        OPEN(w);
        QObject::connect(w.window, &QWindow::visibleChanged, w.window, [&](bool v) { changes << v; });
        // A trailing '+' means there is text. Some stages are left mid-animation.
        for (int i = 0; i < stages.size(); ++i) {
            QString stage = stages[i];
            const bool text = stage.endsWith('+');
            if (text) stage.chop(1);
            w.model.set(stage, text ? lines(6) : QString(), {}, "Status.");
            if (i % 2) QTest::qWait(60); else QVERIFY(w.settle());
            QCOMPARE(changes, QList<bool>{true});
        }
        QVERIFY(w.settle());
        w.model.set("hidden");
        QTRY_VERIFY_WITH_TIMEOUT(!w.window->isVisible(), 5000);
        QTest::qWait(500);
        QCOMPARE(changes, (QList<bool>{true, false}));
    }
    void markdownIsNotInterpretedEither() {
        OPEN(w);
        const QString md = "**stars** _under_ `code` # heading [link](image://leak/m) ![x](image://leak/n)";
        w.listen(md); QVERIFY(w.settle());
        const int format = w.text->property("textFormat").toInt();
        QVERIFY2(format != int(Qt::MarkdownText), "Markdown format");
        const auto t = w.text->property("text").toString();
        auto out = format == Qt::PlainText ? t : QTextDocumentFragment::fromHtml(t).toPlainText();
        QCOMPARE(out.replace(QChar::Nbsp, ' ').trimmed(), md);
        w.window->grabWindow();
        QTest::qWait(300);
        QVERIFY2(g_loads.isEmpty(), qPrintable(g_loads.join(' ')));
    }

    // --- the button that edits the words ---
    void theWordsButtonIsVisibleOnlyWhileListening_data() {
        QTest::addColumn<QString>("stage");
        QTest::addColumn<bool>("text");
        for (const auto *stage : {"preparing", "listening", "finishing", "done", "error"})
            for (bool text : {false, true})
                QTest::addRow("%s%s", stage, text ? " with text" : "") << QString(stage) << text;
    }
    void theWordsButtonIsVisibleOnlyWhileListening() {
        QFETCH(QString, stage); QFETCH(bool, text);
        OPEN(w);
        w.model.set("preparing", {}, {}, "Loading\u2026"); QVERIFY(w.settle());
        w.model.set(stage, text ? lines(3) : QString(), {}, "Status.");
        QVERIFY(w.settle(700));
        auto *button = w.find("wordsButton");
        QVERIFY2(button, "no wordsButton");
        QCOMPARE(shown(button) && button->isEnabled(), stage == "listening");
    }
    void theWordsButtonSitsLeftOfStopInsideTheShape_data() {
        QTest::addColumn<int>("count");
        QTest::newRow("bare notch") << 0;
        QTest::newRow("a few lines") << 3;
        QTest::newRow("at the limit") << 60;
    }
    void theWordsButtonSitsLeftOfStopInsideTheShape() {
        QFETCH(int, count);
        OPEN(w);
        w.listen(count ? lines(count) : QString()); QVERIFY(w.settle(900));
        auto *button = w.find("wordsButton");
        QVERIFY2(button && shown(button), "no visible wordsButton");
        const auto r = Window::rect(button), stop = Window::rect(w.stop);
        QVERIFY(r.width() >= 12 && r.height() >= 12);
        QVERIFY2(w.shapeRect().adjusted(-0.5, -0.5, 0.5, 0.5).contains(r), "outside the shape");
        QVERIFY2(w.inputRect().contains(r), "outside inputRect");
        if (count) QVERIFY(shown(w.stop));
        if (shown(w.stop)) {
            QVERIFY2(!r.intersects(stop), "overlaps the stop button");
            QVERIFY2(r.right() <= stop.left() + 0.5, "not left of the stop button");
        }
        auto *accessible = QAccessible::queryAccessibleInterface(button);
        QVERIFY2(accessible, "no accessible interface");
        QCOMPARE(accessible->text(QAccessible::Name), QString("Edit your words"));
    }
    void aClickOnTheWordsButtonEditsOnceAndNeverToggles_data() { theWordsButtonSitsLeftOfStopInsideTheShape_data(); }
    void aClickOnTheWordsButtonEditsOnceAndNeverToggles() {
        QFETCH(int, count);
        OPEN(w);
        g_opener.opened.clear();
        w.listen(count ? lines(count) : QString()); QVERIFY(w.settle(900));
        auto *button = w.find("wordsButton");
        QVERIFY2(button && shown(button), "no visible wordsButton");
        const auto centre = Window::rect(button).center().toPoint();
        QTest::mouseClick(w.window, Qt::LeftButton, Qt::NoModifier, centre);
        QTest::qWait(150);
        QCOMPARE(w.model.edits, 1);
        QCOMPARE(w.model.toggles, 0);
        QVERIFY2(g_opener.opened.isEmpty(), "the window opened something itself");
        w.model.set("finishing", "Words.", {}, "Finishing\u2026"); QVERIFY(w.settle());
        QTest::mouseClick(w.window, Qt::LeftButton, Qt::NoModifier, centre);
        QTest::qWait(100);
        QCOMPARE(w.model.edits, 1);
    }
    void theWordsButtonOfThePreviewOpensNothing() {
        g_opener.opened.clear();
        Window w(true);
        QVERIFY(w.complete());
        QTRY_VERIFY_WITH_TIMEOUT(shown(w.find("wordsButton")), 8000);
        QTest::qWait(400);
        auto *button = w.find("wordsButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown(button), 8000);
        QTest::mouseClick(w.window, Qt::LeftButton, Qt::NoModifier, Window::rect(button).center().toPoint());
        QTest::qWait(300);
        QCOMPARE(w.model.edits, 0);
        QCOMPARE(w.model.toggles, 0);
        QCOMPARE(w.model.reads, 0);
        QVERIFY(g_opener.opened.isEmpty());
    }

    // --- clicks ---
    void inputRectIsTheVisibleShape() {
        OPEN(w);
        const QRectF surface(0, 0, w.window->width(), w.window->height());
        QStringList bad;
        const auto sample = [&](int milliseconds) {
            QElapsedTimer t; t.start();
            while (t.elapsed() < milliseconds) {
                QTest::qWait(12);
                const auto in = w.inputRect();
                if (!in.isEmpty() && !surface.contains(in)) bad << "outside the surface";
                // While a spring overshoots by a hair, allow 8 px; settled is checked below.
                if (w.window->isVisible() && w.shape->height() > 1) {
                    const auto s = w.shapeRect().adjusted(8, 0, -8, -8);
                    if (!s.isEmpty() && !in.contains(s))
                        bad << QString("shape %1x%2 not covered by %3x%4").arg(s.width()).arg(s.height()).arg(in.width()).arg(in.height());
                }
            }
        };
        const auto exact = [&] {
            const auto in = w.inputRect(), s = w.shapeRect();
            return std::abs(in.left() - s.left()) <= 2 && std::abs(in.right() - s.right()) <= 2
                && std::abs(in.top() - s.top()) <= 1 && std::abs(in.bottom() - s.bottom()) <= 2;
        };
        QVERIFY(w.inputRect().isEmpty());
        w.model.set("preparing", {}, {}, "Loading…"); sample(900); QVERIFY(w.settle()); QVERIFY(exact());
        QVERIFY(w.inputRect().height() <= 60 && w.inputRect().width() <= 490);
        w.listen("Words."); sample(900); QVERIFY(w.settle()); QVERIFY(exact());
        w.listen(lines(60)); sample(900); QVERIFY(w.settle()); QVERIFY(exact());
        w.model.set("done", lines(60), {}, "Pasted"); sample(900); QVERIFY(w.settle()); QVERIFY(exact());
        QVERIFY2(w.inputRect().height() <= 60, "clicks are still caught where the panel was");
        w.model.set("hidden"); sample(1200);
        QTRY_VERIFY_WITH_TIMEOUT(!w.window->isVisible(), 5000);
        QVERIFY(w.inputRect().isEmpty());
        QVERIFY2(bad.isEmpty(), qPrintable(bad.mid(0, 5).join("; ")));
    }
    void stopButtonCallsToggleExactlyOnce() {
        OPEN(w);
        w.listen("Some words."); QVERIFY(w.settle());
        QVERIFY(w.stop->isVisible() && w.stop->isEnabled());
        const auto centre = Window::rect(w.stop).center().toPoint();
        QVERIFY(w.inputRect().contains(centre));
        QTest::mouseClick(w.window, Qt::LeftButton, Qt::NoModifier, Window::rect(w.view).center().toPoint());
        QCOMPARE(w.model.toggles, 0);
        QTest::mouseClick(w.window, Qt::LeftButton, Qt::NoModifier, centre);
        QTest::qWait(100);
        QCOMPARE(w.model.toggles, 1);
        w.model.set("finishing", "Some words.", {}, "Finishing…"); QVERIFY(w.settle());
        QTest::mouseClick(w.window, Qt::LeftButton, Qt::NoModifier, centre);
        QCOMPARE(w.model.toggles, 1);  // a second stop would start a new session
    }

    // --- text ---
    void mainTextIsFormattedThenPendingAndPendingIsDimmer() {
        OPEN(w);
        const auto plain = [&] {
            const auto t = w.text->property("text").toString();
            auto out = w.text->property("textFormat").toInt() == Qt::PlainText ? t : QTextDocumentFragment::fromHtml(t).toPlainText();
            return out.replace(QChar::Nbsp, ' ').replace(QChar::LineSeparator, '\n').replace(QChar::ParagraphSeparator, '\n');
        };
        w.listen("First line.\nSecond", "third fourth"); QVERIFY(w.settle());
        QCOMPARE(plain(), QString("First line.\nSecond third fourth"));
        QVERIFY(w.text->height() > 30);  // the line break is one
        const auto brightest = [&](const QString &formatted, const QString &pending) {
            w.listen(formatted, pending);
            w.settle(600);
            const QImage image = w.window->grabWindow();
            const auto r = Window::rect(w.text).toAlignedRect();
            const double scale = image.width() / double(w.window->width());
            int best = 0;
            for (int y = int(r.top() * scale); y < int(r.bottom() * scale) && y < image.height(); ++y)
                for (int x = int(r.left() * scale); x < int(r.right() * scale) && x < image.width(); ++x)
                    best = std::max(best, qGray(image.pixel(x, y)));
            return best;
        };
        const int decided = brightest("MMMMMMMM", ""), undecided = brightest("", "MMMMMMMM");
        QVERIFY2(decided > 180, qPrintable(QString::number(decided)));
        QVERIFY2(undecided > 30 && undecided < decided - 50, qPrintable(QString("%1 vs %2").arg(undecided).arg(decided)));
    }
    void untrustedTextIsShownLiterallyAndLoadsNothing() {
        OPEN(w);
        const QString evil = "<img src=\"image://leak/a\"> <img src='http://127.0.0.1:9/b.png'> <b>bold</b> "
                             "<a href=\"x\">link</a> &amp; &lt; </font> \"q\" 'q' a  b";
        const QString pending = "<font color=\"red\"><img src=image://leak/p>";
        w.model.set("preparing", {}, {}, evil); QVERIFY(w.settle(300));
        w.listen(evil, pending); QVERIFY(w.settle());
        const auto t = w.text->property("text").toString();
        auto shown = w.text->property("textFormat").toInt() == Qt::PlainText ? t : QTextDocumentFragment::fromHtml(t).toPlainText();
        shown.replace(QChar::Nbsp, ' ');
        QCOMPARE(shown, evil + ' ' + pending);
        for (const auto *name : {"heardText", "statusText"})
            QCOMPARE(w.find(name)->property("textFormat").toInt(), int(Qt::PlainText));
        w.model.set("error", {}, {}, evil); QVERIFY(w.settle());
        QCOMPARE(w.find("statusText")->property("text").toString(), evil);
        w.window->grabWindow();
        QTest::qWait(300);
        QVERIFY2(g_loads.isEmpty(), qPrintable(g_loads.join(' ')));
    }
    void previewPlaysByItselfAndNeverTouchesDictation() {
        Window w(true);
        QVERIFY(w.complete());
        QTRY_COMPARE_WITH_TIMEOUT(w.viewName(), QString("open"), 8000);
        QTRY_VERIFY_WITH_TIMEOUT(w.text->property("text").toString().size() > 20, 8000);
        QTRY_VERIFY(w.stop->isVisible() && w.stop->opacity() > 0.9);
        QTest::mouseClick(w.window, Qt::LeftButton, Qt::NoModifier, Window::rect(w.stop).center().toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(w.viewName() != "open" || w.window->property("stage").toString() != "listening", 3000);
        w.model.set("listening", "REAL SECRET TEXT");
        QTest::qWait(300);
        QVERIFY(!w.text->property("text").toString().contains("REAL SECRET"));
        QCOMPARE(w.model.toggles, 0);
        QCOMPARE(w.model.reads, 0);
    }
    void theWordsWindowIsOrdinaryAndHiddenAtStart() {
        Words w;
        QVERIFY(w.window);
        QVERIFY(!w.window->isVisible());
        QCOMPARE(w.window->title(), QString("Sayline words"));
        QCOMPARE(w.window->objectName(), QString("wordsWindow"));
        QVERIFY(!w.window->flags().testFlag(Qt::WindowDoesNotAcceptFocus));
        QVERIFY(!w.window->flags().testFlag(Qt::WindowStaysOnTopHint));
        QVERIFY(w.open());
        QVERIFY(w.focused("wordField"));
        QCOMPARE(w.all("wordRow").size(), 2);
        QCOMPARE(w.textOf("countText"), QString("2 of 200"));
        QVERIFY(!w.find("emptyState"));
    }
    void wordsAreAddedByKeyboardAndButton() {
        Words w({});
        QVERIFY(w.open());
        QVERIFY(w.find("emptyState"));
        w.type("Qt");
        w.key(Qt::Key_Return);
        QCOMPARE(w.file(), QByteArray("Qt\n"));
        QVERIFY(w.focused("wordField"));
        QCOMPARE(w.textOf("wordField"), QString());
        w.type("KWin");
        w.key(Qt::Key_Tab);
        QVERIFY(w.focused("heardField"));
        w.type("quin");
        w.key(Qt::Key_Return);
        QCOMPARE(w.file(), QByteArray("Qt\nquin = KWin\n"));
        QVERIFY(w.focused("wordField"));
        w.type("KDE");
        w.click(w.find("addButton"));
        QCOMPARE(w.file(), QByteArray("Qt\nquin = KWin\nKDE\n"));
        QCOMPARE(w.textOf("countText"), QString("3 of 200"));
        QVERIFY(!w.find("emptyState"));
    }
    void anErrorIsShownAndTheTextKept() {
        Words w;
        QVERIFY(w.open());
        QVERIFY(!w.find("errorText"));
        w.type("Sayline");
        w.key(Qt::Key_Return);
        QVERIFY(w.textOf("errorText").contains("already listed"));
        QCOMPARE(w.textOf("wordField"), QString("Sayline"));
        w.type("x");
        QVERIFY(!w.find("errorText"));
    }
    void aRowIsEditedInPlace() {
        Words w;
        QVERIFY(w.open());
        w.click(w.all("wordRow").at(1));
        QVERIFY(w.focused("editWord"));
        QCOMPARE(w.textOf("editHeard"), QString("saline"));
        w.key(Qt::Key_A, Qt::ControlModifier);
        w.type("SayLine");
        w.key(Qt::Key_Return);
        QCOMPARE(w.file(), QByteArray("# mine\nSayline\nsaline = SayLine\n"));
        QVERIFY(!w.find("editWord"));
        w.click(w.all("wordRow").at(0));
        w.type("s");
        w.key(Qt::Key_Escape);  // cancels the edit, not the window
        QVERIFY(w.window->isVisible());
        QVERIFY(!w.find("editWord"));
        QCOMPARE(w.file(), QByteArray("# mine\nSayline\nsaline = SayLine\n"));
    }
    void removingCanBeUndone() {
        Words w;
        QVERIFY(w.open());
        QVERIFY(!w.find("undoButton"));
        QTest::qWait(30);
        w.click(w.all("removeButton").at(0));
        QCOMPARE(w.file(), QByteArray("# mine\nsaline = Sayline\n"));
        QVERIFY(w.textOf("removedText").contains("Sayline"));
        w.click(w.find("undoButton"));
        QCOMPARE(w.file(), QByteArray("# mine\nSayline\nsaline = Sayline\n"));
        QVERIFY(!w.find("undoButton"));
    }
    void theListWorksWithTheKeyboard() {
        Words w;
        QVERIFY(w.open());
        for (int i = 0; i < 3; ++i) w.key(Qt::Key_Tab);
        QVERIFY(w.find("wordList")->hasActiveFocus());
        w.key(Qt::Key_Down);
        w.key(Qt::Key_Return);
        QVERIFY(w.focused("editWord"));
        QCOMPARE(w.textOf("editHeard"), QString("saline"));
        w.key(Qt::Key_Escape);
        QVERIFY(w.find("wordList")->hasActiveFocus());
        w.key(Qt::Key_Delete);
        QCOMPARE(w.file(), QByteArray("# mine\nSayline\n"));
        w.key(Qt::Key_Escape);
        QVERIFY(!w.window->isVisible());
    }
    void screenshot() {
        const auto to = qEnvironmentVariable("SAYLINE_SHOTS");
        if (to.isEmpty()) QSKIP("SAYLINE_SHOTS is not set");
        Words w("# mine\nSayline\nsaline = Sayline\nsay line = Sayline\nNemotron\nKWin\nPipeWire\n");
        QVERIFY(w.open());
        QTest::qWait(100);
        QVERIFY(w.window->grabWindow().save(to + "/words.png"));
        w.click(w.all("removeButton").at(5));
        w.click(w.all("wordRow").at(1));
        w.type("x");
        w.key(Qt::Key_Return);
        w.click(w.all("wordRow").at(2));
        QTest::qWait(100);
        QVERIFY(w.window->grabWindow().save(to + "/words-editing.png"));
        Words empty({});
        QVERIFY(empty.open());
        QTest::qWait(100);
        QVERIFY(empty.window->grabWindow().save(to + "/words-empty.png"));
    }
    void openingAgainReadsTheFileAndTextIsPlain() {
        Words w;
        QVERIFY(w.open());
        w.key(Qt::Key_Escape);
        QVERIFY(!w.window->isVisible());
        Sandbox::instance().write("words-window.txt", "<b>bold</b>\n");
        QVERIFY(w.open());
        QCOMPARE(w.all("wordRow").size(), 1);
        QCOMPARE(w.textOf("rowWord"), QString("<b>bold</b>"));
        QCOMPARE(w.find("rowWord")->property("textFormat").toInt(), int(Qt::PlainText));
    }
    void aLongListKeepsItsPlace() {
        QByteArray data;
        for (int i = 0; i < 60; ++i) data += "word " + QByteArray::number(i) + '\n';
        Words w(data);
        QVERIFY(w.open());
        auto *view = w.find("wordList");
        view->setProperty("contentY", 400);
        QTest::qWait(50);
        const double at = view->property("contentY").toDouble();
        w.click(w.all("removeButton").at(15));
        QCOMPARE(w.list->entries().size(), 59);
        QVERIFY(std::abs(view->property("contentY").toDouble() - at) < 2);
    }
    // --- the setup window ---
    void theSetupWindowIsOrdinaryAndCanBeOpenedTwice() {
        SetupPage s;
        QVERIFY(s.window);
        QVERIFY(!s.window->isVisible());
        QCOMPARE(s.window->title(), QString("Sayline setup"));
        QCOMPARE(s.window->objectName(), QString("setupWindow"));
        QVERIFY(s.open());
        QVERIFY(s.focused("mainButton"));
        QVERIFY(s.open());
        QVERIFY(s.focused("mainButton"));
        QCOMPARE(s.setup.calls, QStringList({"refresh", "refresh"}));
        s.key(Qt::Key_Escape);
        QVERIFY(!s.window->isVisible());
        QVERIFY(s.open());
        QCOMPARE(s.all("setupItem").size(), 3);
    }
    void theFirstStartOffersToInstallEverything() {
        SetupPage s;
        QVERIFY(s.open());
        QCOMPARE(s.textOf("mainButton"), QString("Install \u00b7 1.4 GB"));
        QVERIFY(!s.find("doneButton"));
        QVERIFY(s.textOf("introText").contains("stays on this computer"));
        QVERIFY(!s.find("readyText"));
        QCOMPARE(s.textOf("itemState", 0), QString("Not installed \u00b7 Required"));
        QCOMPARE(s.textOf("itemState", 2), QString("Not installed \u00b7 Optional: better punctuation"));
        QCOMPARE(s.all("glyph-missing").size(), 3);
        QVERIFY(!s.find("itemProgress"));
        s.click("mainButton");
        QCOMPARE(s.setup.calls.last(), QString("install"));
    }
    void installingShowsProgressAndMovesNothing() {
        SetupPage s;
        QVERIFY(s.open());
        const auto words = s.find("wordsButton")->mapToScene({});
        const auto main = s.find("mainButton")->mapToScene({});
        s.setup.busy = true;
        s.setup.set(0, "ready");
        s.setup.set(1, "installing", 0.42);
        s.setup.set(2, "waiting");
        QTest::qWait(50);
        QCOMPARE(s.find("wordsButton")->mapToScene({}), words);
        QCOMPARE(s.find("mainButton")->mapToScene({}), main);
        QCOMPARE(s.textOf("mainButton"), QString("Cancel"));
        QVERIFY(!s.find("doneButton"));
        QVERIFY(s.find("closingNote")->opacity() > 0.9);
        QCOMPARE(s.textOf("itemState", 1), QString("Installing 42% \u00b7 Required"));
        QCOMPARE(s.all("glyph-ready").size(), 1);
        QCOMPARE(s.all("glyph-installing").size(), 1);
        QCOMPARE(s.all("glyph-waiting").size(), 1);
        QCOMPARE(s.all("itemProgress").size(), 1);
        auto *bar = QAccessible::queryAccessibleInterface(s.find("itemProgress"));
        QVERIFY(bar && bar->valueInterface());
        QCOMPARE(bar->role(), QAccessible::ProgressBar);
        QCOMPARE(bar->text(QAccessible::Name), QString("Speech model progress"));
        QCOMPARE(bar->valueInterface()->currentValue().toDouble(), 42.0);
        s.setup.set(1, "installing", -1);
        QCOMPARE(s.textOf("itemState", 1), QString("Installing\u2026 \u00b7 Required"));
        s.click("mainButton");
        QCOMPARE(s.setup.calls.last(), QString("cancel"));
    }
    void aFailureSaysWhyAndCanBeTriedAgain() {
        SetupPage s;
        QVERIFY(s.open());
        s.setup.set(0, "ready");
        s.setup.set(1, "failed", -1, "<b>No connection.</b>");
        QCOMPARE(s.textOf("mainButton"), QString("Try again"));
        QCOMPARE(s.textOf("itemDetail"), QString("<b>No connection.</b>"));
        QCOMPARE(s.find("itemDetail")->property("textFormat").toInt(), int(Qt::PlainText));
        QCOMPARE(s.all("glyph-failed").size(), 1);
        s.click("mainButton");
        QCOMPARE(s.setup.calls.last(), QString("install"));
    }
    void withOnlyTheOptionalPartMissingBothAreOffered() {
        SetupPage s;
        QVERIFY(s.open());
        s.setup.set(0, "ready");
        s.setup.set(1, "ready");
        QCOMPARE(s.textOf("mainButton"), QString("Install \u00b7 270 MB"));
        QCOMPARE(s.textOf("readyText"), QString("Ready. Press Ctrl+Space and speak."));
        s.click("mainButton");
        QCOMPARE(s.setup.calls.last(), QString("install"));
        s.click("doneButton");
        QCOMPARE(s.setup.calls.last(), QString("finish"));
        QVERIFY(!s.window->isVisible());
    }
    void whenAllIsReadyDoneFinishesAndCloses() {
        SetupPage s;
        QVERIFY(s.open());
        s.setup.all("ready");
        QCOMPARE(s.textOf("mainButton"), QString("Done"));
        QVERIFY(!s.find("doneButton"));
        s.key(Qt::Key_Return);
        QCOMPARE(s.setup.calls.last(), QString("finish"));
        QVERIFY(!s.window->isVisible());
    }
    void aShortcutIsRecorded() {
        SetupPage s;
        QVERIFY(s.open());
        QVERIFY(s.tabTo("changeButton"));
        s.key(Qt::Key_Return);
        QVERIFY(s.recording());
        QVERIFY(s.focused("recorder"));
        s.key(Qt::Key_D, Qt::MetaModifier | Qt::ShiftModifier);
        QCOMPARE(s.setup.asked, QStringList("Meta+Shift+D"));
        QVERIFY(!s.recording());
        QVERIFY(s.focused("changeButton"));
        QCOMPARE(s.all("keyCap").size(), 3);
        s.click("changeButton");
        s.key(Qt::Key_F9, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(s.setup.asked.last(), QString("Ctrl+Alt+F9"));
        s.click("changeButton");
        s.key(Qt::Key_Escape, Qt::ControlModifier);
        QCOMPARE(s.setup.asked.last(), QString("Ctrl+Esc"));
    }
    void aRefusedShortcutSaysWhyAndCanBeRepeated() {
        SetupPage s;
        s.setup.refuse = true;
        QVERIFY(s.open());
        QVERIFY(!s.find("shortcutError"));
        s.click("changeButton");
        s.key(Qt::Key_Space, Qt::AltModifier);
        QVERIFY(s.recording());
        QCOMPARE(s.textOf("shortcutError"), QString("Another app already uses Alt+Space."));
        s.setup.refuse = false;
        s.key(Qt::Key_J, Qt::AltModifier);
        QVERIFY(!s.recording());
        QVERIFY(!s.find("shortcutError"));
        QCOMPARE(s.setup.shortcut, QString("Alt+J"));
    }
    void recordingIsCancelledAndKeepsItsKeys() {
        SetupPage s;
        QVERIFY(s.open());
        s.click("changeButton");
        s.key(Qt::Key_Escape);  // the recording, not the window
        QVERIFY(!s.recording());
        QVERIFY(s.window->isVisible());
        s.click("changeButton");
        s.click("changeButton");  // now labelled Cancel
        QVERIFY(!s.recording());
        s.click("changeButton");
        s.key(Qt::Key_Tab);  // leaves, as everywhere
        QVERIFY(!s.recording());
        QVERIFY(!s.focused("recorder"));
        QCOMPARE(s.setup.asked, QStringList());
        s.setup.calls.clear();
        s.click("changeButton");
        s.key(Qt::Key_Return);
        s.key(Qt::Key_Space);
        QCOMPARE(s.setup.asked, QStringList({"Return"}));
        QCOMPARE(s.setup.calls, QStringList());
    }
    void aLoneModifierIsOnlyShown() {
        SetupPage s;
        QVERIFY(s.open());
        s.click("changeButton");
        QTest::keyPress(s.window, Qt::Key_Control);
        QCOMPARE(s.textOf("recorderText"), QString("Ctrl + \u2026"));
        QTest::keyPress(s.window, Qt::Key_Shift, Qt::ControlModifier);
        QCOMPARE(s.textOf("recorderText"), QString("Ctrl + Shift + \u2026"));
        QTest::keyRelease(s.window, Qt::Key_Shift, Qt::ControlModifier | Qt::ShiftModifier);
        QTest::keyRelease(s.window, Qt::Key_Control, Qt::ControlModifier);
        QVERIFY(s.textOf("recorderText").startsWith("Press"));
        QVERIFY(s.recording());
        QCOMPARE(s.setup.asked, QStringList());
    }
    void theShortcutIsNamedAsThePlatformDoes() {
        SetupPage s;
        s.setup.shortcut = "Meta+Ctrl+Space";
        emit s.setup.changed();
        QVERIFY(s.open());
        const auto names = [&](const char *platform) {
            s.window->setProperty("platform", platform);
            return s.window->property("shortcutText").toString();
        };
        QCOMPARE(names("linux"), QString("Meta+Ctrl+Space"));
        QCOMPARE(names("windows"), QString("Win+Ctrl+Space"));
        QCOMPARE(names("osx"), QString("\u2303\u2318Space"));
    }
    void aShortcutThatCannotBeChangedOffersTheSystemSettings() {
        SetupPage s;
        s.setup.editable = false;
        s.setup.note = "Set it in the system settings.";
        emit s.setup.changed();
        QVERIFY(s.open());
        QVERIFY(!s.find("changeButton"));
        QCOMPARE(s.textOf("shortcutNote"), s.setup.note);
        QVERIFY(s.tabTo("settingsButton"));
        s.key(Qt::Key_Space);
        QCOMPARE(s.setup.calls.last(), QString("settings"));
    }
    void theSwitchAndTheWordsWorkByMouseAndKeyboard() {
        SetupPage s;
        QVERIFY(s.open());
        auto *toggle = s.find("pasteSwitch");
        QCOMPARE(toggle->property("checked").toBool(), true);
        QCOMPARE(s.textOf("pasteNote"), s.setup.pasteNote);
        s.click("pasteSwitch");
        QCOMPARE(s.setup.paste, false);
        QVERIFY(s.tabTo("pasteSwitch"));
        s.key(Qt::Key_Space);
        QCOMPARE(s.setup.paste, true);
        s.key(Qt::Key_Return);
        QCOMPARE(s.setup.paste, false);
        s.setup.paste = true;  // changed elsewhere
        emit s.setup.changed();
        QCOMPARE(toggle->property("checked").toBool(), true);
        auto *accessible = QAccessible::queryAccessibleInterface(toggle);
        QVERIFY(accessible && accessible->state().checkable && accessible->state().checked);
        QVERIFY(s.tabTo("wordsButton"));
        s.key(Qt::Key_Return);
        QCOMPARE(s.model.edits, 1);
    }
    void theSetupPageScrollsWhenSmallOrLarge_data() {
        QTest::addColumn<int>("points");
        QTest::newRow("usual font") << 0;
        QTest::newRow("large font") << 18;
    }
    void theSetupPageScrollsWhenSmallOrLarge() {
        QFETCH(int, points);
        const QFont before = QGuiApplication::font();
        const auto restore = qScopeGuard([&] { QGuiApplication::setFont(before); });
        if (points) { QFont large = before; large.setPointSize(points); QGuiApplication::setFont(large); }
        SetupPage s;
        s.setup.set(0, "ready");
        s.setup.set(1, "ready");
        QVERIFY(s.open());
        s.window->resize(380, 440);
        QTest::qWait(100);
        auto *page = s.find("setupPage");
        QVERIFY(page->property("contentHeight").toDouble() > page->height());
        QVERIFY(shown(s.find("mainButton")) && shown(s.find("doneButton")));
        QVERIFY(Window::rect(s.find("doneButton")).right() <= 380);
        QVERIFY(Window::rect(s.find("mainButton")).bottom() <= 440);
        QVERIFY(s.tabTo("wordsButton"));  // scrolled into view
        QVERIFY(shown(s.find("wordsButton")));
        QVERIFY(Window::rect(s.find("wordsButton")).bottom() <= Window::rect(page).bottom() + 0.5);
        for (int i = 0; i < 40; ++i) s.key(Qt::Key_Up);
        QCOMPARE(page->property("contentY").toDouble(), 0.0);
        s.key(Qt::Key_PageDown);
        QVERIFY(page->property("contentY").toDouble() > 0);
    }
    void setupScreenshots() {
        const auto to = qEnvironmentVariable("SAYLINE_SHOTS");
        if (to.isEmpty()) QSKIP("SAYLINE_SHOTS is not set");
        SetupPage s;
        const auto shot = [&](const char *name) {
            QTest::qWait(150);
            QVERIFY(s.window->grabWindow().save(to + "/" + name + ".png"));
        };
        QVERIFY(s.open());
        shot("first");
        s.setup.busy = true;
        s.setup.set(0, "ready");
        s.setup.set(1, "installing", 0.42, "460 MB of 1.1 GB");
        s.setup.set(2, "waiting");
        shot("installing");
        s.setup.busy = false;
        s.setup.set(1, "failed", -1, "The download stopped. Check the internet connection.");
        s.setup.set(2, "missing");
        shot("failed");
        s.setup.set(1, "ready");
        shot("optional");
        s.setup.set(2, "ready");
        shot("ready");
        s.click("changeButton");
        QTest::keyPress(s.window, Qt::Key_Control);
        shot("recording");
        s.key(Qt::Key_Escape);
        s.setup.editable = false;
        s.setup.note = "This desktop sets the shortcut itself.";
        emit s.setup.changed();
        s.setup.set(2, "missing");
        s.window->resize(380, 440);
        shot("small");
        QFont large = QGuiApplication::font();
        const auto restore = qScopeGuard([before = large] { QGuiApplication::setFont(before); });
        large.setPointSize(18);
        QGuiApplication::setFont(large);
        SetupPage big;
        QVERIFY(big.open());
        QTest::qWait(150);
        QVERIFY(big.window->grabWindow().save(to + "/large-font.png"));
    }
};

int main(int argc, char **argv) {
    // SAYLINE_SCREEN=WxH picks the offscreen screen size.
    const QByteArray size = qgetenv("SAYLINE_SCREEN");
    Sandbox &box = Sandbox::instance();
    if (!size.isEmpty()) {
        QByteArray screens;
        int x = 0, n = 0;
        for (const auto &one : size.split(',')) {
            const auto parts = one.split('x');
            screens += QByteArray(n ? "," : "") + "{\"name\":\"test" + QByteArray::number(n) + "\",\"x\":"
                + QByteArray::number(x) + ",\"y\":0,\"width\":" + parts.value(0) + ",\"height\":" + parts.value(1)
                + ",\"logicalDpi\":96,\"logicalBaseDpi\":96,\"dpr\":1}";
            x += parts.value(0).toInt();
            ++n;
        }
        box.write("screen.json", "{\"screens\":[" + screens + "]}");
        qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" + box.path("screen.json").toUtf8());
    }
    qputenv("QT_QUICK_BACKEND", "software");
    qputenv("QML_DISABLE_DISK_CACHE", "1");
    QGuiApplication app(argc, argv);
    if (!size.isEmpty() && (app.screens().size() != size.split(',').size()
            || app.primaryScreen()->geometry().height() != size.split(',').first().split('x').value(1).toInt()))
        qFatal("the requested screens were not applied");
    QDesktopServices::setUrlHandler("file", &g_opener, "open");
    WindowTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "window_test.moc"
