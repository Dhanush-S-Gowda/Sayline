<h1 align="center">
  <a href="https://dhanush-s-gowda.github.io/Sayline/">
    <img src="packaging/icons/org.sayline.Sayline.png" alt="Sayline logo" width="64" height="64" align="absmiddle">
  </a>
  Sayline
</h1>

<p align="center">
  <strong>Give your keyboard a breather.</strong><br>
  Local voice typing for Linux, with experimental Windows and macOS builds.
</p>

<p align="center">
  <img src="docs/Screenshot.png" alt="The Sayline notch: a black panel at the top of the screen with a waveform, a stop button and the live, punctuated transcript" width="560"><br>
  <sub>The notch grows with your words and never takes focus from your app.</sub>
</p>

---

## What it is

Press **Ctrl+Space**, speak, and press it again. A small black notch at the top of
the screen shows your words as you say them. When you stop, the text is copied.
On KDE Plasma 6 on Wayland it is also pasted into the app you were using.

- Speech recognition and text formatting run on your computer. Nothing is sent to a cloud.
- It adds punctuation, capital letters and line breaks as you go.
- You can teach it your own names and terms, and fix the words it gets wrong.

## Install (AppImage, any Linux desktop)

You need a 64-bit Intel or AMD CPU (x86-64-v2 or newer) and glibc 2.35 or newer.

1. Download `Sayline-<version>-x86_64.AppImage` and make it executable:
   ```sh
   chmod +x Sayline-*-x86_64.AppImage
   ```
2. Run the setup from the place where the file will stay. It shows what it will do and asks first:
   ```sh
   ./Sayline-*-x86_64.AppImage --setup
   ```
   It installs the speech engine (`nemo-speech`), downloads the speech model and the
   language model (145 MB), and adds a menu entry and the shortcut. Add `--yes` to skip the question.
3. Check that everything is there:
   ```sh
   ./Sayline-*-x86_64.AppImage --check
   ```

If you move the file, run `--install` again. `--uninstall` removes the desktop
integration; your words, transcripts and models stay.

## Install from source (KDE Plasma 6 on Wayland)

Tested on Fedora KDE. Install the build tools and Qt 6.7 or newer, for example on Fedora:

```sh
sudo dnf install gcc-c++ cmake qt6-qtbase-devel qt6-qtdeclarative-devel \
  qt6-qtmultimedia-devel qt6-qtwebsockets-devel ydotool wl-clipboard
```

Debian and Ubuntu:

```sh
sudo apt install build-essential cmake qt6-base-dev qt6-declarative-dev \
  qt6-multimedia-dev qt6-websockets-dev qdbus-qt6 plasma-workspace ydotool wl-clipboard
```

Arch:

```sh
sudo pacman -S --needed base-devel cmake qt6-base qt6-declarative \
  qt6-multimedia qt6-websockets qt6-tools plasma-workspace ydotool wl-clipboard
```

Then, in the Sayline folder:

```sh
curl -fsSL https://github.com/NVIDIA/NeMo-Speech.cpp/raw/main/scripts/install.sh | sh
export PATH="$HOME/.local/bin:$PATH"
nemo-speech pull nemotron-en
./scripts/fetch-model.sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j2
./scripts/install-kde.sh
```

The installer sets up Sayline under `~/.local` and the Ctrl+Space shortcut. It needs a
running Plasma session and does not need `sudo`. `ydotool` is optional; without it the
text is copied and you press Ctrl+V yourself. Do not run Sayline as root.

## Using it

1. Press **Ctrl+Space**. The notch appears and says "Listening".
2. Speak. The text appears in the notch as you go.
3. Press **Ctrl+Space** again, or the stop button. The notch shows
   "Pasted" (KDE) or "Copied, press Ctrl+V" and then closes.

Sayline never types while you speak; the text goes in once, at the end. To copy only, run
`sayline --paste never`. `sayline --paste auto` turns pasting back on.

## Teaching it your words

Sayline spells names and terms the way you write them only if it knows them. For example,
"Sayline" is not a word that most speech models know.

1. Click the **pencil** in the notch, or run `sayline --words`. The window "Sayline words" opens.
2. Type a word and click **Add**.
3. For a word it hears wrongly, also fill in **Heard as**. For example, word `Sayline`,
   heard as `saline`: whenever it hears "saline", it writes "Sayline". "Heard as" can have up to four words.
4. Click a word to change it, or use the remove button on its row. **Undo** brings back the last one removed.

Dictation keeps going while this window is open. If the window is still in front when
you stop, the text is only copied, so your words never end up in the list.

The list is saved in `~/.config/sayline/words.txt`, one entry per line. You can also edit
that file by hand; lines starting with `#` are comments. Sayline uses the first 200
entries, of up to 64 bytes each, and reads the file again at the start of every dictation.

## Other systems

- **GNOME, X11 and other Linux desktops.** The AppImage runs there too. Sayline cannot
  paste on these desktops, so the text is copied and the notch says "Copied, press
  Ctrl+V". `--install` sets a GNOME shortcut, Ctrl+Space if it is free. On other desktops,
  bind a key to the `--toggle` command that `--install` prints, in your keyboard settings.
- **Windows and macOS: experimental.** CI builds a Windows `.zip` and a macOS `.dmg` from each
  change. They are unsigned, and nobody has run them on a real machine yet. Ctrl+Space works on
  Windows and Option+Space on macOS. You also need `nemo-speech` installed. On macOS, pasting
  needs Sayline to be allowed under Accessibility; otherwise the text is copied.

## Troubleshooting

- **Run `--check`** (AppImage) first. It says what is missing and what to do.
- **Nothing is pasted (KDE).** Check that `ydotool` is installed and its daemon is running,
  or accept copy-only with `sayline --paste never`.
- **"Missing wl-copy"** (source build on Wayland without XWayland). Install `wl-clipboard`.
- **"nemo-speech not found"**. Install it again with the command in "Install from source".
- **"Port 18080 is in use"**. Something else is using the speech port. Stop that
  `nemo-speech serve`; Sayline starts its own.
- **"KWin integration did not connect"** (KDE). Check that KWin scripting is enabled, run
  `--install` or `scripts/install-kde.sh` again, and read the log.
- **Ctrl+Space does nothing.** Another program may own the key. On KDE, assign another key
  to "Sayline: toggle dictation" in System Settings, KWin.
- **Logs.** On Linux, `~/.local/state/sayline/sayline.log` has the events, without your words.
  Transcripts are kept for 24 hours in the same folder.

## Credits

The recognition engine and `nemotron-en` model come from NVIDIA's
[NeMo-Speech.cpp project](https://github.com/NVIDIA/NeMo-Speech.cpp); check that project
for its runtime licence and model terms.

Formatting uses [llama.cpp](https://github.com/ggml-org/llama.cpp) (MIT) with
[SmolLM2-135M](https://huggingface.co/HuggingFaceTB/SmolLM2-135M) (Apache 2.0).
Pronunciations come from [Flite](https://github.com/festvox/flite) (BSD-style),
Carnegie Mellon University.
