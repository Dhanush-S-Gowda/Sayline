#!/usr/bin/env bash
# Build dist/Sayline-<version>-x86_64.AppImage from the current tree, in Docker.
#   SAYLINE_APPIMAGE_CACHE  downloads (default dist/cache)
#   SAYLINE_APPIMAGE_WORK   build folder, removed and recreated (default dist/work)
#   SAYLINE_BUILD_JOBS      compile jobs (default 4)
set -euo pipefail
here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd -- "$here/../.." && pwd)"
cache="${SAYLINE_APPIMAGE_CACHE:-$root/dist/cache}"
work="${SAYLINE_APPIMAGE_WORK:-$root/dist/work}"
jobs="${SAYLINE_BUILD_JOBS:-4}"
for tool in docker curl sha256sum tar git; do
    command -v "$tool" >/dev/null || { printf 'Missing: %s\n' "$tool" >&2; exit 1; }
done
mkdir -p "$cache" "$work" "$root/dist"
rm -rf -- "$work/source" "$work/build"
mkdir -p "$work/source" "$work/build"

# A snapshot, so that the tree may change while this builds.
(cd "$root" && git ls-files -z --cached --others --exclude-standard \
    | while IFS= read -r -d '' file; do if [[ -e "$file" ]]; then printf '%s\0' "$file"; fi; done \
    | tar --null --files-from=- -cf -) | tar -C "$work/source" -xf -

. "$here/versions.sh"
download_list | while read -r name url sha256; do
    if ! printf '%s  %s\n' "$sha256" "$cache/$name" | sha256sum --check --status 2>/dev/null; then
        printf 'Downloading %s\n' "$name"
        curl --fail --location --proto '=https' --proto-redir '=https' --retry 3 -sS -o "$cache/$name.part" "$url"
        printf '%s  %s\n' "$sha256" "$cache/$name.part" | sha256sum --check --status \
            || { printf 'Wrong checksum: %s\n' "$url" >&2; exit 1; }
        mv -- "$cache/$name.part" "$cache/$name"
    fi
done

cpus="$(nproc)"
if ((cpus > 4)); then cpus=4; fi  # Docker refuses more CPUs than there are

docker build -t sayline-appimage-build -f "$here/Containerfile" "$here"
docker run --rm --name sayline-test-build --ulimit core=0 --security-opt label=disable --cpus "$cpus" --memory 4g --user "$(id -u):$(id -g)" \
    -e HOME=/tmp -e JOBS="$jobs" \
    -v "$work/source:/src:ro" -v "$cache:/cache:ro" -v "$work/build:/work" -v "$root/dist:/out" \
    sayline-appimage-build bash /src/packaging/appimage/build-inside.sh
