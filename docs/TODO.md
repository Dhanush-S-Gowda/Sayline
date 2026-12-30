# Sayline 0.5.0: what is left

The contract for every part is `docs/NOTCH_SPEC.md`; what the tests cover is in
`tests/COVERAGE.md`. Preview: `./scripts/preview.sh ./build/sayline`

## State when work stopped (2026-12-30)
Last pushed commit on `notch-ui`: `2bd0090`. Everything below is in the working tree only,
**not committed, not pushed, not installed**. The full test suite has not run on it.

| Part | State |
|---|---|
| Focus error at a cold start ("KWin has not reported the focused app") | Done; reproduced before and gone after in a private KWin; tests pass |
| Pasting optional: `--paste auto\|never`, installer accepts a missing `ydotool` | Done, tests pass |
| Pencil button in the notch that opens the word list | Done, tests pass. Window tests not repeated since its last change of place (beside the time in the bare notch). Not tried on a real desktop |
| `Sayline` in a new word list | Done, tests pass |
| Lists `1. Text`, capital `K`, "I", sentence starts, accented first letters | Done; short model suites pass, long ones not run |
| Lost speech (section "Audio" of the spec) | Code complete, works with a real server; 6 older tests still expect the old behaviour. See "Lost speech" |
| `tests/audio_test.cpp` for it | Written without sight of the code; results: see "Lost speech" |
| AppImage (`packaging/appimage/`) | Scripts written, no finished file yet; see "AppImage" |
| CI: Windows and macOS engine | Changes not pushed yet; see "CI" |

## Lost speech
Two real dictations broke off after 119 s and 153 s. Cause, reproduced on a separate server:
nemo-speech 0.3.0 (cpp-httplib 0.50.1) reads a WebSocket frame header with single reads from
a 4096-byte buffer. When the server is behind and a header straddles a refill, it drops the
TCP connection (code 1006). It is not the pong timeout, and no server flag avoids it. That
the two real cases had this cause is likely, not proven: there is no server log of them.

| Frames, server behind | Result |
|---|---|
| Sizes used up to `2bd0090` (about 690 bytes) | dropped 4 of 4 |
| 2040 or 4088 bytes payload (2048 or 4096 on the wire) | no drop in 3 runs, up to 70 s behind |

Measured with a Python client, not with QWebSocket. Fix: frames of 2040 bytes, the whole
session's audio kept in memory and sent again on a new connection. A commit in mid-speech
damages the word at the cut, so there is none. Without extra load the server needs 0.31 s
for 1 s of audio; with 8 busy threads 1.14 s, so it falls behind.

Checked with the real Controller and nemo-speech, 60 s of recorded speech at real time,
no language model, other work running on the computer:

| Run | Words | Wait after the stop |
|---|---|---|
| Undisturbed | 153 | 42.9 s |
| 8 busy threads | 153, identical | 48.2 s, no lost connection |
| Server killed at 20 s | 153, identical | 5.5 s, server started again |

Open:
- The wait after the stop: over 40 s is too long to be pleasant. Measure on a quiet
  computer first; the backlog comes from a server slower than speech.
- `controller` test: 116 passed, 6 failed, 4 skipped, before the last change (port check).
  By the report the 6 expect an immediate error or the old 4 s limit; adapt them to the spec.
- Not exercised: a real microphone and its last 250 ms; a server ping during a backlog
  (its 6-byte pong breaks the alignment; the reconnect then has to save the dictation).

## AppImage
**No AppImage exists yet.** In Docker everything compiles (436 of 436); then collecting the
libraries stopped at `libXrandr.so.2`, needed by Qt's FFmpeg plugin. `build-inside.sh` is
changed for that (X extension libraries come from the host) but was not run again; another
missing library may follow. Untested: starting it, `--check`, `--install`, `--uninstall`,
every distribution, FUSE, size, and the default build after the `SAYLINE_PORTABLE_CPU` option.

```sh
packaging/appimage/build.sh        # about 15 min; SAYLINE_APPIMAGE_CACHE=<folder> keeps downloads
packaging/appimage/test-distros.sh '' fedora-44 ubuntu-newest arch   # no arguments: all
```

SELinux blocks the mounts, so both scripts use `--security-opt label=disable`. `AppRun`
unsets the user's Qt plugin and theme variables; the text editor that the pencil button
starts does not get them either.

## CI
Run for `2bd0090`: Fedora, Ubuntu engine, sanitizers and lint pass.
- Windows: suite `quality` scored 19 of 24, the limit is 80% (Linux has 20). One expectation
  was wrong ("london" in lower case). `annotate-failure.sh` now shows the missed sentences.
- macOS: suite `long` ran into its limit of 1800 s: 4 threads on 3 cores. The tests now use
  no more threads than cores.
`required` stays red until both pass.

## To do
1. The open points of "Lost speech", then run the whole suite once.
2. Commit and push to `notch-ui`; get `required` green.
3. `./scripts/install-kde.sh`, then real use: microphone, one paste at the end, clicks
   passing beside the notch, the pencil button, a new session on the other monitor.
4. Finish the AppImage and test it on several distributions.
5. Smaller speech and language models: q4_k, q5_k and q6_k speech models are converted
   from the official one but **not evaluated**; official SmolLM2 Q4_K_M is 101 MB. Change only
   if accuracy does not suffer measurably. Threads and right context are not measured either.
6. Branch protection for `main` that requires the check `required` (owner's decision).
7. GNOME support (owner's decision): needs a GNOME Shell extension for the shortcut, the
   focused window and the placement of the notch.
8. Report the frame header bug to the nemo-speech project (owner's decision).
9. Later: Windows and macOS versions. Unsigned: consider SignPath Foundation for Windows;
   macOS needs "Open Anyway".

## CPU and memory
Real dictation of 4 min 18 s on an i5-1235U, version `d97a05e`, with other work running, so
only a rough guide: speech server 137% of one core on average and about 625 MB; Sayline with
the language model 25% and about 330 MB. Idle with models loaded: 0% CPU, about 1.2 GB; both
end 5 minutes after the last dictation. To be measured again on a quiet computer.

## Speed
Short sentences on an idle 12-thread computer: 0.4-0.9 s with 2 listed names, 1.0-2.2 s
with 200. The 8-15 s seen earlier came mostly from other work running at the same time.

## Known limits
- "windows" can stay in lower case; ordinary words can get a capital in mid-sentence
  ("the previous Tokens"). Untested idea: in the `k == 0` path of `LiveFormatter::step()`
  compare both cases with `Lm::continuations`, keep the capital only above a margin and
  never for words such as "it".
- Words the speech model mishears are not repaired, except names in the word list.
- A name can replace a real word in rare sentences ("my neighbour is Danish").
- With both "Prime" and "Velmora Prime" listed, a misheard "vel mora prime" is not
  corrected, because a heard listed word is never replaced.
