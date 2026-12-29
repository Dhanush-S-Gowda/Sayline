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

Method: `Toggle()`. The D-Bus interface stays as it was.

Stages: `hidden` → `preparing` → `listening` → `finishing` → `done` → `hidden`.
`done` lasts 1400 ms. `error` stays until the next toggle, which goes to `hidden`.
If no words were recognised, stopping ends in `hidden`: no copy, no paste, no
`done` and no `error`, whatever the server answers. It may pass through
`finishing` for at most 4 s, so that a short word still on its way is not lost.
A toggle during `finishing` is remembered and starts a new session after the paste.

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
  `stopButton`.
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

## Engine (engine/, no Qt)
`LiveFormatter` in `engine/live_formatter.h`; one thread only.
- Never drops, adds or reorders words. It may change punctuation, line breaks
  and the case of a first letter, turn a spoken number that starts a list item
  into `1.`, and replace heard words by a listed word.
- Listed words keep exactly the capitals they have in the list.
- A heard word that is itself listed is never replaced by another listed word.
- At most 200 listed words (`kMaxListed`) of 64 bytes each (`kMaxListedBytes`) are
  used, in file order. Comments, blanks and duplicates do not count. The rest is
  counted by `parseWordList(text, &ignored)` and logged as `words.limit`, without the words.
- The result does not depend on how the transcript was split into updates in a
  way that loses or repeats words.

## Ownership while building
engine: engine/** · window: qml/** · controller: src/**, packaging/**, CMakeLists.txt ·
tests: tests/**, .github/**. Nobody edits another part's files; report instead.
