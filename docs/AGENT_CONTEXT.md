# AGENT_CONTEXT v2 (Sayline 0.5.0)
scope=orientation; not policy. User/session/AGENTS instructions prevail. Read SESSION_STATE.md next; open work is in TODO.md. Contract for the notch UI and engine: NOTCH_SPEC.md (if code and it disagree, code is wrong).

product=Sayline (local live dictation), binary=sayline, version=0.5.0 (CMakeLists.txt, main.cpp setApplicationVersion).
target=Fedora 44, KDE Plasma 6, Wayland, x86_64 (CI container: fedora:44). impl=C++20, Qt>=6.7, QML. CMake>=3.28 (root CMakeLists.txt).
app=no Python. model/ holds the Python reference implementation and experiments; the app does not run them.
unsupported=non-KWin desktops, macOS, Windows. Qt portability != OS integration portability.
brand=Sayline everywhere: org.sayline.Sayline, /Sayline, sayline-shortcut, SaylineToggle, sayline-history-cleanup, SAYLINE_* env vars. Previous names only in explicit migration code (migrateLegacyState in src/runtime.cpp, install-kde.sh cleanup) and their tests.

entry=src/main.cpp. flags: --toggle, --background (D-Bus activation; no auto-toggle), --quit, --preview (no mic/model/D-Bus), --smoke-test (overlay-only, exits after ~700 ms), --prune-history and --migrate-state (headless: no GUI, mic or model).
flow=KWin shortcut (packaging/kwin-shortcut/contents/code/main.js) sends workspace.activeWindow.internalId -> D-Bus org.sayline.Sayline /Sayline ToggleOnWindow(id) -> Controller (src/controller.cpp) -> owned nemo-speech serve -> QAudioSource -> WebSocket -> Transcript -> engine (FormatterWorker) -> ClipboardWriter (wl-copy/wl-paste) -> ydotool paste keys.
  Manual Toggle() uses the last focus id reported by the KWin bridge.
  Text is pasted ONCE, after finishing. Nothing is typed while speaking. No backspaces, no deletions.
  Focus is taken at paste time: sendPasteKeys() sends keys to the app focused at that moment.
  Paste keys by app class (src/pastekeys.cpp): default Ctrl+V; Zed Shift+Insert; terminals Ctrl+Shift+V; SAYLINE_TERMINAL_CLASSES adds classes.
  Empty transcript: nothing copied, nothing pasted (finishSession).

phase ordinals (src/controller.h Phase; logged as state.change from/to; add new phases at the end only):
 Idle0,WaitingForFocus1,Loading2,Connecting3,Listening4,Finalizing5,Failed6,Exiting7,Formatting8,Pasting9.
stage mapping (Controller::stage()): hidden|preparing|listening|finishing|done|error. done lasts 1400 ms (m_doneTimer). Failed => error while shown.

map:
 engine/ (no Qt; target sayline-engine, engine/CMakeLists.txt): live_formatter.{h,cpp}=LiveFormatter (one thread, never drops/reorders words); lm.{h,cpp}=llama.cpp GGUF scorer (2 slots, 32 rows); gap_search.{h,cpp}=punctuation gap beam search; words.{h,cpp}=parseWordList, WordCorrector (Flite sound + LM meaning); cli.cpp=sayline-format; flite_types.c. Model: SmolLM2-135M Q8_0 GGUF.
 src/: controller.{h,cpp}=lifecycle, focus handshake, audio, WebSocket, phases, finishing, failure, paste, history. transcript.{h,cpp}=committed+preview text, delta/snapshot/complete. formatterworker.{h,cpp}=engine in its own QThread; FormatterEngine interface for tests. clipboardwriter.{h,cpp}=wl-copy/wl-paste publish+verify. pastekeys.{h,cpp}=per-app paste keys. runtime.{h,cpp}=JSONL log, state paths, migration, 24h pruning. main.cpp=options, D-Bus registration, window setup, InputMask.
 qml/: Main.qml (Window 700px wide, transparent, frameless, WindowDoesNotAcceptFocus, root.view/inputRect/maximumShapeHeight, remap()); NotchShape.qml; TranscriptView.qml (Flickable transcriptView, scrollBar); StopButton, Waveform, BusyDots, CheckMark, WarningGlyph, Spring; DemoModel.qml (--preview scripted demo, no dictation).
 packaging/focus.js=temporary KWin script (placement, stacking, focus handshake, BridgeEvent). packaging/kwin-shortcut/=persistent shortcut script. packaging/org.sayline.Sayline.desktop, packaging/icons/.
 scripts/: install-kde.sh (user install under ~/.local), fetch-model.sh (SmolLM2 GGUF, 145 MB), preview.sh (visual preview).
 tests/: CMakeLists.txt (+ engine/engine_tests.cmake), protocol_test.cpp, runtime_test.cpp, clipboard_test.cpp, controller_test.cpp, window_test.cpp, bridge_engine_test.cpp, kwin_test.cjs, policy_test.cjs, installer_test.sh, common/sandbox.h, require_tool.cmake, lsan.supp; engine/{units_test.cpp,model_test.cpp,check.h} (engine/CMakeLists.txt there requires CMake 3.21 for the engine-only build).
 .github/workflows/ci.yml; .github/scripts/{fetch-model.sh,fetch-deps.sh,fetch-linters.sh}.
 CMakeLists.txt=targets, resources (qml, focus.js, sound.mp3, sayline-icon.ico), install, DBus service + systemd user timer (hourly --prune-history) generated at install time.

notch window (qml/Main.qml, contract in NOTCH_SPEC.md):
 surface fixed size while visible, transparent, never takes focus; only root.inputRect (shape) takes clicks (InputMask in main.cpp applies it as the Wayland window mask).
 surface height = half of the tallest screen + 8 px, set while hidden (tallestScreen()). Shape maximum = 50% of the height of the screen it is on (root.maximumShapeHeight). Scroll bar appears only when text overflows.
 remap(): between two sessions the surface is hidden and shown again, so KWin places a new session on the monitor of the new target.
 root.view = hidden|notch|open. open only when text exists and stage is listening|finishing.
 placement: focus.js placeOverlay() centres the surface horizontally at the top edge of the MaximizeArea of the captured target window, applied once per surface so focus changes do not undo it.
 NEVER use clientArea(KWin.WorkArea): it spans all outputs. Use KWin.MaximizeArea(target) (focus.js). Multi-monitor and negative-origin cases are in window/bridge tests.
 previewMode (--preview) plays DemoModel and does not use dictation.

engine thread and fallbacks (src/formatterworker.cpp, src/controller.cpp):
 FormatterWorker runs LiveFormatter in its own QThread; only the newest input is kept; session 0 = abandon.
 model path: $SAYLINE_LM, else <GenericDataLocation>/sayline/models/SmolLM2-135M-Q8_0.gguf (liveFormatterFactory). Missing or failing model => unavailable => final text is the recogniser's own text. Dictation never fails because of the model.
 finish: publish formatted+pending when the engine answers. If the engine takes >15 s (m_engineDeadline), publish formatted+pending only when made from the current heard text, else the raw heard text, so no word is lost.

failure during dictation (Controller::fail, copyHeard):
 a failure while listening or finishing copies the heard words to the clipboard WITHOUT paste keys; stage error; once verified, status gets "Text copied.".
 a shown error stops the idle timer, so it survives the 5 min idle shutdown; only a toggle ends it.

word list limits (~/.config/sayline/words.txt; $SAYLINE_WORDS overrides; read at every session start; created with a comment header if missing):
 kMaxListed=200 entries, kMaxListedBytes=64 bytes each (engine/words.h). Lines are whitespace-normalised. A line whose first visible character is '#' is a comment; `C#` is a word. Blank lines and duplicates do not count. Extra entries are counted by parseWordList(text, &ignored), logged as words.limit {used, ignored} with no words.
 files up to 1 MiB are read completely; a larger file is cut after its last whole line (readWords).
 nameList prompt budget kNameListBytes=600 (engine/words.cpp).
 A heard word that is itself listed is never replaced by another listed word; a heard span reaching into a listed word is not replaced (WordCorrector::candidate).

clipboard verification (src/clipboardwriter.cpp): wl-copy --type "text/plain;charset=utf-8" with text on stdin (never argv); wl-paste --no-newline readback; exact match required; retry every 50 ms; total deadline 3000 ms; failure => stage error, NO keys sent. No QClipboard::setText (old Wayland selection bug).
 no spoken text in process args.

backend (Controller::ensureBackend): nemo-speech serve --asr-model nemotron-en --device cpu --host 127.0.0.1 --port 18080 --asr.streaming.rnnt_right_context 6.
 readiness: GET http://127.0.0.1:18080/ready (.ready). WS /v1/audio/transcriptions/realtime: session.created -> session.update -> session.updated -> PCM16 binary -> *.delta / *.completed; stop = input_audio_buffer.commit -> input_audio_buffer.committed.
 delta is ambiguous (suffix OR full revision, no flag); explicit full transcript field is authoritative. Do not invent exact revisions.
 port occupied by an unrelated listener => refuse ("Port 18080 is in use"); NEVER kill an unrelated server.
 model load limit 180 s. finalization waits at most 4000 ms (m_deadline).

process ownership: the backend child is owned by Controller: PR_SET_PDEATHSIG=SIGKILL on the child; SIGTERM, then SIGKILL after 3000 ms (m_killTimer). Signals routed to the Qt loop via signalfd (main.cpp). beginExit()/shutdown() kill paste-key and backend children.
 lifecycle: Ctrl+Space (Toggle) stops audio and starts finishing; the notch stays through finishing and done and hides after the paste. Model + Qt stay warm 300000 ms (5 min, m_idle) after the UI hides; reopen cancels idle; expiry exits BOTH. Process must be able to exit.
 focus: require the authenticated KWin handshake and the focused target BEFORE model/audio start (token per process, m_bridgeToken). Identify the overlay by PID. Use the unique bus owner, not the well-known name, for reports.

paste/publish rules: m_injecting serializes publication. NO deletion and NO paste before verified clipboard publication. Keys go to the app focused at paste time (sendPasteKeys). Cursor edits or focus changes during the session are best effort.

privacy: runtime events (sayline.log) log COUNTS and states, not dictated words (e.g. clipboard.publish bytes, words.limit used/ignored counts). Exception: backend.output forwards backend stderr, which may contain text. Session history files hold the transcript text (transcripts/session-<UTC>-<UUID>.json, 0600, atomic QSaveFile, debounced 750 ms, rewritten at state changes).

state ($XDG_STATE_HOME/sayline else ~/.local/state/sayline; migrateLegacyState and stateDirectory in src/runtime.cpp): log=sayline.log, rotated at 2 MiB (one .1). History pruned after 24 h at startup, at save, and by the hourly user timer (--prune-history; no GUI, no model).

build and test (run from the repo root; build dir name is free):
 cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
 cmake --build build -j2
 ctest --test-dir build --output-on-failure
 core-only=-DSAYLINE_CORE_ONLY=ON (protocol, runtime, clipboard, installer tests; no Qt Quick).
 CMake options: SAYLINE_CORE_ONLY, SAYLINE_TEST_TIMEOUT (tests/engine/engine_tests.cmake, default 600 s), GGML_NATIVE=OFF for portable builds (CI).
 SAYLINE_LM=<path to SmolLM2-135M-Q8_0.gguf> enables the model tests (tests/engine/check.h); without it they SKIP (exit 77) locally.
 SAYLINE_REQUIRE_ALL=1: a missing model or tool FAILS the test instead of skipping (tests/engine/check.h, tests/require_tool.cmake). CI sets it.
 SAYLINE_SCREEN=WxH: window-tall test runs the window test on a taller screen (tests/CMakeLists.txt).
 ./scripts/fetch-model.sh   # downloads the formatter model to the default path
 ./scripts/install-kde.sh   # USER desktop install under ~/.local; replaces the installed binary; needs a Plasma session (not for automated test runs)
 ./scripts/preview.sh       # visual preview of the notch (no microphone, model or input)
 Tests: all tests run offscreen with no session bus and a private HOME/XDG dirs (tests/CMakeLists.txt sayline_test). No microphone, inference or input injection in tests. Fake clipboard commands isolate the OS clipboard.
 test names (CTest): protocol, runtime-storage, verified-clipboard, installer-preflight, kwin-script, policy, controller, window, window-tall, qt-kwin-bridge, startup-exit; engine-units, engine-model-{invariant,incremental,revisions,edges,sessions,determinism,long,listed,quality,commands,fulllist}.

CI (.github/workflows/ci.yml; branches other than main on push, and PRs to main):
 env SAYLINE_REQUIRE_ALL=1; MODEL_SHA256 pins the model.
 jobs: linux (Fedora 44 container; build with Ninja, GGML_NATIVE=OFF, ccache; ctest with SAYLINE_LM set), engine (ubuntu-24.04, windows-2025, macos-15; tests/engine only), sanitizers (ASan+UBSan on labels 'engine|controller'), lint (actionlint, shellcheck on .github/scripts, tests/*.sh, scripts/*.sh), required (the one check branch protection should require; fails if any job is not success).
 Branch protection on main is the owner's decision; not configured here.
