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

Sayline turns your speech into text on your own computer. Press **Ctrl+Space**, speak,
and press it again. Your words appear in a small notch at the top of the screen while you
talk, already with punctuation. Nothing is sent to a cloud.

## How it is different

The usual way works in two steps. A speech program writes the words. When you stop, a big
chat model writes the whole text again. That second step can change words, drop words, or add
words you never said.

Sayline does it differently:

- The text appears while you speak. It is formatted as you go.
- The small model (SmolLM2, 135M, 145 MB) never writes the text. It only helps to place
  punctuation, capital letters, line breaks and lists. It also checks whether a misheard word
  is one of your own listed words.
- It cannot invent, drop or reorder words.
- Both models run on your CPU. No GPU, no cloud.
- Your own corrections work even without the small model. If the small model is missing,
  you still get the speech engine's text.

| | The usual way | Sayline |
|---|---|---|
| When the text appears | After you stop | While you speak |
| Who writes the text | A big chat model, again | The speech model. The small model only formats |
| Can it change, drop or invent words? | Yes | It never drops or invents words. It only swaps a misheard word for one on your own list |

## How fast it is

Measured on a laptop: Intel Core i5-1235U, 16 GB memory, no GPU, Fedora 44, balanced power
profile, December 2026. The test streamed recorded English speech (LibriSpeech) in real time.

| What | Result |
|---|---|
| First words on screen | about 1.1 s after you start speaking |
| **Finished text in the clipboard** | **about 1 s after you stop** (0.9 to 1.1 s, three dictations of 30 s) |
| Speech engine done | 0.3 to 0.4 s after you stop |
| One minute of speech, sent at once | 10 to 15 s (4 to 6 times faster than real time) |
| Speech model loaded | 1.2 to 1.6 s if used recently (about 3 s in daily use). Stays loaded for 5 minutes |
| Formatting speed | about 290 words a minute, about twice normal speaking speed |
| CPU while speaking | about 1.2 of 12 threads, for the speech engine |
| Memory | about 0.9 GB for the speech engine, 0.3 GB for Sayline |
| Word errors | 3.2% on 60 test sentences (a small sample) |

A busy computer is slower. These numbers are from a quiet laptop.

## Install (AppImage, any Linux desktop)

You need a 64-bit Intel or AMD CPU (x86-64-v2 or newer) and glibc 2.35 or newer.

1. Download `Sayline-<version>-x86_64.AppImage` and make it executable:
   ```sh
   chmod +x Sayline-*-x86_64.AppImage
   ```
2. Start it from the place where the file will stay. The first start opens the **setup
   window**. It shows what is installed and what is missing. Click **Install** and it
   installs the missing parts: the speech engine, the speech model, the language model,
   and the menu entry with the shortcut.
   - In a terminal, `--setup` does the same. It shows the steps and asks first. Add `--yes` to skip the question:
     ```sh
     ./Sayline-*-x86_64.AppImage --setup
     ```
3. Check that everything is there:
   ```sh
   ./Sayline-*-x86_64.AppImage --check
   ```

If you move the file, run `--install` again. `--uninstall` removes the desktop
integration. Your words, transcripts and models stay.

Windows and macOS have no installer yet. CI builds an unsigned `.zip` (Windows) and an unsigned
`.dmg` (macOS). See [Build it yourself](#build-it-yourself).

## The two models

Sayline uses two models and one speech engine:

| Part | What it does | Size | Needed |
|---|---|---|---|
| Speech engine, `nemo-speech` | Runs the speech model | about 10 MB | Required |
| Speech model, `nemotron-en` (NVIDIA Nemotron) | Turns your voice into text | 668 MB | Required |
| Language model, SmolLM2-135M | Better punctuation, lists and names | 145 MB | Recommended |

The setup window installs all three. You can also install them by hand.

Linux, by hand:

```sh
curl -fsSL https://github.com/NVIDIA/NeMo-Speech.cpp/raw/main/scripts/install.sh | sh -s -- --version 0.3.0
nemo-speech pull nemotron-en
./Sayline-*-x86_64.AppImage --fetch-model   # the language model (AppImage)
```

macOS, by hand:

```sh
curl -fsSL https://github.com/NVIDIA/NeMo-Speech.cpp/raw/main/scripts/install.sh | sh -s -- --version 0.3.0
nemo-speech pull nemotron-en
```

The language model on macOS is a file download. See [docs/MODELS.md](docs/MODELS.md) for the
exact commands, the checksums, where each file goes, and what you see when one is missing.
That page covers Windows too.

## Build it yourself

| System | Guide |
|---|---|
| Linux (Fedora, Debian, Ubuntu, Arch, AppImage) | [docs/BUILD_LINUX.md](docs/BUILD_LINUX.md) |
| Windows (experimental) | [docs/BUILD_WINDOWS.md](docs/BUILD_WINDOWS.md) |
| macOS (experimental) | [docs/BUILD_MACOS.md](docs/BUILD_MACOS.md) |

Model files for all systems: [docs/MODELS.md](docs/MODELS.md).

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

## Settings

- **Open the setup window** again with `sayline --settings`, or the "Settings" entry in the
  menu (AppImage). It shows what is installed and lets you install what is missing.
- **Shortcut.** In the setup window, click **Change**, then press the new keys. A shortcut needs
  Ctrl, Alt or the Meta key. This works on KDE, GNOME (after `--install`), X11, Windows and macOS.
  On other Wayland desktops, change the shortcut in that desktop's keyboard settings; the setup
  window says so. On Linux you can also run `--shortcut Ctrl+Alt+D` (AppImage) or
  `sayline --shortcut Ctrl+Alt+D`, which saves the key and exits.
- **Paste.** The setup window has a switch, "Paste into the app I was using". `--paste never`
  turns it off, `--paste auto` on again.

## Troubleshooting

- **Run `--check`** (AppImage) first. It says what is missing and what to do.
- **The setup window shows "Failed".** Click **Try again**. Only the parts that failed are installed again.
- **"The speech model is missing. Open Sayline's settings."** Open the setup window and install
  the speech model. Sayline does not start a download by itself while you dictate.
- **"nemo-speech not found"**. Install the speech engine from the setup window, or with the
  command in [docs/MODELS.md](docs/MODELS.md).
- **Nothing is pasted (KDE).** Check that `ydotool` is installed and its daemon is running,
  or accept copy-only with `sayline --paste never`.
- **"Missing wl-copy"** (source build on Wayland without XWayland). Install `wl-clipboard`.
- **"Port 18080 is in use"**. Something else is using the speech port. Stop that
  `nemo-speech serve`; Sayline starts its own.
- **"KWin integration did not connect"** (KDE). Check that KWin scripting is enabled, run
  `--install` or `scripts/install-kde.sh` again, and read the log.
- **Ctrl+Space does nothing.** Another program may own the key. Choose another key in the
  setup window. On KDE you can also assign a key to "Sayline: toggle dictation" in System
  Settings, KWin.
- **No language model.** Sayline says "Basic punctuation only: see Settings" once after a
  dictation, and the text keeps the speech engine's own punctuation. Install the language model
  from the setup window.
- **Logs.** On Linux, `~/.local/state/sayline/sayline.log` has the events, without your words.
  Transcripts are kept for 24 hours in the same folder.
- **Windows and macOS: experimental.** They are built and start-tested by CI, unsigned, and not
  yet used on real machines. See [docs/BUILD_WINDOWS.md](docs/BUILD_WINDOWS.md) and
  [docs/BUILD_MACOS.md](docs/BUILD_MACOS.md) for the warnings and the permissions.

## Credits

Speech recognition: NVIDIA Nemotron, in [NeMo-Speech.cpp](https://github.com/NVIDIA/NeMo-Speech.cpp).
Formatting: [SmolLM2](https://huggingface.co/HuggingFaceTB/SmolLM2-135M) from Hugging Face.

Also built with [llama.cpp](https://github.com/ggml-org/llama.cpp), [Flite](https://github.com/festvox/flite) and [Qt](https://www.qt.io).
