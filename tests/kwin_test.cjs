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

// KWin 6.8 may centre the surface after it was placed: it goes back, but not for ever.
const centred = surface('centred');
centred.frameGeometryChanged = signal();
open(centred);
for (let i = 1; i <= 5; ++i) {  // the first placement was one of five tries
    centred.frameGeometry = {x: 610, y: 196, width: 700, height: 600};
    centred.frameGeometryChanged.emit();
    at(centred, 610, i < 5 ? 0 : 196, `put back, time ${i}`);
}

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
// --- NOTCH_SPEC "Focus": the notch never keeps the focus ---
const external = {x: 1920, y: 100, width: 2560, height: 1400};
const helper = fs.readFileSync(path.join(root, 'packaging/focus.js'), 'utf8');
// A fresh KWin with its own windows. `async` delays replies and activation
// signals until flush(), as the real compositor does.
function desktop({active = null, target = '', async = false}) {
    const app = (id, resourceClass, more = {}) =>
        ({internalId: id, resourceClass, area: laptop, desktopWindow: false, dock: false, ...more});
    const w = {
        editor: app('editor', 'dev.zed.Zed', {area: external}),
        browser: app('browser', 'firefox'),
        shell: app('shell', 'plasmashell'),                              // an ordinary window of the shell
        desk: app('desk', 'plasmashell', {desktopWindow: true, area: external}),
        panel: app('panel', 'plasmashell', {dock: true, area: external}),
        notch: {...surface('notch', 'org.sayline.Sayline'), desktopWindow: false, dock: false},
    };
    const windows = Object.values(w);
    const added = signal(), removed = signal(), activated = signal(), calls = [], sets = [], queue = [];
    const later = fn => async ? queue.push(fn) : fn();
    let current = active ? w[active] : null;
    const activate = window => { current = window; later(() => activated.emit(window)); };
    const flush = () => {
        for (let n = 0; queue.length; ++n) {
            assert(n < 100, 'activation loop');
            queue.shift()();
        }
    };
    let depth = 0;
    vm.runInNewContext(helper, {
        workspace: {windowAdded: added, windowRemoved: removed, windowActivated: activated, stackingOrder: windows,
            windowList: () => windows,
            get activeWindow() { return current; },
            set activeWindow(window) {
                sets.push(window && window.internalId);
                assert(sets.length < 20 && ++depth < 10, 'activation loop');
                activate(window);
                --depth;
            },
            clientArea: (kind, window) => kind === 1 ? (window.area || laptop) : {x: 0, y: 0, width: 4480, height: 1500}},
        KWin: {WorkArea: 0, MaximizeArea: 1},
        callDBus: (...args) => {
            calls.push(args);
            const reply = args.at(-1);
            if (typeof reply === 'function') later(() => reply(args[3] === 'PlacementTarget' ? target : undefined));
        }
    });
    flush();
    const reports = () => calls.filter(c => c[3] === 'Focus').map(c => [String(c[4]), String(c[5])]);
    const open = (name, window) => { w[name] = window; windows.push(window); added.emit(window); flush(); return window; };
    return {w, calls, sets, reports, open, flush,
        last: () => reports().at(-1),
        use: name => { activate(w[name]); flush(); },
        close: name => { windows.splice(windows.indexOf(w[name]), 1); removed.emit(w[name]); flush(); },
        current: () => current && current.internalId};
}
const none = ['', ''];
const noNotch = (d, label) => assert(!d.reports().some(([id, cls]) => id === 'notch' || /sayline/i.test(cls)),
    `${label}: the notch was reported: ${JSON.stringify(d.reports())}`);
const beforeReady = d => {
    const ready = d.calls.findIndex(c => c[3] === 'BridgeEvent' && c[4] === 'ready');
    const report = d.calls.findIndex(c => c[3] === 'Focus' && c[4] === '' && c[5] === '');
    assert(ready >= 0, 'the helper never reported ready');
    assert(report >= 0 && report < ready, `"no app" must be reported before ready: ${JSON.stringify(d.calls.map(c => c.slice(3, 6)))}`);
};
const onExternal = d => assert.deepEqual([d.w.notch.frameGeometry.x, d.w.notch.frameGeometry.y],
    [1920 + (2560 - 700) / 2, 100], 'the notch is not on the monitor of the target');

const cases = [];
const check = (name, body) => { for (const async of [false, true]) cases.push([`${name}${async ? ' (async)' : ''}`, () => body(async)]); };
check('notch active at start: the target is activated again and reported', async => {
    const d = desktop({active: 'notch', target: 'editor', async});
    assert.equal(d.current(), 'editor');
    assert.deepEqual(d.sets, ['editor']);
    assert.deepEqual(d.last(), ['editor', 'dev.zed.Zed']);
    noNotch(d, 'start');
    onExternal(d);
    assert(d.calls.some(c => c[3] === 'BridgeEvent' && c[4] === 'ready'));
});
for (const [label, target] of [['no target', ''], ['a closed target', 'gone']])
    check(`notch active at start, ${label}: no app, reported before ready`, async => {
        const d = desktop({active: 'notch', target, async});
        assert.deepEqual(d.last(), none);
        assert(d.reports().every(([id, cls]) => !id && !cls), JSON.stringify(d.reports()));
        beforeReady(d);
    });
for (const target of ['desk', 'panel'])
    check(`notch active at start, the target is the ${target}: no app, placed there`, async => {
        const d = desktop({active: 'notch', target, async});
        assert.deepEqual(d.last(), none);
        noNotch(d, target);
        onExternal(d);
    });
for (const active of ['desk', 'panel']) {
    check(`the ${active} is active at start: no app, placed on its monitor`, async => {
        const d = desktop({active, target: active, async});
        assert(d.reports().every(([id, cls]) => !id && !cls), JSON.stringify(d.reports()));
        onExternal(d);
    });
    check(`the ${active} is activated after an app: no app`, async => {
        const d = desktop({active: 'browser', target: 'browser', async});
        assert.deepEqual(d.last(), ['browser', 'firefox']);
        d.use(active);
        assert.deepEqual(d.last(), none);
        assert.deepEqual(d.sets, [], 'nothing is to be activated');
        d.use('notch');  // the window used before it is not an app
        assert.deepEqual(d.last(), none);
        noNotch(d, active);
    });
}
check('an ordinary window of plasmashell is an app', async => {
    const d = desktop({active: 'shell', target: 'shell', async});
    assert.deepEqual(d.last(), ['shell', 'plasmashell']);
    d.use('desk');
    d.use('shell');
    assert.deepEqual(d.last(), ['shell', 'plasmashell']);
});
check('notch activated later: the last used window comes back once', async => {
    const d = desktop({active: 'browser', target: 'browser', async});
    d.use('editor');
    d.use('notch');
    assert.equal(d.current(), 'editor');
    assert.deepEqual(d.sets, ['editor']);
    assert.deepEqual(d.last(), ['editor', 'dev.zed.Zed']);
    d.use('browser');
    d.use('notch');
    assert.equal(d.current(), 'browser');
    assert.deepEqual(d.sets, ['editor', 'browser']);
    assert.deepEqual(d.last(), ['browser', 'firefox']);
    noNotch(d, 'later');
});
check('notch activated and nothing was used before: no app', async => {
    const d = desktop({active: null, target: '', async});
    d.use('notch');
    assert(d.reports().every(([id, cls]) => !id && !cls), JSON.stringify(d.reports()));
    assert(d.sets.length === 0, JSON.stringify(d.sets));
});
check('notch activated after the last used window closed: no app', async => {
    const d = desktop({active: 'browser', target: 'browser', async});
    d.close('browser');
    d.use('notch');
    assert(!d.sets.includes('browser'), 'a closed window was activated');
    assert.deepEqual(d.last(), none);
});
// The words window: an ordinary window of the app, never the notch and never a target.
const wordsSurface = caption => ({internalId: 'words', resourceClass: 'org.sayline.Sayline', caption,
    desktopWindow: false, dock: false, frameGeometry: {x: 40, y: 50, width: 420, height: 520},
    captionChanged: signal()});
const untouched = (window, label) => {
    assert(!window.keepAbove && !window.skipTaskbar && !window.skipSwitcher && !window.skipPager, `${label}: kept above or hidden`);
    assert.deepEqual([window.frameGeometry.x, window.frameGeometry.y], [40, 50], `${label}: moved`);
};
for (const title of ['Sayline words', 'Sayline setup'])
check(`"${title}" stays ordinary, is no app while active, then apps are as usual`, async => {
    const d = desktop({active: 'browser', target: 'browser', async});
    const words = d.open('words', wordsSurface(title));
    d.use('words');
    untouched(words, title);
    assert.deepEqual(d.last(), none);
    assert.deepEqual(d.sets, [], 'the focus was taken from it');
    d.use('notch');  // the window used before the notch is this one
    assert.equal(d.current(), 'words');
    assert.deepEqual(d.last(), none);
    d.close('words');
    d.use('editor');
    assert.deepEqual(d.last(), ['editor', 'dev.zed.Zed']);
});
check('a title set after the window was added', async => {
    const d = desktop({active: 'browser', target: 'browser', async});
    const words = d.open('words', wordsSurface(''));
    d.use('editor');
    d.use('words');  // still taken for the notch
    words.frameGeometry = {x: 40, y: 50, width: 420, height: 520};
    words.caption = 'Sayline words';
    words.captionChanged.emit();
    d.flush();
    assert(!words.keepAbove && !words.skipTaskbar && !words.skipSwitcher && !words.skipPager, 'still the notch');
    assert.equal(d.current(), 'words', 'the focus is given back to it');
    assert.deepEqual(d.last(), none);
    words.minimized = true;
    d.use('browser');
    assert.equal(words.minimized, true);
    assert.equal(words.keepAbove, false);
});
const broken = [];
for (const [name, body] of cases) {
    try { body(); } catch (error) { broken.push(`${name}: ${error.message.split('\n').slice(0, 4).join(' | ')}`); }
}
if (broken.length) {
    console.error(broken.join('\n'));
    console.error(`${broken.length} of ${cases.length} focus cases failed`);
    process.exit(1);
}
console.log(`KWin overlay policy, ${cases.length} focus cases and activation shortcut checks passed`);
