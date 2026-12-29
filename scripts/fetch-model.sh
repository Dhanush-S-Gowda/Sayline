#!/usr/bin/env bash
# Download the small language model that punctuates and corrects (145 MB, Apache 2.0).
set -euo pipefail
revision=1076b85d135017971845b19b8d07df1479155988
sha256=813966e2b5e5aba261f6f198849a13b815db3c77bf4e389e72aa1e0f35a0d455
name=SmolLM2-135M-Q8_0.gguf
target="${XDG_DATA_HOME:-$HOME/.local/share}/sayline/models/$name"
verify() { printf '%s  %s\n' "$sha256" "$1" | sha256sum --check --status; }
if [[ -f "$target" ]] && verify "$target"; then
    printf 'Already there: %s\n' "$target"
    exit 0
fi
mkdir -p "$(dirname -- "$target")"
partial="$(mktemp "$target.XXXXXX")"
trap 'rm -f -- "$partial"' EXIT
curl --fail --location --proto '=https' --proto-redir '=https' --output "$partial" \
    "https://huggingface.co/ggml-org/SmolLM2-135M-GGUF/resolve/$revision/$name"
if ! verify "$partial"; then
    printf '%s\n' 'The downloaded model does not match its checksum. Nothing was installed.' >&2
    exit 1
fi
mv -- "$partial" "$target"
trap - EXIT
printf 'Installed: %s\n' "$target"
