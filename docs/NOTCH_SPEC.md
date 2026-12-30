# Sayline 0.5: the notch

The contract between the engine, the controller, the window and the tests. If
code and this file disagree, the code is wrong.

## What the user sees
1. Ctrl+Space: a small black notch slides out of the top edge, centred on the
   monitor of the window in use. Nothing else is shown yet.
2. At the first recognised words, a panel grows downwards out of the notch, as
   one continuous black shape. It shows the transcript live.
3. When the text needs another line, the shape grows downwards smoothly. The
   whole text stays visible until the shape reaches its maximum height, 50% of
   the screen height. After that the shape stops growing: older lines move up
   out of view, the newest line is always shown, and a scroll bar appears.
4. Ctrl+Space or the stop button: the last words are finished, the full text is
   copied, and pasted ONCE where the cursor is at that moment. Nothing is typed
   into any app before that.
5. The panel shrinks back into the notch, which briefly shows the result
   ("Pasted", or "Copied, press Ctrl+V"), then slides away.

## Removed: spoken punctuation
There is no mode in which punctuation or formatting is dictated as commands.
"comma", "full stop", "new line" and the like are ordinary words. The toggle,
its setting, the command guide, `formatPunctuation`, per-word modes and spans,
the `punctuation_*` history fields and the icon are gone.

## `dictation` (Controller, context property for QML)
All properties notify with `changed()`.

| Property | Type | Meaning |
|---|---|---|
| `stage` | string | `hidden`, `preparing`, `listening`, `finishing`, `done`, `error` |
| `status` | string | one short line for `preparing`, `finishing`, `done`, `error` |
| `heard` | string | the recogniser's own text, all of it |
| `formatted` | string | text already corrected and punctuated; may contain `\n` |
| `pending` | string | words after `formatted` that are not decided yet |
| `level` | double | microphone level, 0 to 1 |
| `elapsed` | int | whole seconds since listening started; stops at `finishing` |

Methods: `Toggle()`, and `EditWords()`, for the window only. The D-Bus interface stays as
it was.

Stages: `hidden` → `preparing` → `listening` → `finishing` → `done` → `hidden`.
`done` lasts 1400 ms. `error` stays until the next toggle, which goes to `hidden`.
If no words were recognised, stopping ends in `hidden`: no copy, no paste, no
`done` and no `error`, whatever the server answers. It may pass through
`finishing` for at most 10 s, so that a short word still on its way is not lost.
A toggle during `finishing` is remembered and starts a new session after the paste.

## Focus
- A session needs the KWin bridge to be connected, not a focused app. If the bridge
  is connected and no app is in use (nothing focused, or the desktop or a panel),
  dictation starts all the same and ends with `Copied, press Ctrl+V`. If the bridge
  does not connect within 5 s: stage `error`.
- The notch never keeps the focus. If the compositor activates it all the same,
  also before the bridge was connected, the window used before it is activated again
  and is the one reported; if there is none, no app is in use.

## Settings
- `<GenericConfigLocation>/sayline/settings.ini`, section `[output]`, key `paste`: `auto` or
  `never`, read at every session start. Missing file or unknown value: `auto`.
- `sayline --paste never` and `sayline --paste auto` write it and exit, without starting the
  app, the microphone or a model. Any other value is refused with an error and exit code 1.

## Editing the words
- The notch has a small button (objectName `wordsButton`, accessible name `Edit your words`),
  left of the stop button and quieter than it, visible and clickable while `listening`.
- A click calls `EditWords()` once: the words file (created first if missing, with `Sayline`
  in it) opens in the user's default text editor. The dictation goes on.
- The editor takes the focus, so this session is then only copied, never pasted, and ends
  with `Copied, press Ctrl+V`: a dictation must not end up in the words file. The next
  session pastes as usual and uses the edited words.
- If no editor can be opened, the dictation is not disturbed; this is logged.

## Audio
- Nothing said while `listening` is lost because the recogniser is slow or hangs up. The
  app keeps the session's audio in memory until the session ends, never on disk.
- Audio goes to the server in binary WebSocket messages of exactly 2040 bytes (16-bit
  mono), the last one filled with silence; text messages after the first audio are padded
  with spaces so that every frame on the wire has a multiple of 8 bytes. nemo-speech
  0.3.0 drops the connection when a frame header straddles its 4096-byte read buffer.
- If the server closes the connection or reports an error in mid-dictation or while
  `finishing`, the app connects again by itself (starting the server again if it has ended)
  and sends the session's audio from the beginning, as fast as the server takes it, then
  the live audio. Recording goes on meanwhile. The words already shown stay until the
  repetition has got as far; no word appears twice.
- Only when three connections in a row end without getting further is it a failure (stage
  `error`, the longest text so far copied).
- When the user stops, the last 250 ms still in the microphone's buffer are included. If the
  recogniser is behind, `finishing` waits as long as it makes progress, and gives up after
  10 s without any message from it, with the longest text so far.

## Finishing
- Final text: the engine's `finish()`.
- No language model file, or it fails: the final text is the recogniser's own
  text. Dictation must never fail because of the language model.
- If the engine takes longer than 15 s to finish, use `formatted` + `pending`; if
  these were made from an older transcript, use `heard`, so that no word is lost.
- Publish with `ClipboardWriter` (it verifies that the clipboard holds exactly the
  text, nothing more or less), then send only
  the paste keys of the app focused at that moment. Never send backspaces.
- `ydotool` missing or failing, or no focused app: the text stays in the
  clipboard, stage `done`, status `Copied, press Ctrl+V`. Not an error.
- Pasting is optional. `paste=auto` (default) pastes when `ydotool` works, `paste=never`
  only copies: no key is ever sent, and it ends like a missing `ydotool`. Nothing in the
  app or its setup requires `ydotool`; setup says in one line how to add it.
- The clipboard cannot be verified: stage `error`, and no keys are sent.
- Paste delivered: stage `done`, status `Pasted`.
- A failure while `listening` or `finishing` (speech server, microphone) never
  loses the words: if `heard` is not empty it is copied without sending any keys.
  The stage is `error`; once the copy is verified, `status` ends with `Text copied.`
  Once the recogniser has delivered its last words, a server error changes
  nothing: the text is finished and pasted as usual.
- `error` is not removed by the idle shutdown; only a toggle ends it.

## Window (qml/Main.qml)
- The surface has a fixed size and is transparent. Only the shape inside it
  animates; the surface is never resized or moved while visible. It never takes
  focus and stays on top.
- The surface's top edge is the top of the usable area; it is centred there.
- Every new session is placed on the monitor of the window in use when it was
  started, also when the previous notch was still visible. A surface is
  placed only when it is shown, so in this case it is hidden and shown again once.
- `root.inputRect` (rect, window coordinates) is the visible shape. Everything
  outside it must let clicks through (C++ applies it as the window mask).
- `root.view` is `hidden`, `notch` or `open`. `open` only when there is text and
  the stage is `listening` or `finishing`. The window stays visible until the
  closing animation has ended.
- objectNames: `notchShape`, `finalText`, `heardText`, `statusText`,
  `stopButton`, `wordsButton`.
- Maximum height of the shape: 50% of the height of the screen it is on
  (`root.maximumShapeHeight`, whole pixels). The surface is no taller than half of
  the tallest connected screen plus a small margin.
- Scroll bar (objectName `scrollBar`): only when the text is taller than its
  area; slim, rounded, inside the shape at the right. It can be dragged, and the
  wheel scrolls too. The text area is `transcriptView` (a Flickable).
- New text keeps the newest line in view, unless the user has scrolled up; then
  the view stays where they put it until they return to the bottom. If the text
  gets shorter and the view is at the bottom again, or all text fits, it follows.
- `formatted` is the main text; `pending` follows in a dimmer colour. Transcript
  text is untrusted: it is never interpreted as markup.
- With `previewMode` true the window plays a scripted demo by itself and does
  not use `dictation`.

## Files on the user's machine
- Language model: `$SAYLINE_LM`, else `<GenericDataLocation>/sayline/models/SmolLM2-135M-Q8_0.gguf`.
- The user's words: `$SAYLINE_WORDS`, else `<GenericConfigLocation>/sayline/words.txt`,
  one per line. A line whose first visible character is `#` is a comment (`C#` is
  a word). Read at every session start; files up to 1 MiB are read completely.
  If the default file does not exist it is created with a short explanation in comments
  and one entry, `Sayline`, which is used from that first session on. An existing file is
  never changed.

## AppImage (packaging/appimage/)
- `Sayline-<version>-x86_64.AppImage`: one file with Sayline, its Qt, and the engine. It
  starts on current KDE Plasma 6 (Wayland) distributions without installing packages for
  Qt, and works on every x86-64 CPU from x86-64-v2 on, using faster instructions
  where the CPU has them.
- `--install` sets up the desktop integration for the current user (D-Bus activation,
  the KWin shortcut Ctrl+Space, menu entry and icon, history clean-up timer) for the
  AppImage at its present place; run again after moving it. `--uninstall` removes
  exactly these. Neither needs root, nor touches transcripts, words or models.
- `--check` lists what is there and what is missing, one line each, with what to do:
  Plasma 6 on Wayland, `nemo-speech`, `wl-copy` and `wl-paste`, the language model
  (optional: better text), `ydotool` with a reachable daemon (optional: automatic paste).
  Exit code 0 when dictation can work, also without the optional ones.
- Without Plasma 6 it says so and exits with an error; it never crashes for that reason.
- Models are not in the file. `--fetch-model` downloads the language model, verified.

## Engine (engine/, no Qt)
`LiveFormatter` in `engine/live_formatter.h`; one thread only.
- Never drops, adds or reorders words. It may change punctuation, line breaks
  and the case of a first letter, turn a spoken number that starts a list item
  into `1.`, and replace heard words by a listed word.
- Listed words keep exactly the capitals they have in the list.
- A list item is written `1. Text`: one space after the marker, and the first letter
  of the item is a capital unless a listed word says otherwise.
- A heard word that is itself listed is never replaced by another listed word.
- At most 200 listed words (`kMaxListed`) of 64 bytes each (`kMaxListedBytes`) are
  used, in file order. Comments, blanks and duplicates do not count. The rest is
  counted by `parseWordList(text, &ignored)` and logged as `words.limit`, without the words.
- The result does not depend on how the transcript was split into updates in a
  way that loses or repeats words.

## Ownership while building
engine: engine/** · window: qml/** · controller: src/**, packaging/**, CMakeLists.txt ·
tests: tests/**, .github/**. Nobody edits another part's files; report instead.
