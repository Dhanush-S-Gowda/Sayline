# Sayline 0.5.0: what is left

The contract for every part is `docs/NOTCH_SPEC.md`; what the tests cover is in
`tests/COVERAGE.md`. Preview: `./scripts/preview.sh ./build/sayline`

## Needs a person
1. A real desktop trial on KDE: `./scripts/install-kde.sh` (or the AppImage with `--install`),
   then dictate with the microphone; one paste at the end; clicks passing beside the notch;
   the pencil; a new session on the other monitor; a dictation of more than three minutes.
2. The AppImage on a real GNOME session. Tested so far only with Xvfb in containers: the
   clipboard through XWayland, the shortcut and the notch's place are not proven on GNOME,
   XFCE, Sway or others, nor is starting it through FUSE.
3. The Windows and macOS builds on real machines. CI builds them and starts them once
   without a screen; nobody has dictated with them. They are unsigned: Windows warns, macOS
   needs "Open Anyway". For Windows, SignPath Foundation signs open source projects.

## Owner's decisions
- Merge `notch-ui` into `main`, and branch protection for `main` with the check `required`.
- Report the frame header bug to the nemo-speech project (0.4.0 is out; not checked there).
- Boosting the listed words in the recogniser (below).

## Ideas, measured
Recogniser, 60 utterances, 1136 words, computer busy (speed is rough):

| Model, right context | Word errors |
|---|---|
| installed q8, 6 (in use) | 3.17% |
| converted q8 / q6 / q5 / q4, 6 | 2.99 / 2.73 / 2.90 / 2.90% |
| converted q8, 13 | 3.26% |

The differences are within the noise. The q4 model (403 MB) would save memory; it needs a
larger comparison first.

Boosting (`speech_contexts` in `session.update`): the installed model ignores it, because it
has no tokenizer; converted ones work. "Sayline" in synthetic speech was heard in 20 of 24
clips at score 3 instead of 0, but "sailing club" became "Sayline Club" and some ordinary
words got capitals. Not used. If it is offered, then only as a choice of the user.

## Known limits
- Words the recogniser mishears are only repaired when they are in the word list: by sound,
  or exactly with "Heard as". "two" for "to" stays.
- The text after a list starts a new paragraph only after certain phrases (NOTCH_SPEC,
  "Engine"); other wordings stay in the last item. An item's own second sentence that begins
  with "Now" or "Overall" is split off.
- A name can replace a real word in rare sentences ("my neighbour is Danish"; "salem" can
  become Sayline). With "saline = Sayline" the medical word can no longer be dictated.
- With both "Prime" and "Velmora Prime" listed, a misheard "vel mora prime" is not
  corrected, because a heard listed word is never replaced.
- The wait after the stop, measured on a quiet laptop (Intel Core i5-1235U, 16 GB, no GPU, Fedora 44,
  balanced power profile, December 2026, LibriSpeech streamed in real time): the speech engine is
  done 0.3 to 0.4 s after the stop; one minute of speech sent at once takes 10 to 15 s. Earlier,
  with the computer busy, 60 s of speech waited over 40 s (0.31 s per second of audio when idle,
  1.14 s with 8 busy threads).
- macOS: the speech server outlives a crash of the app (not a normal end).
- Off KDE there is no tray icon: `sayline --quit` ends the app.

## Lost speech: background
nemo-speech 0.3.0 (cpp-httplib 0.50.1) reads a WebSocket frame header from a 4096-byte
buffer. When it is behind and a header straddles a refill, it drops the connection (code
1006). Hence frames of 2040 bytes, and the whole session's audio kept for a repetition.

## CPU and memory
Real dictation of 4 min 18 s on an i5-1235U, version `d97a05e`, other work running, so only a
rough guide: speech server 137% of one core and about 625 MB; Sayline with the language model
25% and about 330 MB. Idle with models loaded: 0% CPU, about 1.2 GB, until 5 minutes after the
last dictation.

## Rebuilding the AppImage
```sh
packaging/appimage/build.sh          # about 5-15 min; SAYLINE_APPIMAGE_CACHE=<folder> keeps downloads
packaging/appimage/test-distros.sh fedora-44 ubuntu-24.04 debian-12 arch alpine
```
