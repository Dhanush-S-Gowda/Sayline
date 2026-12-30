#!/usr/bin/env bash
# Runs in the build container: /src tree, /cache downloads, /work scratch, /out result.
set -euo pipefail
trap 'echo "build-inside.sh: line $LINENO failed" >&2' ERR
qt=/work/qt
app=/work/AppDir
packaging=/src/packaging/appimage

mkdir -p "$qt/lib" /work/cmake /work/llama /work/flite
for archive in qtbase qtdeclarative qtwayland qtmultimedia qtwebsockets qtshadertools qttools; do
    7z x -y -bso0 -bsp0 -o"$qt" "/cache/$archive.7z"
done
7z x -y -bso0 -bsp0 -o"$qt/lib" /cache/icu.7z
tar -C /work/cmake --strip-components=1 -xzf /cache/cmake.tar.gz
tar -C /work/llama --strip-components=1 -xzf /cache/llama.tar.gz
tar -C /work/flite --strip-components=1 -xzf /cache/flite.tar.gz
mkdir -p /work/wl-clipboard
tar -C /work/wl-clipboard --strip-components=1 -xzf /cache/wl-clipboard.tar.gz
CC=gcc-12 meson setup /work/wl-build /work/wl-clipboard --buildtype=release \
    -Dzshcompletiondir=no -Dfishcompletiondir=no
ninja -C /work/wl-build -j "$JOBS"

version="$(sed -n -E 's/^project\(Sayline VERSION ([0-9.]+).*/\1/p' /src/CMakeLists.txt)"
[[ -n "$version" ]]
export LD_LIBRARY_PATH="$qt/lib"  # for moc and friends, in this container only
/work/cmake/bin/cmake -S /src -B /work/cmake-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=gcc-12 -DCMAKE_CXX_COMPILER=g++-12 -DCMAKE_PREFIX_PATH="$qt" \
    -DBUILD_TESTING=OFF -DSAYLINE_PORTABLE_CPU=ON -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
    -DFETCHCONTENT_SOURCE_DIR_LLAMA=/work/llama -DFETCHCONTENT_SOURCE_DIR_FLITE=/work/flite 2>&1 | tee /work/configure.log
# CMake only warns, and builds without the shortcut and click-through on X11.
! grep -q 'libX11 and libXext headers not found' /work/configure.log \
    || { echo "libx11-dev or libxext-dev is missing in Containerfile" >&2; exit 1; }
/work/cmake/bin/cmake --build /work/cmake-build -j "$JOBS" --target sayline sayline-format
unset LD_LIBRARY_PATH

rm -rf "$app"
usr="$app/usr"
mkdir -p "$usr/bin" "$usr/lib" "$usr/plugins" "$usr/qml" "$usr/share/sayline" "$usr/share/licenses"
cp /work/cmake-build/sayline /work/cmake-build/engine/sayline-format "$qt/bin/qdbus" "$usr/bin/"
printf '[Paths]\nPrefix=..\n' > "$usr/bin/qt.conf"
# A directory of their own, which AppRun puts at the end of PATH.
install -D -s -m 755 -t "$usr/libexec/wl-clipboard" /work/wl-build/src/wl-copy /work/wl-build/src/wl-paste

# ggml loads its CPU back ends by name, so nothing lists them as needed.
find /work/cmake-build -name 'libggml-cpu-*.so' -exec cp -t "$usr/lib" {} +
ls "$usr/lib"/libggml-cpu-*.so >/dev/null

for plugin in platforms/libqwayland-generic.so platforms/libqwayland-egl.so platforms/libqoffscreen.so \
    platforms/libqxcb.so xcbglintegrations/libqxcb-egl-integration.so xcbglintegrations/libqxcb-glx-integration.so \
    platforminputcontexts/libcomposeplatforminputcontextplugin.so \
    platforminputcontexts/libibusplatforminputcontextplugin.so wayland-decoration-client/libbradient.so \
    wayland-shell-integration/libxdg-shell.so wayland-graphics-integration-client/libqt-plugin-wayland-egl.so \
    multimedia/libffmpegmediaplugin.so imageformats/libqico.so tls/libqopensslbackend.so; do
    install -D -m 755 "$qt/plugins/$plugin" "$usr/plugins/$plugin"
done
# Only the QML modules that qml/*.qml import, without their other sub-modules.
for module in QtQml QtQml/Models QtQml/WorkerScript QtQuick QtQuick/Window QtQuick/Shapes QtQuick/Templates; do
    mkdir -p "$usr/qml/$module"
    find "$qt/qml/$module" -maxdepth 1 -type f ! -name '*.qmltypes' -exec cp -t "$usr/qml/$module" {} +
done

# Qt loads OpenSSL by name, so nothing lists it as needed. The certificates are the
# system's: Qt looks where each distribution keeps them.
for library in libssl.so.3 libcrypto.so.3; do
    cp -L "/usr/lib/x86_64-linux-gnu/$library" "$usr/lib/$library"
    echo "$library /usr/lib/x86_64-linux-gnu/$library" > "/work/$library.from"
done

# A new import in qml/ must be added to the list above.
for module in $(sed -n -E 's/^import (Qt[A-Za-z0-9.]*).*/\1/p' /src/qml/*.qml | sort -u); do
    [[ -f "$usr/qml/${module//.//}/qmldir" ]] || { echo "QML module $module is not bundled" >&2; exit 1; }
done

# Left to the system: the C and C++ runtime, what must match the graphics driver (GL,
# DRM, and the X11 and XCB parts Mesa uses), what the system's fonts, sound and message
# bus need, and GLib, which the system's HarfBuzz links. Everything else is bundled.
host='^(ld-linux.*|lib(c|m|dl|rt|pthread|resolv|stdc\+\+|gcc_s|z|zstd|GL|EGL|GLX|GLdispatch|drm|gbm|vulkan|X11|X11-xcb|xcb|xcb-(dri2|dri3|glx|present|randr|shm|sync|xfixes)|wayland-client|fontconfig|freetype|harfbuzz|fribidi|expat|uuid|glib-2\.0|gthread-2\.0|gobject-2\.0|gio-2\.0|gmodule-2\.0|dbus-1|pulse|asound))\.so(\..*)?$'
: > /work/host-libs
: > /work/system-libs
cat /work/libssl.so.3.from /work/libcrypto.so.3.from >> /work/system-libs
mapfile -t queue < <(find "$usr/bin" "$usr/lib" "$usr/plugins" "$usr/qml" -type f \( -name '*.so*' -o -perm -u+x \))
while ((${#queue[@]})); do
    file="${queue[0]}"; queue=("${queue[@]:1}")
    while read -r need; do
        [[ -e "$usr/lib/$need" ]] && continue
        if [[ "$need" =~ $host ]]; then echo "$need" >> /work/host-libs; continue; fi
        found="$(find "$qt/lib" /work/cmake-build -name "$need" -print -quit)"
        # Qt's official binaries come from RHEL; Ubuntu names the same bzip2 differently.
        [[ "$need" != libbz2.so.1 ]] || found=/lib/x86_64-linux-gnu/libbz2.so.1.0
        if [[ -z "$found" ]]; then
            found="$(/sbin/ldconfig -p | awk -v n="$need" '$1 == n && /x86-64/ && !seen++ {print $NF}')"
            [[ -n "$found" ]] || { echo "Cannot find $need (needed by $file)" >&2; exit 1; }
        fi
        case "$found" in "$qt"/* | /work/*) ;; *) echo "$need $found" >> /work/system-libs ;; esac
        cp -L "$found" "$usr/lib/$need"
        queue+=("$usr/lib/$need")
    done < <(objdump -p "$file" 2>/dev/null | awk '$1 == "NEEDED" {print $2}')
done
# Make every file find the bundled libraries by its own place: no LD_LIBRARY_PATH.
while IFS= read -r -d '' file; do
    objdump -p "$file" >/dev/null 2>&1 || continue
    directory="$(dirname "$file")"
    relative="$(realpath --relative-to="$directory" "$usr/lib")"
    if [[ "$relative" == . ]]; then rpath='$ORIGIN'; else rpath="\$ORIGIN/$relative"; fi
    patchelf --set-rpath "$rpath" "$file"
done < <(find "$usr/bin" "$usr/lib" "$usr/plugins" "$usr/qml" -type f -print0)
strip --strip-unneeded "$usr/bin/sayline" "$usr/bin/sayline-format" "$usr/lib"/lib{ggml,llama}*.so*

install -m 755 "$packaging/AppRun" "$app/AppRun"
install -m 755 "$packaging/integration.sh" "$usr/share/sayline/integration.sh"
cp -R /src/packaging/kwin-shortcut "$usr/share/sayline/kwin-shortcut"
cp /src/packaging/org.sayline.Sayline.desktop /src/packaging/icons/org.sayline.Sayline.png "$app/"
cp /src/packaging/org.sayline.Sayline.desktop /src/packaging/icons/org.sayline.Sayline.png "$usr/share/sayline/"
cp "$app/org.sayline.Sayline.png" "$app/.DirIcon"
echo "$version" > "$usr/share/sayline/version"

licences="$usr/share/licenses"
cp /src/LICENSE "$licences/Sayline-MIT.txt"
cp /usr/share/common-licenses/LGPL-3 "$licences/LGPL-3.0.txt"
cp /usr/share/common-licenses/GPL-3 "$licences/GPL-3.0.txt"
cp /usr/share/common-licenses/LGPL-2.1 "$licences/LGPL-2.1.txt"
cp /work/llama/LICENSE "$licences/llama.cpp-ggml-MIT.txt"
for extra in /work/llama/licenses/*; do [[ -f "$extra" ]] && cp "$extra" "$licences/llama.cpp-$(basename "$extra").txt"; done
cp /work/flite/COPYING "$licences/Flite.txt"
cp /cache/icu-LICENSE "$licences/ICU.txt"
cp /cache/runtime-LICENSE "$licences/AppImage-type2-runtime.txt"
cp /work/wl-clipboard/COPYING "$licences/wl-clipboard-GPL-3.0.txt"
mkdir -p "$licences/qt-sbom"
cp "$qt"/sbom/{qtbase,qtdeclarative,qtwayland,qtmultimedia,qtwebsockets}-*.source.spdx "$licences/qt-sbom/"
while read -r _ path; do
    # The file behind the name belongs to the package; /lib is /usr/lib to dpkg.
    real="$(readlink -f -- "$path")"
    owner="$( (dpkg -S "$real" || dpkg -S "${real#/usr}") 2>/dev/null | sed -n '1s/:.*//p')"
    [[ -n "$owner" ]] && cp "/usr/share/doc/$owner/copyright" "$licences/$owner.txt"
done < /work/system-libs
cat > "$licences/NOTICE.txt" <<NOTICE
Sayline $version AppImage: what is inside besides Sayline (MIT).

Qt 6.8.3, unmodified official binaries, LGPL-3.0 (qdbus: GPL-3.0 or LGPL-3.0 as
stated in qt-sbom/). Source: https://download.qt.io/official_releases/qt/6.8/6.8.3/
The libraries are separate files: unpack with --appimage-extract and replace them.
FFmpeg 7.1 libraries as shipped with Qt Multimedia, LGPL-2.1 or later.
Source: https://ffmpeg.org/releases/ and Qt's build scripts in qt5.git.
ICU 73.2 (ICU.txt). llama.cpp/ggml b13759, MIT. Flite's CMU lexicon, BSD-style.
AppImage type2 runtime 20251108, MIT, statically linking libfuse (LGPL-2.1),
squashfuse, zlib and zstd. Source: https://github.com/AppImage/type2-runtime
OpenSSL 3, Apache-2.0, as packaged by Ubuntu 22.04 (libssl3.txt), for downloads.
wl-clipboard 2.3.0 (wl-copy, wl-paste; separate programs), GPL-3.0-or-later.
Source: https://github.com/bugaevc/wl-clipboard/archive/refs/tags/v2.3.0.tar.gz
Third-party code inside Qt is listed with its licences in qt-sbom/.
NOTICE

name="Sayline-$version-x86_64.AppImage"
mksquashfs "$app" /work/app.squashfs -root-owned -noappend -no-progress -quiet \
    -comp zstd -Xcompression-level 19 -b 256K -mkfs-time 0 -all-time 0
cat /cache/runtime-x86_64 /work/app.squashfs > "/out/$name.part"
chmod 755 "/out/$name.part"
mv -f "/out/$name.part" "/out/$name"
(cd /out && sha256sum "$name" > "$name.sha256")

{
    echo "Bundled files:"; (cd "$app" && find . -type f ! -path './usr/share/licenses/*' -printf '%s %P\n' | sort -rn)
    echo "Left to the system:"; sort -u /work/host-libs
    echo "System libraries bundled:"; sort -u /work/system-libs
    echo "Newest glibc symbol needed:"
    find "$app" -type f -exec objdump -T {} + 2>/dev/null | grep -oE 'GLIBC_[0-9.]+' | sort -Vu | tail -n1 || true
    echo "Newest libstdc++ symbol needed:"
    find "$app" -type f -exec objdump -T {} + 2>/dev/null | grep -oE 'GLIBCXX_[0-9.]+' | sort -Vu | tail -n1 || true
} > "/out/$name.contents.txt"
ls -l "/out/$name"; cat "/out/$name.sha256"
