"""Punctuate a live word stream (Nemotron's words) with the language model.

Nemotron's own punctuation is removed first; its capital letters are kept
(names), except those it put at the start of its own sentences, so the model
decides where sentences start.

Per word boundary, cheapest first:

1. One forward pass over the raw, not yet formatted words gives, at every
   boundary, log P(next word) and log P(best punctuation token) in one go
   (the context cache means only the new words are run). If the plain word
   wins by `tau` nats, it is accepted: no punctuation can beat it, because a
   gap's probability can only shrink as it continues.
2. Otherwise the full gap search (gap_search.py) runs at that boundary with
   the next `lookahead` words as right context. A boundary waits until that
   many words exist, unless the speaker paused or stopped.

Accepting a plain word keeps the text identical to what step 1 scored, so its
results for later boundaries stay exact; after a search they are recomputed.

If Nemotron revises words that were already formatted, the formatted text is
rolled back to the first changed word (free: the context cache is cropped).
"""

from __future__ import annotations

import re
import time
from dataclasses import dataclass, field

import torch

from gap_search import GapSearch, list_number_words

_LEAD = "\"'“‘([{«¿¡"
_TRAIL = ".,!?;:\"'”’)]}»…"
_I_WORD = re.compile(r"I(\b|')")


def asr_words(text: str) -> list[str]:
    """Nemotron text → words without punctuation. Capitals Nemotron put at the
    start of its own sentences are lowered; others (names, I) are kept."""
    out = []
    sentence_start = True
    for raw in text.split():
        w = raw.strip(_LEAD).rstrip(_TRAIL)
        ends = raw.rstrip("\"'”’)]}»").endswith((".", "?", "!", "…"))
        if w:
            if sentence_start and w[0].isupper() and not _I_WORD.match(w) and not w[1:2].isupper():
                w = w[0].lower() + w[1:]
            out.append(w)
        sentence_start = ends or (sentence_start and not w)
    return out


@dataclass
class Stats:
    plain: int = 0          # boundaries accepted from the detection pass
    searched: int = 0       # boundaries that needed the gap search
    rollbacks: int = 0
    detect_s: float = 0.0
    search_s: float = 0.0
    last_search_s: float = 0.0
    log: list = field(default_factory=list)


class StreamFormatter:
    def __init__(self, gs: GapSearch, lookahead: int = 4, tau: float = 0.5,
                 depth: int = 2, beam: int = 16, rescore: int = 8, margin: float = 8.0):
        self.gs, self.lm = gs, gs.lm
        self.lookahead, self.tau = lookahead, tau
        self.search_args = dict(max_gap_tokens=depth, beam=beam, rescore=rescore, margin=margin)
        tok = self.lm.tok
        # gap tokens other than plain spaces: what "some punctuation here" starts with
        self.punct_ids = torch.tensor([i for i in gs.vocab.tolist() if tok.decode([i]).strip(" ")])
        self.reset()

    def reset(self) -> None:
        self.text = ""              # formatted so far
        self.words: list[str] = []  # input words already in self.text
        self.marks: list[int] = []  # len(self.text) after each of them
        self.stats = Stats()

    # ------------------------------------------------------------------

    def sync(self, words: list[str]) -> None:
        """Roll back if the recogniser changed words that are already formatted."""
        k = 0
        for a, b in zip(self.words, words):
            if a.lower() != b.lower():
                break
            k += 1
        if k < len(self.words):
            self.words, self.marks = self.words[:k], self.marks[:k]
            self.text = self.text[: self.marks[-1]] if k else ""
            self.stats.rollbacks += 1

    def _commit(self, gap: str, word: str, heard: str | None = None) -> None:
        """Append gap + word (as shown); `heard` is the recogniser's word, if
        the shown one differs (a list number: "one" shown as "1.")."""
        self.text += gap + word
        self.words.append(heard or word)
        self.marks.append(len(self.text))

    def step(self, words: list[str], stable: int, flush: bool) -> bool:
        """Do one unit of work: a detection pass (accepting every plain
        boundary it can), or one gap search. `stable` = how many of `words`
        will not change any more. `flush` = the speaker paused or stopped, so
        do not wait for right context. Returns False when there is nothing to
        do until more words arrive."""
        i = i0 = len(self.words)
        if stable <= i:
            return False
        pending = words[i:stable]

        if self.text:  # 1. detection pass over the raw pending words
            t = time.perf_counter()
            text = self.text + " " + " ".join(pending)
            ctx = self.lm.context(text)
            enc = self.lm.tok(self.lm.preamble + text, return_offsets_mapping=True, add_special_tokens=False)
            # token index by start offset. Most tokenizers count a word's
            # leading space in its offsets; for those that do not, look one
            # character later (below).
            offs = enc["offset_mapping"]
            starts = {}
            for n, (a, _) in enumerate(offs):
                starts.setdefault(a, n)
            pos, uncertain = len(self.lm.preamble) + len(self.text), None
            self.last_margin = None
            for j, w in enumerate(pending):
                n = starts.get(pos)  # token that begins with the space before w
                if n is None and pos + 1 in starts and (starts[pos + 1] == 0 or offs[starts[pos + 1] - 1][1] <= pos):
                    n = starts[pos + 1]  # offsets without the space
                dist = ctx.dist_after(n + 1) if n is not None else None
                if dist is None:
                    uncertain = j
                    break
                plain = dist[enc["input_ids"][n]].item()
                punct = dist[self.punct_ids].max().item()
                if plain - punct < self.tau:
                    uncertain = j
                    self.last_margin = plain - punct
                    break
                self._commit(" ", w)
                self.stats.plain += 1
                pos += 1 + len(w)
            self.stats.detect_s += time.perf_counter() - t
            if uncertain is None:
                return True
            i += uncertain

        # 2. gap search at boundary i, once there is enough right context
        right = words[i:i + self.lookahead]
        if i + self.lookahead > stable and not flush:
            return len(self.words) > i0  # wait for more words
        t = time.perf_counter()
        r = self.gs.search(self.text, " ".join(right), **self.search_args)[0]
        shown = r.words.split(" ")
        gap = r.gap.lstrip() if not self.text else r.gap  # no break before the first word
        k = list_number_words(" ".join(right)) if shown[0].lower() != right[0].lower() else 0
        if k:  # "one everyone" → "1. Everyone", "and three the" → "3. The"
            for heard in right[:k - 1]:
                self._commit(gap, "", heard); gap = ""  # "and" is part of the number
            self._commit(gap, shown[0], right[k - 1])
            if len(shown) > 1:  # the next word's case was decided with it
                self._commit(" ", shown[1], right[k])
        else:
            self._commit(gap, shown[0])
        first = shown[0]
        dt = time.perf_counter() - t
        self.stats.searched += 1
        self.stats.search_s += dt
        self.stats.last_search_s = dt
        self.stats.log.append((i, repr(gap), first, round(dt, 2), getattr(self, "last_margin", None)))
        self.last_margin = None
        return True

    def finish(self) -> str:
        """End of dictation: decide the punctuation after the last word."""
        if self.text:
            r = self.gs.search(self.text, self.lm.end_text, **self.search_args)[0]
            return self.text + r.gap.rstrip()
        return self.text
