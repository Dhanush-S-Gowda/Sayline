#!/usr/bin/env bash
# Show why a step failed as an annotation, which can be read without signing in.
# Usage: annotate-failure.sh LOG...   Logs that do not exist are left out.
set -euo pipefail
for log in "$@"; do
    [[ -f "$log" ]] || continue
    # The lines that name a problem, else the end of the log.
    text="$(grep -aE 'error|Error|FAIL|Failed|\*\*\*|expected:|got:|Timeout|exception|ERROR:|SUMMARY:|not met:|^quality|checks passed' "$log" | head -60 || true)"
    [[ -n "$text" ]] || text="$(tail -40 "$log")"
    text="${text:0:12000}"
    text="${text//'%'/%25}"
    text="${text//$'\r'/}"
    text="${text//$'\n'/%0A}"
    printf '::error title=%s::%s\n' "$(basename -- "$log")" "$text"
done
