"""Correct the user's own words (words.txt) where the recogniser misheard them.

It runs on the recogniser's words, before punctuation:

1. Sound: spans of one to three heard words are compared with each listed word
   by pronunciation (espeak-ng). Only close ones go on.
2. Meaning: the language model scores the sentence with the heard words and
   with the listed word. The listed word must win by `margin` nats.

The model only chooses between the two; it never writes text. The list is put
in front of the text it scores, because it cannot know unusual names otherwise.
"""

from __future__ import annotations

import re
import shutil
import subprocess
from functools import lru_cache
from pathlib import Path

VOWELS = set("aeiouæɑɒɔəɛɜɪʊʌɐᵻɚ")
RIGHT = 3      # words after a span to wait for before deciding
LEFT = 30      # words before it that the model sees


def load_words(path: str | Path) -> list[str]:
    p = Path(path)
    if not p.is_file():
        return []
    lines = (" ".join(l.split()) for l in p.read_text(encoding="utf-8").splitlines())
    return list(dict.fromkeys(l for l in lines if l and not l.startswith("#")))


def name_list(listed: list[str]) -> str:
    """The list as a sentence put before the text the model sees."""
    return "Names used in this text: " + ", ".join(listed) + "."


@lru_cache(maxsize=20000)
def phonemes(text: str) -> str:
    out = subprocess.run(["espeak-ng", "-q", "--ipa", "-v", "en-us", "--", text.lower()],
                         capture_output=True, text=True, check=True).stdout
    return re.sub(r"[\sˈˌː]", "", out)


@lru_cache(maxsize=50000)
def distance(a: str, b: str) -> float:
    """Edit distance per phoneme, 0 = same sound. Vowel for vowel costs half."""
    row = list(range(len(b) + 1))
    for i, x in enumerate(a, 1):
        prev, row[0] = row[0], i
        for j, y in enumerate(b, 1):
            sub = 0 if x == y else 0.5 if x in VOWELS and y in VOWELS else 1
            prev, row[j] = row[j], min(row[j] + 1, row[j - 1] + 1, prev + sub)
    return row[-1] / max(len(a), len(b), 1)


class WordCorrector:
    def __init__(self, lm, listed: list[str], max_distance: float = 0.35, margin: float = 3.0):
        if not shutil.which("espeak-ng"):
            raise RuntimeError("espeak-ng is not installed")
        self.lm, self.listed = lm, listed
        self.max_distance, self.margin = max_distance, margin
        self.sounds = {w: phonemes(w) for w in listed}
        self.preamble = name_list(listed) + "\n\n"
        self.reset()

    def reset(self) -> None:
        self.decided: dict[tuple, bool] = {}
        self.log: list[tuple[str, str, float, float, bool]] = []  # heard, listed, distance, nats, replaced
        self._ctx = None

    def _candidate(self, words: list[str], i: int):
        """(distance, span length, heard, listed word) closest in sound, or None."""
        best = None
        for n in range(1, min(3, len(words) - i) + 1):
            heard = " ".join(words[i:i + n])
            bare = re.sub(r"['’]s$", "", heard)
            for w in self.listed:
                if n > len(w.split()) + 2:
                    continue
                d = 0.0 if bare.lower() == w.lower() else distance(phonemes(bare), self.sounds[w])
                if d <= self.max_distance and (best is None or d < best[0]):
                    best = (d, n, heard, w + heard[len(bare):])
        return best

    def _gain(self, left: list[str], heard: str, listed: str, right: list[str]) -> float:
        """log P(text with the listed word) - log P(text as heard)."""
        lm = self.lm
        before, sp = " ".join(left[-LEFT:]), " " if left else ""
        after = "".join(" " + w for w in right)
        saved = lm.preamble, lm._ctx  # the formatter's cache stays untouched
        lm.preamble, lm._ctx = self.preamble, self._ctx
        try:
            ctx = lm.context(before)
            a, b = (sum(lp for _, lp in toks) for toks in
                    lm.continuation_logprobs(ctx, [sp + heard + after, sp + listed + after]))
            self._ctx = lm._ctx
        finally:
            lm.preamble, lm._ctx = saved
        return b - a

    def apply(self, words: list[str], stable: int, flush: bool) -> tuple[list[str], int]:
        """Corrected words, and how many of them will not change any more."""
        out: list[str] = []
        out_stable, i = None, 0
        while i < len(words):
            if i >= stable and out_stable is None:
                out_stable = len(out)
            c = self._candidate(words, i) if out_stable is None else None
            # "the Danosh": the better match starts one or two words later
            if c and any((o := self._candidate(words, j)) and o[0] < c[0] for j in range(i + 1, i + c[1])):
                c = None
            if c is None or c[2] == c[3]:
                n = c[1] if c else 1
                out += words[i:i + n]
                i += n
                continue
            d, n, heard, listed = c
            key = (tuple(w.lower() for w in out[-8:]), heard.lower(), listed)
            if key not in self.decided:
                if i + n + RIGHT > stable and not flush:
                    out_stable = len(out)  # wait for more words
                    continue
                gain = self._gain(out, heard, listed, words[i + n:i + n + RIGHT])
                # only the capitals differ: keep lower case only if it is clearly right (Mark / mark)
                need = -self.margin if heard.lower() == listed.lower() else self.margin
                self.decided[key] = gain > need
                self.log.append((heard, listed, round(d, 2), round(gain, 1), gain > need))
            out += listed.split() if self.decided[key] else words[i:i + n]
            i += n
        return out, len(out) if out_stable is None else out_stable
