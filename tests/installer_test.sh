#!/usr/bin/env bash
# Isolated installer fixtures; never contact the desktop or write installed files.
set -euo pipefail
source_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
fixture="$(mktemp -d /tmp/sayline-installer-test.XXXXXX)"
trap '/usr/bin/rm -rf -- "$fixture"' EXIT
mkdir -p "$fixture/scripts" "$fixture/bin" "$fixture/build"
cp "$source_dir/scripts/install-kde.sh" "$fixture/scripts/install-kde.sh"
cat > "$fixture/bin/qdbus6" <<'MOCK'
#!/usr/bin/env bash
set -eu
printf '%s\n' "$3" >> "$SAYLINE_TEST_LOG"
case "$3" in
    org.freedesktop.DBus.NameHasOwner)
        if [[ "$SAYLINE_TEST_MODE" == migrate && "$4" == org.nemodict.NeMoDict && ! -f "$SAYLINE_TEST_LOG.stopped" ]]; then echo true; else echo false; fi ;;
    org.nemodict.NeMoDict.Quit) touch "$SAYLINE_TEST_LOG.stopped" ;;
    org.freedesktop.DBus.ListActivatableNames)
        echo org.freedesktop.DBus
        if [[ "$SAYLINE_TEST_MODE" != missing ]]; then echo org.sayline.Sayline; fi ;;
    org.kde.kwin.Scripting.isScriptLoaded) echo true ;;
esac
MOCK
chmod +x "$fixture/bin/qdbus6"
for command_name in cmake kwriteconfig6 nemo-speech ydotool wl-copy wl-paste systemctl; do
    printf '#!/bin/sh\nexit 0\n' > "$fixture/bin/$command_name"
    chmod +x "$fixture/bin/$command_name"
done
cat > "$fixture/build/sayline" <<'MOCK'
#!/usr/bin/env bash
[[ "$1" == --migrate-state ]]
printf '%s\n' state-migration >> "$SAYLINE_TEST_LOG"
MOCK
chmod +x "$fixture/build/sayline"
cat > "$fixture/bin/cmake" <<'MOCK'
#!/usr/bin/env bash
printf 'cmake %s\n' "$*" >> "$SAYLINE_TEST_LOG"
MOCK
chmod +x "$fixture/bin/cmake"
cat > "$fixture/bin/unlink" <<'MOCK'
#!/usr/bin/env bash
# Never remove a real installed binary from this fixture.
printf '%s\n' remove-old-executable >> "$SAYLINE_TEST_LOG"
MOCK
chmod +x "$fixture/bin/unlink"
# Only the fakes and plain file tools: "missing" must really mean missing.
mkdir -p "$fixture/sys"
for tool in bash sh env mkdir mv rm cp ln cat mktemp dirname basename stat wc cut awk sed grep head tail tr chmod \
            install touch printf test uname readlink realpath date sleep find sort id nproc timeout xargs tee; do
    found="$(command -v "$tool" || true)"
    if [[ "$found" == /* ]]; then ln -s "$found" "$fixture/sys/$tool"; fi
done
export PATH="$fixture/bin:$fixture/sys"
export XDG_RUNTIME_DIR="$fixture/runtime" XDG_CONFIG_HOME="$fixture/config" XDG_DATA_HOME="$fixture/data"
export XDG_STATE_HOME="$fixture/state" XDG_CACHE_HOME="$fixture/cache"
mkdir -p "$XDG_RUNTIME_DIR"
unset YDOTOOL_SOCKET DISPLAY WAYLAND_DISPLAY
export DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/sayline-test-bus
# Safety: refuse to run if the installer could reach a real desktop tool.
for tool in qdbus6 kwriteconfig6 nemo-speech ydotool wl-copy wl-paste systemctl cmake unlink; do
    [[ "$(command -v "$tool")" == "$fixture/bin/$tool" ]] || { echo "SAFETY: real $tool would be run" >&2; exit 1; }
done
export HOME="$fixture/home"
export SAYLINE_TEST_LOG="$fixture/calls"
unset SAYLINE_INSTALL_PREFIX

export SAYLINE_TEST_MODE=registered
bash "$fixture/scripts/install-kde.sh" > "$fixture/output" 2> "$fixture/error"
reload_line=0
list_line=0
line_number=0
while IFS= read -r method; do
    ((line_number+=1))
    case "$method" in
        org.freedesktop.DBus.ReloadConfig) if [[ "$reload_line" == 0 ]]; then reload_line="$line_number"; fi ;;
        org.freedesktop.DBus.ListActivatableNames) list_line="$line_number" ;;
    esac
done < "$SAYLINE_TEST_LOG"
[[ "$reload_line" -gt 0 && "$reload_line" -lt "$list_line" ]]
output="$(cat "$fixture/output")"
[[ "$output" == *'Installed: Sayline activation'* ]]
calls="$(cat "$SAYLINE_TEST_LOG")"
[[ "$calls" == *'org.kde.kwin.Scripting.isScriptLoaded'* ]]
[[ "$calls" == *'remove-old-executable'* ]]
printf '%s\n' 'PASS: reload before activation discovery; verify KWin script.'
# Matching cache and existing binary must still rebuild changed sources/assets.
printf 'CMAKE_HOME_DIRECTORY:INTERNAL=%s\n' "$fixture" > "$fixture/build/CMakeCache.txt"
: > "$SAYLINE_TEST_LOG"
bash "$fixture/scripts/install-kde.sh" > "$fixture/output" 2> "$fixture/error"
calls="$(cat "$SAYLINE_TEST_LOG")"
[[ "$calls" == *'cmake --build '* ]]
printf '%s\n' 'PASS: existing cached binary still triggers a build.'


: > "$SAYLINE_TEST_LOG"
export SAYLINE_TEST_MODE=missing
if bash "$fixture/scripts/install-kde.sh" > "$fixture/output" 2> "$fixture/error"; then
    printf '%s\n' 'FAIL: installer accepted missing activation.' >&2
    exit 1
fi
error="$(cat "$fixture/error")"
output="$(cat "$fixture/output")"
calls="$(cat "$SAYLINE_TEST_LOG")"
[[ "$error" == *'has not registered Sayline'* ]]
[[ "$output" != *'Installed:'* ]]
[[ "$calls" != *'org.kde.KWin.reconfigure'* ]]
[[ "$calls" != *'remove-old-executable'* ]]
printf '%s\n' 'PASS: missing activation fails before claiming success.'

: > "$SAYLINE_TEST_LOG"
export SAYLINE_TEST_MODE=migrate
bash "$fixture/scripts/install-kde.sh" > "$fixture/output" 2> "$fixture/error"
calls="$(cat "$SAYLINE_TEST_LOG")"
[[ "$calls" == *'org.nemodict.NeMoDict.Quit'* ]]
[[ "$calls" == *'state-migration'* ]]
[[ "$calls" == *'cmake -S '* ]]
[[ "$calls" == *'remove-old-executable'* ]]
printf '%s\n' 'PASS: stop the previous app through its stable bus name before migration.'

# --- ydotool is optional: missing or unreachable, the installation goes on ---
export SAYLINE_TEST_MODE=registered
install_now() {
    : > "$SAYLINE_TEST_LOG"
    status=0
    bash "$fixture/scripts/install-kde.sh" > "$fixture/output" 2> "$fixture/error" || status=$?
}
one_line_about_ydotool() {
    local lines
    lines="$(cat "$fixture/output" "$fixture/error" | grep -ci ydotool || true)"
    [[ "$lines" == 1 ]] || { echo "FAIL: $1: $lines lines about ydotool, not one:" >&2
                             cat "$fixture/output" "$fixture/error" >&2; exit 1; }
}
expect_installed() {
    [[ "$status" == 0 && "$(cat "$fixture/output")" == *'Installed:'* ]] || {
        echo "FAIL: $1 stopped the installation (status $status):" >&2
        cat "$fixture/output" "$fixture/error" >&2; exit 1; }
    one_line_about_ydotool "$1"
}

mv "$fixture/bin/ydotool" "$fixture/ydotool.aside"
install_now
expect_installed 'a missing ydotool'
printf '%s\n' 'PASS: without ydotool the installation completes and says so once.'

# Installed, but no daemon answers: the tool fails and so does its service.
printf '#!/bin/sh\necho "failed to connect socket" >&2\nexit 2\n' > "$fixture/bin/ydotool"
chmod +x "$fixture/bin/ydotool"
cp "$fixture/bin/systemctl" "$fixture/systemctl.aside"
printf '#!/bin/sh\ncase "$*" in *ydotool*) exit 3 ;; esac\nexit 0\n' > "$fixture/bin/systemctl"
printf '#!/bin/sh\nexit 1\n' > "$fixture/bin/pgrep"
chmod +x "$fixture/bin/pgrep"
install_now
expect_installed 'an unreachable ydotool daemon'
printf '%s\n' 'PASS: an unreachable ydotool daemon does not stop the installation.'
cp "$fixture/systemctl.aside" "$fixture/bin/systemctl"
cp "$fixture/ydotool.aside" "$fixture/bin/ydotool"

# --- every other requirement still stops it ---
for required in cmake qdbus6 kwriteconfig6 nemo-speech wl-copy wl-paste; do
    mv "$fixture/bin/$required" "$fixture/$required.aside"
    install_now
    [[ "$status" != 0 && "$(cat "$fixture/output")" != *'Installed:'* ]] || {
        echo "FAIL: installed although $required is missing" >&2; exit 1; }
    mv "$fixture/$required.aside" "$fixture/bin/$required"
done
printf '%s\n' 'PASS: each other missing requirement stops the installation.'
