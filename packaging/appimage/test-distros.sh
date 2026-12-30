#!/usr/bin/env bash
# Try the AppImage in Docker images of several distributions.
# usage: test-distros.sh [APPIMAGE] [name ...]        names: see image_of below
#   SAYLINE_TEST_MODEL  language model to mount read-only (default: the installed one)
#   SAYLINE_TEST_LOGS   log folder (default dist/test-logs)
#   SAYLINE_TEST_JOBS   distributions at once (default 2)
#   SAYLINE_TEST_PLASMA 0 skips the KDE session (a large install)
# Containers are named sayline-test-* and removed; pulled images are listed in
# <logs>/pulled-images so that they can be removed.
set -uo pipefail
here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd -- "$here/../.." && pwd)"
all="fedora-44 fedora-43 ubuntu-24.04 ubuntu-newest debian-13 arch tumbleweed debian-12 alpine"

image_of() {
    case "$1" in
        fedora-44) echo fedora:44 ;;            fedora-43) echo fedora:43 ;;
        ubuntu-24.04) echo ubuntu:24.04 ;;      ubuntu-newest) echo ubuntu:rolling ;;
        debian-13) echo debian:13 ;;            debian-12) echo debian:12 ;;
        arch) echo archlinux:latest ;;          tumbleweed) echo opensuse/tumbleweed:latest ;;
        alpine) echo alpine:latest ;;
        *) echo "unknown distribution: $1" >&2; return 1 ;;
    esac
}
# full: Plasma 6 is packaged, the KDE session is tried too. none: only the X11 test.
plasma_of() { case "$1" in ubuntu-24.04 | debian-12 | alpine) echo none ;; *) echo full ;; esac; }
x11_packages() {
    case "$distro" in
        fedora-*) echo xorg-x11-server-Xvfb ImageMagick xclip pulseaudio dbus-daemon dconf gnome-settings-daemon \
            gsettings-desktop-schemas glib2 mesa-dri-drivers python3 procps-ng findutils diffutils dejavu-sans-fonts ;;
        ubuntu-* | debian-*) echo xvfb xauth imagemagick xclip pulseaudio dbus dconf-gsettings-backend dconf-service \
            gnome-settings-daemon-common gsettings-desktop-schemas libglib2.0-bin libgl1-mesa-dri python3 procps fonts-dejavu-core ;;
        arch) echo xorg-server-xvfb imagemagick xclip pulseaudio dbus dconf gnome-settings-daemon mesa python procps-ng ttf-dejavu diffutils ;;
        tumbleweed) echo xorg-x11-server-Xvfb ImageMagick xclip pulseaudio-daemon dbus-1-daemon dconf gnome-settings-daemon \
            gsettings-desktop-schemas glib2-tools Mesa-dri python3 procps findutils diffutils dejavu-fonts ;;
    esac
}

as_root() { docker exec -u 0 "$container" sh -c "$1"; }
as_user() { docker exec -u 1000:1000 "$container" "$@"; }
start() {
    container="sayline-test-$1-$2"
    docker rm -f "$container" >/dev/null 2>&1
    docker run -d --name "$container" --ulimit core=0 --cap-add SYS_NICE --security-opt label=disable --cpus 4 --memory 4g "${device[@]}" -v "$appimage:/dist/app.AppImage:ro" \
        -v "$here/test:/t:ro" -v "$model:/models/model.gguf:ro" "$3" sleep 3600 >/dev/null \
        && as_root 'mkdir -p /tmp/home && chown 1000:1000 /tmp/home' \
        && as_root 'grep -q "^[^:]*:[^:]*:1000:" /etc/passwd || echo "tester:x:1000:1000::/tmp/home:/bin/sh" >> /etc/passwd'
}
drop() { docker rm -f "$container" >/dev/null 2>&1; }
refresh() {
    case "$1" in
        fedora-*) echo true ;;
        ubuntu-* | debian-*) echo 'apt-get update -qq' ;;
        arch) echo 'pacman -Syu --noconfirm --noprogressbar' ;;
        tumbleweed) echo 'zypper -n --gpg-auto-import-keys refresh' ;;
    esac
}
install() {
    case "$distro" in
        fedora-*) as_root "dnf -y -q install $*" ;;
        ubuntu-* | debian-*) as_root "DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends $*" ;;
        arch) as_root "pacman -S --noconfirm --needed --noprogressbar $*" ;;
        tumbleweed) as_root "zypper -n install --no-recommends $*" ;;
    esac
}
package_for() {  # the distribution's package with this library
    case "$distro" in
        fedora-* | tumbleweed) echo "'$1()(64bit)'" ;;
        ubuntu-* | debian-*)
            case "$1" in
                libGL.so.1) echo libgl1 ;; libEGL.so.1) echo libegl1 ;; libOpenGL.so.0) echo libopengl0 ;;
                libGLX.so.0) echo libglx0 ;; libGLdispatch.so.0) echo libglvnd0 ;; libX11-xcb.so.1) echo libx11-xcb1 ;;
                libxcb.so.1) echo libxcb1 ;; libxcb-*.so.*) lib=${1%.so.*}; echo "$lib${1##*.so.}" ;;
                libfontconfig.so.1) echo libfontconfig1 ;; libfreetype.so.6) echo libfreetype6 ;;
                libxkbcommon.so.0) echo libxkbcommon0 ;; libglib-2.0.so.0 | libgthread-2.0.so.0) echo libglib2.0-0 ;;
                libdbus-1.so.3) echo libdbus-1-3 ;; libwayland-client.so.0) echo libwayland-client0 ;;
                libwayland-cursor.so.0) echo libwayland-cursor0 ;; libwayland-egl.so.1) echo libwayland-egl1 ;;
                libpulse.so.0) echo libpulse0 ;; libz.so.1) echo zlib1g ;; libharfbuzz.so.0) echo libharfbuzz0b ;;
                libdrm.so.2) echo libdrm2 ;; libgbm.so.1) echo libgbm1 ;; libX11.so.6) echo libx11-6 ;; libXext.so.6) echo libxext6 ;; libXrandr.so.2) echo libxrandr2 ;;
                *) echo "no-package-known-for-$1" ;;
            esac ;;
        arch)
            case "$1" in
                libGL*.so.* | libEGL.so.1 | libOpenGL.so.0) echo libglvnd ;; libX11-xcb.so.1) echo libx11 ;; libxcb*) echo libxcb ;; libfontconfig.so.1) echo fontconfig ;;
                libfreetype.so.6) echo freetype2 ;; libxkbcommon.so.0) echo libxkbcommon ;;
                libglib-2.0.so.0 | libgthread-2.0.so.0) echo glib2 ;; libdbus-1.so.3) echo dbus ;;
                libwayland-*) echo wayland ;; libpulse.so.0) echo libpulse ;; libz.so.1) echo zlib ;;
                libharfbuzz.so.0) echo harfbuzz ;; libdrm.so.2) echo libdrm ;; libgbm.so.1) echo mesa ;;
                libX11.so.6) echo libx11 ;; libXext.so.6) echo libxext ;; libXrandr.so.2) echo libxrandr ;; *) echo "no-package-known-for-$1" ;;
            esac ;;
    esac
}
plasma_packages() {
    case "$distro" in
        fedora-*) echo kwin dbus-daemon dbus-tools python3 pulseaudio foot kf6-kconfig procps-ng findutils dejavu-sans-mono-fonts ;;
        ubuntu-* | debian-13) echo kwin-wayland dbus python3 pulseaudio foot procps fonts-dejavu-core libkf6config-bin ;;
        arch) echo kwin dbus python pulseaudio foot kconfig procps-ng ttf-dejavu ;;
        tumbleweed) echo kwin6 dbus-1 dbus-1-daemon dbus-1-tools python3 pulseaudio-daemon foot kf6-kconfig procps findutils dejavu-fonts ;;
    esac
}

device=()
one() {
    distro="$1"
    device=()
    local image plasma
    image="$(image_of "$distro")" || return 1
    plasma="$(plasma_of "$distro")"
    if ! docker image inspect "$image" >/dev/null 2>&1; then
        docker pull -q "$image" >/dev/null || { echo "RESULT pull FAIL $image"; return 1; }
        echo "$image" >> "$logs/pulled-images"
    fi
    echo "IMAGE $image $(docker image inspect "$image" --format '{{index .RepoDigests 0}}')"

    start "$distro" plain "$image" || { echo "RESULT container FAIL plain"; return 1; }
    if as_root '(command -v rpm >/dev/null && rpm -qa) || (command -v dpkg >/dev/null && dpkg -l) || (command -v pacman >/dev/null && pacman -Q) || apk list -I' 2>/dev/null \
        | grep -iE '(^| )(qt[56]?-|libqt[56]|qt6)' >/dev/null; then echo "RESULT no-qt FAIL the image has Qt"; else echo "RESULT no-qt PASS none installed"; fi
    as_user sh /t/plain.sh bare
    if [[ $distro == alpine ]]; then
        out="$(as_user sh -c 'HOME=/tmp/home APPIMAGE_EXTRACT_AND_RUN=1 "/tmp/home/My Apps/Sayline test.AppImage" --check' 2>&1)"; code=$?
        if [[ $code == 1 && $out == *'no GNU C library'* ]]; then echo "RESULT musl-refused PASS $out"
        else echo "RESULT musl-refused FAIL exit $code $out"; fi
        drop; return
    fi
    missing="$(as_user sh /t/plain.sh libs | tr '\n' ' ')"
    echo "RESULT missing-libs INFO ${missing:-none}"
    as_root "$(refresh "$distro")" >/dev/null 2>&1
    if [[ -n "${missing// /}" ]]; then
        packages="$(for lib in $missing; do package_for "$lib"; done | sort -u | tr '\n' ' ')"
        echo "PACKAGES $packages"
        install "$packages" >/dev/null || echo "RESULT libs-install FAIL $packages"
    fi
    # Every desktop has the certificates; these small images do not.
    install curl ca-certificates >/dev/null || echo "RESULT curl-install FAIL"
    as_user sh /t/plain.sh ready
    as_user sh /t/plain.sh fetch
    if install "$(x11_packages)" > "$logs/$distro.x11.log" 2>&1; then
        as_user bash /t/x11.sh
        code=$?
        [[ $code == 0 ]] || echo "RESULT x11-session FAIL exit $code"
        docker cp "$container:/tmp/shots/." "$logs/$distro-shots" >/dev/null 2>&1
    else echo "RESULT x11-packages FAIL $(tail -3 "$logs/$distro.x11.log" | tr '\n' ' ')"; fi
    drop
    [[ $plasma == full && ${SAYLINE_TEST_PLASMA:-1} == 1 ]] || return 0

    # KWin needs the host's render node to composite at all.
    device=()
    [[ -e /dev/dri/renderD128 ]] && device=(--device /dev/dri/renderD128 --group-add "$(stat -c %g /dev/dri/renderD128)")
    start "$distro" plasma "$image" || { echo "RESULT container FAIL plasma"; return 1; }
    as_root "$(refresh "$distro")" >/dev/null 2>&1
    if install "$(plasma_packages)" > "$logs/$distro.packages.log" 2>&1; then
        echo "RESULT plasma-packages INFO installed"
        docker exec -u 1000:1000 -e PLASMA=6 "$container" bash /t/plasma.sh
        code=$?
        [[ $code == 0 ]] || echo "RESULT plasma-session FAIL exit $code"
    else
        echo "RESULT plasma-packages FAIL $(tail -3 "$logs/$distro.packages.log" | tr '\n' ' ')"
    fi
    drop
}

appimage="$(ls "$root"/dist/Sayline-*-x86_64.AppImage 2>/dev/null | tail -n1)"
if [[ ${1:-} == *.AppImage ]]; then appimage="$1"; shift; fi
[[ $# -gt 0 && -z $1 ]] && shift
[[ -f "$appimage" ]] || { echo "No AppImage. Run packaging/appimage/build.sh first." >&2; exit 1; }
appimage="$(readlink -f -- "$appimage")"
logs="${SAYLINE_TEST_LOGS:-$root/dist/test-logs}"
mkdir -p "$logs"
model="${SAYLINE_TEST_MODEL:-${XDG_DATA_HOME:-$HOME/.local/share}/sayline/models/SmolLM2-135M-Q8_0.gguf}"
[[ -f "$model" ]] || { echo "No language model at $model; set SAYLINE_TEST_MODEL." >&2; exit 1; }
if [[ -n "$(find "$model" ! -perm -004)" ]]; then  # containers read it as another user
    cp -- "$model" "$logs/model.gguf"; chmod 644 "$logs/model.gguf"; model="$logs/model.gguf"
fi
chmod -R a+rX "$here/test"

names=("$@")
((${#names[@]})) || read -ra names <<< "$all"
jobs="${SAYLINE_TEST_JOBS:-2}"
# shellcheck disable=SC2154
trap 'for n in $(docker ps -aq --filter name=^sayline-test- ); do docker rm -f "$n" >/dev/null; done; exit 130' INT TERM
for name in "${names[@]}"; do
    image_of "$name" >/dev/null || exit 1
    while (($(jobs -rp | wc -l) >= jobs)); do wait -n; done
    { one "$name" > "$logs/$name.log" 2>&1; echo "finished $name"; } &
done
wait
rm -f "$logs/model.gguf"

status=0
for name in "${names[@]}"; do
    echo "== $name"
    grep '^RESULT ' "$logs/$name.log" | sed 's/^RESULT /  /'
    if grep -qE 'Aborted|dumped core|Segmentation fault' "$logs/$name.log"; then
        echo "  crash FAIL a program aborted, see $logs/$name.log"
        status=1
    fi
    if grep -qE '^RESULT .* FAIL' "$logs/$name.log" || ! grep -q '^RESULT ' "$logs/$name.log"; then status=1; fi
done
exit $status
