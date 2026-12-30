# SESSION_STATE: Sayline 0.5.0

branch=notch-ui (main is the PR target). Work is in the working tree; see docs/TODO.md for open work.
version=0.5.0 (CMakeLists.txt). Previous release: 0.4.0. Root CMake minimum: 3.28.

## What changed since 0.4.0
- Notch UI (qml/Main.qml): a black notch drops from the top edge, grows downwards with live text, caps at 50% of the screen height with a scroll bar, and folds back after the finish. Contract: docs/NOTCH_SPEC.md.
- Words window (qml/WordsWindow.qml, src/wordlist.*): the pencil in the notch, `sayline --words` and D-Bus `Words` open "Sayline words". Words are added, edited, removed and restored with Undo, written straight to words.txt. No text editor. A dictation goes on; it is only copied if the words window is active at the end.
- Corrections: a line `saline = Sayline` always writes Sayline, with or without the language model (engine/words.*, LiveFormatter, Controller::corrected).
- Other desktops (src/desktop_linux.cpp, src/desktop_x11.cpp): off KDE Plasma 6 Wayland there is no KWin bridge, no ydotool and no paste. The text is copied, "Copied, press Ctrl+V". Ctrl+Space through X11 or the GlobalShortcuts portal; on GNOME `--install` sets a shortcut.
- Windows and macOS (src/desktop_windows.cpp, src/desktop_mac.mm, CI job `desktop`): Ctrl+Space and Option+Space, built and packed by CI, unsigned. Not run on a real machine: experimental.
- AppImage (packaging/appimage/): `--setup`, `--check`, `--install`, `--uninstall`, `--fetch-model`; glibc 2.35 or newer.
- `--quit` and `--help` work without a display: src/main.cpp sets QT_QPA_PLATFORM=offscreen for them (ctest `no-display`).
- Paste is set in settings.ini `[output] paste`, or `sayline --paste auto|never`.
- Finishing waits at most 10 s for a short word still on its way (was 4 s).
- Fallbacks: no model or a failing model => the recogniser's text, with corrections applied. A failure during dictation copies the heard words without paste keys (see AGENT_CONTEXT.md "failure during dictation").
- Word list: at most 200 entries of 64 bytes (engine/words.h). Extra entries are counted in the log as words.limit.
- Controller phases Formatting and Pasting were added at the end of the enum (src/controller.h).
- Logs carry counts, not words; the session JSON keeps the transcript.
- CI: .github/workflows/ci.yml (Fedora build and tests, Windows and macOS builds, engine on three OSes, sanitizers, lint, and a `required` check).
- Identifiers unchanged from 0.4.0: org.sayline.Sayline, /Sayline, sayline-shortcut, SAYLINE_* variables.

## Lessons that still apply
- DBus: ServiceUnknown despite a loaded shortcut came from stale registration. The installer calls DBus ReloadConfig and checks activation discovery (scripts/install-kde.sh and packaging/appimage/integration.sh). Keep both.
- First word missing from the overlay: on KDE the notch must not record before the KWin focus handshake. The token is per process; the notch is identified by PID; startup is gated on the handshake (Controller WaitingForFocus, Focus(), BridgeEvent()).
- Stale pasted clipboard: publish with wl-copy (text on stdin) and accept only an exact wl-paste readback where wl-copy is used. Otherwise Qt's clipboard, read back and compared. Send no keys if verification fails (src/clipboardwriter.cpp).
- Multi-monitor placement on KDE: KWin WorkArea spans all outputs. Use MaximizeArea of the captured target window (packaging/focus.js). The target comes from ToggleOnWindow and is kept across focus changes. Each session is placed anew: the surface is hidden and shown again between sessions (Main.qml).
- The words window is an ordinary window of the app, found by its title "Sayline words" (packaging/focus.js). It is never a paste target and never taken for the notch.
- Dark top seam (0.2.4 lesson): no white 1 px rule on the top edge. Re-check the 0.5.0 notch in light and dark rendering before relying on it.
- Lifecycle: Ctrl+Space stops audio and the notch stays through finishing and done. On KDE, the app exits 5 min after the last session (the KWin shortcut starts it again). Elsewhere it frees the model and speech server after 5 min and keeps running. A shown error survives the idle shutdown until a toggle. The speech server is owned by the app and never killed if it belongs to someone else (port check in Controller::startBackend).
- Diagnosing a missing paste: read sayline.log around clipboard.*, insertion.*, focus.changed, bridge.* and overlay.*, plus the session JSON. asr.event and shortcut.toggle alone prove nothing about delivery.
- Lost speech: nemo-speech 0.3.0 drops the connection when it is behind and a WebSocket frame header straddles its 4096-byte buffer. Send 2040-byte payloads and keep the session's audio for a replay (docs/TODO.md "Lost speech").
- The notch itself can be KWin's active window at a cold start; the focus helper must skip it (packaging/focus.js).
- Wayland without XWayland: the notch cannot place or copy as an X11 client. wl-copy and wl-paste are required there (startSession says "Missing wl-copy").

## Upgrade and state
- Installer (scripts/install-kde.sh) stops old and new instances, runs the headless state migration (`--migrate-state`), verifies activation and the shortcut, removes obsolete integration, and enables the hourly cleanup timer. Old names appear only in migration and cleanup code and its tests.
- State directory: $XDG_STATE_HOME/sayline, else ~/.local/state/sayline. Log sayline.log (2 MiB, one rotation). Transcripts transcripts/session-*.json, pruned after 24 h.

## Known disagreements between code and the docs or packaging
- packaging/appimage/README.md says the menu entry has an "Edit words" action. packaging/org.sayline.Sayline.desktop has no such action; the words window is opened from the notch or `--words`.
- On Wayland without XWayland, a non-KDE session needs wl-clipboard. The README and NOTCH_SPEC say so; packaging/appimage/README.md does not mention it.
- NOTCH_SPEC.md places a notch off KDE under the pointer, not on the window in use; that is what the code does.

## Verification
Test results: the CI workflow. The scripted preview was seen on a real Plasma desktop (scale 1.05). Real dictation on the desktop is still open, see docs/TODO.md. Windows and macOS builds have not been run on a real machine.
