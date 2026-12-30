#!/usr/bin/env python3
"""Punctuation precision and recall of sayline-format on the sentences in eval/.

    punct_eval.py SAYLINE_FORMAT MODEL.gguf eval/held.txt [options for sayline-format]

A line holds one dictation as it should come out; "\\n" is a line break. The
punctuation is removed, list markers become spoken numbers, and what comes back
is compared word boundary by word boundary. Needs no packages."""
import os, re, subprocess, sys, time

NUMBERS = "one two three four five six seven eight nine ten".split()
KINDS = ("ends", "commas", "questions", "markers")


def parse(text):
    """Words in lower case, the kinds of mark after each and the list markers."""
    words, marks, markers = [], {k: set() for k in KINDS}, set()
    for token in text.replace("\\n", "\n").split():
        number = re.match(r"^(\d+)\.(.*)$", token)
        if number and int(number[1]) <= 10:
            markers.add(len(words))
            words.append(NUMBERS[int(number[1]) - 1])
            token = number[2]
            if not token:
                continue
        core = token.strip("\"'“”‘’()[]")
        bare = core.rstrip(".,!?;:…")
        tail = core[len(bare):]
        if bare:
            words.append(bare.lower())
        if words:
            if any(c in tail for c in ".!?…"):
                marks["ends"].add(len(words) - 1)
            if "?" in tail:
                marks["questions"].add(len(words) - 1)
            if "," in tail:
                marks["commas"].add(len(words) - 1)
    marks["markers"] = markers
    return words, marks


def spoken(gold):
    """What the recogniser would hear, after transcriptWords has had it."""
    out, start = [], True
    for token in gold.replace("\\n", "\n").split():
        number = re.match(r"^(\d+)\.$", token)
        if number:
            out.append(NUMBERS[int(number[1]) - 1])
            start = True
            continue
        word = token.rstrip(".,!?;:…")
        if start and not re.match(r"^I\b", word) and not word[1:2].isupper():
            word = word[0].lower() + word[1:]
        out.append(word)
        start = token.endswith((".", "!", "?"))
    return " ".join(out)


def main():
    tool, model, path = sys.argv[1:4]
    gold = [line for line in open(path, encoding="utf-8").read().splitlines() if line.strip()]
    began = time.time()
    run = subprocess.run([tool, model, *sys.argv[4:]], input="".join(spoken(g) + "\n" for g in gold),
                         capture_output=True, text=True, check=True)
    seconds = sum(float(x[:-2]) for x in run.stderr.splitlines() if x.endswith(" s"))
    out = run.stdout.splitlines()
    total = {k: [0, 0, 0] for k in KINDS}  # right, produced, expected
    for g, o in zip(gold, out):
        gw, gm = parse(g)
        ow, om = parse(o)
        # A list number that came out as a marker reads as the number again.
        if gw != ow:
            print("words differ:", g, "|", o, file=sys.stderr)
            continue
        for k in KINDS:
            total[k][0] += len(gm[k] & om[k])
            total[k][1] += len(om[k])
            total[k][2] += len(gm[k])
        if os.environ.get("SHOW") and any(gm[k] != om[k] for k in KINDS):
            print("want", g, "\n got", o)
    for k in KINDS:
        right, made, want = total[k]
        p, r = right / made if made else 1, right / want if want else 1
        print(f"{k:10} precision {p:.3f} ({right}/{made})  recall {r:.3f} ({right}/{want})  F1 {2 * p * r / (p + r) if p + r else 0:.3f}")
    print(f"{len(gold)} dictations, {seconds:.1f} s in the formatter, {time.time() - began:.1f} s in all")


if __name__ == "__main__":
    main()
