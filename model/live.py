"""Live screen: Nemotron transcribes, the language model formats.

    uv run python live.py                        microphone, window
    uv run python live.py --wav talk.wav         play a recording at speaking speed
    uv run python live.py --wav talk.wav --headless     print to the terminal
    uv run python live.py --model Qwen2.5-0.5B   another model from models/
    uv run python live.py --system               with a system prompt (lm.SYSTEM_PROMPT),
                                                 on SmolLM2-135M-Instruct unless --model is given
    uv run python live.py --system "Your own instructions."

Names and terms listed in words.txt are corrected: where Nemotron's words sound
like one of them, the language model decides which fits (custom_words.py).

Top panel: Nemotron's own output (grey = still changing).
When you press Stop, the finished text of the bottom panel is copied to the clipboard.
Bottom panel: the same words with Nemotron's punctuation removed and the
language model's punctuation instead (grey = words not formatted yet).
"""

from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

from asr_client import AsrServer, AsrStream, file_command, mic_command
from custom_words import WordCorrector, load_words, name_list
from gap_search import GapSearch
from lm import LIVE_MODEL_DIR, MODELS, LM, STYLE_PREAMBLE, SYSTEM_PROMPT
from stream_format import StreamFormatter, asr_words

IDLE_FLUSH_S = 1.2  # a pause this long: format the remaining words without waiting


class Session:
    """One dictation: ASR stream + formatter worker thread."""

    def __init__(self, fmt: StreamFormatter, port: int, source: list[str], realtime: bool,
                 words: list[str] = (), boost: float = 4.0, corrector: WordCorrector | None = None):
        self.fmt = fmt
        self.corrector = corrector
        self.wake = threading.Event()
        self.asr = AsrStream(port, source, realtime, on_change=self.wake.set, words=words, boost=boost)
        self.final_text = None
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


def build(args):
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


def run_headless(args, server_msg, fmt, corrector):
    print(server_msg, file=sys.stderr)
    source = file_command(args.wav) if args.wav else mic_command()
    s = Session(fmt, args.port, source, True, args.word_list, args.boost, corrector)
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
    if corrector:
        for heard, listed, d, gain, replaced in corrector.log:
            print(f"  {'fixed' if replaced else 'kept '} {heard!r} / {listed!r}  sound {d:.2f}, {gain:+.1f} nats")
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


def run_window(args, server_msg, fmt, corrector):
    import tkinter as tk
    from tkinter import font as tkfont

    root = tk.Tk()
    root.title("Sayline · live formatting")
    root.geometry("980x640")
    base = tkfont.nametofont("TkDefaultFont").actual()["family"]
    body = (base, 13)

    def panel(title):
        tk.Label(root, text=title, anchor="w", font=(base, 11, "bold")).pack(fill="x", padx=12, pady=(10, 2))
        t = tk.Text(root, wrap="word", height=10, font=body, relief="flat", padx=10, pady=8,
                    background="#fbfbfb", highlightthickness=1, highlightbackground="#ddd")
        t.pack(fill="both", expand=True, padx=12)
        t.tag_configure("grey", foreground="#999")
        t.configure(state="disabled")
        return t

    asr_box = panel("Nemotron (its own punctuation)")
    fmt_box = panel("Language model (Nemotron's words, punctuation removed and decided again)")
    bar = tk.Frame(root)
    bar.pack(fill="x", padx=12, pady=10)
    button = tk.Button(bar, text="Start", width=10)
    button.pack(side="left")
    status = tk.Label(bar, text=server_msg, anchor="w", fg="#555")
    status.pack(side="left", fill="x", expand=True, padx=12)

    state = {"session": None, "note": ""}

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
            s = state["session"] = Session(fmt, args.port, source, True, args.word_list, args.boost, corrector)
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
            show(asr_box, committed, preview)
            show(fmt_box, v["formatted"], " ".join(v["pending"]))
            status.configure(text=state["note"] + (s.asr.state.error or s.status()))
            if s.final_text is not None and button.cget("text") != "Start":
                button.configure(text="Start", state="normal")
                if s.final_text.strip():
                    state["note"] = "Copied · " if copy_text(root, s.final_text) else "Could not copy · "
                if args.exit_when_done:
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
                    help="path or name under models/ (default SmolLM2-135M, the fastest, or "
                         "SmolLM2-135M-Instruct with --system; Qwen2.5-0.5B is a little slower)")
    ap.add_argument("--system", nargs="?", const=SYSTEM_PROMPT, default=None, metavar="TEXT",
                    help="put a system prompt first; the dictated text is the user message the "
                         "model continues (no assistant reply). Without TEXT: lm.SYSTEM_PROMPT")
    ap.add_argument("--threads", type=int, default=6,
                    help="torch CPU threads; the rest are left to Nemotron, which must keep up with speech")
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

    server = AsrServer(args.port, args.asr_model)
    t = time.monotonic()
    result: dict = {}
    loader = threading.Thread(target=lambda: result.update(built=build(args)))
    loader.start()  # load the language model while the ASR server starts
    try:
        msg = server.start()
        loader.join()
        msg += f" · models ready in {time.monotonic() - t:.0f} s"
        (run_headless if args.headless else run_window)(args, msg, *result["built"])
    finally:
        server.stop()


if __name__ == "__main__":
    main()
