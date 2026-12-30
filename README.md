<h1 align="center">
  <a href="https://dhanush-s-gowda.github.io/Sayline/">
    <img src="packaging/icons/org.sayline.Sayline.png" alt="Sayline logo" width="64" height="64" align="absmiddle">
  </a>
  Sayline
</h1>

<p align="center">
  <strong>Give your keyboard a breather.</strong><br>
  Live, local voice typing for KDE Plasma on Wayland.
</p>

<p align="center">
  <a href="https://dhanush-s-gowda.github.io/Sayline/">
    <img src="https://img.shields.io/badge/Website-Try%20the%20demo%20%E2%86%97-2563EB?style=for-the-badge" alt="Website: try the interactive demo" height="28">
  </a>
  &nbsp;
  <a href="#quick-start">
    <img src="https://img.shields.io/badge/Get%20started-Install%20Sayline-1F2937?style=for-the-badge" alt="Get started: install Sayline" height="28">
  </a>
</p>

<p align="center">
  Press <kbd>Ctrl</kbd> + <kbd>Space</kbd>, speak, and press it again. The finished text lands in the app you're using.<br>
  Powered by NVIDIA Nemotron through NeMo-Speech.cpp, running locally on your computer.
</p>

<p align="center">
  <img src="docs/Screenshot.png" alt="The Sayline notch: a black panel at the top of the screen with a waveform, a stop button and the live, punctuated transcript" width="560"><br>
  <sub>A small notch that grows with your words and never takes focus from your app.</sub>
</p>

---

## Features

- **A notch, not a window**: a small black notch drops from the top of the
  screen, grows downwards with your words, and folds back when you stop.
- **Formatted while you speak**: a small language model adds punctuation,
  capital letters, quotes, paragraphs, and numbered lists as you go.
- **Your words, spelled right**: list names and terms once, and Sayline
  corrects them where they were misheard.
- **Pasted once, at the end**: nothing is typed while you talk. When you stop,
  the finished text goes to the clipboard and into the app you are in.
- **Private**: speech recognition and formatting run on your CPU. No cloud.

## Your words

Put names and terms in `~/.config/sayline/words.txt`, one per line, spelled the
way they should be written. A line whose first visible character is `#` is a comment (`C#` is a word). Sayline reads
the file at the start of every dictation. The pencil button in the notch opens it in
your text editor; that dictation is then only copied, not pasted. A new list
contains `Sayline`. Sayline uses the first **200** entries, of up
to 64 bytes each; anything past that is ignored and noted in `sayline.log`.

A listed word replaces a heard one only when the two sound alike **and** the
language model finds that it fits the sentence better.

## Paste or copy

With [`ydotool`](https://github.com/ReimuNotMoe/ydotool) set up, Sayline pastes the text for you. Without it the text is copied and
the notch says `Copied, press Ctrl+V`. To always copy only, run
`sayline --paste never`; `sayline --paste auto` turns pasting on again.

## Quick start

Sayline is tested on **Fedora KDE Plasma 6 / Wayland**. Other distributions can
work with Plasma 6 / KWin on Wayland when they provide Qt 6.7 or newer and the
dependencies below. Their installation paths have not been verified yet.

### Fedora KDE (tested)

```sh
sudo dnf install gcc-c++ cmake qt6-qtbase-devel qt6-qtdeclarative-devel \
  qt6-qtmultimedia-devel qt6-qtwebsockets-devel ydotool wl-clipboard
```

### Debian / Ubuntu KDE

```sh
sudo apt install build-essential cmake qt6-base-dev qt6-declarative-dev \
  qt6-multimedia-dev qt6-websockets-dev qdbus-qt6 plasma-workspace \
  ydotool wl-clipboard
```

Your package sources must provide **Qt 6.7 or newer**. If they provide an older
Qt version, this source will not build without a newer Qt installation.

### Arch Linux KDE

```sh
sudo pacman -S --needed base-devel cmake qt6-base qt6-declarative \
  qt6-multimedia qt6-websockets qt6-tools plasma-workspace ydotool wl-clipboard
```

### Install speech recognition and run

Install NVIDIA's NeMo-Speech.cpp runtime and fetch the model Sayline uses:

```sh
curl -fsSL https://github.com/NVIDIA/NeMo-Speech.cpp/raw/main/scripts/install.sh | sh
export PATH="$HOME/.local/bin:$PATH"
nemo-speech pull nemotron-en
```

Fetch the language model that formats the text (145 MB). Without it, Sayline
still works and keeps the recognizer's own punctuation:

```sh
./scripts/fetch-model.sh
```

From the Sayline repository, build and install the KDE shortcut:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j2
./scripts/install-kde.sh
```

The installer configures Sayline under `~/.local`. Press **Ctrl+Space** to
start or stop dictation. It starts and manages its own speech process on port
`18080`; keep that port free and do not start a separate `nemo-speech serve`.
The installer requires an active Plasma session, D-Bus, systemd user services,
`qdbus`, and `kwriteconfig6`. It does not require `sudo`.

For automatic pasting (optional), configure and start `ydotoold` for your
distribution and ensure it can access `/dev/uinput`. Do not run Sayline as root.

## Testing on another KDE distribution

Confirm that the session is Plasma 6 on Wayland and that the installed Qt is
6.7 or newer. Install the packages above using your distribution's package
manager, then build and run the visual preview:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j2
./scripts/preview.sh
```

The preview plays every case of the notch in turn; it does not test the microphone,
speech model, shortcut, or text insertion. To exercise those, install the
NeMo-Speech.cpp runtime and model, configure `ydotoold` (optional), then run
`./scripts/install-kde.sh` in the Plasma session. Try dictating into a text
editor and verify that **Ctrl+Space** opens and closes the notch, live text
appears in it, and the text is pasted once when you stop. Please report the distro and
version, Plasma and Qt versions, and any installer or runtime error when sharing
test results.

## Windows and macOS

Windows and macOS are **not supported**. Sayline currently depends on Linux
Wayland, KWin scripting, D-Bus, `ydotool`, and Linux-specific process handling.
Porting would require replacing those integrations; installing Qt and building
the current source is not sufficient. A future port would also need Qt 6.7+,
CMake 3.28+, and a C++20 compiler, plus platform-specific equivalents for the
desktop integration and input injection.

## Speech recognition credits

The recognition engine and `nemotron-en` model come from NVIDIA's
[NeMo-Speech.cpp project](https://github.com/NVIDIA/NeMo-Speech.cpp); Sayline
provides the KDE interface and integration. Check NVIDIA's project for its
runtime license, notices, and model terms.

Formatting uses [llama.cpp](https://github.com/ggml-org/llama.cpp) (MIT) with
[SmolLM2-135M](https://huggingface.co/HuggingFaceTB/SmolLM2-135M) (Apache 2.0).
Pronunciations come from [Flite](https://github.com/festvox/flite) (BSD-style),
Carnegie Mellon University.
