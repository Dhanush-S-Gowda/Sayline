# Sayline AppImage

```sh
packaging/appimage/build.sh          # dist/Sayline-<version>-x86_64.AppImage (needs Docker)
packaging/appimage/test-distros.sh   # tries it in images of several distributions
```

## For users

Needs KDE Plasma 6 on Wayland, x86-64-v2 and glibc 2.35 or newer. Qt and the text
engine are inside the file. These are not:

1. Clipboard: the package `wl-clipboard`.
2. Speech recognition:
   ```sh
   curl -fsSL https://github.com/NVIDIA/NeMo-Speech.cpp/raw/main/scripts/install.sh | sh
   ~/.local/bin/nemo-speech pull nemotron-en
   ```
3. Then, with the AppImage where it is going to stay:
   ```sh
   chmod +x Sayline-*-x86_64.AppImage
   ./Sayline-*-x86_64.AppImage --fetch-model   # optional, 145 MB: better punctuation
   ./Sayline-*-x86_64.AppImage --check
   ./Sayline-*-x86_64.AppImage --install       # Ctrl+Space; no root
   ```
4. Optional, for automatic paste: `ydotool` 1.0 or newer with `ydotoold` running and
   allowed to open `/dev/uinput`. Without it the text is copied and you press Ctrl+V.
   `--paste never` turns pasting off.

Run `--install` again after moving or replacing the file; `--uninstall` removes what
it added. Without FUSE add `--appimage-extract-and-run` before the other options.

## How it is built

- Base: Ubuntu 22.04 (glibc 2.35), pinned by digest, packages from a dated snapshot.
- Qt 6.8.3 LTS, CMake and the AppImage runtime from their official releases; every
  download is pinned by SHA-256 in `versions.sh`.
- `SAYLINE_PORTABLE_CPU=ON`: one llama.cpp CPU back end per instruction set, chosen at
  start (`ggml_backends.cpp`). The default build is unchanged.
- No `LD_LIBRARY_PATH`: files find their libraries by relative RPATH, Qt by `qt.conf`.
  `AppRun` removes Qt settings of another installation (`QT_PLUGIN_PATH` and the like)
  from Sayline's environment, and so from the programs it starts, and adds
  `~/.local/bin` to the end of `PATH`.
- Licences: `usr/share/licenses/` inside the file.
