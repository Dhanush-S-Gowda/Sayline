# Build Sayline on Windows (experimental)

This guide is complete on its own. The steps are the ones the CI job `desktop` runs for Windows
(`windows-2025`, Qt 6.8.3, MSVC 2022). The CI runs them in bash. Here they run in PowerShell, and
the one bash script runs in Git Bash.

**Status: Windows is experimental.** CI builds it, runs the protocol test and starts the program
once. The build is unsigned. Nobody has yet used it for dictation on a real machine.

The models are in [MODELS.md](MODELS.md).

## What you need

- **Visual Studio 2022**, with the "Desktop development with C++" workload (MSVC compiler and
  Windows SDK).
- **CMake** 3.28 or newer, on PATH (the project's minimum).
- **Python 3** on PATH, for `aqtinstall` (the tool that downloads Qt).
- **PowerShell** (Windows PowerShell 5.1 or PowerShell 7).
- **Git for Windows**. It gives you Git Bash, which runs `fetch-deps.sh`, and it has `curl`, `tar`
  and `sha256sum`.
- **7-Zip**, on PATH as `7z`, for the `.zip`.

Check the tools:

```powershell
cmake --version
python --version
bash --version
7z
```

## Get the source

```powershell
git clone https://github.com/Dhanush-S-Gowda/Sayline.git sayline
cd sayline
```

## 1. Install Qt 6.8.3

CI puts Qt in a folder under the runner's temp folder. Here we use `$HOME\sayline-tools`. The
download is large, so the first run takes a while.

```powershell
$temp = "$HOME\sayline-tools"
python -m venv "$temp\aqt"
& "$temp\aqt\Scripts\python.exe" -m pip install aqtinstall==3.3.0
& "$temp\aqt\Scripts\python.exe" -m aqt install-qt windows desktop 6.8.3 win64_msvc2022_64 -m qtmultimedia qtwebsockets qtshadertools -O "$temp\qt"
$qt = "$temp\qt\6.8.3\msvc2022_64"
$env:PATH = "$qt\bin;$env:PATH"
```

`$env:PATH` only lasts for this PowerShell window. Run the next steps in the same window, or set
the path again.

## 2. Fetch the pinned dependencies

This step is a bash script. Run it in Git Bash, from the `sayline` folder. It downloads llama.cpp
and Flite, checks their SHA-256 and unpacks them into `deps`:

```sh
bash .github/scripts/fetch-deps.sh deps
```

Run it from Git Bash, not from PowerShell. In PowerShell, `bash` may start WSL instead, and that
does not help here.

## 3. Build

In PowerShell, in the `sayline` folder:

```powershell
$deps = (Resolve-Path deps).Path
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DGGML_NATIVE=OFF -DCMAKE_PREFIX_PATH="$qt" -DFETCHCONTENT_SOURCE_DIR_LLAMA="$deps\llama" -DFETCHCONTENT_SOURCE_DIR_FLITE="$deps\flite"
cmake --build build --config Release --parallel 4 --target sayline protocol-test
```

The program is `build\Release\sayline.exe`.

## 4. Test

The CI test for Windows runs two checks, `protocol` and `startup-exit`:

```powershell
ctest --test-dir build -C Release --output-on-failure --no-tests=error -R "^(protocol|startup-exit)$"
```

## 5. Package: the .zip

This makes `dist\Sayline-windows-x86_64.zip`, as CI does:

```powershell
New-Item -ItemType Directory -Force -Path dist\Sayline | Out-Null
Copy-Item build\Release\sayline.exe dist\Sayline\
windeployqt --release --compiler-runtime --qmldir qml dist\Sayline\sayline.exe
Push-Location dist
7z a Sayline-windows-x86_64.zip Sayline
Pop-Location
```

`windeployqt` copies the Qt files that the program needs next to it. The folder `dist\Sayline` is
then complete.

## Run

Double-click `build\Release\sayline.exe`, or `dist\Sayline\sayline.exe` from the zip. The first
start opens the **setup window**. It installs the speech engine, the speech model and the
language model. The engine is installed with the pinned `install.ps1` script (see
[MODELS.md](MODELS.md)).

- The default shortcut is **Ctrl+Space**. You can change it in the setup window. If another
  program holds the same keys, the setup window says so.
- Text is copied, then Ctrl+V is sent to the app in front of you. The notch then says "Pasted".
- The app has no taskbar entry. Use `sayline.exe --settings` to open the setup window again.

**Unsigned warning.** Windows does not know the program's publisher, so it may show a warning
(SmartScreen, "Windows protected your PC"). Click **More info**, then **Run anyway**. Only do this
for a build you made yourself or got from a source you trust.

**Microphone.** If nothing is recognised, check **Settings, Privacy & security, Microphone** and
make sure your microphone is allowed for apps.

## Common problems

- **`bash` is not found, or starts WSL.** Install Git for Windows, then run `fetch-deps.sh` from
  Git Bash.
- **"hash is ..., expected ..."** from `fetch-deps.sh`. A download is not the expected file. Run
  it again. If it happens again, check your network and your proxy settings.
- **`cmake` cannot find Qt.** Check that `$qt` points at the folder that has `lib\cmake\Qt6`, and
  that `-DCMAKE_PREFIX_PATH="$qt"` is in the `cmake -S` command.
- **`windeployqt` is not found.** Qt's `bin` folder is not on PATH. Run the `$env:PATH` line from
  step 1 again in this window.
- **`7z` is not found.** Install 7-Zip and open a new PowerShell window.
- **Another program holds the shortcut.** The setup window says so. Choose another key with
  **Change**.
- **The notch says "Copied" and not "Pasted".** Sayline could not send Ctrl+V to the app in front
  of you. The text is in the clipboard: press Ctrl+V yourself. Windows pasting is experimental.
