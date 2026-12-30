# Models and the speech engine

Sayline needs three things. The setup window installs them all. This page is for doing it by
hand, or for finding the files.

| Part | Size | Needed | Where it goes |
|---|---|---|---|
| Speech engine `nemo-speech` 0.3.0 | about 10 MB | Required | A program in your PATH, or in the folder below |
| Speech model `nemotron-en` | 668 MB | Required | The speech cache folder (below) |
| Language model SmolLM2-135M | 145 MB | Recommended | The Sayline models folder (below) |

Sayline does not dictate without the first two. Without the language model it still works, with
basic punctuation only.

## Where the files go

| | Linux | macOS | Windows |
|---|---|---|---|
| Speech engine `nemo-speech` | `~/.local/bin` (or in PATH) | `~/.local/bin` (or in PATH) | `%LOCALAPPDATA%\Programs\NeMoSpeech\bin` (or in PATH) |
| Speech model folder | `$NEMO_SPEECH_MODEL_DIR`, else `~/.cache/nemo-speech/models` | `~/Library/Caches/NeMoSpeech/models` | `%LOCALAPPDATA%\NeMoSpeech\models` |
| Language model folder | `$XDG_DATA_HOME/sayline/models`, else `~/.local/share/sayline/models` | `~/Library/Application Support/sayline/models` | `%LOCALAPPDATA%\sayline\models` |

The speech model sits in `nvidia/nemotron-speech-streaming-en-0.6b/<revision>/` inside the
speech model folder. Sayline finds the revision that `nemo-speech` expects.

`SAYLINE_LM` (Linux and macOS: `export SAYLINE_LM=/path/to/file.gguf`; Windows: set it in the
environment) points Sayline to a language model file somewhere else.

## 1. Speech engine (nemo-speech 0.3.0)

Sayline uses version 0.3.0 of NVIDIA's NeMo-Speech.cpp. The app downloads its installer from a
fixed tag and checks its SHA-256 before it runs it.

**Linux and macOS** (the official installer):

```sh
curl -fsSL https://github.com/NVIDIA/NeMo-Speech.cpp/raw/main/scripts/install.sh | sh -s -- --version 0.3.0
```

The same script, pinned to version 0.3.0, as Sayline runs it:

```sh
curl --fail --location --proto '=https' -o install.sh \
  https://raw.githubusercontent.com/NVIDIA/NeMo-Speech.cpp/v0.3.0/scripts/install.sh
sha256sum install.sh          # Linux. macOS: shasum -a 256 install.sh
# must be c364c26ba45fb61b772dc75e9d9d2cb7373cddcda20d6f4a3a1347823c31fc9b
sh install.sh --version 0.3.0 --backend cpu --binary-only --no-modify-path
```

**Windows** (PowerShell, the pinned script Sayline runs):

```powershell
Invoke-WebRequest -Uri "https://raw.githubusercontent.com/NVIDIA/NeMo-Speech.cpp/v0.3.0/scripts/install.ps1" -OutFile install.ps1
Get-FileHash install.ps1 -Algorithm SHA256
# must be 206967f84360d55b8ce61e3868d9e556f72aaceae33a6d64553f339a66fc3937
powershell -NoProfile -ExecutionPolicy Bypass -File install.ps1 -Version 0.3.0 -Backend cpu -BinaryOnly -NoModifyPath
```

Check that it is there:

```sh
command -v nemo-speech          # Linux and macOS
```

```powershell
Get-Command nemo-speech         # Windows
```

To remove it, delete the `nemo-speech` program from the folder above. This repository has no
uninstall command for it.

## 2. Speech model (nemotron-en, 668 MB)

Run this once the engine is installed. It downloads about 668 MB:

```sh
nemo-speech pull nemotron-en          # Linux, macOS
```

```powershell
nemo-speech pull nemotron-en          # Windows
```

Check that it is there:

```sh
nemo-speech --json model list         # look for "nemotron-en" with a revision
```

Or look for a `.gguf` file in the speech model folder above. Sayline shows the speech model as
installed only when a `.gguf` file is in the folder for the revision it expects. While the
download runs, a file ending in `.gguf.partial` is there. It becomes a `.gguf` file only when
it is complete.

To remove it, delete the `nvidia/nemotron-speech-streaming-en-0.6b` folder inside the speech
model folder.

## 3. Language model (SmolLM2-135M, 145 MB)

| | |
|---|---|
| File | `SmolLM2-135M-Q8_0.gguf` |
| Size | 145 MB |
| SHA-256 | `813966e2b5e5aba261f6f198849a13b815db3c77bf4e389e72aa1e0f35a0d455` |
| URL | `https://huggingface.co/ggml-org/SmolLM2-135M-GGUF/resolve/1076b85d135017971845b19b8d07df1479155988/SmolLM2-135M-Q8_0.gguf` |
| Licence | Apache 2.0 |

**Linux.** From a source checkout, `./scripts/fetch-model.sh` downloads it, checks the SHA-256
and installs it. In the AppImage, `./Sayline-*-x86_64.AppImage --fetch-model` does the same.

By hand:

```sh
mkdir -p ~/.local/share/sayline/models
curl --fail --location --proto '=https' -o ~/.local/share/sayline/models/SmolLM2-135M-Q8_0.gguf \
  "https://huggingface.co/ggml-org/SmolLM2-135M-GGUF/resolve/1076b85d135017971845b19b8d07df1479155988/SmolLM2-135M-Q8_0.gguf"
sha256sum ~/.local/share/sayline/models/SmolLM2-135M-Q8_0.gguf
```

**macOS.** By hand, in Terminal:

```sh
mkdir -p "$HOME/Library/Application Support/sayline/models"
curl --fail --location --proto '=https' -o "$HOME/Library/Application Support/sayline/models/SmolLM2-135M-Q8_0.gguf" \
  "https://huggingface.co/ggml-org/SmolLM2-135M-GGUF/resolve/1076b85d135017971845b19b8d07df1479155988/SmolLM2-135M-Q8_0.gguf"
shasum -a 256 "$HOME/Library/Application Support/sayline/models/SmolLM2-135M-Q8_0.gguf"
```

**Windows.** By hand, in PowerShell:

```powershell
$dir = "$env:LOCALAPPDATA\sayline\models"
New-Item -ItemType Directory -Force -Path $dir | Out-Null
Invoke-WebRequest -Uri "https://huggingface.co/ggml-org/SmolLM2-135M-GGUF/resolve/1076b85d135017971845b19b8d07df1479155988/SmolLM2-135M-Q8_0.gguf" -OutFile "$dir\SmolLM2-135M-Q8_0.gguf"
Get-FileHash "$dir\SmolLM2-135M-Q8_0.gguf" -Algorithm SHA256
```

On each system, the SHA-256 must match the value above. The hash comparison is not case
sensitive. If it does not match, delete the file and try again. Sayline checks the hash only
when it downloads the file itself. A file you copy in is used as it is, so check its hash.

To remove it, delete `SmolLM2-135M-Q8_0.gguf` from the Sayline models folder. Sayline then
keeps the speech engine's own punctuation.

## What you see when one is missing

- **Setup window.** It lists each part, with its size and "Not installed". Click **Install**
  and it installs the missing parts. The language model is marked "Optional: better punctuation".
- **Starting a dictation.** If the speech engine or the speech model is missing, Sayline does
  not record. The setup window opens instead. Sayline never starts a silent download.
- **Language model missing.** Dictation works. After a dictation, the status says
  "Basic punctuation only: see Settings". This is shown once for each start of the app.
- **AppImage `--check`.** Prints one line for each part. A missing speech engine says to run
  the install command. A missing speech model says `run: nemo-speech pull nemotron-en`. A missing
  language model is marked as optional, with the `--fetch-model` command. Only the required
  parts make `--check` exit with code 1.

Logs have no dictation text. On Linux they are in `~/.local/state/sayline/sayline.log`.
