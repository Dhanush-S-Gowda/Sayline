#!/usr/bin/env bash
# --check, --fetch-model, --install and --uninstall of the Sayline AppImage.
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
plasma_problem() {  # empty when this is a Plasma 6 Wayland session
    if [[ -z "${WAYLAND_DISPLAY:-}${WAYLAND_SOCKET:-}" ]]; then echo 'not a Wayland session'
    elif [[ "${KDE_SESSION_VERSION:-6}" =~ ^[0-5]$ ]]; then echo "this is Plasma $KDE_SESSION_VERSION"
    elif [[ "$(name_owned org.kde.KWin)" != true ]]; then echo 'KWin is not running on the session bus'
    elif ! have kwriteconfig6; then echo 'kwriteconfig6 (Plasma 6, package kconfig) is missing'
    fi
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
    problem="$(plasma_problem)"
    if [[ -z "$problem" ]]; then ok "Plasma 6" "Wayland session with KWin"
    else missing "Plasma 6" "$problem; Sayline needs KDE Plasma 6 on Wayland"; fi
    if have nemo-speech; then ok nemo-speech "$(command -v nemo-speech)"
    else missing nemo-speech "curl -fsSL https://github.com/NVIDIA/NeMo-Speech.cpp/raw/main/scripts/install.sh | sh"; fi
    local speech="${NEMO_SPEECH_MODEL_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/nemo-speech/models}"
    if [[ -n "$(find -L "$speech" -name '*.gguf' -path '*nemotron*' -print -quit 2>/dev/null)" ]]; then
        ok "speech model" "nemotron-en"
    else missing "speech model" "run: nemo-speech pull nemotron-en"; fi
    local tool
    for tool in wl-copy wl-paste; do
        if have "$tool"; then ok "$tool" "$(command -v "$tool")"
        else missing "$tool" "install the package wl-clipboard"; fi
    done
    local model="${SAYLINE_LM:-$data/sayline/models/$model_name}"
    if [[ -f "$model" ]]; then ok "language model" "$model"
    else optional "language model" "not there; for better text run this file with --fetch-model"; fi
    if grep -qsx '[[:space:]]*paste[[:space:]]*=[[:space:]]*never[[:space:]]*' "$config/sayline/settings.ini"; then
        optional ydotool "not used: paste is set to never"
    else
        problem="$(ydotool_problem)"
        if [[ -z "$problem" ]]; then ok ydotool "daemon reachable: text is pasted"
        else optional ydotool "$problem; text is copied, you press Ctrl+V. $ydotool_hint"; fi
    fi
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
    local problem
    problem="$(plasma_problem)"
    [[ -z "$problem" ]] || die "$problem. Installing needs KDE Plasma 6 on Wayland."
    # Without FUSE the file can only run unpacked, also when D-Bus starts it.
    local mode=""
    if [[ ! -e /dev/fuse ]] || ! { have fusermount3 || have fusermount; }; then
        mode=" --appimage-extract-and-run"
        say "FUSE is not available: the shortcut will unpack the AppImage at each start (slower)."
    fi

    stop_instance org.nemodict.NeMoDict /NeMoDict org.nemodict.NeMoDict.Quit
    stop_instance org.sayline.Sayline /Sayline org.sayline.Sayline.Quit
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
    sed "s|^Exec=.*|Exec=\"$(printf '%s' "$self" | sed 's/[&|]/\\&/g')\"$mode --toggle|" \
        "$here/usr/share/sayline/org.sayline.Sayline.desktop" | put "$data/applications/org.sayline.Sayline.desktop"
    put "$data/icons/hicolor/256x256/apps/org.sayline.Sayline.png" < "$here/usr/share/sayline/org.sayline.Sayline.png"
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
    awk '!seen[$0]++' "$manifest.new" > "$manifest"; rm -f -- "$manifest.new"

    reload_dbus
    "$qdbus" org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus.ListActivatableNames \
        | grep -qx org.sayline.Sayline \
        || die "the files are in place, but D-Bus has not registered Sayline. Check XDG_DATA_HOME."
    kwriteconfig6 --file kwinrc --group Plugins --key sayline-shortcutEnabled true
    kwin /Scripting org.kde.kwin.Scripting.unloadScript sayline-shortcut >/dev/null
    kwin /KWin org.kde.KWin.reconfigure >/dev/null
    local attempt loaded=false
    for ((attempt = 0; attempt < 40; attempt++)); do
        if [[ "$(kwin /Scripting org.kde.kwin.Scripting.isScriptLoaded sayline-shortcut)" == true ]]; then loaded=true; break; fi
        sleep 0.1
    done
    [[ "$loaded" == true ]] || die "KWin did not load the Sayline shortcut script."
    if user_systemd; then
        systemctl --user daemon-reload
        systemctl --user enable --now sayline-history-cleanup.timer
    else
        say "No systemd user session: the hourly clean-up timer is not running (Sayline also cleans up while it runs)."
    fi
    say "Installed for $self. Press Ctrl+Space to dictate. Run --install again if you move the file."
    say "If Ctrl+Space belongs to another program, assign it in System Settings: KWin, 'Sayline: toggle dictation'."
    [[ -z "$(ydotool_problem)" ]] || say "$ydotool_hint"
    say ""
    check || say "Fix what is MISSING above before dictating."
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

case "$1" in
    --check) check ;;
    --fetch-model) fetch_model ;;
    --install) install_desktop ;;
    --uninstall) uninstall_desktop ;;
esac
