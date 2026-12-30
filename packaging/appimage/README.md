# Sayline AppImage

```sh
packaging/appimage/build.sh          # dist/Sayline-<version>-x86_64.AppImage (needs Docker)
packaging/appimage/test-distros.sh   # tries it in images of several distributions
```

## For users

Needs x86-64-v2, glibc 2.35 or newer, and a graphical session: any desktop, Wayland
or X11. On KDE Plasma 6 Wayland the text can be pasted for you; everywhere else it is
left in the clipboard and you paste it. Qt, the text engine and `wl-clipboard` are
inside the file. Speech recognition is not. One command, with the AppImage where it
is going to stay, is enough: started from the file manager it opens a setup window that
shows what is there and installs what is not (speech engine, speech model, language
model, menu entry and shortcut). "Settings" in the menu entry opens it again. In a
terminal, `--setup` does the same:

```sh
chmod +x Sayline-*-x86_64.AppImage
./Sayline-*-x86_64.AppImage --setup        # --setup --yes does not ask
```

It installs `nemo-speech` with its official installer, pulls `nemotron-en`, then does
`--fetch-model` (145 MB, better punctuation) and `--install`. Those also work one by one.

- `--shortcut Ctrl+Alt+D` changes the shortcut (KDE, GNOME, X11).
- `--check` says what is there, what is missing, and which mode applies.
- `--install` adds a menu entry (with "Edit words" and "Settings"), D-Bus activation and a clean-up
  timer. The shortcut: on KDE Ctrl+Space; on GNOME a custom shortcut, Ctrl+Space if
  free, else Ctrl+Alt+Space or another, as it tells you; elsewhere it prints the
  command to bind yourself. Run it again after moving or replacing the file.
- `--uninstall` removes exactly that.
- Optional on KDE, for automatic paste: `ydotool` 1.0 or newer with `ydotoold` allowed
  to open `/dev/uinput`. `--paste never` turns pasting off.

Without FUSE add `--appimage-extract-and-run` before the other options.

The system provides: the C and C++ libraries, OpenGL/EGL and graphics drivers, X11 and
XCB, `wayland-client`, fontconfig, FreeType, HarfBuzz, GLib, D-Bus, PulseAudio and ALSA
libraries, and the certificate store used for downloads (OpenSSL itself is inside).
Any desktop has them; `--check` names what a bare system lacks. musl systems
(Alpine) are not supported.

## How it is built

- Base: Ubuntu 22.04 (glibc 2.35), pinned by digest, packages from a dated snapshot.
- Qt 6.8.3 LTS, wl-clipboard 2.3.0 (built here), CMake and the AppImage runtime from their official releases; every
  download is pinned by SHA-256 in `versions.sh`.
- `SAYLINE_PORTABLE_CPU=ON`: one llama.cpp CPU back end per instruction set, chosen at
  start (`ggml_backends.cpp`). The default build is unchanged.
- No `LD_LIBRARY_PATH`: files find their libraries by relative RPATH, Qt by `qt.conf`.
  `AppRun` removes Qt settings of another installation (`QT_PLUGIN_PATH` and the like)
  from Sayline's environment, and so from the programs it starts, and adds
  `~/.local/bin` and the bundled `wl-copy` to the end of `PATH`, so the system's come first.
- Licences: `usr/share/licenses/` inside the file.
