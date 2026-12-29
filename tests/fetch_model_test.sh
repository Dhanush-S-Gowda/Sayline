#!/usr/bin/env bash
# Black box test of scripts/fetch-model.sh: a fake curl, a PATH without any other
# downloader, a private HOME. No network, nothing outside the fixture is written.
set -euo pipefail
source_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
script="$source_dir/scripts/fetch-model.sh"
expected=813966e2b5e5aba261f6f198849a13b815db3c77bf4e389e72aa1e0f35a0d455
name=SmolLM2-135M-Q8_0.gguf
real_model="${SAYLINE_LM:-}"

fixture="$(mktemp -d "${TMPDIR:-/tmp}/sayline-fetch-test.XXXXXX")"
trap '/usr/bin/rm -rf -- "$fixture"' EXIT
mkdir -p "$fixture/bin"
for tool in bash sh env sha256sum shasum mkdir mv rm cp ln cat mktemp dirname basename stat wc cut awk sed grep \
            head tail tr chmod install touch printf test uname readlink realpath date sleep sync flock find sort; do
    found="$(command -v "$tool" || true)"
    if [[ "$found" == /* ]]; then ln -s "$found" "$fixture/bin/$tool"; fi
done
# FAKE_MODE: good = serve the file named by FAKE_PAYLOAD; bad = serve other bytes;
# broken = write part of a file, then fail like a dropped connection.
cat > "$fixture/bin/curl" <<'MOCK'
#!/usr/bin/env bash
set -eu
printf '%s\n' "$*" >> "$FAKE_LOG"
output=
while (($#)); do
    case "$1" in
        --output) output="$2"; shift ;;
        --output=*) output="${1#*=}" ;;
        --*) ;;
        -*o) output="$2"; shift ;;
        -o*) output="${1#-o}" ;;
    esac
    shift
done
serve() {
    case "$FAKE_MODE" in
        good) cat "$FAKE_PAYLOAD" ;;
        bad) printf 'not the model' ;;
        broken) printf 'half a mod' ;;
    esac
}
if [[ -n "$output" && "$output" != - ]]; then serve > "$output"; else serve; fi
[[ "$FAKE_MODE" != broken ]] || exit 18
MOCK
chmod +x "$fixture/bin/curl"

failures=0
fail() { echo "FAIL: $*" >&2; failures=$((failures + 1)); }

# run HOME_DIR MODE [XDG_DATA_HOME]; sets `status`. The script sees only this environment.
run() {
    local vars=("HOME=$1" "PATH=$fixture/bin" "FAKE_MODE=$2" "FAKE_LOG=$fixture/curl.log"
                "FAKE_PAYLOAD=$real_model" "TMPDIR=$fixture/tmp")
    if [[ -n "${3:-}" ]]; then vars+=("XDG_DATA_HOME=$3"); fi
    mkdir -p "$1" "$fixture/tmp"
    : > "$fixture/curl.log"
    status=0
    (cd "$fixture" && /usr/bin/env -i "${vars[@]}" "$fixture/bin/bash" "$script") > "$fixture/output" 2>&1 || status=$?
}
files_under() { if [[ -d "$1" ]]; then find "$1" ! -type d | sort; fi; }
hash_of() { local h; h="$(sha256sum < "$1")"; printf '%s' "${h%% *}"; }

# --- a download that does not verify installs nothing ---
for mode in bad broken; do
    data="$fixture/$mode/data"
    run "$fixture/$mode/home" "$mode" "$data"
    [[ "$status" != 0 ]] || fail "$mode download: the script reported success"
    [[ -s "$fixture/curl.log" ]] || fail "$mode download: curl was not used"
    [[ -z "$(files_under "$data")" ]] || fail "$mode download: files left behind: $(files_under "$data")"
    [[ -z "$(files_under "$fixture/$mode/home")" ]] || fail "$mode download: files left in HOME"
done

# --- a damaged file that is already there is never taken as verified ---
data="$fixture/damaged/data"
mkdir -p "$data/sayline/models"
printf 'damaged' > "$data/sayline/models/$name"
run "$fixture/damaged/home" bad "$data"
[[ "$status" != 0 ]] || fail "damaged file and bad download: success reported"
[[ -s "$fixture/curl.log" ]] || fail "a damaged file was accepted without downloading"
extra="$(files_under "$data" | grep -v "/sayline/models/$name\$" || true)"
[[ -z "$extra" ]] || fail "partial files left beside the damaged model: $extra"
if [[ -f "$data/sayline/models/$name" ]] && grep -q 'not the model' "$data/sayline/models/$name"; then
    fail "the rejected download was installed"
fi

if [[ ! -f "$real_model" || "$(hash_of "$real_model")" != "$expected" ]]; then
    ((failures == 0)) || exit 1
    echo "SKIP: SAYLINE_LM does not name the pinned model; success cases not run" >&2
    if [[ "${SAYLINE_REQUIRE_ALL:-}" == 1 ]]; then exit 1; fi
    exit 77
fi

check_installed() { # DATA_DIR LABEL
    local model="$1/sayline/models/$name"
    [[ "$status" == 0 ]] || { fail "$2: status $status: $(cat "$fixture/output")"; return; }
    [[ -f "$model" ]] || { fail "$2: no model at $model"; return; }
    [[ "$(hash_of "$model")" == "$expected" ]] || fail "$2: installed file has the wrong hash"
    [[ "$(files_under "$1")" == "$model" ]] || fail "$2: other files left: $(files_under "$1")"
}

# --- a fresh install, to $XDG_DATA_HOME (with a space in the path) ---
data="$fixture/fresh/data dir"
run "$fixture/fresh/home" good "$data"
check_installed "$data" "fresh install"
grep -q 'https://' "$fixture/curl.log" || fail "the model is not fetched over https"

# --- a verified file: nothing is done ---
if [[ -f "$data/sayline/models/$name" ]]; then
    touch -d '2001-01-01 00:00:00 UTC' "$data/sayline/models/$name"
    run "$fixture/fresh/home" bad "$data"
    [[ "$status" == 0 ]] || fail "second run failed with status $status"
    [[ ! -s "$fixture/curl.log" ]] || fail "curl ran although a verified model exists"
    [[ "$(stat -c %Y "$data/sayline/models/$name")" == 978307200 ]] || fail "the verified model was rewritten"
    check_installed "$data" "second run"
fi

# --- a damaged file is replaced by a good download ---
data="$fixture/damaged/data"
run "$fixture/damaged/home" good "$data"
check_installed "$data" "replacing a damaged file"

# --- without XDG_DATA_HOME: ~/.local/share ---
run "$fixture/plain/home" good
check_installed "$fixture/plain/home/.local/share" "default data directory"

((failures == 0)) || exit 1
echo "PASS: fetch-model installs only a verified model and leaves nothing partial."
