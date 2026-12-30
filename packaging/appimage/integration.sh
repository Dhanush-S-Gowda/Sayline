#!/usr/bin/env bash
# --check, --fetch-model, --setup, --install and --uninstall of the Sayline AppImage.
set -euo pipefail
here="${APPDIR:?}"
data="${XDG_DATA_HOME:-$HOME/.local/share}"
config="${XDG_CONFIG_HOME:-$HOME/.config}"
manifest="$data/sayline/appimage-install.manifest"
backups="$data/sayline/appimage-backup"
qdbus="$here/usr/bin/qdbus"
model_name=SmolLM2-135M-Q8_0.gguf
model_sha256=813966e2b5e5aba261f6f198849a13b815db3c77bf4e389e72aa1e0f35a0d455
model_url="https://huggingface.co/ggml-org/SmolLM2-135M-GGUF/resolve/1076b85d135017971845b19b8d07df1479155988/$model_name"
gnome_schema=org.gnome.settings-daemon.plugins.media-keys
gnome_key=/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/sayline/
speech_installer=https://github.com/NVIDIA/NeMo-Speech.cpp/raw/main/scripts/install.sh
ydotool_hint='Optional, for automatic paste: install ydotool 1.0 or newer and run its daemon (ydotoold) with access to /dev/uinput.'

say() { printf '%s\n' "$*"; }
die() { printf 'Sayline: %s\n' "$*" >&2; exit 1; }
have() { command -v "$1" >/dev/null 2>&1; }
# The AppImage's own variables must not reach the desktop's programs.
self="${APPIMAGE:-}"
unset APPIMAGE ARGV0 OWD

# ---------------------------------------------------------------- check
failed=0
line() { printf '%-9s %-16s %s\n' "$1" "$2" "$3"; }
ok() { line ok "$1" "$2"; }
missing() { line MISSING "$1" "$2"; failed=1; }
optional() { line optional "$1" "$2"; }

missing_libraries() {
    have ldd || return 0
    find "$here/usr/bin" "$here/usr/lib" "$here/usr/plugins" "$here/usr/qml" -type f \
        \( -name '*.so*' -o -name sayline -o -name qdbus \) -exec ldd {} + 2>/dev/null \
        | awk '/=> not found/ {print $1}' | sort -u
}
name_owned() {  # true, false, or nothing when the bus cannot be asked
    "$qdbus" org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus.NameHasOwner "$1" 2>/dev/null || true
}
has_display() { [[ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}${WAYLAND_SOCKET:-}" ]]; }
# plasma: KDE Plasma 6 on Wayland, where Sayline can paste. gnome: GNOME, whose
# shortcuts gsettings can set. other: everything else.
desktop_kind() {
    local current=":${XDG_CURRENT_DESKTOP:-}:"
    if [[ -n "${WAYLAND_DISPLAY:-}${WAYLAND_SOCKET:-}" && ! "${KDE_SESSION_VERSION:-6}" =~ ^[0-5]$ \
        && "$(name_owned org.kde.KWin)" == true ]] && have kwriteconfig6; then echo plasma
    elif [[ "$current" == *:GNOME:* ]] && have gsettings \
        && gsettings list-keys "$gnome_schema" 2>/dev/null | grep -x custom-keybindings >/dev/null; then echo gnome
    else echo other
    fi
}
desktop_name() {
    local session="${XDG_SESSION_TYPE:-}"
    [[ -n "$session" ]] || { if [[ -n "${WAYLAND_DISPLAY:-}" ]]; then session=wayland; else session=x11; fi; }
    printf '%s, %s' "${XDG_CURRENT_DESKTOP:-unnamed desktop}" "$session"
}
ydotool_problem() {
    have ydotool || { echo 'not installed'; return; }
    local help
    # Versions before 1.0 take other key names and would type the wrong thing.
    if ! help="$(ydotool key --help 2>&1)"; then echo 'its daemon (ydotoold) is not reachable'
    elif [[ "$help" == *'plus (+)'* ]]; then echo 'too old, 1.0 or newer is needed'
    fi
}
check() {
    failed=0
    ok CPU "x86-64-v2 or newer"
    ok glibc "$(getconf GNU_LIBC_VERSION | awk '{print $2}')"
    local libraries problem
    libraries="$(missing_libraries | tr '\n' ' ')"
    if [[ -z "$libraries" ]]; then ok libraries "all found"
    else missing libraries "install the packages that provide: $libraries"; fi
    local kind mode="copy only: the text is left in the clipboard, you paste it"
    kind="$(desktop_kind)"
    if [[ $kind == plasma ]]; then mode="paste mode: the text goes into the window you were in"; fi
    if has_display; then ok desktop "$(desktop_name)"
    else missing desktop "no display; run this in a graphical session"; fi
    if have nemo-speech; then ok nemo-speech "$(command -v nemo-speech)"
    else missing nemo-speech "curl -fsSL https://github.com/NVIDIA/NeMo-Speech.cpp/raw/main/scripts/install.sh | sh"; fi
    local speech="${NEMO_SPEECH_MODEL_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/nemo-speech/models}"
    if [[ -n "$(find -L "$speech" -name '*.gguf' -path '*nemotron*' -print -quit 2>/dev/null)" ]]; then
        ok "speech model" "nemotron-en"
    else missing "speech model" "run: nemo-speech pull nemotron-en"; fi
    local model="${SAYLINE_LM:-$data/sayline/models/$model_name}"
    if [[ -f "$model" ]]; then ok "language model" "$model"
    else optional "language model" "not there; for better text run this file with --fetch-model"; fi
    if [[ $kind == plasma ]]; then
        local tool
        for tool in wl-copy wl-paste; do
            if have "$tool"; then ok "$tool" "$(command -v "$tool")"
            else missing "$tool" "install the package wl-clipboard"; fi
        done
        if grep -qsx '[[:space:]]*paste[[:space:]]*=[[:space:]]*never[[:space:]]*' "$config/sayline/settings.ini"; then
            mode="copy only: paste is set to never"
        else
            problem="$(ydotool_problem)"
            if [[ -z "$problem" ]]; then ok ydotool "daemon reachable"
            else
                mode="copy only: you press Ctrl+V"
                optional ydotool "$problem. $ydotool_hint"
            fi
        fi
    fi
    ok mode "$mode"
    return "$failed"
}

# ---------------------------------------------------------------- fetch-model
fetch_model() {
    local target="$data/sayline/models/$model_name" url="${SAYLINE_MODEL_URL:-$model_url}"
    verify() { printf '%s  %s\n' "$model_sha256" "$1" | sha256sum -c - >/dev/null 2>&1; }
    if [[ -f "$target" ]] && verify "$target"; then say "Already there: $target"; return; fi
    mkdir -p "$(dirname -- "$target")"
    partial="$(mktemp "$target.XXXXXX")"
    trap 'rm -f -- "${partial:-}"' EXIT
    say "Downloading the language model (145 MB) ..."
    if have curl; then
        local secure=()
        [[ -n "${SAYLINE_MODEL_URL:-}" ]] || secure=(--proto '=https' --proto-redir '=https')
        curl --fail --location "${secure[@]}" --output "$partial" "$url" || die "the download failed."
    elif have wget; then
        wget -O "$partial" "$url" || die "the download failed."
    else die "--fetch-model needs curl or wget."; fi
    verify "$partial" || die "the downloaded file does not match its checksum. Nothing was installed."
    mv -f -- "$partial" "$target"
    trap - EXIT
    say "Installed: $target"
}

# ---------------------------------------------------------------- install
# Manifest lines, tab separated: "file PATH SHA256", "dir PATH", "replaced PATH".
record() { printf '%s\t%s\t%s\n' "$1" "$2" "${3:-}" >> "$manifest.new"; }
recorded() { [[ -f "$manifest" ]] && awk -F'\t' -v k="$1" -v p="$2" '$1 == k && $2 == p {f=1} END {exit !f}' "$manifest"; }
hash_of() { sha256sum -- "$1" | cut -c1-64; }
make_dirs() {
    local directory="$1" new=()
    while [[ ! -d "$directory" ]]; do new=("$directory" "${new[@]}"); directory="$(dirname -- "$directory")"; done
    for directory in "${new[@]}"; do mkdir -- "$directory"; record dir "$directory"; done
}
backup_of() { printf '%s/%s' "$backups" "$(printf '%s' "$1" | sha256sum | cut -c1-24)"; }
put() {  # put TARGET, content on stdin
    local target="$1"
    make_dirs "$(dirname -- "$target")"
    if recorded replaced "$target"; then record replaced "$target"
    elif [[ -e "$target" ]] && ! recorded file "$target"; then  # someone else's: keep it
        mkdir -p "$backups"; cp -a -- "$target" "$(backup_of "$target")"; record replaced "$target"
    fi
    rm -f -- "$target"
    cat > "$target"
    record file "$target" "$(hash_of "$target")"
}
stop_instance() {
    local service="$1" object="$2" method="$3" attempt
    [[ "$(name_owned "$service")" == true ]] || return 0
    "$qdbus" "$service" "$object" "$method"
    for ((attempt = 0; attempt < 60; attempt++)); do
        [[ "$(name_owned "$service")" == false ]] && return 0
        sleep 0.1
    done
    die "the previous instance ($service) has not stopped. Close it and try again."
}
reload_dbus() { "$qdbus" org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus.ReloadConfig >/dev/null; }
kwin() { "$qdbus" org.kde.KWin "$@"; }
user_systemd() { have systemctl && systemctl --user show-environment >/dev/null 2>&1; }

install_desktop() {
    [[ -n "$self" && -f "$self" ]] || die "run --install from the AppImage file itself."
    self="$(readlink -f -- "$self")"
    # D-Bus, systemd and menu entries all quote differently; these characters are not worth it.
    case "$self" in *[\"\\\$\`%]* | *$'\n'* | *$'\t'*)
        die "the path of the AppImage contains one of \" \\ \$ \` % . Move it and run --install again." ;;
    esac
    local kind
    kind="$(desktop_kind)"
    # Without FUSE the file can only run unpacked, also when D-Bus starts it.
    local mode=""
    if [[ ! -e /dev/fuse ]] || ! { have fusermount3 || have fusermount; }; then
        mode=" --appimage-extract-and-run"
        say "FUSE is not available: the shortcut will unpack the AppImage at each start (slower)."
    fi

    stop_instance org.nemodict.NeMoDict /NeMoDict org.nemodict.NeMoDict.Quit
    # The setup window installs from inside the running app: that one stays.
    [[ ${1:-} == --keep-running ]] || stop_instance org.sayline.Sayline /Sayline org.sayline.Sayline.Quit
    "$here/usr/bin/sayline" --migrate-state

    mkdir -p "$data/sayline"
    : > "$manifest.new"
    # Keep what an earlier install recorded until it is written again.
    [[ -f "$manifest" ]] && grep -E $'^(dir|key)\t' "$manifest" >> "$manifest.new" || true
    put "$data/dbus-1/services/org.sayline.Sayline.service" <<UNIT
[D-BUS Service]
Name=org.sayline.Sayline
Exec="$self"$mode --background
UNIT
    put "$data/systemd/user/sayline-history-cleanup.service" <<UNIT
[Unit]
Description=Remove Sayline transcripts older than 24 hours
[Service]
Type=oneshot
ExecStart="$self"$mode --prune-history
UNIT
    put "$data/systemd/user/sayline-history-cleanup.timer" <<UNIT
[Unit]
Description=Hourly Sayline transcript retention check
[Timer]
OnCalendar=hourly
Persistent=true
[Install]
WantedBy=timers.target
UNIT
    # Every Exec line keeps its own options.
    sed "s|^Exec=sayline\b|Exec=\"$(printf '%s' "$self" | sed 's/[&|]/\\&/g')\"$mode|" \
        "$here/usr/share/sayline/org.sayline.Sayline.desktop" | put "$data/applications/org.sayline.Sayline.desktop"
    put "$data/icons/hicolor/256x256/apps/org.sayline.Sayline.png" < "$here/usr/share/sayline/org.sayline.Sayline.png"
    if [[ $kind == plasma ]]; then install_kwin_files; fi
    awk '!seen[$0]++' "$manifest.new" > "$manifest"; rm -f -- "$manifest.new"

    if [[ -n "$(name_owned org.freedesktop.DBus)" ]]; then
        reload_dbus
        "$qdbus" org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus.ListActivatableNames \
            | grep -x org.sayline.Sayline >/dev/null \
            || die "the files are in place, but D-Bus has not registered Sayline. Check XDG_DATA_HOME."
    else
        say "No session bus here: D-Bus learns about Sayline at the next login."
    fi
    if user_systemd; then
        systemctl --user daemon-reload
        systemctl --user enable --now sayline-history-cleanup.timer
    else
        say "No systemd user session: the hourly clean-up timer is not running (Sayline also cleans up while it runs)."
    fi
    say "Installed for $self. Run --install again if you move the file."
    case "$kind" in
        plasma) load_kwin_script ;;
        gnome) install_gnome_shortcut "\"$self\"$mode --toggle" ;;
        other)
            say "Bind a key to this command in your desktop's keyboard settings:  \"$self\"$mode --toggle"
            say "While it runs, Sayline also asks for Ctrl+Space itself, where the desktop allows that."
            ;;
    esac
    say ""
    check || say "Fix what is MISSING above before dictating."
}
install_kwin_files() {
    local source="$here/usr/share/sayline/kwin-shortcut" file
    while IFS= read -r file; do
        put "$data/kwin/scripts/sayline-shortcut/$file" < "$source/$file"
    done < <(cd "$source" && find . -type f | sed 's|^\./||' | sort)

    # Settings of the desktop: note what was there, once.
    if ! recorded key kwinrc; then
        record key kwinrc "$(kreadconfig --file kwinrc --group Plugins --key sayline-shortcutEnabled)"
    fi
    if ! recorded key kglobalshortcutsrc; then
        record key kglobalshortcutsrc "$(kreadconfig --file kglobalshortcutsrc --group kwin --key SaylineToggle)"
    fi
}
load_kwin_script() {
    kwriteconfig6 --file kwinrc --group Plugins --key sayline-shortcutEnabled true
    kwin /Scripting org.kde.kwin.Scripting.unloadScript sayline-shortcut >/dev/null
    kwin /KWin org.kde.KWin.reconfigure >/dev/null
    local attempt loaded=false
    for ((attempt = 0; attempt < 40; attempt++)); do
        if [[ "$(kwin /Scripting org.kde.kwin.Scripting.isScriptLoaded sayline-shortcut)" == true ]]; then loaded=true; break; fi
        sleep 0.1
    done
    [[ "$loaded" == true ]] || die "KWin did not load the Sayline shortcut script."
    # What KDE holds: the user's own choice stays. Not written yet: the default.
    local keys
    keys="$(kreadconfig --file kglobalshortcutsrc --group kwin --key SaylineToggle)"
    if [[ $keys == __absent ]]; then keys=Ctrl+Space; else keys="${keys%%,*}"; keys="${keys%%[[:cntrl:]]*}"; keys="${keys%%\\t*}"; fi
    if [[ -n "$keys" && "$keys" != none ]]; then say "Press $keys to dictate."; fi
    say "To change it, or if another program holds it: System Settings, KWin, 'Sayline: toggle dictation'."
    [[ -z "$(ydotool_problem)" ]] || say "$ydotool_hint"
}

# ---------------------------------------------------------------- GNOME shortcut
gnome_paths() {  # the custom shortcuts there are, one path per line
    gsettings get "$gnome_schema" custom-keybindings | grep -o "'[^']*'" | tr -d "'" || true
}
gnome_set_paths() {  # the paths as arguments
    local list="" path
    for path in "$@"; do list="$list${list:+, }'$path'"; done
    gsettings set "$gnome_schema" custom-keybindings "[$list]"
}
gnome_string() { local value="${1//\\/\\\\}"; printf "'%s'" "${value//\'/\\\'}"; }  # as GVariant text
accelerator() {  # <Primary><Shift>space and <Shift><Control>space give the same
    local key="${1,,}" modifiers
    modifiers="$(grep -o '<[^>]*>' <<< "$key" | sed 's/<primary>/<control>/; s/<ctrl>/<control>/' | sort -u | tr -d '\n')"
    printf '%s%s' "$modifiers" "${key##*>}"
}
taken_shortcuts() {
    local schema path binding
    for schema in org.gnome.desktop.wm.keybindings org.gnome.shell.keybindings org.gnome.mutter.keybindings \
        org.gnome.mutter.wayland.keybindings "$gnome_schema"; do
        gsettings list-recursively "$schema" 2>/dev/null || true
    done | grep -o "'<[^']*'" | tr -d "'" || true
    while IFS= read -r path; do
        [[ -n "$path" && "$path" != "$gnome_key" ]] || continue
        binding="$(gsettings get "$gnome_schema.custom-keybinding:$path" binding 2>/dev/null)" || continue
        binding="${binding#\'}"
        printf '%s\n' "${binding%\'}"
    done < <(gnome_paths)
}
free_shortcut() {
    local taken="" one candidate
    while IFS= read -r one; do
        if [[ -n "$one" ]]; then taken="$taken$(accelerator "$one")"$'\n'; fi
    done < <(taken_shortcuts)
    for candidate in '<Control>space' '<Control><Alt>space' '<Super><Alt>d' '<Control><Alt>d'; do
        grep -qxF -- "$(accelerator "$candidate")" <<< "$taken" || { printf '%s' "$candidate"; return; }
    done
}
install_gnome_shortcut() {  # command
    local schema="$gnome_schema.custom-keybinding:$gnome_key" binding="" paths=()
    mapfile -t paths < <(gnome_paths)
    if [[ " ${paths[*]} " == *" $gnome_key "* ]]; then  # installed before: the user's choice of keys stays
        binding="$(gsettings get "$schema" binding)"; binding="${binding#\'}"; binding="${binding%\'}"
    fi
    [[ -n "$binding" ]] || binding="$(free_shortcut)"
    recorded key gnome || printf 'key\tgnome\t\n' >> "$manifest"
    gsettings set "$schema" name "'Sayline: toggle dictation'"
    gsettings set "$schema" command "$(gnome_string "$1")"
    gsettings set "$schema" binding "$(gnome_string "$binding")"
    [[ " ${paths[*]} " == *" $gnome_key "* ]] || gnome_set_paths "${paths[@]}" "$gnome_key"
    if [[ -n "$binding" ]]; then
        say "Press $binding to dictate (change it in Settings, Keyboard, Custom Shortcuts)."
        [[ "$binding" == '<Control>space' ]] || say "Ctrl+Space was already taken."
    else say "No free shortcut was found: give 'Sayline: toggle dictation' one in Settings, Keyboard, Custom Shortcuts."; fi
}
uninstall_gnome_shortcut() {
    local path paths=()
    while IFS= read -r path; do
        if [[ -n "$path" && "$path" != "$gnome_key" ]]; then paths+=("$path"); fi
    done < <(gnome_paths)
    if ((${#paths[@]})); then gnome_set_paths "${paths[@]}"
    else gsettings reset "$gnome_schema" custom-keybindings; fi
    gsettings reset-recursively "$gnome_schema.custom-keybinding:$gnome_key"
}
kreadconfig() {  # prints __absent when the key is not set
    if have kreadconfig6; then kreadconfig6 "$@" --default __absent; else echo __absent; fi
}

# ---------------------------------------------------------------- uninstall
uninstall_desktop() {
    [[ -f "$manifest" ]] || { say "The AppImage has not installed anything for this user."; return; }
    local session=false
    [[ -n "$(name_owned org.freedesktop.DBus)" ]] && session=true
    if [[ $session == true ]]; then stop_instance org.sayline.Sayline /Sayline org.sayline.Sayline.Quit; fi
    if user_systemd; then
        systemctl --user disable --now sayline-history-cleanup.timer >/dev/null 2>&1 || true
        systemctl --user clean --what=state sayline-history-cleanup.timer >/dev/null 2>&1 || true
    fi
    local kind path value
    while IFS=$'\t' read -r kind path value; do
        case "$kind" in
            file)
                if [[ -f "$path" && "$(hash_of "$path")" == "$value" ]]; then
                    rm -f -- "$path"
                    if recorded replaced "$path" && [[ -e "$(backup_of "$path")" ]]; then
                        mv -- "$(backup_of "$path")" "$path"
                    fi
                elif [[ -e "$path" ]]; then say "Left alone, changed since the install: $path"; fi ;;
            key)
                if [[ $path == gnome ]]; then
                    if have gsettings && uninstall_gnome_shortcut; then :
                    else say "Could not remove the shortcut: delete 'Sayline: toggle dictation' in GNOME's Settings."; fi
                    continue
                fi
                have kwriteconfig6 || continue
                if [[ $path == kwinrc ]]; then set -- --file kwinrc --group Plugins --key sayline-shortcutEnabled
                else
                    set -- --file kglobalshortcutsrc --group kwin --key SaylineToggle
                    if [[ $value == __absent && $session == true ]]; then
                        "$qdbus" org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel.unregister kwin SaylineToggle >/dev/null 2>&1 || true
                    fi
                fi
                if [[ $value == __absent ]]; then kwriteconfig6 "$@" --delete
                else kwriteconfig6 "$@" -- "$value"; fi ;;
        esac
    done < "$manifest"
    if [[ $session == true ]]; then
        if [[ "$(name_owned org.kde.KWin)" == true ]]; then
            kwin /Scripting org.kde.kwin.Scripting.unloadScript sayline-shortcut >/dev/null || true
            kwin /KWin org.kde.KWin.reconfigure >/dev/null || true
        fi
        reload_dbus || true
    fi
    if user_systemd; then systemctl --user daemon-reload; fi
    awk -F'\t' '$1 == "dir" {print length($2) "\t" $2}' "$manifest" | sort -rn | cut -f2- > "$manifest.dirs"
    rm -f -- "$manifest"
    rmdir -- "$backups" 2>/dev/null || true
    while IFS= read -r path; do
        [[ "$path" == "$data/sayline" ]] || rmdir -- "$path" 2>/dev/null || true
    done < "$manifest.dirs"
    rm -f -- "$manifest.dirs"
    rmdir -- "$data/sayline" 2>/dev/null || true  # stays while it holds the model
    say "Removed Sayline's desktop integration. Transcripts, words and models are untouched."
}

# ---------------------------------------------------------------- setup
setup() {
    [[ -n "$self" && -f "$self" ]] || die "run --setup from the AppImage file itself."
    case "${1:-}" in '' | --yes) ;; *) die "unknown option for --setup: $1" ;; esac
    say "Setup does this, for your user only and without root:"
    if have nemo-speech; then say "  1. speech engine: nemo-speech is already installed"
    else say "  1. speech engine: download and run NVIDIA's installer, $speech_installer"; fi
    say "  2. speech model:  nemo-speech pull nemotron-en (a large download, once)"
    say "  3. language model for punctuation: 145 MB download, checksum verified"
    say "  4. desktop integration for this file: menu entry, shortcut, clean-up timer (--install)"
    if [[ ${1:-} != --yes ]]; then
        local answer=""
        printf 'Continue? [y/N] '
        read -r answer || true
        [[ "$answer" == [yY] || "$answer" == [yY][eE][sS] ]] || { say; say "Nothing was changed."; return 1; }
    fi
    if ! have nemo-speech; then
        have curl || die "the installer of the speech engine needs curl."
        script="$(mktemp)"
        trap 'rm -f -- "${script:-}"' EXIT
        curl --fail --location --proto '=https' --proto-redir '=https' -sS --output "$script" "$speech_installer" \
            || die "the download of the speech engine installer failed."
        sh "$script" || die "the speech engine installer failed."
        rm -f -- "$script"; trap - EXIT
        hash -r
        have nemo-speech || die "the installer finished, but nemo-speech is not in PATH or ~/.local/bin."
    fi
    nemo-speech pull nemotron-en || die "nemo-speech could not download the speech model."
    fetch_model
    install_desktop
}

case "$1" in
    --setup) setup "${2:-}" ;;
    --check) check ;;
    --fetch-model) fetch_model ;;
    --install) install_desktop "${2:-}" ;;
    --uninstall) uninstall_desktop ;;
esac
