#!/usr/bin/env bash
# `sayline --paste never|auto`: writes the setting and exits, with no session bus,
# no display and no tool started. Black box; everything lives in a fixture.
set -euo pipefail
binary="$1"
fixture="$(mktemp -d "${TMPDIR:-/tmp}/sayline-paste-test.XXXXXX")"
trap '/usr/bin/rm -rf -- "$fixture"' EXIT
mkdir -p "$fixture/bin" "$fixture/home" "$fixture/runtime"
chmod 700 "$fixture/runtime"
for tool in nemo-speech ydotool wl-copy wl-paste; do
    printf '#!/bin/sh\necho "%s $*" >> "%s/started"\nexit 1\n' "$tool" "$fixture" > "$fixture/bin/$tool"
    chmod +x "$fixture/bin/$tool"
done
settings="$fixture/config/sayline/settings.ini"

failures=0
fail() { echo "FAIL: $*" >&2; failures=$((failures + 1)); }

# paste VALUE: sets `status`.
paste() {
    status=0
    (cd "$fixture" && timeout 20 /usr/bin/env -i "HOME=$fixture/home" "PATH=$fixture/bin" \
        "XDG_CONFIG_HOME=$fixture/config" "XDG_DATA_HOME=$fixture/data" "XDG_STATE_HOME=$fixture/state" \
        "XDG_CACHE_HOME=$fixture/cache" "XDG_RUNTIME_DIR=$fixture/runtime" \
        "DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/sayline-test-bus" \
        "$binary" --paste "$1") > "$fixture/output" 2> "$fixture/error" || status=$?
}
# value SECTION KEY: the value in the settings file, or nothing.
value() {
    local section='' line
    [[ -f "$settings" ]] || return 0
    while IFS= read -r line || [[ -n "$line" ]]; do
        line="${line%$'\r'}"
        if [[ "$line" == \[*\] ]]; then
            section="${line:1:${#line}-2}"
        elif [[ "$section" == "$1" && "$line" == "$2"*=* ]]; then
            line="${line#*=}"
            printf '%s' "${line# }"
        fi
    done < "$settings"
}

# --- another value is refused; nothing is created ---
for bad in sometimes always NEVER ''; do
    paste "$bad"
    [[ "$status" == 1 ]] || fail "--paste '$bad': exit code $status, not 1"
    [[ -s "$fixture/error" ]] || fail "--paste '$bad': no error message"
    [[ ! -e "$settings" ]] || fail "--paste '$bad' wrote a settings file"
    /usr/bin/rm -rf -- "$fixture/config"
done

# --- never and auto are written ---
for good in never auto never; do
    paste "$good"
    [[ "$status" == 0 ]] || fail "--paste $good: exit code $status: $(head -c 600 "$fixture/error")"
    [[ "$(value output paste)" == "$good" ]] || fail "--paste $good: settings.ini does not say so"
done

# --- other keys are kept ---
mkdir -p "$fixture/config/sayline"
printf '[General]\nfirst=1\n\n[output]\npaste=auto\nother=kept\n\n[mine]\nkey=value\n' > "$settings"
paste never
[[ "$status" == 0 ]] || fail "exit code $status with other keys present"
[[ "$(value output paste)" == never ]] || fail "paste was not changed"
[[ "$(value output other)" == kept ]] || fail "another key of [output] was lost"
[[ "$(value mine key)" == value ]] || fail "another section was lost"
[[ "$(value General first)" == 1 ]] || fail "a general key was lost"

# --- a refused value leaves the file as it is ---
before="$(sha256sum < "$settings")"
paste sometimes
[[ "$status" == 1 ]] || fail "exit code $status for a refused value"
[[ "$(sha256sum < "$settings")" == "$before" ]] || fail "a refused value changed the file"

[[ ! -e "$fixture/started" ]] || fail "a tool was started: $(cat "$fixture/started")"

((failures == 0)) || exit 1
echo "PASS: --paste writes the setting and starts nothing."
