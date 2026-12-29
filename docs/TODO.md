# Sayline 0.5.0: what is left

The contract for every part is `docs/NOTCH_SPEC.md`; what the tests cover is in
`tests/COVERAGE.md`. Preview: `./scripts/preview.sh ./build/sayline`

## To do
1. Real use on the desktop: `./scripts/fetch-model.sh`, then `./scripts/install-kde.sh`.
   Check microphone, one paste at the end, clicks passing beside the notch, a new
   session on the other monitor while the notch is still visible, and that the words
   are in the clipboard after the speech server is stopped in mid-dictation.
2. Branch protection for `main` that requires the check `required` (owner's decision).
3. Later: Windows and macOS versions (paste, shortcut, window placement), AppImage,
   model download on first start. Release builds need `-DGGML_NATIVE=OFF`.
   Unsigned: consider SignPath Foundation for Windows; macOS needs "Open Anyway".

## Speed
Short sentences on an idle 12-thread computer: 0.4-0.9 s with 2 listed names, 1.0-2.2 s
with 200. The 8-15 s seen earlier came mostly from other work running at the same time.

## Known limits
- Lists read aloud get blank lines between items; "windows" can stay in lower case.
- A name can replace a real word in rare sentences ("my neighbour is Danish").
- With both "Prime" and "Velmora Prime" listed, a misheard "vel mora prime" is not
  corrected, because a heard listed word is never replaced.
