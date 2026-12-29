#!/usr/bin/env bash
# Put the pinned language model at $1. The hash is checked every time, also for a
# file that came out of the CI cache.
set -euo pipefail
target="$1"
revision=1076b85d135017971845b19b8d07df1479155988
url="https://huggingface.co/ggml-org/SmolLM2-135M-GGUF/resolve/$revision/SmolLM2-135M-Q8_0.gguf"
sha256=813966e2b5e5aba261f6f198849a13b815db3c77bf4e389e72aa1e0f35a0d455
size=144810560

if [[ ! -f "$target" ]]; then
    mkdir -p "$(dirname -- "$target")"
    curl --fail --location --proto '=https' --retry 3 --max-time 600 --output "$target.part" "$url"
    mv -- "$target.part" "$target"
fi
actual_size=$(($(wc -c < "$target")))
if [[ "$actual_size" != "$size" ]]; then
    echo "Model size is $actual_size, expected $size" >&2
    exit 1
fi
if command -v sha256sum > /dev/null; then
    actual=$(sha256sum < "$target")
else
    actual=$(shasum -a 256 < "$target")
fi
if [[ "${actual%% *}" != "$sha256" ]]; then
    echo "Model hash is ${actual%% *}, expected $sha256" >&2
    exit 1
fi
