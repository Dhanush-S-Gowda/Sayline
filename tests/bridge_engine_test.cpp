#include <QtTest>
#include <QJSEngine>
#include <QFile>
#include <QUuid>

class MockWindow : public QObject {
    Q_OBJECT
    Q_PROPERTY(QByteArray resourceClass MEMBER resourceClass)
    Q_PROPERTY(QUuid internalId MEMBER internalId)
    Q_PROPERTY(int pid MEMBER pid)
    Q_PROPERTY(bool keepAbove READ keepAbove WRITE setKeepAbove NOTIFY keepAboveChanged)
    Q_PROPERTY(bool minimized READ minimized WRITE setMinimized NOTIFY minimizedChanged)
    Q_PROPERTY(bool skipTaskbar MEMBER skipTaskbar)
    Q_PROPERTY(bool skipPager MEMBER skipPager)
    Q_PROPERTY(bool skipSwitcher MEMBER skipSwitcher)
    Q_PROPERTY(QList<QObject*> desktops MEMBER desktops)
    Q_PROPERTY(QRectF frameGeometry MEMBER frameGeometry)
    Q_PROPERTY(bool desktopWindow MEMBER desktopWindow)
    Q_PROPERTY(bool dock MEMBER dock)
    Q_PROPERTY(QString caption MEMBER caption NOTIFY captionChanged)
public:
    QString caption;
    bool desktopWindow = false, dock = false;
    QByteArray resourceClass;
    QUuid internalId = QUuid::createUuid();
    int pid = 0;
    bool skipTaskbar = false, skipPager = false, skipSwitcher = false;
    QList<QObject*> desktops;
    QRectF frameGeometry{0, 0, 700, 600};
    QRectF usableArea{0, 0, 1920, 1080};
    bool keepAbove() const { return above; }
    bool minimized() const { return mini; }
    void setKeepAbove(bool value) { if (above != value) { above = value; emit keepAboveChanged(); } }
    void setMinimized(bool value) { if (mini != value) { mini = value; emit minimizedChanged(); } }
private:
    bool above = false, mini = false;
signals:
    void keepAboveChanged();
    void minimizedChanged();
    void captionChanged();
};
class MockWorkspace : public QObject {
    Q_OBJECT
    Q_PROPERTY(QList<QObject*> stackingOrder MEMBER windows)
    Q_PROPERTY(QObject* activeWindow READ activeWindow WRITE activate NOTIFY windowActivated)
public:
    QList<QObject*> windows;
    QObject *active = nullptr;
    QList<QObject*> activations;  // what the script asked for
    QObject *activeWindow() const { return active; }
    // KWin announces the new active window.
    void activate(QObject *window) {
        activations << window;
        active = window;
        if (activations.size() < 10) emit windowActivated(window);
    }
    Q_INVOKABLE QRectF clientArea(int kind, QObject *target) const {
        if (kind == 0) return {0, 0, 4480, 1500}; // Combined WorkArea must not be used.
        return qobject_cast<MockWindow *>(target)->usableArea;
    }
signals:
    void windowAdded(QObject *window);
    void windowActivated(QObject *window);
    void windowRemoved(QObject *window);
};
// The helper script in a fresh engine, with a notch, an editor on a second
// monitor, a browser and the shell's desktop, panel and an ordinary window.
struct Desktop {
    MockWindow notch, editor, browser, shell, desk, panel;
    MockWorkspace workspace;
    QJSEngine engine;
    Desktop() {
        notch.pid = 1001; notch.resourceClass = "unexpected-wayland-app-id";
        editor.resourceClass = "dev.zed.Zed"; browser.resourceClass = "firefox";
        for (auto *w : {&shell, &desk, &panel}) w->resourceClass = "plasmashell";
        desk.desktopWindow = true; panel.dock = true;
        for (auto *w : {&editor, &desk, &panel}) w->usableArea = {1920, 100, 2560, 1400};
        int pid = 2000;
        for (auto *w : {&editor, &browser, &shell, &desk, &panel}) w->pid = ++pid;
        workspace.windows = {&desk, &panel, &shell, &editor, &browser, &notch};
        for (auto *w : workspace.windows) QJSEngine::setObjectOwnership(w, QJSEngine::CppOwnership);
        QJSEngine::setObjectOwnership(&workspace, QJSEngine::CppOwnership);
    }
    static QString id(const MockWindow &w) { return w.internalId.toString(); }
    bool start(MockWindow *active, const MockWindow *target) {
        workspace.active = active;
        if (!QMetaType::hasRegisteredConverterFunction<QJSValue, QRectF>())
            QMetaType::registerConverter<QJSValue, QRectF>([](const QJSValue &v) {
                return QRectF(v.property("x").toNumber(), v.property("y").toNumber(),
                              v.property("width").toNumber(), v.property("height").toNumber());
            });
        auto kwin = engine.newObject();
        kwin.setProperty("WorkArea", 0);
        kwin.setProperty("MaximizeArea", 1);
        engine.globalObject().setProperty("KWin", kwin);
        engine.globalObject().setProperty("workspace", engine.newQObject(&workspace));
        engine.globalObject().setProperty("capturedTarget", target ? id(*target) : QString());
        engine.evaluate("var calls=[]; function callDBus(){ calls.push(Array.from(arguments)); const r = arguments[arguments.length-1];"
                        " if (typeof r === 'function') r(arguments[3] === 'PlacementTarget' ? capturedTarget : undefined); }");
        QFile script(QStringLiteral(SAYLINE_SOURCE_DIR) + "/packaging/focus.js");
        if (!script.open(QIODevice::ReadOnly)) return false;
        auto source = script.readAll();
        source.replace("@APP_PID@", "1001");
        source.replace("@DBUS_OWNER@", ":1.123");
        source.replace("@BRIDGE_TOKEN@", "private-test-token");
        const auto result = engine.evaluate(QString::fromUtf8(source));
        if (result.isError()) qWarning() << result.toString();
        return !result.isError();
    }
    // "id class" of every focus report, in order; "none" for no app.
    QStringList reports() {
        return engine.evaluate("calls.filter(c => c[3] === 'Focus').map(c => String(c[4]) || String(c[5]) ?"
                               " String(c[4]) + ' ' + String(c[5]) : 'none')").toVariant().toStringList();
    }
    static QString as(const MockWindow &w) { return id(w) + ' ' + QString::fromUtf8(w.resourceClass); }
    bool noAppBeforeReady() {
        return engine.evaluate("(() => { const r = calls.findIndex(c => c[3] === 'BridgeEvent' && c[4] === 'ready');"
                               " const f = calls.findIndex(c => c[3] === 'Focus' && c[4] === '' && c[5] === '');"
                               " return f >= 0 && r > f; })()").toBool();
    }
};

class BridgeEngineTest : public QObject {
    Q_OBJECT
private slots:
    void theNotchActiveAtStartGivesTheFocusBack() {
        Desktop d;
        QVERIFY(d.start(&d.notch, &d.editor));
        QCOMPARE(d.workspace.active, &d.editor);
        QCOMPARE(d.workspace.activations, QList<QObject*>{&d.editor});
        QVERIFY(!d.reports().isEmpty());
        QCOMPARE(d.reports().last(), Desktop::as(d.editor));
        for (const auto &r : d.reports()) QVERIFY2(!r.contains(Desktop::id(d.notch)), qPrintable(r));
        QCOMPARE(d.notch.frameGeometry.topLeft(), QPointF(1920 + (2560 - 700) / 2, 100));
    }
    void theNotchActiveAtStartWithoutATargetMeansNoApp() {
        Desktop d;
        QVERIFY(d.start(&d.notch, nullptr));
        QVERIFY2(d.noAppBeforeReady(), qPrintable(d.reports().join(", ")));
        for (const auto &r : d.reports()) QCOMPARE(r, QString("none"));
    }
    void theNotchActivatedLaterGivesTheFocusBackOnce() {
        Desktop d;
        QVERIFY(d.start(&d.browser, &d.browser));
        d.workspace.active = &d.editor; emit d.workspace.windowActivated(&d.editor);
        d.workspace.active = &d.notch; emit d.workspace.windowActivated(&d.notch);
        QCOMPARE(d.workspace.active, &d.editor);
        QCOMPARE(d.workspace.activations, QList<QObject*>{&d.editor});
        QCOMPARE(d.reports().last(), Desktop::as(d.editor));
        for (const auto &r : d.reports()) QVERIFY2(!r.contains(Desktop::id(d.notch)), qPrintable(r));
    }
    void theDesktopAndPanelsAreNoApp_data() {
        QTest::addColumn<bool>("panel");
        QTest::newRow("desktop") << false;
        QTest::newRow("panel") << true;
    }
    void theDesktopAndPanelsAreNoApp() {
        QFETCH(bool, panel);
        Desktop d;
        auto &shellPart = panel ? d.panel : d.desk;
        QVERIFY(d.start(&shellPart, &shellPart));
        for (const auto &r : d.reports()) QCOMPARE(r, QString("none"));
        QCOMPARE(d.notch.frameGeometry.topLeft(), QPointF(1920 + (2560 - 700) / 2, 100));
        d.workspace.active = &d.shell; emit d.workspace.windowActivated(&d.shell);
        QCOMPARE(d.reports().last(), Desktop::as(d.shell));  // an ordinary window of the same class
        d.workspace.active = &shellPart; emit d.workspace.windowActivated(&shellPart);
        QCOMPARE(d.reports().last(), QString("none"));
    }

    void theWordsWindowIsOrdinaryAndNoApp_data() {
        QTest::addColumn<bool>("late");
        QTest::addColumn<QString>("title");
        QTest::newRow("words, titled at once") << false << "Sayline words";
        QTest::newRow("words, titled later") << true << "Sayline words";
        QTest::newRow("setup, titled at once") << false << "Sayline setup";
        QTest::newRow("setup, titled later") << true << "Sayline setup";
    }
    void theWordsWindowIsOrdinaryAndNoApp() {
        QFETCH(bool, late);
        QFETCH(QString, title);
        MockWindow words;
        Desktop d;
        QVERIFY(d.start(&d.editor, &d.editor));
        words.pid = 1001;
        words.caption = late ? QString() : title;
        QJSEngine::setObjectOwnership(&words, QJSEngine::CppOwnership);
        d.workspace.windows << &words;
        emit d.workspace.windowAdded(&words);
        d.workspace.active = &words; emit d.workspace.windowActivated(&words);
        if (late) {
            words.caption = title;
            emit words.captionChanged();
        }
        QCOMPARE(d.workspace.active, &words);
        QCOMPARE(d.reports().last(), QString("none"));
        QVERIFY(!words.keepAbove() && !words.skipTaskbar && !words.skipSwitcher);
        words.setMinimized(true);
        QVERIFY(words.minimized());
        d.workspace.active = &d.editor; emit d.workspace.windowActivated(&d.editor);
        QCOMPARE(d.reports().last(), Desktop::as(d.editor));
    }

    void actualQtTypesAndSignals() {
        MockWindow overlay, editor, otherEditor;
        overlay.pid = 1001; overlay.resourceClass = "unexpected-wayland-app-id";
        editor.pid = 1002; editor.resourceClass = "dev.zed.Zed";
        editor.usableArea = {1920, 100, 2560, 1400};
        otherEditor.pid = 1003; otherEditor.resourceClass = "dev.zed.Zed";
        MockWorkspace workspace;
        workspace.windows = {&overlay, &editor, &otherEditor}; workspace.active = &otherEditor;
        QJSEngine::setObjectOwnership(&overlay, QJSEngine::CppOwnership);
        QJSEngine::setObjectOwnership(&editor, QJSEngine::CppOwnership);
        QJSEngine::setObjectOwnership(&otherEditor, QJSEngine::CppOwnership);
        QJSEngine::setObjectOwnership(&workspace, QJSEngine::CppOwnership);
        QJSEngine engine;
        // KWin installs this conversion for script assignments to frameGeometry.
        if (!QMetaType::hasRegisteredConverterFunction<QJSValue, QRectF>())
            QMetaType::registerConverter<QJSValue, QRectF>([](const QJSValue &value) {
                return QRectF(value.property("x").toNumber(), value.property("y").toNumber(),
                              value.property("width").toNumber(), value.property("height").toNumber());
            });
        auto kwin = engine.newObject();
        kwin.setProperty("WorkArea", 0);
        kwin.setProperty("MaximizeArea", 1);
        engine.globalObject().setProperty("KWin", kwin);
        engine.globalObject().setProperty("workspace", engine.newQObject(&workspace));
        engine.globalObject().setProperty("capturedTarget", editor.internalId.toString());
        QVERIFY(!engine.evaluate("var calls=[]; function callDBus(){ calls.push(Array.from(arguments)); if(arguments[3] === 'PlacementTarget') arguments[4](capturedTarget); }").isError());
        QFile script(QStringLiteral(SAYLINE_SOURCE_DIR) + "/packaging/focus.js");
        QVERIFY(script.open(QIODevice::ReadOnly));
        auto source = script.readAll();
        source.replace("@APP_PID@", "1001");
        source.replace("@DBUS_OWNER@", ":1.123");
        source.replace("@BRIDGE_TOKEN@", "private-test-token");
        const auto result = engine.evaluate(QString::fromUtf8(source));
        QVERIFY2(!result.isError(), qPrintable(result.toString()));
        QVERIFY(overlay.keepAbove());
        QVERIFY(overlay.skipTaskbar);
        // Centred on the captured target's output, hung from the top of its usable area.
        QCOMPARE(overlay.frameGeometry, QRectF(1920 + (2560 - 700) / 2, 100, 700, 600));
        overlay.frameGeometry.moveTopLeft({200, 300});
        QVERIFY(!editor.keepAbove());
        const auto focus = engine.evaluate("calls.find(c => c[3] === 'Focus')");
        QCOMPARE(focus.property(0).toString(), QString(":1.123"));
        QCOMPARE(focus.property(5).toString(), QString("dev.zed.Zed"));
        QCOMPARE(focus.property(6).toString(), QString("private-test-token"));
        QVERIFY(engine.evaluate("calls.filter(c => c[3] === 'Focus' || c[3] === 'BridgeEvent')"
                                ".every(c => c[6] === 'private-test-token')").toBool());
        QVERIFY(engine.evaluate("calls.some(c => c[3] === 'BridgeEvent' && c[4] === 'ready')").toBool());
        QVERIFY(!engine.evaluate("calls.some(c => c[4] === 'error')").toBool());
        overlay.setMinimized(true);
        QVERIFY(!overlay.minimized());
        overlay.setKeepAbove(false);
        QVERIFY(overlay.keepAbove());
        emit workspace.windowActivated(&editor);
        QCOMPARE(overlay.frameGeometry.topLeft(), QPointF(200, 300));
        QCOMPARE(engine.evaluate("calls.filter(c => c[3] === 'Focus').length").toInt(), 2);
    }
};
QTEST_GUILESS_MAIN(BridgeEngineTest)
#include "bridge_engine_test.moc"
