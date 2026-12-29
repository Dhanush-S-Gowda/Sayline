"""Benchmark the gap search on labelled examples.

    uv run python bench.py                 all cases
    uv run python bench.py --only bullets  one category
    uv run python bench.py -v              print the top 3 for every case

Each case is (prefix, words as dictated, accepted continuations). A continuation
is everything after the prefix: the gap plus the words, with their casing.

For every miss the expected answer is also scored exactly, which tells the two
kinds of failure apart:
    search miss   the expected answer scores higher than what was returned,
                  so the search never reached it
    model miss    the model really prefers something else
"""

from __future__ import annotations

import argparse
import time
from collections import defaultdict

from gap_search import GapSearch
from lm import LM, MODEL_DIR, STYLE_PREAMBLE, SYSTEM_PROMPT

CASES: list[tuple[str, str, str, list[str]]] = [
    # category, prefix, words, accepted continuations
    ("none", "I want to", "go home", [" go home"]),
    ("none", "She opened the", "door slowly", [" door slowly"]),
    ("none", "The meeting is scheduled for", "Monday morning", [" Monday morning"]),
    ("none", "He told me", "that he was tired", [" that he was tired"]),
    ("none", "It costs five", "dollars a month", [" dollars a month"]),

    ("comma", "However", "we decided to stay", [", we decided to stay"]),
    ("comma", "After the meeting ended", "we went out for dinner", [", we went out for dinner"]),
    ("comma", "If it rains tomorrow", "we will cancel the trip", [", we will cancel the trip"]),
    ("comma", "I bought apples, oranges", "and bananas", [", and bananas", " and bananas"]),
    ("comma", "John", "can you send me the report", [", can you send me the report"]),
    ("comma", "My brother, who lives in Paris", "is visiting next week", [", is visiting next week"]),

    ("period", "I finished the report", "it is on your desk", [". It is on your desk", "; it is on your desk"]),
    ("period", "The store was closed", "we went home instead", [". We went home instead", ", so we went home instead"]),
    ("period", "Mr", "Smith arrived late", [". Smith arrived late"]),
    ("period", "We left at noon", "the traffic was terrible", [". The traffic was terrible"]),

    ("question", "Are you coming to the party", "let me know by Friday", ["? Let me know by Friday"]),
    ("question", "What time is it", "I need to leave soon", ["? I need to leave soon"]),
    ("question", "Can you help me with this", "thanks", ["? Thanks", "? Thanks!"]),

    ("exclaim", "Watch out", "there is a car coming", ["! There is a car coming"]),
    ("exclaim", "Congratulations on the new job", "you deserve it", ["! You deserve it"]),

    ("quotes", "He said", "I'm late", [', "I\'m late', ', “I\'m late']),
    ("quotes", "Where are you going", "she asked", ['?" she asked', "?” she asked"]),
    ("quotes", "She whispered", "don't move", [', "Don\'t move', ', “Don\'t move']),

    # Direct speech that starts the sentence. The opening quote is one gap (the
    # words' right context gives the speech away), the closing ,"/?"/!" another.
    ("speech", "", "I'm late,\" he said", ['"I\'m late," he said', "“I'm late,\" he said"]),
    ("speech", "", "Where are you going?\" she asked", ['"Where are you going?" she asked']),
    ("speech", "He left the room.", "Wait for me!\" she cried", [' "Wait for me!" she cried', '\n\n"Wait for me!" she cried', '\n"Wait for me!" she cried']),
    ("speech", "The phone rang.", "Hello? Who is this?\" I asked", [' "Hello? Who is this?" I asked', '\n\n"Hello? Who is this?" I asked', '\n"Hello? Who is this?" I asked']),
    ("speech", "\"I'm late", "he said", [',\" he said']),
    ("speech", "\"Where are you going", "she asked", ['?" she asked']),
    ("speech", "\"Stop", "he shouted", ['!" he shouted', ',\" he shouted']),
    ("speech", "\"We should leave now", "said Maria", [',\" said Maria']),
    ("speech", "\"I'm late,\" he said", "I have to go.\"", ['. "I have to go."', ', "I have to go."']),
    ("speech", "\"Okay,\" she said.", "Let's go.\"", [' "Let\'s go."', '\n\n"Let\'s go."', '\n"Let\'s go."']),

    ("colon/dash", "You will need three things", "flour, sugar and eggs", [": flour, sugar and eggs"]),
    ("colon/dash", "There is only one thing left to do", "run", [": run", " — run", "—run", ": Run"]),
    ("colon/dash", "I was going to tell him", "but then I forgot", [", but then I forgot", "... but then I forgot", " — but then I forgot", " but then I forgot"]),
    ("colon/dash", "The results (shown in table two", "were surprising", [") were surprising"]),
    ("colon/dash", "The time was 5", "30 pm", [":30 pm"]),
    ("colon/dash", "I like it", "it is simple and fast", [": it is simple and fast", "; it is simple and fast", ". It is simple and fast", " — it is simple and fast"]),

    ("newline", "Dear Sarah", "thank you for your letter", [",\n\nThank you for your letter", ",\nThank you for your letter"]),
    ("newline", "Hi team", "please find the agenda below", [",\n\nPlease find the agenda below", ",\nPlease find the agenda below"]),
    ("newline", "See you on Monday.\n\nBest regards", "Alex", [",\nAlex", ",\n\nAlex"]),
    ("newline", "Subject: Meeting tomorrow", "hi everyone", ["\n\nHi everyone", "\nHi everyone"]),
    ("newline", "That was the end of the first part.", "Chapter two", ["\n\nChapter two", "\nChapter two"]),
    ("newline", "Thanks for the update", "I will review it today", [". I will review it today", "! I will review it today"]),

    ("bullets", "Things to buy:\n- milk", "eggs", ["\n- eggs"]),
    ("bullets", "Agenda:\n* budget review", "hiring plan", ["\n* hiring plan"]),
    ("bullets", "Key points:\n• Revenue grew by ten percent", "costs went down", ["\n• Costs went down", "\n• costs went down"]),
    ("bullets", "Things to buy:\n- milk\n- eggs", "and that is all", ["\n\nAnd that is all", "\nAnd that is all"]),
    ("bullets", "Things to buy:", "milk", ["\n- milk", "\n\n- milk", "\n* milk", "\n• milk", "\nmilk", "\nMilk", "\n- Milk", "\n\n- Milk"]),
    ("bullets", "Steps:\n1. Open the app\n2. Sign in", "go to settings", ["\n3. Go to settings"]),

    # spoken number words: a list number at the start of a line, the word itself elsewhere
    ("numbers", "Three rules:\n1. Be on time.", "two no excuses", ["\n2. No excuses"]),
    ("numbers", "He mentioned three things:\n\n1. Everyone has to be punctual.", "two no more excuses",
     ["\n2. No more excuses", "\n\n2. No more excuses"]),
    ("numbers", "The steps are simple:\n\n1. Open the app.\n\n2. Sign in.", "three go to settings",
     ["\n\n3. Go to settings", "\n3. Go to settings"]),
    ("numbers", "Can I ask you", "one question", [" one question"]),
    ("numbers", "Two rules:\n1. Be on time.\n2. No excuses.", "and three be kind", ["\n3. Be kind"]),
    ("numbers", "The meeting starts at", "two o'clock", [" two o'clock"]),
    ("numbers", "The plan for tomorrow is simple.", "first we fix the login bug",
     [" First, we fix the login bug", " First we fix the login bug"]),
]


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--model", default=str(MODEL_DIR), help="path or name under models/")
    ap.add_argument("--only", help="run one category")
    ap.add_argument("--depth", type=int, default=3)
    ap.add_argument("--beam", type=int, default=32)
    ap.add_argument("--margin", type=float, default=10.0)
    ap.add_argument("--rescore", type=int, default=16)
    ap.add_argument("--preamble", action="store_true", help="use lm.STYLE_PREAMBLE")
    ap.add_argument("--system", nargs="?", const=SYSTEM_PROMPT, default=None, metavar="TEXT",
                    help="system prompt first, text as the user message (default text: lm.SYSTEM_PROMPT)")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()

    gs = GapSearch(LM(args.model, preamble=STYLE_PREAMBLE if args.preamble else "", system=args.system))
    cases = [c for c in CASES if not args.only or c[0] == args.only]
    by_cat = defaultdict(list)
    misses = []
    timings = []
    t_all = time.perf_counter()

    for cat, prefix, words, accepted in cases:
        t = time.perf_counter()
        results = gs.search(prefix, words, max_gap_tokens=args.depth, beam=args.beam,
                            margin=args.margin, rescore=args.rescore)
        secs = time.perf_counter() - t
        timings.append(gs.timing)
        texts = [r.gap + r.words for r in results]
        rank = next((i + 1 for i, s in enumerate(texts) if s in accepted), None)
        by_cat[cat].append((rank, secs))
        mark = "ok " if rank == 1 else (f"#{rank} " if rank else "-- ")
        print(f"{mark:4} {cat:10} {secs:4.1f}s  {prefix!r} | {words!r}  →  {texts[0]!r}")
        if args.verbose:
            for r in results[:3]:
                print(f"           {r.logprob:7.2f}  {(r.gap + r.words)!r}")
        if rank != 1:
            best = gs.score_options(prefix.rstrip(), accepted)[0]
            kind = "search miss" if best.logprob > results[0].logprob else "model miss"
            misses.append((cat, prefix, words, texts[0], results[0].logprob, best, rank, kind))

    print(f"\n{'category':12} {'n':>3} {'top-1':>6} {'top-3':>6} {'found':>6}  {'avg s':>5}")
    tot = []
    for cat, rows in by_cat.items():
        tot += rows
        n = len(rows)
        print(f"{cat:12} {n:3} {sum(r == 1 for r, _ in rows) / n:6.0%} "
              f"{sum(bool(r) and r <= 3 for r, _ in rows) / n:6.0%} {sum(bool(r) for r, _ in rows) / n:6.0%}  "
              f"{sum(s for _, s in rows) / n:5.1f}")
    n = len(tot)
    print(f"{'all':12} {n:3} {sum(r == 1 for r, _ in tot) / n:6.0%} "
          f"{sum(bool(r) and r <= 3 for r, _ in tot) / n:6.0%} {sum(bool(r) for r, _ in tot) / n:6.0%}  "
          f"{sum(s for _, s in tot) / n:5.1f}")
    print(f"(found = expected answer anywhere in the {args.rescore} rescored; total {time.perf_counter() - t_all:.0f} s)")
    avg = {k: sum(t[k] for t in timings) / len(timings) for k in ("context", "search", "rescore", "total")}
    srt = sorted(t["total"] for t in timings)
    print(f"time per prediction: mean {avg['total']:.2f} s (context {avg['context']:.2f} + search {avg['search']:.2f} "
          f"+ rescore {avg['rescore']:.2f}), median {srt[len(srt) // 2]:.2f} s, max {srt[-1]:.2f} s")

    if misses:
        print("\nMisses (expected answer scored exactly):")
        for cat, prefix, words, got, got_lp, best, rank, kind in misses:
            print(f"  [{cat}] {prefix!r} | {words!r}")
            print(f"      got      {got_lp:7.2f}  {got!r}")
            print(f"      expected {best.logprob:7.2f}  {(best.gap + best.words)!r}   rank {rank or '-'}  → {kind}")


if __name__ == "__main__":
    main()
