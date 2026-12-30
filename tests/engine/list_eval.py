#!/usr/bin/env python3
"""Lists and paragraphs of sayline-format on the dictations in eval/lists_*.txt.

    list_eval.py SAYLINE_FORMAT MODEL.gguf eval/lists_held.txt [options for sayline-format]

Same format as punct_eval.py. A blank line after a list item "leaves" the list; a
sentence end inside an item with no line break "stays" in it. SHOW=1 prints misses."""
import os, re, subprocess, sys
from punct_eval import spoken


def parse(text):
    """Per word: the line breaks before it, a sentence end before it, a list marker."""
    words, breaks, ends, marks, pending, end = [], [], [], [], 0, False
    for piece in re.split(r"(\\n|\s+)", text):
        if piece == "\\n":
            pending += 1
        if not piece.strip() or piece == "\\n":
            continue
        number = re.match(r"^\d+\.$", piece)
        if number:
            marks.append(len(words))
            continue
        bare = piece.strip("\"'“”‘’()[].,!?;:…")
        if not bare:
            continue
        words.append(bare.lower())
        breaks.append(pending)
        ends.append(end)
        pending, end = 0, piece.rstrip("\"'”’)]").endswith((".", "!", "?"))
    return words, breaks, ends, set(marks)


def events(breaks, ends, marks):
    """Positions that leave a list, and sentence ends that stay inside an item."""
    leave, stay, inside = set(), set(), False
    for i in range(len(breaks)):
        if i in marks:
            inside = True
        elif inside and breaks[i] >= 2:
            leave.add(i)
            inside = False
        elif inside and ends[i] and not breaks[i]:
            stay.add(i)
    return leave, stay


def main():
    tool, model, path = sys.argv[1:4]
    gold = [line for line in open(path, encoding="utf-8").read().splitlines() if line.strip()]
    run = subprocess.run([tool, model, *sys.argv[4:]], input="".join(spoken(g) + "\n" for g in gold),
                         capture_output=True, text=True, check=True)
    total = {k: [0, 0, 0] for k in ("leave", "stay", "start", "markers")}  # right, produced, expected
    for g, o in zip(gold, run.stdout.splitlines()):
        gw, gb, ge, gm = parse(g)
        # A spoken list number is a word again where it became no marker.
        ow, ob, oe, om = parse(o)
        numbers = "one two three four five six seven eight nine ten".split()
        for i in sorted(gm):
            if i not in om and i < len(ow) and ow[i] in numbers:
                del ow[i], ob[i], oe[i]
                om = {m - (m > i) for m in om}
        for i in sorted(om):
            if i not in gm and i < len(gw) and gw[i] in numbers:
                del gw[i], gb[i], ge[i]
                gm = {m - (m > i) for m in gm}
        if len(gw) != len(ow):
            print("words differ:", g, "|", o, file=sys.stderr)
            continue
        gl, gs = events(gb, ge, gm)
        ol, os_ = events(ob, oe, om)
        first = lambda m: {min(m)} if m else set()
        # A leave that was written as a sentence end counts against "stay".
        os_ &= gs | gl
        for k, want, made in (("leave", gl, ol), ("stay", gs, os_), ("start", first(gm), first(om)), ("markers", gm, om)):
            total[k][0] += len(want & made)
            total[k][1] += len(made)
            total[k][2] += len(want)
        if os.environ.get("SHOW") and (gl != ol or gm != om or not gs <= os_):
            print("want", g, "\n got", o)
    for k, (right, made, want) in total.items():
        p, r = right / made if made else 1, right / want if want else 1
        print(f"{k:8} precision {p:.3f} ({right}/{made})  recall {r:.3f} ({right}/{want})")
    seconds = sum(float(x[:-2]) for x in run.stderr.splitlines() if x.endswith(" s"))
    print(f"{len(gold)} dictations, {seconds:.1f} s in the formatter")


if __name__ == "__main__":
    main()
