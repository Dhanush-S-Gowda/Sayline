// Per-process bridge: use the app's PID to identify its surface, even when
// Wayland reports a different resourceClass. Never redirect focus to the overlay.
var owner = "@DBUS_OWNER@";
var token = "@BRIDGE_TOKEN@";
var appPid = Number("@APP_PID@");
var watched = {};
var places = {};  // where each notch surface belongs
var lastUsed = null;  // the window in use before the notch
var givingBack = false;
var reported = null;  // the window id the app has
var takenFrom = null;  // the own window the focus was last taken from
function event(kind, details) {
    callDBus(owner, "/Sayline", "org.sayline.Sayline", "BridgeEvent", kind, details, token, function() {});
}
function isOwn(window) {
    if (!window) return false;
    if (Number(window.pid) === appPid) return true;
    var name = String(window.resourceClass).toLowerCase();
    return name === "org.sayline.sayline" || name === "sayline";
}
// The words and setup windows are ordinary windows of the app, known by their titles.
function isOrdinary(window) {
    if (!isOwn(window)) return false;
    var caption = String(window.caption);
    return caption.indexOf("Sayline words") === 0 || caption.indexOf("Sayline setup") === 0;
}
function isOverlay(window) { return isOwn(window) && !isOrdinary(window); }
function enforceOverlay(window) {
    window.keepAbove = true;
    window.minimized = false;
    window.skipTaskbar = true;
    window.skipPager = true;
    window.skipSwitcher = true;
    window.desktops = [];
    // No frame, and no close animation of KWin's on top of the app's own.
    if ("noBorder" in window) window.noBorder = true;
    if ("skipsCloseAnimation" in window) window.skipsCloseAnimation = true;
}
function findWindow(id) {
    var windows = workspace.stackingOrder;
    for (var i = 0; i < windows.length; ++i)
        if (String(windows[i].internalId) === id) return windows[i];
    return null;
}
// KWin 6.8 may centre a new surface after it was placed here: put it back,
// but only at first, so that a lost monitor can move it, and never without end.
function keepPlace(window) {
    var place = places[String(window.internalId)], geometry = window.frameGeometry;
    if (!place || !isOverlay(window) || place.tries <= 0 || Date.now() > place.until) return;
    if (Math.round(geometry.x) === place.x && Math.round(geometry.y) === place.y) return;
    --place.tries;
    window.frameGeometry = {x: place.x, y: place.y, width: geometry.width, height: geometry.height};
}
function placeOverlay(window, targetId) {
    // The surface can disappear while this asynchronous D-Bus call is pending,
    // or turn out to be an ordinary window.
    if (!findWindow(String(window.internalId)) || !isOverlay(window)) return;
    var target = findWindow(targetId);
    if (!target || isOverlay(target)) target = workspace.activeWindow;
    if (!target || isOverlay(target)) target = window;
    // WorkArea spans ALL outputs; MaximizeArea is output-local and excludes panels.
    var area = workspace.clientArea(KWin.MaximizeArea, target);
    var id = String(window.internalId), geometry = window.frameGeometry;
    places[id] = {x: Math.round(area.x + (area.width - geometry.width) / 2), y: Math.round(area.y),
                  tries: 5, until: Date.now() + 3000};
    keepPlace(window);
    event("overlay_placed", JSON.stringify({target: String(target.internalId),
          area: {x: area.x, y: area.y, width: area.width, height: area.height},
          x: window.frameGeometry.x, y: window.frameGeometry.y}));
}
function configureOverlay(window) {
    if (!isOverlay(window)) return;
    try {
        enforceOverlay(window);
        var id = String(window.internalId);
        if (!watched[id]) {
            watched[id] = true;
            // The captured shortcut target survives cold D-Bus activation. Read it
            // on each new surface so a warm reopen can use a different monitor.
            callDBus(owner, "/Sayline", "org.sayline.Sayline", "PlacementTarget", function(targetId) {
                try { placeOverlay(window, targetId); }
                catch (error) { event("error", "Overlay placement: " + String(error)); }
            });
            if (window.minimizedChanged) window.minimizedChanged.connect(function() {
                if (window.minimized && isOverlay(window)) window.minimized = false;
            });
            if (window.keepAboveChanged) window.keepAboveChanged.connect(function() {
                if (!window.keepAbove && isOverlay(window)) window.keepAbove = true;
            });
            if (window.frameGeometryChanged) window.frameGeometryChanged.connect(function() { keepPlace(window); });
            if (window.captionChanged) window.captionChanged.connect(function() {
                if (isOrdinary(window)) release(window);
            });
            event("overlay_configured", JSON.stringify({pid: Number(window.pid),
                  window: id, resourceClass: String(window.resourceClass), keepAbove: window.keepAbove}));
        }
    } catch (error) {
        event("error", "Overlay configuration: " + String(error));
    }
}
// Its title came late, after it was taken for the notch: make it ordinary again.
function release(window) {
    try {
        window.keepAbove = false;
        window.skipTaskbar = false;
        window.skipPager = false;
        window.skipSwitcher = false;
        if (workspace.currentDesktop) window.desktops = [workspace.currentDesktop];
        if ("noBorder" in window) window.noBorder = false;
        if ("skipsCloseAnimation" in window) window.skipsCloseAnimation = false;
        if (takenFrom === window) {
            takenFrom = null;
            workspace.activeWindow = window;
        }
        if (workspace.activeWindow === window) reportFocus(window);
    } catch (error) {
        event("error", "Own window: " + String(error));
    }
}
// The desktop, panels and the like take no pasted text: they count as no app.
// Neither do the app's own windows: a dictation must not end up in them.
function appId(window) {
    var app = window && !(isOrdinary(window) || window.desktopWindow || window.dock || window.splash || window.onScreenDisplay
                          || window.notification || window.criticalNotification);
    return app ? String(window.internalId) : "";
}
function sendFocus(window) {
    reported = appId(window);
    callDBus(owner, "/Sayline", "org.sayline.Sayline", "Focus",
             reported, reported ? String(window.resourceClass) : "", token, function() {});
}
function reportFocus(window) {
    if (isOverlay(window)) { takenFrom = window; giveFocusBack(lastUsed); return; }
    if (window) lastUsed = window;
    sendFocus(window);
}
// The notch never keeps the focus, though the compositor may hand it over.
function giveFocusBack(previous) {
    if (givingBack) return;  // never chase an activation we caused
    var usable = previous && !isOverlay(previous) && findWindow(String(previous.internalId))
        && !previous.minimized
        && (!previous.desktops || !previous.desktops.length || !workspace.currentDesktop
            || previous.desktops.indexOf(workspace.currentDesktop) >= 0);
    if (usable) {
        givingBack = true;
        workspace.activeWindow = previous;
        givingBack = false;
        lastUsed = previous;
    }
    var back = usable && !isOverlay(workspace.activeWindow) ? previous : null;
    if (appId(back) !== reported) sendFocus(back);
}
workspace.windowAdded.connect(configureOverlay);
workspace.windowActivated.connect(function(window) {
    // Report focus before applying presentation properties, so a compositor
    // property error cannot prevent dictation from learning its target.
    reportFocus(window);
    var windows = workspace.stackingOrder;
    for (var i = 0; i < windows.length; ++i) configureOverlay(windows[i]);
});
var initialWindows = workspace.stackingOrder;
for (var i = 0; i < initialWindows.length; ++i) configureOverlay(initialWindows[i]);
// The report goes first: a waiting session starts at "ready".
function start(targetId) {
    if (isOverlay(workspace.activeWindow)) giveFocusBack(findWindow(targetId));
    else reportFocus(workspace.activeWindow);
    event("ready", "KWin focus and overlay hooks connected");
}
// On a cold start the notch may be up already; the shortcut saw what was in use.
if (isOverlay(workspace.activeWindow))
    callDBus(owner, "/Sayline", "org.sayline.Sayline", "PlacementTarget", start);
else
    start("");
