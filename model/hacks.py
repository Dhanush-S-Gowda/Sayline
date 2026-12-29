"""Where you change the model's attention.

Load the model with `--attn custom` (or `LM(attn="custom")`) and every attention
layer runs `custom_attention` below instead of the built-in kernel. It is the
plain "eager" attention, written out, with three places to change it:

    edit_mask(mask, layer)        the additive causal mask, before it is applied
    edit_scores(scores, layer)    the raw attention scores, after masking
    edit_weights(weights, layer)  the attention matrix, after softmax

All three are identity functions by default, so `--attn custom` gives the same
scores as `--attn sdpa`, only slower.

Shapes (B = batch, H = query heads, q = new tokens, k = all tokens so far):
    mask     (B, 1, q, k)  0.0 = may attend, -inf (dtype min) = blocked
    scores   (B, H, q, k)
    weights  (B, H, q, k)  each row sums to 1

The key-value cache means `q` is often smaller than `k`: query row i is the
token at absolute position  k - q + i.  `absolute_positions` gives you both
index vectors so you can write masks in absolute positions.

Set `RECORD = True` to keep the last attention matrix of every layer in
`RECORDED[layer_idx]` (for plotting or inspection).
"""

from __future__ import annotations

import torch
from torch import nn
from transformers import AttentionInterface
from transformers.masking_utils import AttentionMaskInterface, eager_mask
from transformers.models.qwen3.modeling_qwen3 import repeat_kv

NAME = "custom"

RECORD = False
RECORDED: dict[int, torch.Tensor] = {}


def absolute_positions(q_len: int, kv_len: int, device=None):
    """(query_positions, key_positions) as absolute token indices."""
    q_pos = torch.arange(kv_len - q_len, kv_len, device=device)
    k_pos = torch.arange(kv_len, device=device)
    return q_pos, k_pos


# --------------------------------------------------------------------------
# Change these.
# --------------------------------------------------------------------------

def edit_mask(mask: torch.Tensor, layer: int) -> torch.Tensor:
    """Example, let every token also see the token right after it (the model
    was never trained like this, so expect odd scores):

        q_pos, k_pos = absolute_positions(mask.shape[-2], mask.shape[-1], mask.device)
        peek = k_pos[None, :] == q_pos[:, None] + 1      # (q, k)
        return mask.masked_fill(peek, 0.0)

    The token ahead is only among the keys when it is fed in the same forward
    pass, not when it arrives later through the cache.
    """
    return mask


def edit_scores(scores: torch.Tensor, layer: int) -> torch.Tensor:
    return scores


def edit_weights(weights: torch.Tensor, layer: int) -> torch.Tensor:
    return weights


# --------------------------------------------------------------------------
# Plumbing.
# --------------------------------------------------------------------------

def custom_attention(
    module: nn.Module,
    query: torch.Tensor,
    key: torch.Tensor,
    value: torch.Tensor,
    attention_mask: torch.Tensor | None,
    scaling: float,
    dropout: float = 0.0,
    **kwargs,
):
    layer = module.layer_idx
    key = repeat_kv(key, module.num_key_value_groups)  # shared kv heads -> one per query head
    value = repeat_kv(value, module.num_key_value_groups)

    scores = torch.matmul(query, key.transpose(2, 3)) * scaling
    if attention_mask is not None:
        mask = edit_mask(attention_mask[:, :, :, : key.shape[-2]], layer)
        scores = scores + mask
    scores = edit_scores(scores, layer)

    weights = nn.functional.softmax(scores, dim=-1, dtype=torch.float32).to(query.dtype)
    weights = edit_weights(weights, layer)
    if RECORD:
        RECORDED[layer] = weights.detach()

    out = torch.matmul(weights, value)
    return out.transpose(1, 2).contiguous(), weights


def register() -> str:
    """Register `custom` as an attention implementation and give it an explicit
    (materialised) mask, the same one eager attention gets."""
    AttentionInterface.register(NAME, custom_attention)
    AttentionMaskInterface.register(NAME, eager_mask)
    return NAME
