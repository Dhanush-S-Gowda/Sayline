# Build Sayline on macOS (experimental)

This guide is complete on its own. The steps are the ones the CI job `desktop` runs for macOS
(`macos-15`, Qt 6.8.3, Apple clang). They run here in Terminal, with zsh.

**Status: macOS is experimental.** CI builds the app, runs the protocol test, and starts the
program once. The build is unsigned. Nobody has yet used it for dictation on a real Mac.

The models are in [MODELS.md](MODELS.md).

## What you need

- **Xcode command line tools**, which give you clang, make and python3:

  ```sh
  xcode-select --install
  ```

- **CMake** 3.28 or newer (the project's minimum). With Homebrew: `brew install cmake`. Or
  download it from cmake.org.
- **python3**, for `aqtinstall` (the tool that downloads Qt). The command line tools include it.

Check the tools:

```sh
xcode-select -p
cmake --version
python3 --version
```

## Get the source

```sh
git clone https://github.com/Dhanush-S-Gowda/Sayline.git sayline
cd sayline
```

## 1. Install Qt 6.8.3

CI puts Qt in a folder under its temp folder. Here we use `$HOME/sayline-tools`. The download is
large, so the first run takes a while.

```sh
tools="$HOME/sayline-tools"
python3 -m venv "$tools/aqt"
"$tools/aqt/bin/python" -m pip install aqtinstall==3.3.0
"$tools/aqt/bin/python" -m aqt install-qt mac desktop 6.8.3 clang_64 -m qtmultimedia qtwebsockets qtshadertools -O "$tools/qt"
QT="$tools/qt/6.8.3/macos"
export PATH="$QT/bin:$PATH"
```

The variables last for this Terminal window only. Run the next steps in the same window.

## 2. Fetch the pinned dependencies

This is the CI script. It downloads llama.cpp and Flite, checks their SHA-256 and unpacks them
into `deps`:

```sh
bash .github/scripts/fetch-deps.sh deps
```

## 3. Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DGGML_NATIVE=OFF -DCMAKE_PREFIX_PATH="$QT" \
  -DFETCHCONTENT_SOURCE_DIR_LLAMA="$PWD/deps/llama" -DFETCHCONTENT_SOURCE_DIR_FLITE="$PWD/deps/flite"
cmake --build build --config Release --parallel 4 --target sayline protocol-test
```

The app is `build/Sayline.app`.

## 4. Test

The CI test for macOS runs two checks, `protocol` and `startup-exit`:

```sh
ctest --test-dir build -C Release --output-on-failure --no-tests=error -R '^(protocol|startup-exit)$'
```

## 5. Package: the .dmg

This makes a `.dmg` disk image in `dist`, as CI does. `macdeployqt` copies Qt into the app, signs
it with an ad-hoc signature (`-codesign=-`, not an Apple developer signature), and makes the image:

```sh
mkdir -p dist
macdeployqt build/Sayline.app -qmldir=qml -codesign=- -dmg
cp build/Sayline.dmg "dist/Sayline-macos-$(uname -m).dmg"
```

`uname -m` gives `arm64` on Apple silicon and `x86_64` on Intel Macs. The file name tells you which
one you made.

## Run

Open `build/Sayline.app`, or the `.dmg` from `dist`. The first start opens the **setup window**. It
installs the speech engine, the speech model and the language model. The engine is installed with
the pinned install script (see [MODELS.md](MODELS.md)).

**Open an unsigned app.** The app is not signed by Apple, so macOS stops it the first time:

1. Try to open Sayline once. macOS refuses it.
2. Open **System Settings, Privacy & Security**. Scroll down to the message about Sayline.
3. Click **Open Anyway**, and confirm.

Only do this for a build you made yourself, or one from a source you trust.

**Permissions.** Sayline needs two:

- **Microphone.** macOS asks the first time you dictate. The app says why in its permission text.
  If you said no, allow it under **Privacy & Security, Microphone**.
- **Accessibility.** This lets Sayline paste by itself. Allow it under **Privacy & Security,
  Accessibility**. Until then the text is only copied, and the notch says "Copied, press Cmd+V".

**Shortcut.** The default is **Option+Space**. Ctrl+Space is not used, because on macOS it
switches the input source. You can change the shortcut in the setup window.

## Common problems

- **`xcrun: error` or "invalid active developer path".** Run `xcode-select --install`, then try
  again.
- **`cmake` or `python3` is not found.** Install CMake (see above). For python3, run
  `xcode-select --install` again.
- **"hash is ..., expected ..."** from `fetch-deps.sh`. A download is not the expected file. Run it
  again. If it happens again, check your network.
- **`macdeployqt` is not found.** Qt's `bin` folder is not on PATH. Run the `export PATH` line from
  step 1 again in this window.
- **macOS says it cannot check the app for malicious software.** That is the expected result of an
  unsigned build. Use **Open Anyway** as described above.
- **Sayline quit or crashed, and the speech engine keeps running.** A normal quit stops the engine.
  After a crash it may still run. Quit the `nemo-speech` process in Activity Monitor.
- **No text is pasted.** Check the Accessibility permission. Without it the text is copied and the
  notch says "Copied, press Cmd+V".
