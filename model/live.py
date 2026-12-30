"""Live screen: Nemotron transcribes, Sayline's engine formats and corrects.

    python3 live.py                              microphone, window
    python3 live.py --wav talk.wav               play a recording at speaking speed
    python3 live.py --wav talk.wav --headless    print to the terminal
    python3 live.py --text "some words"          no speech: format this text
    python3 live.py --text                       no speech: format each typed line
    python3 live.py --all                        also show candidates that were kept
    python3 live.py --words names.txt --save session.txt

By default the real C++ engine does the work (sayline-format, built from engine/).
Top panel: Nemotron's own output (grey = still changing).
Middle panel: the engine's text (grey = words not formatted yet).
Bottom panel: every correction, with what the model was given: the words on the
left, the 4 following words, both scores and the margin.
Ordinary misheard words ("there"/"their") are corrected from a list of
sound-alike pairs; --all also shows the pairs that were left as heard.
When you press Stop, the finished text is copied to the clipboard. Nothing is
saved unless you give --save FILE.

--model and --system use the older Python engine instead (needs `uv sync`):
    python3 live.py --model Qwen2.5-0.5B         another model from models/
    python3 live.py --system ["Your own instructions."]

Names and terms listed in words.txt are corrected: where Nemotron's words sound
like one of them, the language model decides which fits.
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
# Set by load_asr(): speech needs websockets, --text does not.
AsrServer = AsrStream = file_command = mic_command = None
IDLE_FLUSH_S = 1.2  # a pause this long: format the remaining words without waiting
GGUF = "~/.local/share/sayline/models/SmolLM2-135M-Q8_0.gguf"
BUILD = ("cmake -S tests/engine -B build-engine -DCMAKE_BUILD_TYPE=Release && "
         "cmake --build build-engine --target sayline-format -j4")


def load_asr():
    global AsrServer, AsrStream, file_command, mic_command
    try:
        import asr_client
    except ModuleNotFoundError as e:
        venv = HERE / ".venv" / "bin" / "python"
        if venv.exists() and Path(sys.prefix) != HERE / ".venv":
            os.execv(venv, [str(venv), str(Path(__file__).resolve()), *sys.argv[1:]])
        sys.exit(f"{e.name} is missing: run this with `uv run python live.py` in {HERE}")
    AsrServer, AsrStream = asr_client.AsrServer, asr_client.AsrStream
    file_command, mic_command = asr_client.file_command, recorder


def recorder() -> list[str]:
    """PipeWire's recorder, else PulseAudio's or ALSA's."""
    if shutil.which("pw-record"):
        return ["pw-record", "--rate=16000", "--channels=1", "--format=s16", "--raw", "-"]
    import asr_client
    return asr_client.mic_command()


def load_words(path) -> list[str]:
    p = Path(path)
    if not p.is_file():
        return []
    lines = (" ".join(l.split()) for l in p.read_text(encoding="utf-8").splitlines())
    return list(dict.fromkeys(l for l in lines if l and not l.startswith("#")))


class Engine:
    """sayline-format --stream: the engine the app uses, fed with a growing text."""

    def __init__(self, words_file: str, all_candidates: bool, threads: int):
        model = os.path.expanduser(os.environ.get("SAYLINE_LM") or GGUF)
        if not Path(model).is_file():
            sys.exit(f"The language model is missing: {model} (set SAYLINE_LM)")
        built = sorted([*ROOT.glob("build*/engine/sayline-format"), *ROOT.glob("build*/sayline-format")],
                       key=lambda p: p.stat().st_mtime, reverse=True)
        self.proc = None
        for binary in built:
            cmd = [str(binary), model, "--stream", "--threads", str(threads)]
            cmd += ["--words", words_file] if Path(words_file).is_file() else []
            cmd += ["--all"]  # a later answer may take back one given in a pause
            proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                    stderr=subprocess.DEVNULL, text=True, encoding="utf-8")
            if proc.stdout.readline().startswith('{"type":"ready"'):  # an older build ends at once
                self.proc, self.binary = proc, binary
                return
            proc.kill()
            proc.wait()
        sys.exit(f"No sayline-format that can --stream has been built. In {ROOT}:\n    {BUILD}")

    def send(self, mark: str, text: str, fixes: dict) -> dict:
        """One update: "+" the text so far, "=" after a pause, "." the end."""
        self.proc.stdin.write(f"{mark} {' '.join(text.split())}\n")
        self.proc.stdin.flush()
        while line := self.proc.stdout.readline():
            event = json.loads(line)
            if event["type"] != "fix":
                return event
            # Asked again after a pause: the newer answer replaces the older one.
            fixes[event["at"], event["heard"]] = event
        raise RuntimeError("the engine ended")

    def stop(self):
        if self.proc and self.proc.poll() is None:
            self.proc.stdin.close()
            try:
                self.proc.wait(5)
            except subprocess.TimeoutExpired:
                self.proc.kill()


def describe(fix: dict) -> str:
    verdict = "ACCEPTED" if fix["accepted"] else "kept"
    line = f"{fix['heard']} -> {fix['written']}  {verdict} ({fix['kind']}{', in a pause' if fix['provisional'] else ''})"
    if fix["kind"] == "correction":
        return line + "  from your word list, no model asked"
    line += f"\n    left: {fix['left'] or '(start)'}\n    next: {fix['right'] or '(end)'}"
    if "margin" not in fix:
        return line + "\n    the name's own letters, no model asked"
    gain = fix["written_score"] - fix["heard_score"]
    line += (f"\n    heard {fix['heard_score']:.1f}, written {fix['written_score']:.1f}, "
             f"difference {gain:+.1f}, margin {fix['margin']:.1f}")
    return line


def shown(fixes: dict, everything: bool) -> list[str]:
    return [describe(f) for f in list(fixes.values()) if everything or f["accepted"]]


def summary(fixes: dict) -> str:
    done = sum(f["accepted"] for f in fixes.values())
    return (f"{done} correction(s) made, {len(fixes) - done} candidate(s) kept.")


def save(path, heard: str, text: str, fixes: dict):
    if path:
        lines = [f"HEARD: {heard}", f"FORMATTED: {text}", *shown(fixes, True), summary(fixes)]
        with open(path, "a", encoding="utf-8") as f:
            f.write("\n".join(lines) + "\n\n")


class Session:
    """One dictation: ASR stream + formatter worker thread."""

    def __init__(self, fmt: StreamFormatter, port: int, source: list[str], realtime: bool,
                 words: list[str] = (), boost: float = 4.0, corrector: WordCorrector | None = None):
        self.fmt = fmt
        self.corrector = corrector
        self.wake = threading.Event()
        self.asr = AsrStream(port, source, realtime, on_change=self.wake.set, words=words, boost=boost)
        self.final_text = None
        self.fixes: dict = {}
        self.started = time.monotonic()
        self.view = {"formatted": "", "pending": [], "lag": 0}
        self.lock = threading.Lock()
        self.worker = threading.Thread(target=self._work, daemon=True)

    def start(self):
        self.fmt.reset()
        if self.corrector:
            self.corrector.reset()
        self.asr.start()
        self.worker.start()

    def _work(self):
        from stream_format import asr_words
        fmt, last_words, last_change = self.fmt, None, time.monotonic()
        while True:
            with self.asr.lock:
                text, done = self.asr.state.text, self.asr.state.done
            words = asr_words(text)
            if words != last_words:
                last_words, last_change = words, time.monotonic()
            flush = done or time.monotonic() - last_change > IDLE_FLUSH_S
            stable = len(words) if flush else max(0, len(words) - 1)  # the newest word may still change
            if self.corrector:
                words, stable = self.corrector.apply(words, stable, flush)
            fmt.sync(words)
            progressed = fmt.step(words, stable, flush)
            with self.lock:
                self.view = {"formatted": fmt.text, "pending": words[len(fmt.words):],
                             "lag": len(words) - len(fmt.words)}
            if done and not progressed and len(fmt.words) == len(words):
                final = fmt.finish()
                with self.lock:
                    for i, (heard, listed, d, gain, replaced) in enumerate(self.corrector.log if self.corrector else []):
                        self.fixes[i, heard, listed] = {
                            "kind": "listed", "heard": heard, "written": listed, "left": "", "right": "",
                            "accepted": replaced, "provisional": False}
                    self.final_text = final
                    self.view = {"formatted": final, "pending": [], "lag": 0}
                return
            if not progressed:
                self.wake.wait(0.25)
                self.wake.clear()

    def status(self) -> str:
        s = self.fmt.stats
        with self.lock:
            lag = self.view["lag"]
        asr = "listening" if self.asr.state.running else ("done" if self.final_text is not None else "finishing")
        avg = s.search_s / s.searched if s.searched else 0
        return (f"ASR {asr} · formatter {lag} word(s) behind · plain {s.plain}, searched {s.searched} "
                f"(avg {avg:.1f} s) · rollbacks {s.rollbacks}"
                + (f" · words fixed {sum(r[-1] for r in self.corrector.log)}" if self.corrector else ""))


class EngineSession(Session):
    """A dictation formatted by the C++ engine."""

    def __init__(self, engine: Engine, port: int, source: list[str], realtime: bool,
                 words: list[str] = (), boost: float = 4.0):
        super().__init__(None, port, source, realtime, words, boost)
        self.engine = engine

    def start(self):
        self.asr.start()
        self.worker.start()

    def _work(self):
        last, last_change, paused = "", time.monotonic(), False
        try:
            while True:
                with self.asr.lock:
                    text, done = self.asr.state.text, self.asr.state.done
                if done:
                    break
                if text != last:
                    last, last_change, paused = text, time.monotonic(), False
                    self._update("+", text)
                elif text and not paused and time.monotonic() - last_change > IDLE_FLUSH_S:
                    paused = True
                    self._update("=", text)
                else:
                    self.wake.wait(0.25)
                    self.wake.clear()
            final = self._update(".", text)
        except (RuntimeError, OSError, ValueError) as e:
            self.asr.state.error = f"engine: {e}"
            final = self.view["formatted"]
        with self.lock:
            self.final_text = final

    def _update(self, mark: str, text: str) -> str:
        fixes = dict(self.fixes)
        reply = self.engine.send(mark, text, fixes)
        pending = reply.get("pending", "").split()
        with self.lock:
            self.fixes = fixes
            self.view = {"formatted": reply["formatted"], "pending": pending, "lag": len(pending)}
        return reply["formatted"]

    def status(self) -> str:
        with self.lock:
            lag, done = self.view["lag"], sum(f["accepted"] for f in self.fixes.values())
        asr = "listening" if self.asr.state.running else ("done" if self.final_text is not None else "finishing")
        return f"ASR {asr} · engine {lag} word(s) behind · words fixed {done}"


def new_session(args, fmt, corrector, engine, source):
    if engine:
        return EngineSession(engine, args.port, source, True, args.word_list, args.boost)
    return Session(fmt, args.port, source, True, args.word_list, args.boost, corrector)


def run_text(args, engine):
    lines = [args.text] if args.text else (line.strip() for line in sys.stdin)
    if not args.text:
        print("Type a line and press Enter; Ctrl+D ends.", file=sys.stderr)
    for text in lines:
        if not text:
            continue
        fixes: dict = {}
        words = text.split()
        for n in range(1, len(words) + 1):  # one word at a time, as dictation does
            engine.send("+", " ".join(words[:n]), fixes)
        final = engine.send(".", text, fixes)["formatted"]
        print("HEARD    :", text)
        print("FORMATTED:", final)
        print(*shown(fixes, args.all), summary(fixes), sep="\n")
        save(args.save, text, final, fixes)


def build(args):
    from custom_words import WordCorrector, name_list
    from gap_search import GapSearch
    from lm import LIVE_MODEL_DIR, MODELS, LM, STYLE_PREAMBLE, SYSTEM_PROMPT
    from stream_format import StreamFormatter

    if args.system == "":
        args.system = SYSTEM_PROMPT
    model = args.model or (MODELS / "SmolLM2-135M-Instruct" if args.system is not None else LIVE_MODEL_DIR)
    preamble, system = STYLE_PREAMBLE if args.preamble else "", args.system
    if args.word_list:
        # Without this, unusual names surprise the small models so much that
        # they put line breaks in front of them.
        if system is not None:
            system = f"{system} {name_list(args.word_list)}"
        else:
            preamble = name_list(args.word_list) + "\n\n" + preamble
    lm = LM(model, threads=args.threads, preamble=preamble, system=system)
    fmt = StreamFormatter(GapSearch(lm), lookahead=args.lookahead, tau=args.tau,
                          depth=args.depth, beam=args.beam, rescore=args.rescore)
    corrector = None
    if args.word_list:
        fmt.gs.keep_case = {part for w in args.word_list for part in w.split()}
        if args.word_check:
            try:
                corrector = WordCorrector(lm, args.word_list, margin=args.word_margin)
            except RuntimeError as e:
                print(f"Word check off: {e}", file=sys.stderr)
    return fmt, corrector


def run_headless(args, server_msg, fmt, corrector, engine):
    print(server_msg, file=sys.stderr)
    source = file_command(args.wav) if args.wav else mic_command()
    s = new_session(args, fmt, corrector, engine, source)
    s.start()
    last, max_lag, asr_done_at = 0.0, 0, None
    try:
        while s.final_text is None:
            time.sleep(0.2)
            max_lag = max(max_lag, s.view["lag"])
            if asr_done_at is None and s.asr.state.done:
                asr_done_at = time.monotonic()
            if s.asr.state.error and not getattr(s, "_reported", False):
                s._reported = True
                print("ASR error:", s.asr.state.error, file=sys.stderr)
            if args.verbose and time.monotonic() - last > 2:
                last = time.monotonic()
                with s.lock:
                    v = dict(s.view)
                print(f"[{time.monotonic() - s.started:5.1f}s] {s.status()}\n   …{v['formatted'][-70:]} | {' '.join(v['pending'])}", flush=True)
    except KeyboardInterrupt:
        s.asr.stop()
        while s.final_text is None:
            time.sleep(0.2)
    total = time.monotonic() - s.started
    print("\nNEMOTRON:", s.asr.state.text)
    print("FORMATTED:", s.final_text)
    print(*shown(s.fixes, args.all), summary(s.fixes), sep="\n")
    save(args.save, s.asr.state.text, s.final_text, s.fixes)
    print(f"\n{s.status()}\nsession {total:.1f} s · formatter at most {max_lag} words behind · "
          f"finished {time.monotonic() - (asr_done_at or time.monotonic()):.1f} s after Nemotron")


def copy_text(root, text: str) -> bool:
    """Put text on the clipboard. wl-copy / xclip keep it after the window
    closes; Tk's own clipboard is the fallback and does not."""
    for cmd in (["wl-copy"], ["xclip", "-selection", "clipboard"]):
        if shutil.which(cmd[0]):
            try:
                subprocess.run(cmd, input=text.encode(), stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, timeout=2, check=True)
                return True
            except (OSError, subprocess.SubprocessError):
                pass
    try:
        root.clipboard_clear()
        root.clipboard_append(text)
        return True
    except Exception:
        return False


def run_window(args, server_msg, fmt, corrector, engine):
    import tkinter as tk
    from tkinter import font as tkfont

    root = tk.Tk()
    root.title("Sayline · live formatting")
    root.geometry("980x860")
    base = tkfont.nametofont("TkDefaultFont").actual()["family"]
    body = (base, 13)

    def panel(title):
        tk.Label(root, text=title, anchor="w", font=(base, 11, "bold")).pack(fill="x", padx=12, pady=(10, 2))
        t = tk.Text(root, wrap="word", height=8, font=body, relief="flat", padx=10, pady=8,
                    background="#fbfbfb", highlightthickness=1, highlightbackground="#ddd")
        t.pack(fill="both", expand=True, padx=12)
        t.tag_configure("grey", foreground="#999")
        t.configure(state="disabled")
        return t

    asr_box = panel("Nemotron (its own punctuation)")
    fmt_box = panel("Language model (Nemotron's words, punctuation removed and decided again)")
    fix_box = panel("Corrections (what the model was given)")
    bar = tk.Frame(root)
    bar.pack(fill="x", padx=12, pady=10)
    button = tk.Button(bar, text="Start", width=10)
    button.pack(side="left")
    status = tk.Label(bar, text=server_msg, anchor="w", fg="#555")
    status.pack(side="left", fill="x", expand=True, padx=12)

    state = {"session": None, "note": "", "fixes": None}

    def show(box, solid, grey):
        box.configure(state="normal")
        box.delete("1.0", "end")
        box.insert("end", solid)
        if grey:
            box.insert("end", (" " if solid else "") + grey, "grey")
        box.see("end")
        box.configure(state="disabled")

    def toggle():
        s = state["session"]
        if s is None or s.final_text is not None:
            source = file_command(args.wav) if args.wav else mic_command()
            s = state["session"] = new_session(args, fmt, corrector, engine, source)
            state["note"] = ""
            s.start()
            button.configure(text="Stop")
        else:
            s.asr.stop()
            button.configure(text="Finishing…", state="disabled")

    button.configure(command=toggle)

    def tick():
        s = state["session"]
        if s is not None:
            with s.asr.lock:
                committed, preview = s.asr.state.committed, s.asr.state.preview
            with s.lock:
                v = dict(s.view)
                lines = "\n".join(shown(s.fixes, args.all))
            if lines != state["fixes"]:
                state["fixes"] = lines
                show(fix_box, lines, "")
            show(asr_box, committed, preview)
            show(fmt_box, v["formatted"], " ".join(v["pending"]))
            status.configure(text=state["note"] + (s.asr.state.error or s.status()))
            if s.final_text is not None and button.cget("text") != "Start":
                button.configure(text="Start", state="normal")
                save(args.save, committed, s.final_text, s.fixes)
                if s.final_text.strip():
                    state["note"] = "Copied · " if copy_text(root, s.final_text) else "Could not copy · "
                if args.exit_when_done:
                    print(*shown(s.fixes, args.all), summary(s.fixes), sep="\n")
                    print("NEMOTRON :", committed)
                    print("FORMATTED:", s.final_text)
                    root.after(500, root.destroy)
        root.after(150, tick)

    tick()
    if args.wav and args.exit_when_done:
        root.after(300, toggle)
    root.mainloop()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--wav", help="audio file to play instead of the microphone (any format ffmpeg reads)")
    ap.add_argument("--headless", action="store_true", help="no window; print progress and the result")
    ap.add_argument("--verbose", action="store_true", help="headless: print progress every 2 s")
    ap.add_argument("--exit-when-done", action="store_true", help=argparse.SUPPRESS)
    ap.add_argument("--model", default=None,
                    help="use the Python engine with this model: path or name under models/ (its default is SmolLM2-135M, the fastest, or "
                         "SmolLM2-135M-Instruct with --system; Qwen2.5-0.5B is a little slower)")
    ap.add_argument("--text", nargs="?", const="", default=None,
                    help="format this text instead of speech; without a value, every typed line")
    ap.add_argument("--all", action="store_true", help="also show candidates that were considered and kept")
    ap.add_argument("--save", metavar="FILE", help="append the transcript, the text and the corrections to FILE")
    ap.add_argument("--system", nargs="?", const="", default=None, metavar="TEXT",
                    help="use the Python engine and put a system prompt first; the dictated text is the user message the "
                         "model continues (no assistant reply). Without TEXT: lm.SYSTEM_PROMPT")
    ap.add_argument("--threads", type=int, default=None,
                    help="CPU threads of the formatter (default 2, or 6 for the Python engine)")
    ap.add_argument("--port", type=int, default=18090, help="nemo-speech port (Sayline uses 18080)")
    ap.add_argument("--asr-model", default="nemotron-en")
    ap.add_argument("--words", default=str(Path(__file__).resolve().parent / "words.txt"), metavar="FILE",
                    help="names and terms to get right, one per line (default words.txt)")
    ap.add_argument("--boost", type=float, default=4.0,
                    help="how strongly Nemotron favours the listed words, 0 to 5. No effect yet: the published "
                         "nemotron-en lacks the tokenizer this needs (NeMo-Speech.cpp issue 120)")
    ap.add_argument("--no-word-check", dest="word_check", action="store_false",
                    help="do not correct listed words with the sound and language-model check")
    ap.add_argument("--word-margin", type=float, default=3.0,
                    help="nats by which a listed word must beat the heard one; lower corrects more")
    ap.add_argument("--preamble", action="store_true")
    ap.add_argument("--tau", type=float, default=0.5, help="accept a plain word when it beats punctuation by this many nats")
    ap.add_argument("--lookahead", type=int, default=4, help="words of right context for a search")
    ap.add_argument("--depth", type=int, default=2)
    ap.add_argument("--beam", type=int, default=16)
    ap.add_argument("--rescore", type=int, default=8)
    args = ap.parse_args()
    args.word_list = load_words(args.words)
    python_engine = args.model is not None or args.system is not None
    args.threads = args.threads or (6 if python_engine else 2)

    if args.text is not None:
        if python_engine:
            ap.error("--text works with the C++ engine only")
        engine = Engine(args.words, args.all, args.threads)
        try:
            run_text(args, engine)
        except KeyboardInterrupt:
            pass
        finally:
            engine.stop()
        return

    load_asr()
    server = AsrServer(args.port, args.asr_model)
    t = time.monotonic()
    result: dict = {}

    def prepare():
        if python_engine:
            result["built"] = (*build(args), None)
        else:
            result["built"] = (None, None, Engine(args.words, args.all, args.threads))

    loader = threading.Thread(target=prepare)
    loader.start()  # load the language model while the ASR server starts
    try:
        msg = server.start()
        loader.join()
        if "built" not in result:
            sys.exit(1)
        msg += f" · models ready in {time.monotonic() - t:.0f} s"
        (run_headless if args.headless else run_window)(args, msg, *result["built"])
    except KeyboardInterrupt:
        pass
    finally:
        server.stop()
        if result.get("built") and result["built"][2]:
            result["built"][2].stop()


if __name__ == "__main__":
    main()
