#!/usr/bin/env bash
# Play every case of the notch at the top of the screen. Records and types nothing.
# Usage: scripts/preview.sh [path/to/sayline]     Ctrl+C stops it.
set -euo pipefail
project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
app="${1:-$project_dir/build/sayline}"
qdbus_bin=""
for candidate in qdbus6 qdbus /usr/lib64/qt6/bin/qdbus /usr/lib/qt6/bin/qdbus; do
    if command -v "$candidate" >/dev/null 2>&1; then qdbus_bin="$candidate"; break; fi
done
if [[ -z "$qdbus_bin" ]]; then printf '%s\n' 'This needs Plasma 6 and Qt qdbus.' >&2; exit 1; fi
kwin() { "$qdbus_bin" org.kde.KWin "$@"; }
script="$(mktemp "${TMPDIR:-/tmp}/sayline-preview.XXXXXX.js")"
app_pid=""
cleanup() {
    if [[ -n "$app_pid" ]]; then kill "$app_pid" 2>/dev/null || true; fi
    kwin /Scripting org.kde.kwin.Scripting.unloadScript sayline-preview >/dev/null 2>&1 || true
    rm -f -- "$script"
}
trap cleanup EXIT
trap 'exit 0' INT TERM
"$app" --preview &
app_pid=$!
# A Wayland app cannot place itself; ask KWin to, for this process only.
cat > "$script" <<JS
function place(window) {
    if (!window || Number(window.pid) !== $app_pid) return;
    window.keepAbove = true;
    window.skipTaskbar = true;
    window.skipPager = true;
    window.skipSwitcher = true;
    var area = workspace.clientArea(KWin.MaximizeArea, window);
    var size = window.frameGeometry;
    window.frameGeometry = {x: Math.round(area.x + (area.width - size.width) / 2), y: Math.round(area.y),
                            width: size.width, height: size.height};
}
workspace.windowAdded.connect(place);
workspace.stackingOrder.forEach(place);
JS
kwin /Scripting org.kde.kwin.Scripting.unloadScript sayline-preview >/dev/null
id="$(kwin /Scripting org.kde.kwin.Scripting.loadScript "$script" sayline-preview)"
kwin "/Scripting/Script$id" org.kde.kwin.Script.run
wait "$app_pid"
