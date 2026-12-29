#!/usr/bin/env bash
# Pinned actionlint and shellcheck, verified by checksum, unpacked into $1.
set -euo pipefail
target="$1"
mkdir -p "$target"
cd "$target"
curl --fail --location --proto '=https' --retry 3 --output actionlint.tar.gz \
    https://github.com/rhysd/actionlint/releases/download/v1.7.12/actionlint_1.7.12_linux_amd64.tar.gz
curl --fail --location --proto '=https' --retry 3 --output shellcheck.tar.xz \
    https://github.com/koalaman/shellcheck/releases/download/v0.11.0/shellcheck-v0.11.0.linux.x86_64.tar.xz
sha256sum --check --strict <<'SUMS'
8aca8db96f1b94770f1b0d72b6dddcb1ebb8123cb3712530b08cc387b349a3d8  actionlint.tar.gz
8c3be12b05d5c177a04c29e3c78ce89ac86f1595681cab149b65b97c4e227198  shellcheck.tar.xz
SUMS
tar -xzf actionlint.tar.gz actionlint
tar -xJf shellcheck.tar.xz --strip-components=1 shellcheck-v0.11.0/shellcheck
