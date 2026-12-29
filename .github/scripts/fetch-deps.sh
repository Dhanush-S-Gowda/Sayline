#!/usr/bin/env bash
# Download the engine's two source dependencies, verify them, and unpack them into
# $1/llama and $1/flite for -DFETCHCONTENT_SOURCE_DIR_*. engine/CMakeLists.txt
# has no hashes, so CI checks them here.
set -euo pipefail
target="$1"
cmake_file="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)/engine/CMakeLists.txt"

fetch() {
    local name="$1" url="$2" sha256="$3" actual
    # A version bump in the engine must update the hash here, never bypass it.
    grep -qF -- "$url" "$cmake_file" || { echo "engine/CMakeLists.txt no longer uses $url" >&2; exit 1; }
    mkdir -p "$target/$name"
    curl --fail --location --proto '=https' --retry 3 --max-time 600 --output "$target/$name.tar.gz" "$url"
    if command -v sha256sum > /dev/null; then
        actual=$(sha256sum < "$target/$name.tar.gz")
    else
        actual=$(shasum -a 256 < "$target/$name.tar.gz")
    fi
    [[ "${actual%% *}" == "$sha256" ]] || { echo "$name: hash is ${actual%% *}, expected $sha256" >&2; exit 1; }
    tar -xzf "$target/$name.tar.gz" -C "$target/$name" --strip-components=1
}

fetch llama https://github.com/ggml-org/llama.cpp/archive/refs/tags/b13759.tar.gz \
    4922a3461dc483466ccba950cdf961457a45e0c960b95571c36643ed0278b321
fetch flite https://github.com/festvox/flite/archive/6c9f20dc915b17f5619340069889db0aa007fcdc.tar.gz \
    5d23a2c6248568708aff4996015baed49f02ccc2ec4de17de3b9e13b95491ce6
