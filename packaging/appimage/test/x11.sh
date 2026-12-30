#!/bin/bash
# A GNOME session on X11 (Xvfb) without KDE: setup, install, dictation into the
# clipboard, uninstall. Runs as a normal user. usage: x11.sh
export HOME=/tmp/x11home LANG=C.UTF-8
export XDG_RUNTIME_DIR=/tmp/x11run XDG_DATA_HOME=$HOME/.local/share XDG_CONFIG_HOME=$HOME/.config \
    XDG_CACHE_HOME=$HOME/.cache XDG_STATE_HOME=$HOME/.local/state
export DISPLAY=:99 XDG_CURRENT_DESKTOP=GNOME XDG_SESSION_TYPE=x11 USER_MARKER=kept \
    APPIMAGE_EXTRACT_AND_RUN=1 QT_FORCE_STDERR_LOGGING=1 PULSE_SERVER=unix:/tmp/x11run/pulse/native
result() { printf 'RESULT %s %s %s\n' "$1" "$2" "$3"; }
check_that() { if eval "$2"; then result "$1" PASS "$3"; else result "$1" FAIL "$4"; fi; }
if [[ ${1:-} != inside ]]; then
    rm -rf /tmp/x11run /tmp/shots "$HOME"; mkdir -m 700 /tmp/x11run; mkdir -p /tmp/shots
    mkdir -p "$HOME/My Apps" "$HOME/fakes" "$HOME/.local/bin" "$XDG_DATA_HOME" "$XDG_CONFIG_HOME"
    exec timeout 400 dbus-run-session -- bash "$0" inside
fi
a="$HOME/My Apps/Sayline test.AppImage"
cp /dist/app.AppImage "$a"; chmod +x "$a"
cp /t/systemctl "$HOME/fakes/"; chmod +x "$HOME/fakes/"*
export PATH="$HOME/fakes:/usr/local/bin:/usr/bin:/bin"

Xvfb :99 -screen 0 1280x800x24 >"$HOME/xvfb.log" 2>&1 &
printf 'load-module module-null-sink sink_name=fake\nload-module module-native-protocol-unix\nload-module module-remap-source master=fake.monitor source_name=mic\nset-default-source mic\n' > /tmp/x11run/pulse.pa
pulseaudio -n -F /tmp/x11run/pulse.pa --exit-idle-time=-1 --use-pid-file=false >"$HOME/pulse.log" 2>&1 &
sleep 2
for _ in $(seq 100); do [[ -S /tmp/.X11-unix/X99 ]] && break; sleep 0.1; done
sleep 1
shot() { import -window root "/tmp/shots/$1.png" 2>/dev/null; }

# ---- the window starts
out=$(timeout 90 "$a" --smoke-test 2>&1); code=$?; printf '%s\n' "$out"
check_that smoke-x11 "[[ $code == 0 ]]" "exit 0 on the xcb platform" "exit $code"
"$a" --preview >"$HOME/preview.log" 2>&1 & preview=$!
sleep 6; shot preview
check_that preview "kill -0 $preview 2>/dev/null" "running, see the screenshot" "$(tail -3 "$HOME/preview.log" | tr '\n' ' ')"
pkill -f "usr/bin/sayline --preview"; kill "$preview" 2>/dev/null; wait "$preview" 2>/dev/null

# ---- --setup with stubs: no real installer, engine or model download
mkdir -p "$HOME/setup"
cat > "$HOME/setup/curl" <<'STUB'
#!/bin/sh
# Stands in for curl: the speech installer is a stub; local files are real.
case "$*" in *file://*) exec /usr/bin/curl "$@" ;; esac
printf '%s\n' "$*" >> "$HOME/setup.log"
while [ $# -gt 0 ]; do [ "$1" = --output ] && out=$2; shift; done
cat > "$out" <<'INSTALLER'
mkdir -p "$HOME/.local/bin"
printf '#!/bin/sh\necho "nemo-speech $*" >> "$HOME/setup.log"\n' > "$HOME/.local/bin/nemo-speech"
chmod +x "$HOME/.local/bin/nemo-speech"
INSTALLER
STUB
chmod +x "$HOME/setup/curl"
export SAYLINE_MODEL_URL=file:///models/model.gguf
if command -v curl >/dev/null; then
    out=$(echo n | PATH="$HOME/setup:$PATH" "$a" --setup 2>&1); code=$?; printf '%s\n' "$out"
    check_that setup-declined "[[ $code == 1 && ! -e \"$HOME/setup.log\" && ! -e \"$XDG_DATA_HOME/sayline\" ]]" \
        "nothing done after no" "exit $code"
    out=$(PATH="$HOME/setup:$PATH" "$a" --setup --yes 2>&1); code=$?; printf '%s\n' "$out"
    check_that setup "[[ $code == 0 ]] && grep -q install.sh \"$HOME/setup.log\" && grep -qx 'nemo-speech pull nemotron-en' \"$HOME/setup.log\" && [[ -f \"$XDG_DATA_HOME/applications/org.sayline.Sayline.desktop\" ]]" \
        "installer, pull, model, install (stubs)" "exit $code $(tr '\n' ';' < "$HOME/setup.log")"
    "$a" --uninstall
    rm -rf "$XDG_DATA_HOME/sayline" "$HOME/.local/bin/nemo-speech"
fi
unset SAYLINE_MODEL_URL

# ---- what dictation needs, faked: the speech server and its model
cp /t/nemo-speech "$HOME/.local/bin/"; chmod +x "$HOME/.local/bin/nemo-speech"
mkdir -p "$XDG_CACHE_HOME/nemo-speech/models/nvidia/nemotron-speech-streaming-en-0.6b/test"
touch "$XDG_CACHE_HOME/nemo-speech/models/nvidia/nemotron-speech-streaming-en-0.6b/test/model.gguf"
export SAYLINE_LM=/models/model.gguf

out=$("$a" --check 2>&1); code=$?; printf '%s\n' "$out"
check_that check "[[ $code == 0 ]] && grep -q '^ok *mode *copy only' <<< \"\$out\"" "exit 0, copy only" \
    "exit $code: $(grep MISSING <<< "$out" | tr '\n' ';')"

# ---- install next to a shortcut of the user's that already holds Ctrl+Space
media=org.gnome.settings-daemon.plugins.media-keys
theirs=/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/custom0/
ours=/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/sayline/
files() { (cd "$HOME" && find . \( -type f -o -type d \) ! -path './fakes*' ! -path './setup*' ! -path './My Apps*' \
    ! -path './.cache*' ! -path './.local/state*' ! -path './.config*' ! -name '*.log' | sort); }
keys() { gsettings get $media custom-keybindings; gsettings list-recursively "$media.custom-keybinding:$theirs"; \
    gsettings list-recursively "$media.custom-keybinding:$ours"; }
round() {  # name, expected binding
    local before files_before out code
    before=$(keys); files_before=$(files)
    out=$("$a" --install 2>&1); code=$?; printf '%s\n' "$out"
    local binding command
    binding=$(gsettings get "$media.custom-keybinding:$ours" binding)
    command=$(gsettings get "$media.custom-keybinding:$ours" command)
    check_that "install-$1" "[[ $code == 0 && \"$binding\" == \"'$2'\" ]] && gsettings get $media custom-keybindings | grep -q sayline" \
        "shortcut $binding" "exit $code, binding $binding"
    check_that "files-$1" "grep -q 'appimage-extract-and-run --background' \"$XDG_DATA_HOME/dbus-1/services/org.sayline.Sayline.service\" && grep -q '^Actions=words;' \"$XDG_DATA_HOME/applications/org.sayline.Sayline.desktop\" && grep -q -- '--words\$' \"$XDG_DATA_HOME/applications/org.sayline.Sayline.desktop\" && grep -q -- '--settings\$' \"$XDG_DATA_HOME/applications/org.sayline.Sayline.desktop\" && ! grep -q '^Exec=sayline' \"$XDG_DATA_HOME/applications/org.sayline.Sayline.desktop\"" \
        "service, menu entry with Edit words" "$command"
    "$a" --install >/dev/null 2>&1
    check_that "reinstall-$1" "[[ \$(gsettings get $media custom-keybindings | grep -o sayline | wc -l) == 1 ]]" "listed once" ""
    "$a" --uninstall
    check_that "uninstall-$1" "[[ \"\$(keys)\" == \"\$before\" && \"\$(files)\" == \"\$files_before\" ]]" \
        "shortcuts and files as before" "$(diff <(printf '%s\n%s' "$before" "$files_before") <(printf '%s\n%s' "$(keys)" "$(files)") | tr '\n' ';')"
}
round free '<Control>space'
gsettings set $media custom-keybindings "['$theirs']"
gsettings set "$media.custom-keybinding:$theirs" name "'Theirs'"
gsettings set "$media.custom-keybinding:$theirs" command "'xterm'"
gsettings set "$media.custom-keybinding:$theirs" binding "'<Primary>space'"
round taken '<Control><Alt>space'

# ---- the shortcut, changed from the app
"$a" --install >/dev/null 2>&1
out=$("$a" --shortcut Ctrl+Alt+D 2>&1); code=$?; printf '%s\n' "$out"
binding=$(gsettings get "$media.custom-keybinding:$ours" binding)
check_that shortcut-change "[[ $code == 0 && \"$binding\" == \"'<Control><Alt>d'\" ]]" "$binding" "exit $code, binding $binding"
out=$("$a" --shortcut Ctrl+Space 2>&1); code=$?; printf '%s\n' "$out"  # theirs holds it
binding=$(gsettings get "$media.custom-keybinding:$ours" binding)
check_that shortcut-taken "[[ $code == 1 && \"$binding\" == \"'<Control><Alt>d'\" ]]" "refused, the old one stays" "exit $code, binding $binding"
"$a" --install >/dev/null 2>&1
binding=$(gsettings get "$media.custom-keybinding:$ours" binding)
check_that shortcut-reinstall "[[ \"$binding\" == \"'<Control><Alt>d'\" ]]" "kept by a second --install" "binding $binding"
"$a" --uninstall

# ---- dictation, started by the shortcut's own command
"$a" --install >/dev/null 2>&1
toggle=$(gsettings get "$media.custom-keybinding:$ours" command); toggle=${toggle#\'}; toggle=${toggle%\'}
log="$XDG_STATE_HOME/sayline/sayline.log"
statuses() { grep '"state.change"' "$log" 2>/dev/null | grep -o '"status":"[^"]*"' | cut -d'"' -f4; }
wait_for() { for _ in $(seq 150); do eval "$1" && return 0; sleep 0.2; done; return 1; }
sh -c "$toggle" >"$HOME/toggle.log" 2>&1 &  # the first start stays running
if wait_for 'statuses | grep -q Listening'; then result listening PASS "the shortcut command starts it, microphone"
else result listening FAIL "$(statuses | tail -1) $(tail -3 "$HOME/toggle.log" | tr '\n' ' ')"; grep -E 'error|warning' "$log" | tail -5; fi
sleep 3; shot listening
sh -c "$toggle" >>"$HOME/toggle.log" 2>&1
if wait_for 'statuses | grep -q "^Copied"'; then result copied PASS "$(statuses | tail -1)"
else result copied FAIL "$(statuses | tail -2 | tr '\n' ';')"; grep -E 'error|warning' "$log" | tail -5; fi
sleep 1
text=$(timeout 5 xclip -o -selection clipboard 2>&1)
printf 'CLIPBOARD %s\n' "$text"
check_that clipboard "grep -qi 'hello world' <<< \"\$text\"" "formatted text readable by another program" "$text"
leaks=$(grep -E '^(LD_LIBRARY_PATH|QT_PLUGIN_PATH|QML_IMPORT_PATH|QT_QPA_PLATFORM_PLUGIN_PATH|APPDIR|APPIMAGE|ARGV0|OWD)=' "$HOME/child-env.nemo-speech" | tr '\n' ' ')
check_that child-env "[[ -z \"$leaks\" ]] && grep -q '^USER_MARKER=kept' \"$HOME/child-env.nemo-speech\"" "clean" "$leaks"
"$a" --words >"$HOME/words.log" 2>&1 &
sleep 6; shot words
check_that words "grep -q . <<< \"\$(ls /tmp/shots/words.png)\"" "asked for the words window, see the screenshot" "$(tail -3 "$HOME/words.log")"
# The setup window's "Menu entry and shortcut": the running app stays.
pid=$(pgrep -f 'usr/bin/sayline' | head -n1)
out=$("$a" --install --keep-running 2>&1); code=$?; printf '%s\n' "$out"
check_that install-running "[[ $code == 0 ]] && kill -0 $pid" "installed, the app kept running" "exit $code, pid $pid"
out=$(env -u DISPLAY -u WAYLAND_DISPLAY timeout 60 "$a" --quit 2>&1); code=$?; printf '%s\n' "$out"; sleep 1
check_that quit-no-display "[[ $code == 0 ]]" "the running app is stopped without a display" "exit $code"
"$a" --uninstall
printf 'LOG\n'; grep -E 'error|warning' "$log" | tail -5
true
