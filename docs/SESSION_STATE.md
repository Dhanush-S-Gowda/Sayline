# SESSION_STATE: Sayline 0.5.0

branch=notch-ui (main is the PR target). Work is in the working tree; see docs/TODO.md for open work.
version=0.5.0 (CMakeLists.txt). Previous release: 0.4.0. Root CMake minimum: 3.28.

## What changed since 0.4.0
- Notch UI (qml/Main.qml): a black notch drops from the top edge, grows downwards with live text, caps at 50% of the screen height with a scroll bar, and folds back after the paste. Contract: docs/NOTCH_SPEC.md.
- Paste once at the end: nothing is typed while speaking, no backspaces. Focus is taken at paste time (Controller::sendPasteKeys).
- Engine (engine/, no Qt): LiveFormatter adds punctuation and capitals, turns a spoken list number into `1.`, and corrects the user's listed words (llama.cpp, SmolLM2-135M, Flite). It runs in its own thread (src/formatterworker.*).
- Fallbacks: no model or a failing model => the recogniser's own text is pasted. A failure during dictation copies the heard words without paste keys (see AGENT_CONTEXT.md "failure during dictation").
- Word list: at most 200 entries of 64 bytes (engine/words.h). Extra entries are counted in the log as words.limit.
- Controller phases Formatting and Pasting were added at the end of the enum (src/controller.h).
- Logs carry counts, not words; the session JSON keeps the transcript.
- CI added: .github/workflows/ci.yml (Fedora 44 build and tests, engine on three OSes, sanitizers, lint, and a `required` check).
- Identifiers unchanged from 0.4.0: org.sayline.Sayline, /Sayline, sayline-shortcut, SAYLINE_* variables.

## Lessons that still apply
- DBus: ServiceUnknown despite a loaded shortcut came from stale registration. The installer calls DBus ReloadConfig and checks activation discovery (scripts/install-kde.sh). Keep both.
- First word missing from the overlay: the overlay must not record before the KWin focus handshake. The token is per process; the overlay is identified by PID; startup is gated on the handshake (Controller WaitingForFocus, Focus(), BridgeEvent()).
- Stale pasted clipboard: publish with wl-copy (text on stdin) and accept only an exact wl-paste readback. No QClipboard setter on Wayland from an unfocused overlay. Send no keys if verification fails (src/clipboardwriter.cpp).
- Multi-monitor placement: KWin WorkArea spans all outputs. Use MaximizeArea of the captured target window (packaging/focus.js). The target comes from ToggleOnWindow and is kept across focus changes. Each session is placed anew: the surface is hidden and shown again between sessions (Main.qml remap()).
- Dark top seam (0.2.4 lesson): no white 1 px rule on the top edge. This was a 0.4.0 overlay fix; re-check the 0.5.0 notch in light and dark rendering before relying on it.
- Lifecycle: Ctrl+Space stops audio and the notch stays through finishing and done. The model and Qt stay warm for 5 min after the notch hides, then exit together. A shown error survives the idle shutdown until a toggle. The backend is owned by the app and never killed if it belongs to someone else (port 18080 check in Controller::ensureBackend).
- Diagnosing a missing paste: read sayline.log around clipboard.*, insertion.*, focus.changed, bridge.* and overlay.*, plus the session JSON. asr.event and shortcut.toggle alone prove nothing about delivery.

- Lost speech: nemo-speech 0.3.0 drops the connection when it is behind and a WebSocket frame header straddles its 4096-byte buffer. Send 2040-byte payloads and keep the session's audio for a replay (docs/TODO.md "Lost speech").
- The notch itself can be KWin's active window at a cold start; the focus helper must skip it (packaging/focus.js).
- Pasting is optional: settings.ini `[output] paste`, `sayline --paste auto|never`. After the pencil button that session is only copied.

## Upgrade and state
- Installer (scripts/install-kde.sh) stops old and new instances, runs the headless state migration (`--migrate-state`), verifies activation and the shortcut, removes obsolete integration, and enables the hourly cleanup timer. Old names appear only in migration and cleanup code and its tests.
- State directory: $XDG_STATE_HOME/sayline, else ~/.local/state/sayline. Log sayline.log (2 MiB, one rotation). Transcripts transcripts/session-*.json, pruned after 24 h.

## Known disagreements between code and docs/NOTCH_SPEC.md
- The spec says the surface "is no taller than needed"; the code sizes it to half the tallest screen + 8 px (Main.qml tallestScreen()).

## Verification
Test results: the CI workflow. The scripted preview was seen on a real Plasma desktop (scale 1.05). Real dictation on the desktop is still open, see docs/TODO.md.
