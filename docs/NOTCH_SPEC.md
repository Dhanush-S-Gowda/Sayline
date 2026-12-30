# Sayline 0.5: the notch

The contract between the engine, the controller, the window and the tests. If
code and this file disagree, the code is wrong.

## What the user sees
1. Ctrl+Space (once set up, see "Setup window"): a small black notch slides out of the top edge, centred on the
   screen. On KDE it is the monitor of the window in use; elsewhere it is the
   monitor under the mouse pointer. Nothing else is shown yet.
2. At the first recognised words, a panel grows downwards out of the notch, as
   one continuous black shape. It shows the transcript live.
3. When the text needs another line, the shape grows downwards smoothly. The
   whole text stays visible until the shape reaches its maximum height, 50% of
   the screen height. After that the shape stops growing: older lines move up
   out of view, the newest line is always shown, and a scroll bar appears.
4. Ctrl+Space or the stop button: the last words are finished and the full text
   is copied. Where pasting is possible (KDE Plasma 6 on Wayland; Windows and
   macOS, which are experimental), it is pasted ONCE into the app that has focus
   at that moment. Nothing is typed into any app before that.
5. The panel shrinks back into the notch, which briefly shows the result
   ("Pasted", or "Copied, press Ctrl+V", or "Copied, press Cmd+V" on macOS), then
   slides away.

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

Methods for the window only: `EditWords()`. It is not on D-Bus.

D-Bus interface `org.sayline.Sayline` at `/Sayline`: `Toggle`, `ToggleOnWindow`,
`PlacementTarget`, `Words`, `Settings`, `Quit`, `Focus` and `BridgeEvent`. `Words` opens the
words window (see "Editing the words"). `Settings` opens the setup window (see "Setup window").
`Focus` and `BridgeEvent` are for the KWin script only.

Stages: `hidden` → `preparing` → `listening` → `finishing` → `done` → `hidden`.
`done` lasts 1400 ms. `error` stays until the next toggle, which goes to `hidden`.
If no words were recognised, stopping ends in `hidden`: no copy, no paste, no
`done` and no `error`, whatever the server answers. It may pass through
`finishing` for at most 10 s, so that a short word still on its way is not lost.
A toggle during `finishing` is remembered and starts a new session after the paste.

## Desktops and systems
Sayline has one code base. Four parts differ: the shortcut, the placement of the
notch, the clipboard and the paste. Everything else is the same.

| System | Ctrl+Space (Option+Space on macOS; changed in the setup window) | Text goes | Status |
|---|---|---|---|
| KDE Plasma 6 on Wayland | KWin script (`--install` or `scripts/install-kde.sh`) | pasted with `ydotool` when it works, else copied | tested |
| Other Linux desktops (GNOME, X11, others) | X11 grab on X11; the GlobalShortcuts portal on Wayland; on GNOME `--install` sets a custom shortcut; else bind `--toggle` yourself | copied: `Copied, press Ctrl+V` | not tested on every desktop |
| Windows | `RegisterHotKey` | copied, then Ctrl+V sent to the app in front: `Pasted` | experimental: built and packed by CI, unsigned, not run on a real machine |
| macOS | Carbon hot key | copied, then Cmd+V sent only if Sayline is allowed under Accessibility; else `Copied, press Cmd+V` | experimental: as Windows |

- `sayline --toggle` is the command to bind. The AppImage's `--install` prints the
  full path of the file.
- Off KDE, the clipboard is Qt's. On Wayland the text is copied through
  `wl-copy` and `wl-paste` when they are installed and the desktop is not GNOME.
  Without XWayland they are required (`Missing wl-copy` otherwise). The AppImage
  carries them.
- Off KDE there is no focus bridge: a session starts at once and no app is asked
  for. The notch is placed by Qt: top centre of the screen under the pointer,
  each time it is shown. On Wayland without XWayland the compositor may decide
  the position.
- Idle shutdown (5 min without a session or a window open, and not while the setup window is
  installing): on KDE Sayline exits,
  and the next shortcut starts it again. Elsewhere it stops the speech server and
  frees the model, and keeps running, because it holds the shortcut or the clipboard.
- The notch never keeps the focus on any system (see the window section).

## Settings
- `<GenericConfigLocation>/sayline/settings.ini`, section `[output]`, key `paste`: `auto` or
  `never`, read at every session start. Missing file or unknown value: `auto`.
- `auto`: KDE sends paste keys through `ydotool` when it works; Windows and macOS
  send their own paste key; other Linux desktops only copy.
- `never`: nothing is pasted on any system; the text is only copied.
- `sayline --paste never` and `sayline --paste auto` write it and exit, without starting the
  app, the microphone or a model. Any other value is refused with an error and exit code 1.
- `<GenericConfigLocation>/sayline/settings.ini`, section `[shortcut]`, key `toggle`: the keys,
  for example `Ctrl+Space`. Default `Ctrl+Space`, or `Alt+Space` on macOS. Written by the setup
  window and by `--shortcut KEYS`; `--shortcut` saves and exits, and a running app takes the new
  keys after a restart.
- `<GenericConfigLocation>/sayline/settings.ini`, section `[setup]`, key `done`: `true` once the
  setup window has been closed (or Done pressed) with the speech engine and speech model in place.
  Until then a start without `--toggle` or `--background` opens the setup window.

## Focus (KDE)
- A session needs the KWin bridge to be connected, not a focused app. If the bridge
  is connected and no app is in use (nothing focused, or the desktop or a panel),
  dictation starts all the same and ends with `Copied, press Ctrl+V`. If the bridge
  does not connect within 5 s: stage `error`.
- The notch never keeps the focus. If the compositor activates it all the same,
  also before the bridge was connected, the window used before it is activated again
  and is the one reported; if there is none, no app is in use.
- The words window is not an app. It is never a paste target: a dictation that
  ends while it is active is only copied. The notch does not take its focus back.

## Editing the words
- The notch has a small pencil button (objectName `wordsButton`, accessible name
  `Edit your words`), left of the stop button and quieter than it, visible and
  clickable while `listening`. A click calls `EditWords()` once: the words file is
  created first if it is missing, then the words window opens. The dictation goes on.
- `sayline --words` does the same. It also starts the app if it is not running. The
  D-Bus method `Words` does the same for a running app.
- The window is titled `Sayline words`. It is an ordinary window, 420 × 520 by
  default, at least 340 × 360. It is not the notch and has no text editor.
- Contents: a heading, "Your words", and a count, "N of 200". Two fields: the word,
  and "Heard as" for a correction. Add writes the entry. Enter in a field adds it.
- The list: click a row, or press Enter on the selected row, to edit it; Save writes
  it, Escape cancels. The remove button removes a row; the Delete key removes the
  selected row.
- Undo: after a removal, a bar shows "Removed <word>" with an Undo button. Undo puts
  back the last removed line, where it was. Adding, editing or another removal
  clears the bar. Only the last removal can be undone.
- Each change is written at once. Comments, blank lines and the order of the other
  lines are kept. A new file is private (owner read and write). An existing file keeps
  its line endings and its byte order mark.
- Refused, with the reason shown in the window: an empty word; a line starting with
  `#`; the text ` = ` inside a word; "Heard as" with more than four words; a line
  longer than 64 bytes; a line break; the same word twice (case ignored), or the same
  "heard as" twice; a 201st entry; a file larger than 1 MiB. A refused change writes nothing.
- If the file changes outside the window, the window reads it again first. An entry
  that is no longer there, or cannot be found again, is refused with a message
  ("That word is no longer there.", "The file has changed. Try again."); nothing is written.
- Escape with no edit open closes the window. Opening it again reads the file again.
- Words are shown as plain text, never as markup.
- A dictation that is running is not interrupted. The next session reads the file
  again and uses the new words.

## Setup window (qml/SetupWindow.qml, src/setup.cpp)
- Title `Sayline setup`. Like the words window (see `ownWindow` in controller.cpp), it is not an
  app: it is never a paste target, and a dictation that ends while it is active is only copied.
- Required: the speech engine (`nemo-speech` 0.3.0) and the speech model (`nemotron-en`). These
  two alone decide `canDictate()`. Optional: the language model (SmolLM2), and `desktop` (menu
  entry, D-Bus activation, shortcut and clean-up timer), which is offered only when running from
  an AppImage.
- It opens: on a start without `--toggle` or `--background` while `[setup] done` is not set; when a
  dictation is asked for and a required part is missing (event `session.needs_setup`: no dictation
  and no silent download); with `--settings`; with the D-Bus method `Settings`.
- Install: the button queues every missing or failed part and runs them in order: engine, speech
  model, language model, desktop. Each part is checked after it finishes. If the engine fails, the
  speech model is taken off the queue. Cancel stops the running part; the parts not yet started go
  back to missing.
- How the parts are installed: the engine by the pinned installer, whose SHA-256 is checked before
  it runs (see docs/MODELS.md); the speech model by `nemo-speech pull nemotron-en`, with progress
  measured from the size of the `*.gguf.partial` file; the language model by HTTPS download,
  resumed from `.partial`, and its SHA-256 is checked before the file takes its name; the desktop
  part by the AppImage's `integration.sh --install --keep-running`.
- Shortcut: Change records new keys, which need one key plus Ctrl, Alt or Meta. While keys are
  recorded, the present shortcut does nothing. Recording ends on Cancel, when the window closes, or
  after 30 s. Where the desktop holds the shortcut itself (other Wayland desktops), the window
  shows "Open system settings" instead of Change.
- Paste: the switch writes `[output] paste`, `auto` or `never`.
- Done calls `setup.finish()`, which writes `[setup] done`. Closing the window does the same when
  the required parts are there.
- While the setup window is open or installing, the idle shutdown waits.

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
  text with the user's corrections applied (see Engine). Dictation must never fail
  because of the language model. Once per app start, the end of a dictation without the language
  model adds ". Basic punctuation only: see Settings" to its status, shown for 3.5 s.
- If the engine takes longer than 15 s to finish, use `formatted` + `pending`; if
  these were made from an older transcript, use `heard`, so that no word is lost.
- Publish with `ClipboardWriter` (it verifies that the clipboard holds exactly the
  text, nothing more or less). Then, only where pasting is set up (see Desktops and
  systems and Settings), send only the paste keys of the app focused at that moment.
  Never send backspaces.
- KDE: `ydotool` missing or failing, or no focused app: the text stays in the
  clipboard, stage `done`, status `Copied, press Ctrl+V`. Not an error.
- Off KDE, Linux: nothing is pasted; stage `done`, status `Copied, press Ctrl+V`.
- Windows and macOS: `Pasted` when the key was sent; otherwise the copied status.
- `paste=never`: no key is ever sent, on any system.
- The clipboard cannot be verified: stage `error`, and no keys are sent.
- Paste delivered: stage `done`, status `Pasted`.
- A failure while `listening` or `finishing` (speech server, microphone) never
  loses the words: if `heard` is not empty it is copied without sending any keys.
  The stage is `error`; once the copy is verified, `status` ends with `Text copied.`
  Once the recogniser has delivered its last words, a server error changes
  nothing: the text is finished and pasted as usual.
- `error` is not removed by the idle shutdown; only a toggle ends it.

## Window (qml/Main.qml, qml/WordsWindow.qml)
- The surface has a fixed size and is transparent. Only the shape inside it
  animates; the surface is never resized or moved while visible. It never takes
  focus and stays on top. Off KDE on X11 it bypasses the window manager; on macOS
  it is a non-activating panel on every space; on Windows it has no taskbar entry.
- The surface's top edge is the top of the usable area; it is centred there.
- On KDE, every new session is placed on the monitor of the window in use when it was
  started, also when the previous notch was still visible. KWin places it (see
  `packaging/focus.js`). A surface is placed only when it is shown, so in this case it is
  hidden and shown again once.
- Off KDE, Qt places it each time it is shown (see Desktops and systems).
- `root.inputRect` (rect, window coordinates) is the visible shape. Everything
  outside it must let clicks through. C++ applies it as the input shape on X11 and
  as the window mask elsewhere.
- `root.view` is `hidden`, `notch` or `open`. `open` only when there is text and
  the stage is `listening` or `finishing`. The window stays visible until the
  closing animation has ended.
- objectNames: `notchShape`, `finalText`, `heardText`, `statusText`,
  `stopButton`, `wordsButton`, `transcriptView`, `scrollBar`.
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
  not use `dictation`. The demo opens no words window.

## Files on the user's machine
- Language model: `$SAYLINE_LM`, else `<GenericDataLocation>/sayline/models/SmolLM2-135M-Q8_0.gguf`.
  A file found there is used as it is; the SHA-256 is checked only when the setup window downloads it.
- The user's words: `$SAYLINE_WORDS`, else `<GenericConfigLocation>/sayline/words.txt`
  (on Linux `~/.config/sayline/words.txt`). Read at every session start; files up to 1 MiB
  are read completely. If the default file does not exist it is created with a short
  explanation in comments and one entry, `Sayline`. An existing file is never changed
  by the app except by the words window. A file named by `$SAYLINE_WORDS` is never created.
- Word file format, one entry per line:
  - `Sayline`: a plain word. It is written as it is listed, when heard words match it
    by sound and context (the language model decides).
  - `saline = Sayline`: a correction. Whenever `saline` is heard, `Sayline` is written,
    with or without the language model. The heard side has one to four words.
  - A line whose first visible character is `#` is a comment (`C#` is a word).
  - At most 200 entries of 64 bytes each are used, in file order. Comments, blanks and
    duplicates do not count.
- Settings: `<GenericConfigLocation>/sayline/settings.ini` (see Settings).
- Logs: on Linux `~/.local/state/sayline/sayline.log` (or under `$XDG_STATE_HOME`), 2 MiB,
  one rotation. They hold counts, not words.
- Transcripts: `transcripts/session-*.json` in the same folder, removed after 24 h. Checked
  every minute while the app runs and by an hourly timer installed on Linux.

## AppImage (packaging/appimage/)
- `Sayline-<version>-x86_64.AppImage`: one file with Sayline, its Qt, the text
  engine and `wl-clipboard`. It needs an x86-64-v2 CPU or newer and glibc 2.35 or
  newer. It runs on any desktop, Wayland or X11, with a graphical session. Models
  and the speech engine are not in the file.
- The file starts without installing Qt. `AppRun` refuses an older glibc or CPU with a
  one-line reason, and a session without a display.
- `--setup [--yes]`: asks, then does for the current user only, without root: installs
  `nemo-speech` with NVIDIA's installer if it is missing, runs `nemo-speech pull
  nemotron-en`, runs `--fetch-model`, and runs `--install`. Without `--yes` it shows the
  steps and asks first; a no leaves everything unchanged.
- `--install` sets up the desktop integration for the current user: D-Bus activation,
  the menu entry and icon, the history clean-up timer, and the shortcut for the desktop
  it finds: a KWin script for Ctrl+Space on KDE Plasma 6; a GNOME custom shortcut
  (Ctrl+Space if free, else another, as it tells you); elsewhere it prints the command to
  bind. Run it again after moving the file. The path may not contain `"`, `\`, `$`, a backtick, `%`
  or a line break. Neither `--install` nor `--setup` needs root or touches transcripts,
  words or models.
- `--uninstall` removes exactly what `--install` put in place. Transcripts, words and models stay.
- `--check` prints one line per item: CPU, glibc, libraries, desktop, `nemo-speech`,
  the speech model `nemotron-en`, the language model (optional), and a `mode` line that
  says whether the text is pasted or only copied. On KDE it also checks `wl-copy` and
  `wl-paste` (required there) and `ydotool` (optional, for paste). Exit code 1 if a
  required item is MISSING, else 0. It does not fail just because the desktop is not KDE.
- `--fetch-model` downloads the language model (145 MB) into the data folder and
  checks its SHA-256 before it is installed. Nothing is installed when the check fails.
- Without FUSE, the shortcut runs the file unpacked at each start; `--install` says so.
- `--appimage-extract-and-run` may be given before the other options.

## Engine (engine/, no Qt)
`LiveFormatter` in `engine/live_formatter.h`; one thread only.
- Never drops, adds or reorders words. It may change punctuation, line breaks
  and the case of a first letter, turn a spoken number that starts a list item
  into `1.`, and replace heard words by a listed word, a correction or a word that sounds alike.
- Corrections (`heard = written`) are always applied, with or without the language
  model. A heard word matches whatever its capitals; the written word is kept as listed. The controller applies the same
  corrections to the recogniser's text when the model is missing or fails.
- Listed words keep exactly the capitals they have in the list.
- A list item is written `1. Text`: one space after the marker, and the first letter
  of the item is a capital unless a listed word says otherwise.
- A heard word that is itself listed is never replaced by another listed word.
- A correction's written side with no capital or digit is ordinary text, not a name. It is
  used only for that exact correction and is never matched by sound.
- A listed name heard as pieces ("say line", "pipe wire") is joined without the model, when
  the letters match the name and the heard form has at least six letters.
- A spoken number becomes a list marker only where it can: item 1 only after punctuation;
  item n only when item n-1 is already in the text; otherwise never.
- A closing sentence after the last list item starts a new paragraph (a blank line). The
  phrases that open it are "these are", "those are", "now", "there are a couple", "overall",
  "therefore this", "in the next paragraph", "in summary" and "in conclusion"; they need a
  sentence end before them. "so finally" needs no sentence end.
- A capital that the model puts on one of about 35 common opening words (such as "the",
  "and", "so", "now") in the middle of a sentence is removed, unless a sentence end fits
  nearly as well.
- Every decision (punctuation, list, paragraph, listed word) is made with at least 4
  following words. In a pause or at the end fewer may exist; what a pause decided is
  decided again when more words arrive. Text committed during speech does not change.
- A list item's blank line: at every word inside an item the model compares "the item goes
  on" with a new paragraph, on 8 following words; the fixed closing phrases still count.
- A "one" also starts a list when a "two" follows within 16 words and the model accepts the
  list; "one of", "at two" and the like are numbers.
- Ordinary misheard words ("there"/"their") are exchanged for a word that sounds alike, from
  a fixed list of pairs (`kSoundAlikes`). The model scores both in the sentence, with 30 words
  before and 4 after; the other word must win by 2 nats if it sounds the same, by 5 if nearly
  the same. Never exchanged: negations, words with a capital, listed words, words taught by a
  correction, and the spoken "one", "two", "four", "eight", which may number a list. Pairs
  that read well either way but differ in meaning (is/was, he/we, a/the) are not in the list.
  `sayline-format --trace --all` and `model/live.py --all` show every score.
- At most 200 listed words (`kMaxListed`) of 64 bytes each (`kMaxListedBytes`) are
  used, in file order. Comments, blanks and duplicates do not count. The rest is
  counted by `parseWordList(text, &ignored)` and logged as `words.limit`, without the words.
- The result does not depend on how the transcript was split into updates in a
  way that loses or repeats words.

## Ownership while building
engine: engine/** · window: qml/** · controller: src/**, packaging/**, CMakeLists.txt ·
tests: tests/**, .github/**. Nobody edits another part's files; report instead.
