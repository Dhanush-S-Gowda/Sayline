"""Loading a causal language model and getting log-probabilities out of it.

Any Hugging Face causal LM with plain attention layers works (Qwen2/3, Llama,
SmolLM ...); the default is Qwen3-1.7B-Base.

Key-value caching, two ways:

1. Context. The text before the gap (an optional fixed preamble plus your
   text) stays cached between calls. A new call runs only the tokens that
   differ from the last one, so while dictating, each query costs only the
   newly added words.

2. Shared context. Searching branches the context into many rows (one per gap
   being tried). Every row reads the context's keys and values from one shared
   tensor (`ForkLayer`); only each row's own tokens are stored per row. Without
   this, 32 rows over a 300-token context would copy about 2 GB per step.

Why not also continue rescoring from each beam step's cache? On this CPU a
forward pass costs ~0.4 s just to stream the 6.8 GB of weights, whatever the
batch. Rescoring from 3-4 beam levels means 3-4 passes; one wide pass from the
shared context is faster, even though it recomputes the 1-3 gap tokens.
"""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

import torch
from transformers import AutoModelForCausalLM, AutoTokenizer
from transformers.cache_utils import DynamicCache, DynamicLayer

MODELS = Path(__file__).resolve().parent / "models"
MODEL_DIR = MODELS / "Qwen3-1.7B-Base"           # most accurate; CLI and benchmark default
LIVE_MODEL_DIR = MODELS / "SmolLM2-135M"         # keeps up with live speech


def resolve(model: str | Path) -> Path:
    """A path, or just a folder name under models/ (e.g. "Qwen3-0.6B-Base")."""
    p = Path(model)
    return p if p.exists() else MODELS / str(model)

# Optional text put before everything you type (--preamble). A base model
# continues whatever kind of document it thinks it is in; this tells it the
# document is carefully punctuated prose, not code, markdown or chat. It is
# computed once and then served from the cache, so it costs nothing per query.
STYLE_PREAMBLE = (
    "The text below was dictated and then carefully edited by a professional editor. "
    "Punctuation, capital letters, quotation marks and paragraph breaks are all correct.\n\n"
)


# Default system prompt for --system. The model never writes a reply: the
# dictated text is the *user* message, and the search continues it.
SYSTEM_PROMPT = (
    "The user's message is dictated speech that a professional editor has punctuated and "
    "formatted. Punctuation, capital letters and quotation marks for direct speech are all "
    "correct. When the speaker lists several points (for example after \"the following\" or "
    "\"three things\", or with \"one\", \"two\", \"first\", \"second\", \"finally\"), the "
    "line before them ends with a colon and each point starts on a new line. A new topic "
    "starts a new paragraph."
)


def chat_wrap(tok, system: str) -> tuple[str, str | None]:
    """(text before the user's message, text that ends it) for a model with a
    chat template: system turn, then an open user turn that the dictated text
    continues. Nothing of the assistant turn is ever used. Models without a
    template get the system prompt as plain text and keep their own end token."""
    if not getattr(tok, "chat_template", None):
        return system.rstrip() + "\n\n", None
    mark = "\x00USER\x00"
    full = tok.apply_chat_template([{"role": "system", "content": system},
                                    {"role": "user", "content": mark}], tokenize=False)
    before, after = full.split(mark)
    return before, (after.strip() or None)


class ForkLayer(DynamicLayer):
    """One layer of cache for a batch of rows that share a context.

    `shared_keys` / `shared_values` hold the context once, shape (1, heads, T, dim).
    `keys` / `values` hold only each row's own tokens, (rows, heads, s, dim).
    Attention sees the two joined; the context is never copied per row.
    """

    def __init__(self, shared_keys, shared_values, keys=None, values=None):
        super().__init__()
        self.shared_keys, self.shared_values = shared_keys, shared_values
        self.keys, self.values = keys, values
        self.is_initialized = True
        self.dtype, self.device = shared_keys.dtype, shared_keys.device

    def get_seq_length(self) -> int:
        return self.shared_keys.shape[-2] + (0 if self.keys is None else self.keys.shape[-2])

    def update(self, key_states, value_states, *args, **kwargs):
        if self.keys is None:
            self.keys, self.values = key_states, value_states
        else:
            self.keys = torch.cat([self.keys, key_states], dim=-2)
            self.values = torch.cat([self.values, value_states], dim=-2)
        rows = self.keys.shape[0]
        return (
            torch.cat([self.shared_keys.expand(rows, -1, -1, -1), self.keys], dim=-2),
            torch.cat([self.shared_values.expand(rows, -1, -1, -1), self.values], dim=-2),
        )

    def batch_select_indices(self, indices: torch.Tensor) -> None:
        if self.keys is not None:
            self.keys, self.values = self.keys[indices], self.values[indices]


@dataclass
class Context:
    text: str                      # everything before the gap, preamble included
    ids: list[int]                 # its tokens, after the start token
    cache: DynamicCache            # batch 1
    token_lps: list[float]         # token_lps[i] = log P(ids[i+1] | ids[:i+1])
    tail: torch.Tensor             # (rows, vocab): tail[r] = log P(next | ids[:tail_from + r])
    tail_from: int
    computed: int = 0              # tokens actually run in the call that made it

    @property
    def logprob(self) -> float:
        return sum(self.token_lps)

    @property
    def next_logprobs(self) -> torch.Tensor:
        """(vocab,) log P(next token | whole context)."""
        return self.tail[-1]

    def dist_after(self, n: int) -> torch.Tensor | None:
        """log P(next token | first n ids), if that position was computed recently."""
        r = n - self.tail_from
        return self.tail[r] if 0 <= r < len(self.tail) else None


TAIL_ROWS = 128  # next-token distributions kept per context (600 KB each)


@dataclass
class Branches:
    """Rows that each continue the same context with their own tokens."""
    cache: DynamicCache            # made of ForkLayers
    next_logprobs: torch.Tensor    # (rows, vocab)


class LM:
    def __init__(self, model_dir: Path | str = MODEL_DIR, attn: str = "sdpa",
                 threads: int | None = None, preamble: str = "", system: str | None = None):
        if threads:
            torch.set_num_threads(threads)
        if attn == "custom":
            import hacks
            hacks.register()
        model_dir = resolve(model_dir)
        self.tok = AutoTokenizer.from_pretrained(model_dir)
        self.model = AutoModelForCausalLM.from_pretrained(
            model_dir, dtype=torch.float32, attn_implementation=attn
        ).eval()
        # Every sequence starts with the beginning-of-text token, so the first
        # real token gets a proper probability too. Qwen base models have none;
        # their <|endoftext|> (the document separator in pre-training) does the job.
        bos = self.tok.bos_token_id
        self.start_id = bos if bos is not None else self.tok.eos_token_id
        self.end_text = self.tok.eos_token  # "the text ends here"
        self.name = Path(model_dir).name
        self.preamble = preamble
        if system is not None:  # system prompt + open user turn (see chat_wrap)
            wrap, end = chat_wrap(self.tok, system)
            self.preamble = wrap + preamble
            self.end_text = end or self.end_text
            if self.preamble.startswith(self.tok.decode([self.start_id])):
                # the template already begins with the start token
                self.preamble = self.preamble[len(self.tok.decode([self.start_id])):]
        self._ctx: Context | None = None

    def encode(self, text: str) -> list[int]:
        return self.tok.encode(text, add_special_tokens=False)

    def _forward(self, ids, cache):
        return self.model(input_ids=ids, past_key_values=cache, use_cache=True)

    # ---- 1. context, cached between calls ---------------------------------

    @torch.inference_mode()
    def context(self, text: str) -> Context:
        """The cache after preamble + text. Reuses the previous call's cache
        for the tokens both share, so only the changed tail is computed. Going
        back to an earlier point of the last text is free (crop the cache, take
        the stored distribution). A Context is valid until the next call."""
        full = self.preamble + text
        ids = [self.start_id] + self.encode(full)
        old = self._ctx
        same = 0
        if old is not None:
            for a, b in zip(old.ids, ids):
                if a != b:
                    break
                same += 1

        if old is not None and same == len(ids):  # same text, or a prefix of the last one
            if len(ids) == len(old.ids):
                old.computed = 0
                return old
            if old.dist_after(len(ids)) is not None:
                old.cache.crop(-(len(old.ids) - len(ids)))
                rows = len(ids) - old.tail_from + 1
                self._ctx = Context(full, ids, old.cache, old.token_lps[: len(ids) - 1],
                                    old.tail[:rows], old.tail_from, computed=0)
                return self._ctx

        if old is not None and same == len(old.ids):  # pure extension: keep the old rows too
            keep, cache = same, old.cache
            lps = old.token_lps + [old.next_logprobs[ids[same]].item()]
            first = [old.tail]
        else:
            # Re-run from one token before the first difference, to get the
            # distribution for the first new token.
            keep = max(min(same, len(ids)) - 1, 0)
            first = []
            if keep == 0:
                cache, lps = DynamicCache(config=self.model.config), []
            else:
                cache, lps = old.cache, old.token_lps[:keep]
                cache.crop(-(len(old.ids) - keep))

        feed = ids[keep:]
        out = self._forward(torch.tensor([feed]), cache)
        lp = torch.log_softmax(out.logits[0].float(), dim=-1)
        lps += lp[:-1].gather(1, torch.tensor(feed[1:])[:, None])[:, 0].tolist()
        tail = torch.cat(first + [lp])
        tail_from = old.tail_from if first else keep + 1
        if len(tail) > TAIL_ROWS:
            tail_from += len(tail) - TAIL_ROWS
            tail = tail[-TAIL_ROWS:].clone()
        self._ctx = Context(full, ids, out.past_key_values, lps, tail, tail_from, computed=len(feed))
        return self._ctx

    # ---- 2. branching the context ---------------------------------------

    def root(self, ctx: Context, upto: int | None = None) -> Branches:
        """One row: the context (or its first `upto` tokens), nothing of its own."""
        cache = DynamicCache(config=self.model.config)
        cache.layers = [
            ForkLayer(layer.keys[..., :upto, :], layer.values[..., :upto, :]) for layer in ctx.cache.layers
        ]
        return Branches(cache, ctx.next_logprobs[None])

    def _select(self, br: Branches, rows: list[int]) -> DynamicCache:
        idx = torch.tensor(rows)
        cache = DynamicCache(config=self.model.config)
        cache.layers = [
            ForkLayer(l.shared_keys, l.shared_values,
                      None if l.keys is None else l.keys[idx], None if l.values is None else l.values[idx])
            for l in br.cache.layers
        ]
        return cache

    @torch.inference_mode()
    def step(self, br: Branches, parents: list[int], tokens: list[int]) -> Branches:
        """Row i of the result is row `parents[i]` of `br` plus `tokens[i]`."""
        out = self._forward(torch.tensor(tokens)[:, None], self._select(br, parents))
        return Branches(out.past_key_values, torch.log_softmax(out.logits[:, -1].float(), dim=-1))

    # ---- 3. scoring continuations from a branch -------------------------

    @torch.inference_mode()
    def extend(self, br: Branches, rows: list[int], feeds: list[list[int]], batch_size: int = 32) -> list[list[float]]:
        """log P of each token of feeds[i], continuing row rows[i] of `br`.
        The branch itself is not changed."""
        out_lps: list[list[float]] = []
        for start in range(0, len(feeds), batch_size):
            chunk, chunk_rows = feeds[start:start + batch_size], rows[start:start + batch_size]
            width = max(len(f) for f in chunk)
            ids = torch.full((len(chunk), width), self.start_id)
            for r, f in enumerate(chunk):
                ids[r, : len(f)] = torch.tensor(f)
            # Right padding needs no attention mask: causal attention never
            # lets a real token see the padding after it.
            lp = torch.log_softmax(self._forward(ids, self._select(br, chunk_rows)).logits.float(), dim=-1)
            for r, (row, f) in enumerate(zip(chunk_rows, chunk)):
                first = br.next_logprobs[row, f[0]].item()
                rest = lp[r, : len(f) - 1].gather(1, torch.tensor(f[1:])[:, None])[:, 0].tolist()
                out_lps.append([first] + rest)
        return out_lps

    @torch.inference_mode()
    def continuation_logprobs(self, ctx: Context, texts: list[str]) -> list[list[tuple[str, float]]]:
        """Exact log P(text | context) for each text, token by token, using the
        tokenizer's real split of the joined string."""
        n = len(ctx.ids)
        results: list = [None] * len(texts)
        plain, plain_idx = [], []
        for i, text in enumerate(texts):
            full = [self.start_id] + self.encode(ctx.text + text)
            if full[:n] == ctx.ids:
                plain.append(full[n:])
                plain_idx.append(i)
            else:
                results[i] = self._resplit(ctx, full)
        if plain:
            for i, f, lps in zip(plain_idx, plain, self.extend(self.root(ctx), [0] * len(plain), plain)):
                results[i] = self.pairs(f, lps)
        return results

    def _resplit(self, ctx: Context, full: list[int]) -> list[tuple[str, float]]:
        """Rare: joining the text changes how the end of the context is split.
        Continue from the last token both agree on, and subtract the context."""
        same = next((k for k, (a, b) in enumerate(zip(ctx.ids, full)) if a != b), min(len(ctx.ids), len(full)))
        keep = same - 1
        lps = self.extend(self.root(ctx, upto=keep), [0], [full[keep:]])[0][1:]  # first is not needed
        total = sum(ctx.token_lps[:keep]) + sum(lps) - ctx.logprob
        return [(self.tok.decode(full[same:]) + " (re-split)", total)]

    def pairs(self, ids: list[int], lps: list[float]) -> list[tuple[str, float]]:
        return [(self.tok.decode([t]), lp) for t, lp in zip(ids, lps)]
