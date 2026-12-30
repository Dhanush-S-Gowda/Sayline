#!/bin/sh
# A distribution image without any Qt. Runs as a normal user.
# usage: plain.sh STAGE     prints "RESULT <test> <PASS|FAIL|INFO> <detail>"
export HOME=/tmp/home APPIMAGE_EXTRACT_AND_RUN=1 LANG=C.UTF-8
a="$HOME/My Apps/Sayline test.AppImage"
mkdir -p "$HOME/My Apps"; [ -f "$a" ] || { cp /dist/app.AppImage "$a"; chmod +x "$a"; }
result() { printf 'RESULT %s %s %s\n' "$1" "$2" "$3"; }
cd /tmp || exit 1
case "$1" in
bare)
    out=$("$a" --check 2>&1); code=$?; printf '%s\n' "$out"
    result bare-check INFO "exit $code"
    out=$(QT_QPA_PLATFORM=offscreen timeout 60 "$a" --smoke-test 2>&1); code=$?; printf '%s\n' "$out" | head -20
    result bare-smoke INFO "exit $code: $(printf '%s' "$out" | grep -m1 -oE 'lib[^ :]+\.so[^ :]*' || true)"
    ;;
libs)  # print the sonames that are missing, one per line
    "$a" --check 2>&1 | sed -n 's/.*install the packages that provide: //p' | tr ' ' '\n' | grep . ;;
ready)
    out=$("$a" --check 2>&1); code=$?; printf '%s\n' "$out"
    if printf '%s' "$out" | grep -q '^ok *libraries'; then result libraries PASS "none missing"; else result libraries FAIL "still missing"; fi
    if [ $code = 1 ] && printf '%s' "$out" | grep -q '^MISSING *desktop *no display' \
        && printf '%s' "$out" | grep -q '^ok *mode *copy only' && printf '%s' "$out" | grep -q '^MISSING *nemo-speech'; then
        result check PASS "exit 1: no display, no nemo-speech; copy only"
    else result check FAIL "exit $code"; fi
    out=$(QT_QPA_PLATFORM=offscreen timeout 90 "$a" --smoke-test 2>&1); code=$?; printf '%s\n' "$out"
    if [ $code = 0 ]; then result smoke PASS "exit 0"; else result smoke FAIL "exit $code"; fi
    tls=$(printf '%s' "$out" | grep -m1 '^secure connections')
    case "$tls" in
        *"yes, 0 "* | "" | *": no,"*) result downloads-tls FAIL "$tls" ;;
        *) result downloads-tls PASS "$tls" ;;
    esac
    for args in "" "--toggle" "--words"; do
        # shellcheck disable=SC2086
        out=$(timeout 60 "$a" $args 2>&1); code=$?; printf '%s\n' "$out"
        if [ $code = 1 ] && printf '%s' "$out" | grep -q 'no display'; then result "no-display ${args:-(none)}" PASS "exit 1 with reason"
        else result "no-display ${args:-(none)}" FAIL "exit $code"; fi
    done
    out=$(env -u DISPLAY -u WAYLAND_DISPLAY timeout 60 "$a" --quit 2>&1); code=$?; printf '%s\n' "$out"
    # Without a session bus it may fail, but only with an ordinary exit code.
    if [ $code -le 1 ]; then result quit-no-display PASS "exit $code, no abort"; else result quit-no-display FAIL "exit $code"; fi
    input='so hello there how are you doing today i wanted to ask whether the meeting is still on for tomorrow if it is please send me the agenda'
    if [ -f /models/model.gguf ]; then
        out=$(printf '%s\n' "$input" | "$a" --format /models/model.gguf --live 2>/tmp/fmt.err); code=$?
        plain() { printf '%s' "$1" | sed 's/\\n/ /g' | tr 'A-Z' 'a-z' | tr -cd 'a-z0-9 ' | tr -s ' ' | sed 's/ $//'; }
        if [ $code = 0 ] && [ "$(plain "$out")" = "$input" ] && printf '%s' "$out" | grep -q '[.?]'; then
            result format PASS "$(cat /tmp/fmt.err | tail -1)"
        else result format FAIL "exit $code $(tail -2 /tmp/fmt.err)"; fi
        printf 'FORMATTED %s\n' "$out"
    fi
    ;;
fetch)
    export SAYLINE_MODEL_URL=file:///models/model.gguf
    if "$a" --fetch-model && "$a" --fetch-model | grep -q 'Already there' \
        && [ "$(sha256sum < /models/model.gguf)" = "$(sha256sum < "$HOME/.local/share/sayline/models/SmolLM2-135M-Q8_0.gguf")" ]; then
        rm -r "$HOME/.local/share/sayline"
        echo wrong > /tmp/wrong
        if SAYLINE_MODEL_URL=file:///tmp/wrong "$a" --fetch-model; then result fetch-model FAIL "accepted a wrong file"
        elif [ -z "$(ls -A "$HOME/.local/share/sayline/models")" ]; then result fetch-model PASS "installed, wrong checksum refused"
        else result fetch-model FAIL "left a file behind"; fi
    else result fetch-model FAIL "download failed"; fi
    ;;
esac
