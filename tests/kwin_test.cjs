const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');
const root = path.join(__dirname, '..');
function signal() {
    const callbacks = [];
    return {connect: callback => callbacks.push(callback), emit: value => callbacks.forEach(fn => fn(value))};
}
// The surface the app creates: fixed size, hung from the top edge of the usable
// area of the captured target's output, centred there (NOTCH_SPEC, "Window").
const surface = (id, resourceClass = 'sayline') =>
    ({resourceClass, internalId: id, frameGeometry: {x: 0, y: 0, width: 700, height: 600}});
// Every write to a window that is not ours is recorded.
const touched = [];
const foreign = window => new Proxy(window, {
    set(target, key, value) { touched.push(`${target.internalId}.${String(key)}`); target[key] = value; return true; }
});
const laptop = {x: 0, y: 0, width: 1920, height: 1080};
const editorWindow = {resourceClass: 'dev.zed.Zed', internalId: 'editor', area: {x: 1920, y: 100, width: 2560, height: 1400}};
const editor = foreign(editorWindow);
const otherEditor = foreign({resourceClass: 'dev.zed.Zed', internalId: 'other', area: laptop});
const overlay = surface('overlay', 'org.sayline.Sayline');
let capturedTarget = 'editor';
let active = otherEditor;
const windows = [editor, otherEditor, overlay];
const added = signal(), activated = signal(), calls = [], placements = [];
vm.runInNewContext(fs.readFileSync(path.join(root, 'packaging/focus.js'), 'utf8'), {
    workspace: {windowAdded: added, windowActivated: activated, stackingOrder: windows,
        get activeWindow() { return active; },
        clientArea: (kind, target) => kind === 1 ? (target.area || laptop) : {x: 0, y: 0, width: 4480, height: 1500}},
    KWin: {WorkArea: 0, MaximizeArea: 1},
    callDBus: (...args) => {
        calls.push(args);
        if (args[3] === 'PlacementTarget') args[4](capturedTarget);
    }
});
const open = window => { windows.push(window); added.emit(window); return window; };
const at = (window, x, y, message) => {
    assert.deepEqual({x: window.frameGeometry.x, y: window.frameGeometry.y}, {x, y}, message);
    assert.equal(window.frameGeometry.width, 700, 'the surface is never resized');
    assert.equal(window.frameGeometry.height, 600, 'the surface is never resized');
};
assert.equal(overlay.keepAbove, true);
assert.equal(overlay.skipTaskbar, true);
assert.equal(overlay.skipSwitcher, true);
assert.equal(overlay.skipPager, true);
assert.deepEqual(Array.from(overlay.desktops), []);
// Captured target on the external output, not the laptop that is active now.
at(overlay, 1920 + (2560 - 700) / 2, 100);
assert.equal(calls.find(call => call[3] === 'Focus')[5], 'dev.zed.Zed');

const focusCount = () => calls.filter(call => call[3] === 'Focus').length;
const before = focusCount();
activated.emit(overlay);
assert.equal(focusCount(), before, 'the overlay must never become the paste target');

// Placement is applied once per surface: later events do not move it.
overlay.frameGeometry = {x: 200, y: 300, width: 700, height: 600};
overlay.keepAbove = false;
overlay.minimized = true;
activated.emit(editor);
activated.emit(otherEditor);
added.emit(overlay);
assert.equal(overlay.minimized, false);
assert.equal(overlay.keepAbove, true, 'stacking is reasserted on focus changes');
at(overlay, 200, 300);
assert.equal(calls.filter(call => call[3] === 'PlacementTarget').length, 1);

capturedTarget = 'other';
at(open(surface('second')), (1920 - 700) / 2, 0, 'a new surface can target another output');

editorWindow.area = {x: -2560, y: -200, width: 1600, height: 900};
capturedTarget = 'editor';
at(open(surface('negative')), -2560 + (1600 - 700) / 2, -200, 'negative origins');

editorWindow.area = {x: 1920, y: 32, width: 1365, height: 768};  // panel at the top, odd width
at(open(surface('panel')), Math.round(1920 + (1365 - 700) / 2), 32, 'below a top panel, whole pixels');

capturedTarget = 'closed-window';  // gone: fall back to the active window's output
active = otherEditor;
at(open(surface('fallback')), 610, 0);

// A window of another app is left completely alone, even when it appears later.
open(foreign({resourceClass: 'org.kde.dolphin', internalId: 'files', area: laptop,
              frameGeometry: {x: 5, y: 6, width: 800, height: 500}}));
assert.deepEqual(touched, [], 'another window was changed');

// Every report into the app carries the private token.
const reports = calls.filter(call => call[3] === 'Focus' || call[3] === 'BridgeEvent');
assert(reports.length >= 5);
for (const call of reports) assert.equal(call[6], '@BRIDGE_TOKEN@', call[3]);
for (const call of calls) {
    assert(['Focus', 'BridgeEvent', 'PlacementTarget'].includes(call[3]), `unexpected call ${call[3]}`);
    assert.equal(call[0], '@DBUS_OWNER@', 'calls go to this process, not to a well-known name');
}
assert(!calls.some(call => call[3] === 'BridgeEvent' && call[4] === 'error'),
       JSON.stringify(calls.filter(call => call[4] === 'error')));
let shortcut;
vm.runInNewContext(fs.readFileSync(path.join(root, 'packaging/kwin-shortcut/contents/code/main.js'), 'utf8'), {
    registerShortcut: (...args) => { shortcut = args; },
    workspace: {activeWindow: editor},
    callDBus: (...args) => calls.push(args)
});
assert.equal(shortcut[2], 'Ctrl+Space');
shortcut[3]();
assert.deepEqual(calls.at(-1), ['org.sayline.Sayline', '/Sayline', 'org.sayline.Sayline', 'ToggleOnWindow', 'editor']);
console.log('KWin overlay policy and activation shortcut checks passed');
