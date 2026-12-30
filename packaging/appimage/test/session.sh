# shellcheck shell=bash
result() { printf 'RESULT %s %s %s\n' "$1" "$2" "$3"; }
a="$HOME/My Apps/Sayline test.AppImage"
run() { "$a" --appimage-extract-and-run "$@"; }
printf 'load-module module-null-sink sink_name=fake\nload-module module-native-protocol-unix\nload-module module-remap-source master=fake.monitor source_name=mic\nset-default-source mic\n' > /tmp/run/pulse.pa
pulseaudio -n -F /tmp/run/pulse.pa --exit-idle-time=-1 --use-pid-file=false >"$HOME/pulse.log" 2>&1 &
env -u WAYLAND_DISPLAY -u QT_QPA_PLATFORM kwin_wayland --virtual --width 1280 --height 800 --no-lockscreen \
    -s nested-0 >"$HOME/kwin.log" 2>&1 &
for _ in $(seq 200); do
    [ -S /tmp/run/nested-0 ] && dbus-send --session --print-reply --dest=org.freedesktop.DBus / \
        org.freedesktop.DBus.NameHasOwner string:org.kde.KWin 2>/dev/null | grep -q true && break
    sleep 0.1
done
sleep 40  # a KWin that has only just started does not see scripts added now
# The bundled qdbus, so that the test needs no Qt tools of the distribution.
(cd /tmp/run && "$a" --appimage-extract >/dev/null)
qdbus() { /tmp/run/squashfs-root/usr/bin/qdbus "$@"; }
kwin_version=$(kwin_wayland --version 2>/dev/null | tail -1)
result kwin INFO "$kwin_version"
files() { (cd "$HOME" && find . \( -type f -o -type l -o -type d \) ! -path './fakes*' ! -path './My Apps*' \
    ! -path './.cache*' ! -name '*.log' ! -name 'child-env.*' ! -name selection | sort); }

out=$(run --check 2>&1); code=$?; printf '%s\n' "$out"
if [ $code = 0 ]; then result check-session PASS "exit 0"; else result check-session FAIL "exit $code: $(printf '%s' "$out" | grep MISSING | tr '\n' ';')"; fi

files > /tmp/run/before
run --install > "$HOME/install.log" 2>&1; code=$?; cat "$HOME/install.log"
service="$XDG_DATA_HOME/dbus-1/services/org.sayline.Sayline.service"
if [ $code = 0 ] && grep -qx "Exec=\"$a\" --appimage-extract-and-run --background" "$service"; then
    result install PASS "exit 0, service points at the file (path with spaces)"
else result install FAIL "exit $code"; fi
run --install > "$HOME/install2.log" 2>&1 && result reinstall PASS "exit 0" || { result reinstall FAIL ""; cat "$HOME/install2.log"; }
[ "$(qdbus org.kde.KWin /Scripting org.kde.kwin.Scripting.isScriptLoaded sayline-shortcut)" = true ] \
    && result kwin-script PASS loaded || result kwin-script FAIL "not loaded"
run --shortcut Ctrl+Alt+D || result shortcut-set FAIL ""
for _ in $(seq 50); do grep -q '^SaylineToggle=Ctrl+Alt+D,' "$XDG_CONFIG_HOME/kglobalshortcutsrc" && break; sleep 0.2; done
if grep -q '^SaylineToggle=Ctrl+Alt+D,' "$XDG_CONFIG_HOME/kglobalshortcutsrc"; then result shortcut-change PASS "kept by KDE"
else result shortcut-change FAIL "$(grep Sayline "$XDG_CONFIG_HOME/kglobalshortcutsrc")"; fi
if run --shortcut Alt+Tab; then result shortcut-taken FAIL "accepted KWin's own"; else result shortcut-taken PASS "refused"; fi
if run --install 2>&1 | grep -qx 'Press Ctrl+Alt+D to dictate.' && grep -q '^SaylineToggle=Ctrl+Alt+D,' "$XDG_CONFIG_HOME/kglobalshortcutsrc"; then
    result shortcut-reinstall PASS "kept and named"
else result shortcut-reinstall FAIL "$(grep Sayline "$XDG_CONFIG_HOME/kglobalshortcutsrc")"; fi
run --shortcut Ctrl+Space || result shortcut-back FAIL ""
grep -q 'enable --now sayline-history-cleanup.timer' "$HOME/systemctl.log" && result timer PASS "enabled (fake systemctl)" || result timer FAIL ""

foot -e sleep 600 >"$HOME/foot.log" 2>&1 &
sleep 3
kwin_script() {  # run a KWin script; its print() output lands in kwin.log
    echo "$1" > /tmp/run/probe.js
    local id; id=$(qdbus org.kde.KWin /Scripting org.kde.kwin.Scripting.loadScript /tmp/run/probe.js sayline-probe)
    qdbus org.kde.KWin /Scripting/Script"$id" org.kde.kwin.Script.run >/dev/null; sleep 0.5
    # A script left loaded takes the number Sayline's next script would get.
    qdbus org.kde.KWin /Scripting org.kde.kwin.Scripting.unloadScript sayline-probe >/dev/null
}
log="$XDG_STATE_HOME/sayline/sayline.log"
shortcut() { qdbus org.kde.kglobalaccel /component/kwin org.kde.kglobalaccel.Component.invokeShortcut SaylineToggle >/dev/null; }
statuses() { grep '"state.change"' "$log" | grep -o '"status":"[^"]*"' | cut -d'"' -f4; }
wait_for() { for _ in $(seq 150); do eval "$1" && return 0; sleep 0.2; done; return 1; }
session() {  # name, expected last status
    : > "$HOME/keys.log"; rm -f "$HOME/selection"; : > "$log" 2>/dev/null
    shortcut
    if wait_for 'statuses 2>/dev/null | grep -q Listening'; then result "$1 listening" PASS "shortcut, D-Bus activation, microphone"
    else result "$1 listening" FAIL "$(statuses | tail -1)"; grep -E 'error|warning' "$log" | tail -5; return 1; fi
    sleep 3
    if [ -n "$3" ]; then
        kwin_script 'workspace.stackingOrder.forEach(function(w){ var g=w.frameGeometry; print("PROBE " + w.resourceClass + " " + Math.round(g.x) + " " + Math.round(g.y) + " " + Math.round(g.width) + " " + Math.round(g.height) + " " + w.keepAbove + " " + (workspace.activeWindow === w)); });'
        probe=$(grep -ai 'PROBE .*sayline' "$HOME/kwin.log" | tail -1 | sed 's/.*PROBE //')
        read -r _ x y w h above active <<< "$probe"
        if [ -n "$probe" ] && [ "$y" = 0 ] && [ $((x * 2 + w)) -ge 1278 ] && [ $((x * 2 + w)) -le 1282 ] && [ "$above" = true ] && [ "$active" = false ]; then
            result notch PASS "at x=$x y=$y ${w}x$h, keep above, not focused"
        else result notch FAIL "probe: $probe"; fi
    fi
    shortcut
    if wait_for 'statuses | grep -qE "^(Pasted|Copied, press Ctrl\+V)$"' && [ "$(statuses | grep -E '^(Pasted|Copied)' | tail -1)" = "$2" ]; then
        result "$1 end" PASS "$2"
    else result "$1 end" FAIL "$(statuses | tail -2 | tr '\n' ';')"; grep -E 'error|warning' "$log" | tail -5; fi
    cp "$log" "$HOME/$1.session.log"
    printf 'CLIPBOARD %s\n' "$(cat "$HOME/selection" 2>/dev/null)"
    printf 'KEYS %s\n' "$(cat "$HOME/keys.log")"
}
quit() { run --quit; wait_for '! qdbus | grep -q org.sayline.Sayline'; sleep 1; }

session paste Pasted notch
if grep -qi 'hello world' "$HOME/selection" && grep -q '[.?]' "$HOME/selection" && grep -q '29:1 42:1 47:1' "$HOME/keys.log"; then
    result paste-content PASS "formatted text in clipboard, terminal paste keys"
else result paste-content FAIL "$(cat "$HOME/selection") / $(cat "$HOME/keys.log")"; fi
leaks=$(cat "$HOME"/child-env.* | grep -E '^(LD_LIBRARY_PATH|QT_PLUGIN_PATH|QML_IMPORT_PATH|QML2_IMPORT_PATH|QT_QPA_PLATFORM_PLUGIN_PATH|APPDIR|APPIMAGE|ARGV0|OWD)=' | sort -u | tr '\n' ' ')
if [ -z "$leaks" ] && grep -q '^USER_MARKER=kept' "$HOME/child-env.nemo-speech"; then result child-env PASS "no AppImage or Qt variables; user's own kept"
else result child-env FAIL "$leaks"; fi
if run --install --keep-running > "$HOME/install3.log" 2>&1 && qdbus | grep -q org.sayline.Sayline; then
    result install-running PASS "installed, the app kept running"
else result install-running FAIL "$(tail -3 "$HOME/install3.log" | tr '\n' ' ')"; fi
quit
mv "$HOME/fakes/ydotool" /tmp/run/ydotool.off
if command -v ydotool >/dev/null; then result no-ydotool INFO "distribution ydotool present"; fi
session no-ydotool 'Copied, press Ctrl+V'
[ -s "$HOME/selection" ] && result no-ydotool-clipboard PASS "text copied" || result no-ydotool-clipboard FAIL "empty"
out=$(run --check 2>&1); code=$?
[ $code = 0 ] && printf '%s' "$out" | grep -q '^optional *ydotool' && result check-no-ydotool PASS "exit 0, optional" || result check-no-ydotool FAIL "exit $code"
quit
mv /tmp/run/ydotool.off "$HOME/fakes/ydotool"
out=$(run --paste never 2>&1); code=$?
if [ $code = 0 ] && grep -q 'paste=never' "$XDG_CONFIG_HOME/sayline/settings.ini" 2>/dev/null; then
    result paste-never-set PASS "written"
    session paste-never 'Copied, press Ctrl+V'
    [ -s "$HOME/keys.log" ] && result paste-never-keys FAIL "keys sent" || result paste-never-keys PASS "no keys"
    quit
else result paste-never-set FAIL "exit $code $out"; fi

run --uninstall; code=$?
files > /tmp/run/after
# The app's own data, and what KWin and Qt write for themselves, stay.
left=$(comm -13 /tmp/run/before /tmp/run/after | grep -vE '^\./\.local/state|^\./\.local/share/kwalletd|^\./\.config(/sayline|/kwin|/kdeglobals|/kglobalshortcutsrc|/kwinrc|/kxkbrc|/kwinoutputconfig|/pulse|/fontconfig|/QtProject|/session|/plasma|/kde|/ktimezonedrc|/breezerc|/kwalletd)' | tr '\n' ' ')
gone=$(comm -23 /tmp/run/before /tmp/run/after | tr '\n' ' ')
if [ $code = 0 ] && [ -z "$left$gone" ]; then result uninstall PASS "nothing of the install left"
else result uninstall FAIL "left: $left gone: $gone"; fi
keys=$(grep -ci sayline "$XDG_CONFIG_HOME/kwinrc" "$XDG_CONFIG_HOME/kglobalshortcutsrc" 2>/dev/null | tr '\n' ' ')
[ "$(qdbus org.kde.KWin /Scripting org.kde.kwin.Scripting.isScriptLoaded sayline-shortcut)" = false ] \
    && ! grep -qi sayline "$XDG_CONFIG_HOME/kwinrc" "$XDG_CONFIG_HOME/kglobalshortcutsrc" 2>/dev/null \
    && result uninstall-kwin PASS "script unloaded, settings removed" || result uninstall-kwin FAIL "$keys"
