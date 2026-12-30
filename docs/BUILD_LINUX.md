# Build Sayline on Linux

This guide is complete on its own. It covers the packages, building from source, running it,
the AppImage, and common problems. The model files are in [MODELS.md](MODELS.md).

Sayline is tested on Fedora KDE (Plasma 6, Wayland). It also runs on GNOME, X11 and other
desktops. There the text is copied and you press Ctrl+V yourself.

## What you need

Install the build tools and Qt 6.7 or newer. Pick your distribution.

**Fedora:**

```sh
sudo dnf install gcc-c++ cmake qt6-qtbase-devel qt6-qtdeclarative-devel \
  qt6-qtmultimedia-devel qt6-qtwebsockets-devel ydotool wl-clipboard
```

**Debian and Ubuntu:**

```sh
sudo apt install build-essential cmake qt6-base-dev qt6-declarative-dev \
  qt6-multimedia-dev qt6-websockets-dev qdbus-qt6 plasma-workspace ydotool wl-clipboard
```

**Arch:**

```sh
sudo pacman -S --needed base-devel cmake qt6-base qt6-declarative \
  qt6-multimedia qt6-websockets qt6-tools plasma-workspace ydotool wl-clipboard
```

`ydotool` is optional. Without it the text is copied and you press Ctrl+V yourself. The KDE
installer also needs `plasma-workspace` (for `kwriteconfig6`, `qdbus`) and `systemctl`.

To build and test the way CI does (Fedora 44), also install these. CI uses them for the full
test run:

```sh
sudo dnf install --setopt=install_weak_deps=False cmake ninja-build gcc gcc-c++ ccache curl tar \
  gzip zstd findutils diffutils nodejs qt6-qtbase-devel qt6-qtdeclarative-devel \
  qt6-qtwebsockets-devel qt6-qtmultimedia-devel qt6-qtsvg dejavu-sans-fonts libX11-devel libXext-devel
```

The build downloads llama.cpp and Flite the first time (CMake `FetchContent`). You need internet
for that.

## Get the source

Clone the repository, or unpack the source archive, and go into the folder:

```sh
git clone https://github.com/Dhanush-S-Gowda/Sayline.git sayline
cd sayline
```

## Models

Sayline needs the speech engine and the speech model. The language model is recommended. Install
them as shown in [MODELS.md](MODELS.md). For a source build on Linux, the short version is:

```sh
curl -fsSL https://github.com/NVIDIA/NeMo-Speech.cpp/raw/main/scripts/install.sh | sh -s -- --version 0.3.0
export PATH="$HOME/.local/bin:$PATH"
nemo-speech pull nemotron-en
./scripts/fetch-model.sh
```

The setup window (first start of the app) can install all three as well.

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j2
```

The program is `build/sayline`.

## Run

```sh
./build/sayline
```

The first start opens the **setup window**. It shows what is missing. Click **Install**. When
the speech engine and the speech model are there, start dictation with `./build/sayline --toggle`
or with the shortcut (Ctrl+Space by default, once the shortcut is set up).

Run it as a normal user. Do not run Sayline as root.

## Install on KDE Plasma 6 (Wayland)

`scripts/install-kde.sh` builds the app again, installs it under `~/.local`, and sets up
Ctrl+Space. It needs a running Plasma session and does not need `sudo`:

```sh
./scripts/install-kde.sh
```

The script stops if one of these is missing: Plasma 6 with `qdbus` and `kwriteconfig6`, or the
commands `cmake`, `nemo-speech`, `wl-copy`, `wl-paste` and `systemctl`. If you move the source
folder, the script rebuilds the CMake cache for the new place.

## Test

CI runs the full test suite on Fedora 44. It needs the language model file, and it fails a test
when a required file is missing:

```sh
export SAYLINE_REQUIRE_ALL=1
export SAYLINE_LM="$HOME/.local/share/sayline/models/SmolLM2-135M-Q8_0.gguf"
ctest --test-dir build --output-on-failure --no-tests=error --parallel "$(nproc)"
```

## Package: AppImage with Docker

The AppImage holds Sayline, its Qt, the text engine and `wl-clipboard`. The speech engine and the
models are not inside it. The AppImage works on any Linux desktop, Wayland or X11. Details are in
[packaging/appimage/README.md](../packaging/appimage/README.md).

You need Docker, and also `curl`, `sha256sum`, `tar` and `git`.

```sh
packaging/appimage/build.sh
```

The result is `dist/Sayline-<version>-x86_64.AppImage`. The build takes about 5 to 15 minutes.
It copies the files git tracks, and the new files git does not ignore, as they are on disk
now. Uncommitted changes to tracked files are included.

Environment variables:

- `SAYLINE_APPIMAGE_CACHE`: where downloads are kept (default `dist/cache`).
- `SAYLINE_APPIMAGE_WORK`: the build folder, removed and made again (default `dist/work`).
- `SAYLINE_BUILD_JOBS`: compile jobs (default 4).

To try the AppImage in images of several distributions:

```sh
packaging/appimage/test-distros.sh fedora-44 ubuntu-24.04 debian-12 arch alpine
```

## Common problems

- **"Missing wl-copy. Install wl-clipboard before dictating."** Install the `wl-clipboard`
  package. It is needed on Wayland when XWayland is not there.
- **"nemo-speech not found."** The speech engine is not installed, or it is not in PATH or in
  `~/.local/bin`. Install it (see [MODELS.md](MODELS.md)), or start Sayline from a terminal with
  `~/.local/bin` in PATH.
- **"This installer requires Plasma 6, Qt qdbus, and kwriteconfig6."** You are not in a Plasma 6
  session, or the Qt tools are missing. Install the packages above.
- **"The previous instance ... has not stopped. Close it before reinstalling."** Quit Sayline
  (`sayline --quit`), then run the installer again.
- **"Installation copied the files, but D-Bus has not registered Sayline for activation."** Check
  `XDG_DATA_HOME`, then run the installer again.
- **Docker errors in `build.sh`** ("Missing: docker"). Install Docker and check that you can run
  it as your user.
- **"Wrong checksum"** in `build.sh`. A download was cut short or changed. Run the build again. If
  it happens again, check your network.
- **Ctrl+Space does nothing on KDE.** Another program may own the key. Change the shortcut in the
  setup window, or in System Settings, KWin, "Sayline: toggle dictation".
- **Nothing is pasted on KDE.** Install `ydotool`, start its daemon, or accept copy-only with
  `sayline --paste never`.
