"""Rank the punctuation between some text and the words that follow it.

    uv run python cli.py                         interactive
    uv run python cli.py "He said" "I'm late"    one search, then exit
    uv run python cli.py --attn custom           run attention through hacks.py
    uv run python cli.py --preamble              tell the model the text is edited prose
    uv run python cli.py --depth 2 --beam 16 --rescore 8    faster, slightly less thorough

The text you type before | stays in a key-value cache between queries, so
while dictating only the newly added words are run through the model.

In the interactive prompt:

    He said | I'm late             search every punctuation gap (spaces around | are ignored)
    :try He said | , I'm | . I'm   score your own continuations, exactly as written
                                   (text after "| " is used as is, so "|  I'm" means " I'm")
    :depth 3   :beam 32   :margin 10   :rescore 16   :top 15   (search settings)
    :tokens                        show per-token log-probs (toggle)
    :help   :quit
"""

from __future__ import annotations

import argparse
import math
import sys
import time

from gap_search import GapSearch, Result
from lm import LM, MODEL_DIR, STYLE_PREAMBLE

SETTINGS = {"depth": 3, "beam": 32, "margin": 10.0, "rescore": 16, "top": 15}


def visible(s: str) -> str:
    return s.replace("\n", "⏎").replace("\t", "⇥")


def timing_text(t: dict) -> str:
    if "search" not in t:
        return f"{t['total']:.1f} s"
    return (f"{t['total']:.1f} s = context {t['context']:.1f} ({t['context_tokens']} new tokens) "
            f"+ search {t['search']:.1f} + rescore {t['rescore']:.1f}")


def show(prefix: str, results: list[Result], top: int, tokens: bool, timing: str, gap_col: bool = True) -> None:
    if not results:
        print("  no candidates")
        return
    best = results[0].logprob
    z = sum(math.exp(r.logprob - best) for r in results)
    tail = prefix[-30:] if len(prefix) <= 30 else "…" + prefix[-29:]
    print(f"\n  {'#':>2}  {'log P':>7}  {'Δ best':>7}  {'share':>6}  " + ("gap      " if gap_col else "") + "text")
    for n, r in enumerate(results[:top], 1):
        share = math.exp(r.logprob - best) / z
        gap = f"{visible(repr(r.gap)):<9}" if gap_col else ""
        print(f"  {n:>2}  {r.logprob:7.2f}  {r.logprob - best:7.2f}  {share:6.1%}  {gap}{visible(tail + r.gap + r.words)}")
        if tokens:
            print("      " + "  ".join(f"{visible(repr(t))}:{lp:.2f}" for t, lp in r.tokens))
    more = f", {len(results) - top} more not shown" if len(results) > top else ""
    print(f"\n  log P is in nats, given the text before. share = softmax over all {len(results)} scored{more}.\n  time: {timing}\n")


def split_pipes(line: str) -> list[str]:
    """Split on '|', dropping at most one space on each side of every pipe."""
    parts = line.split("|")
    out = []
    for i, p in enumerate(parts):
        if i > 0 and p.startswith(" "):
            p = p[1:]
        if i < len(parts) - 1 and p.endswith(" "):
            p = p[:-1]
        out.append(p)
    return out


def run(gs: GapSearch, line: str, state: dict) -> None:
    if line.startswith(":try "):
        parts = split_pipes(line[5:].lstrip())
        if len(parts) < 2:
            print("  usage: :try He said | , I'm | . I'm")
            return
        prefix, options = parts[0], [p for p in parts[1:] if p]
        results = gs.score_options(prefix, options)
        show(prefix, results, len(options), state["tokens"], timing_text(gs.timing), gap_col=False)
        return
    if "|" not in line:
        print("  type: text before | words after    e.g.  He said | I'm late")
        return
    prefix, words = line.split("|", 1)
    if not words.strip():
        print("  give at least one word after |")
        return
    results = gs.search(
        prefix.strip(), words.strip(),
        max_gap_tokens=SETTINGS["depth"], beam=SETTINGS["beam"],
        margin=SETTINGS["margin"], rescore=SETTINGS["rescore"],
    )
    show(prefix.strip(), results, SETTINGS["top"], state["tokens"], timing_text(gs.timing))


def command(line: str, state: dict) -> bool:
    """Handle a :setting command. Returns False to quit."""
    name, _, value = line[1:].partition(" ")
    if name in ("q", "quit", "exit"):
        return False
    if name == "help":
        print(__doc__)
    elif name == "tokens":
        state["tokens"] = not state["tokens"]
        print(f"  per-token log-probs {'on' if state['tokens'] else 'off'}")
    elif name in SETTINGS and value:
        try:
            SETTINGS[name] = type(SETTINGS[name])(value)
            print(f"  {name} = {SETTINGS[name]}")
        except ValueError:
            print(f"  {name} needs a number")
    elif name in SETTINGS:
        print(f"  {name} = {SETTINGS[name]}")
    else:
        print("  unknown command, try :help")
    return True


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("prefix", nargs="?", help="text before the gap")
    ap.add_argument("words", nargs="?", help="words after the gap")
    ap.add_argument("--model", default=str(MODEL_DIR), help="path or name under models/")
    ap.add_argument("--attn", default="sdpa", choices=["sdpa", "eager", "custom"],
                    help="custom runs attention through hacks.py (slower)")
    ap.add_argument("--threads", type=int, default=None, help="torch CPU threads")
    ap.add_argument("--tokens", action="store_true", help="show per-token log-probs")
    ap.add_argument("--preamble", action="store_true",
                    help="put a short 'carefully edited text' preamble before your text (cached, no extra cost)")
    ap.add_argument("--any-punct", action="store_true",
                    help="allow punctuation from every script (CJK full-width ， 。 ...), not just Latin")
    for k, v in SETTINGS.items():
        ap.add_argument(f"--{k}", type=type(v), default=v)
    args = ap.parse_args()
    for k in SETTINGS:
        SETTINGS[k] = getattr(args, k)
    state = {"tokens": args.tokens}

    t = time.perf_counter()
    print(f"loading {args.model} (attention: {args.attn}) ...", file=sys.stderr)
    gs = GapSearch(LM(args.model, attn=args.attn, threads=args.threads,
                    preamble=STYLE_PREAMBLE if args.preamble else ""), any_script=args.any_punct)
    print(f"ready in {time.perf_counter() - t:.1f} s, {len(gs.vocab)} punctuation/space tokens", file=sys.stderr)

    if args.prefix is not None:
        run(gs, f"{args.prefix} | {args.words or ''}", state)
        return

    try:
        import readline  # noqa: F401  (arrow keys and history)
    except ImportError:
        pass
    print("type  He said | I'm late   (:help for more)")
    while True:
        try:
            line = input("> ").strip()
        except (EOFError, KeyboardInterrupt):
            print()
            break
        if not line:
            continue
        if line.startswith(":") and not line.startswith(":try "):
            if not command(line, state):
                break
            continue
        run(gs, line, state)


if __name__ == "__main__":
    main()
