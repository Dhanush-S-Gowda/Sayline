"""Find the punctuation that best joins a prefix to the words that follow.

Nothing is enumerated by hand. The gap between the prefix and the words may be
any sequence of up to `max_gap_tokens` tokens that contain no letters or digits
(punctuation, quotes, dashes, spaces, newlines ...). For a gap g the score is

    log P(g | prefix) + log P(words | prefix + g)

Search: a beam search over gap tokens, one batched forward pass per gap length.
Every gap reached is also tried as "stop here" with the words. While searching,
only the first token of the words is scored (it is free: it comes from the
same forward pass). The best gaps are then rescored exactly, in one batched
pass, with the full words and the tokenizer's real split of the joined string.

Every pass reuses the cached context (see lm.py), so a query runs about
1 + depth + 1 forward passes over only the new tokens.

Digits are allowed in a gap only at the start of a line, so numbered lists
("\n3. Go to settings") can be continued without the search inventing numbers
mid-sentence. Likewise, a spoken number word that starts the words ("one",
"two", "first" ...) may be written as a list number, "1." with the next word
capitalised, but only at the start of a line; the model's score decides.

One string, two token splits. The model often writes a blank line before a
list number as one token ("\n\n" "2") while the tokenizer splits the same text
into "\n" "\n" "2", a split the model gives ~10 nats less. So each candidate
is scored both ways (the tokenizer's split, and the tokens the search itself
followed) and the two probabilities are added.

Pruning is safe: a longer gap can only lose probability, so a gap whose own
log P is already `margin` below the best complete candidate cannot come back.
"""

from __future__ import annotations

import math
import re
import time
import unicodedata
from dataclasses import dataclass

import torch

from lm import LM


@dataclass
class Result:
    gap: str                        # everything between the prefix and the words, spaces included
    words: str                      # the words, with the casing that was scored
    logprob: float                  # exact log P(gap + words | prefix), in nats
    tokens: list[tuple[str, float]]  # per-token log-probs


def _is_gap_char(c: str, any_script: bool) -> bool:
    if c in " \n\t":
        return True
    if c.isspace() or not c.isprintable():
        return False  # \r, \x0b, \x1c ... are never what you want
    cat = unicodedata.category(c)
    if not (cat[0] == "P" or cat in ("Sm", "Sc", "Sk")):  # punctuation, math, currency; not emoji (So)
        return False
    # By default only Latin-script punctuation: ASCII, Latin-1 (« » ¿ ¡ ·) and
    # General Punctuation (— – … “ ” ‘ ’). Qwen also knows CJK full-width
    # marks like ， and 。, which `any_script` lets in.
    return any_script or ord(c) < 0xC0 or 0x2000 <= ord(c) <= 0x206F


def gap_vocab(lm: LM, any_script: bool = False) -> torch.Tensor:
    """Ids of every token made only of punctuation, symbols and whitespace."""
    special = set(lm.tok.all_special_ids)
    ids = []
    for i in range(len(lm.tok)):
        if i in special:
            continue
        s = lm.tok.decode([i])
        if s and "\ufffd" not in s and all(_is_gap_char(c, any_script) for c in s):
            ids.append(i)
    return torch.tensor(ids)


def word_variants(words: str) -> list[str]:
    """The words as typed, plus the other case of the first letter.
    The pronoun I (I, I'm, I'd, ...) is only ever upper case."""
    words = words.strip()
    out = [words]
    if words[:1].isalpha() and not re.match(r"I(\b|')", words):
        rest = words[1:]
        if not rest[:1].isupper():  # leave acronyms like NASA alone
            for v in (words[0].upper() + rest, words[0].lower() + rest):
                if v not in out:
                    out.append(v)
    return out


NUMBER_WORDS = {w: i + 1 for i, w in enumerate(
    "one two three four five six seven eight nine ten".split())}
NUMBER_WORDS.update({w: i + 1 for i, w in enumerate(
    "first second third fourth fifth sixth seventh eighth ninth tenth".split())})
NUMBER_WORDS.update({"firstly": 1, "secondly": 2, "thirdly": 3, "fourthly": 4, "fifthly": 5})


def list_number_words(words: str) -> int:
    """How many leading words a list number replaces: "one ..." → 1,
    "and three ..." → 2 (the last item of a spoken list), otherwise 0."""
    w = words.lower().split()
    if w and w[0].rstrip(",.:") in NUMBER_WORDS:
        return 1
    if len(w) > 1 and w[0] == "and" and w[1].rstrip(",.:") in NUMBER_WORDS:
        return 2
    return 0


def as_list_number(words: str) -> str | None:
    """"one everyone has to" → "1. Everyone has to", "and three the" → "3. The";
    None if the words do not start with a number word."""
    k = list_number_words(words)
    if not k:
        return None
    parts = words.split()
    first, rest = parts[k - 1], " ".join(parts[k:])
    n = NUMBER_WORDS.get(first.lower().rstrip(",.:"))
    if n is None:
        return None
    if rest and not re.match(r"I(\b|')", rest):
        rest = rest[0].upper() + rest[1:]
    return f"{n}." + (" " + rest if rest else "")


PAIRS = {'"': '"', "”": "“", "’": "‘", ")": "(", "]": "[", "»": "«"}


def openers_needed(prefix: str, words: str) -> list[str]:
    """Opening marks the gap may need because the words close something the
    text has not opened, as in  'Where are you going?" she asked'."""
    need = []
    for close, open_ in PAIRS.items():
        if close == open_:  # straight quote: unbalanced if the total count is odd
            if close in words and (prefix + words).count(close) % 2:
                need.append(open_)
        elif words.count(close) > words.count(open_) + max(0, prefix.count(open_) - prefix.count(close)):
            need.append(open_)
    return need


class GapSearch:
    def __init__(self, lm: LM, any_script: bool = False, indent: bool = False):
        """indent=False: no spaces or tabs at the start of a line. Models like
        to indent list items ("\n  1."), which dictation never wants."""
        self.lm = lm
        self.indent = indent
        self.vocab = gap_vocab(lm, any_script)
        if not indent:
            keep = [i for i in self.vocab.tolist() if not re.search(r"\n[ \t]", lm.tok.decode([i]))]
            self.vocab = torch.tensor(keep)
        # tokens that would indent when they come right after a line break
        self.lead_space = torch.tensor([lm.tok.decode([i])[:1] in (" ", "\t") for i in self.vocab.tolist()])
        self.digits = torch.tensor([i for i in range(len(lm.tok)) if lm.tok.decode([i]).isascii()
                                    and lm.tok.decode([i]).isdigit()])
        self.keep_case: set[str] = set()  # words (custom_words.py) whose capitals are never changed
        self.timing: dict[str, float] = {}

    def search(
        self,
        prefix: str,
        words: str,
        max_gap_tokens: int = 3,
        beam: int = 32,
        margin: float = 10.0,
        rescore: int = 16,
    ) -> list[Result]:
        lm, vocab = self.lm, self.vocab
        t0 = time.perf_counter()
        prefix = prefix.rstrip()
        ctx = lm.context(prefix)
        t1 = time.perf_counter()
        glued = bool(prefix) and prefix[-1].isalnum()

        # Each ending is the words with or without a leading space; the space
        # is chosen by the model, like the punctuation.
        endings = []
        first_word = re.sub(r"['’]s$", "", words.split(" ")[0])
        for v in [words] if first_word in self.keep_case else word_variants(words):
            for sp in (" ", ""):
                endings.append((sp + v, lm.encode(sp + v)[0]))
        numbered = as_list_number(words)  # only tried at the start of a line
        if numbered:
            endings.append((numbered, lm.encode(numbered)[0]))

        approx: dict[tuple[str, str], float] = {}
        paths: dict[tuple[str, str], list[int]] = {}  # gap tokens of the best path to each key
        best = -math.inf
        br = lm.root(ctx)                 # rows share the context's cache, see lm.ForkLayer
        gaps: list[list[int]] = [[]]      # gap tokens of each row
        gap_lp = torch.zeros(1)

        for depth in range(max_gap_tokens + 1):
            texts = [lm.tok.decode(g) for g in gaps]
            for i, gap in enumerate(texts):
                line_start = bool(re.search(r"\n[ \t]*$", prefix + gap))
                for ending, first in endings:
                    if not gap and glued and not ending.startswith(" "):
                        continue  # "He saidI'm" would merge into one word
                    if not self.indent and ending.startswith(" ") and (prefix + gap).endswith("\n"):
                        continue  # "\n Thanks": indented
                    if ending == numbered and not line_start:
                        continue  # "I have 1. Question" never
                    s = (gap_lp[i] + br.next_logprobs[i, first]).item()
                    key = (gap, ending)
                    if s > approx.get(key, -math.inf):
                        approx[key] = s
                        paths[key] = gaps[i]
                    best = max(best, s)
            if depth == max_gap_tokens:
                break

            # list numbers: digits only right after a newline (or after more digits there)
            line_start = torch.tensor([bool(re.search(r"\n\d*$", (prefix + t)[-12:])) for t in texts])
            num = br.next_logprobs[:, self.digits].masked_fill(~line_start[:, None], -math.inf)
            allowed = torch.cat([vocab, self.digits])
            gap_part = br.next_logprobs[:, vocab]
            if not self.indent:  # after a line break, no token that starts with a space
                at_nl = torch.tensor([(prefix + t).endswith("\n") for t in texts])
                gap_part = gap_part.masked_fill(at_nl[:, None] & self.lead_space[None, :], -math.inf)
            ext = (gap_lp[:, None] + torch.cat([gap_part, num], dim=1)).flatten()
            top_lp, top_idx = ext.topk(min(beam, ext.numel()))
            keep = (top_lp >= best - margin) & (top_lp > -math.inf)
            if not keep.any():
                break
            top_lp, top_idx = top_lp[keep], top_idx[keep]
            parents = (top_idx // len(allowed)).tolist()
            tokens = allowed[top_idx % len(allowed)].tolist()
            br = lm.step(br, parents, tokens)
            gaps = [gaps[p] + [t] for p, t in zip(parents, tokens)]
            gap_lp = top_lp
        t2 = time.perf_counter()

        # Exact rescoring of the most promising (gap, words) pairs. Different
        # token paths can spell the same string; keep each string once.
        ranked = sorted(approx.items(), key=lambda kv: -kv[1])
        seen, pairs = set(), []
        for (gap, ending), _ in ranked:
            text = gap + ending
            if text not in seen:
                seen.add(text)
                pairs.append((gap, ending))
            if len(pairs) == rescore:
                break

        # The search scores only the first token of the words, so it cannot
        # see a closing quote or bracket further on. If the words close one
        # the text never opened, also rescore the best gaps with the opener
        # put in front of the words. This only adds candidates.
        for opener in openers_needed(prefix, words):
            added = 0
            for gap, ending in list(pairs):
                g = gap + ending[: len(ending) - len(ending.lstrip(" "))]
                cand = (g + opener, ending.lstrip(" "))
                if opener in gap or (cand[0] + cand[1]) in seen:
                    continue
                seen.add(cand[0] + cand[1])
                pairs.append(cand)
                added += 1
                if added == 4:
                    break

        # All candidates in one batched pass from the shared context: on this
        # CPU a pass costs about 0.4 s just to read the weights, so one wide
        # pass beats continuing from each beam level separately.
        results = self._rescore(ctx, pairs, paths)
        t3 = time.perf_counter()
        self.timing = {"context": t1 - t0, "search": t2 - t1, "rescore": t3 - t2,
                       "total": t3 - t0, "context_tokens": ctx.computed}
        return results

    def _rescore(self, ctx, pairs, paths) -> list[Result]:
        """Exact log P of each (gap, ending), summed over its two token splits:
        the tokenizer's, and the search's own gap tokens + the words. One
        batched pass for all of them."""
        lm, n = self.lm, len(ctx.ids)
        feeds, owner, options = [], [], [[] for _ in pairs]
        for k, (gap, ending) in enumerate(pairs):
            full = [lm.start_id] + lm.encode(ctx.text + gap + ending)
            canon = full[n:] if full[:n] == ctx.ids else None
            if canon is None:  # rare: the join changes the end of the context
                options[k].append(lm._resplit(ctx, full))
            else:
                feeds.append(canon); owner.append(k)
            path = paths.get((gap, ending))
            if path:
                alt = path + lm.encode(ending)
                if alt != canon:
                    feeds.append(alt); owner.append(k)
        if feeds:
            for k, f, lps in zip(owner, feeds, lm.extend(lm.root(ctx), [0] * len(feeds), feeds)):
                options[k].append(lm.pairs(f, lps))
        results = []
        for (gap, ending), opts in zip(pairs, options):
            sums = [sum(lp for _, lp in o) for o in opts]
            best = max(range(len(opts)), key=lambda j: sums[j])
            words = ending.lstrip(" ")
            g = gap + ending[: len(ending) - len(words)]
            results.append(Result(g, words, float(torch.logsumexp(torch.tensor(sums), 0)), opts[best]))
        return sorted(results, key=lambda r: -r.logprob)

    @staticmethod
    def _results(pairs, scored) -> list[Result]:
        results = []
        for (gap, ending), toks in zip(pairs, scored):
            words = ending.lstrip(" ")
            gap = gap + ending[: len(ending) - len(words)]  # a leading space belongs to the gap
            results.append(Result(gap, words, sum(lp for _, lp in toks), toks))
        return sorted(results, key=lambda r: -r.logprob)

    def score_options(self, prefix: str, options: list[str]) -> list[Result]:
        """Score continuations you wrote yourself, exactly as given."""
        t0 = time.perf_counter()
        ctx = self.lm.context(prefix)
        results = self._results([("", o) for o in options], self.lm.continuation_logprobs(ctx, options))
        self.timing = {"total": time.perf_counter() - t0, "context_tokens": ctx.computed}
        return results
