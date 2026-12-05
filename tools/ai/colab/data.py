#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""JSONL pair loading, protected-placeholder mixing, and output-only loss encoding.

Reuses tools/ai/zenz_prompt.py for the exact Mozkey v3/v3.2 prompt format,
half-width symbol normalization (fullwidthascii-halfwidthascii.tsv), katakana
conversion, and end token id 3 ('</s>').

Usage:
  python3 -m tools.ai.colab.data --train train.jsonl --ratio 0.05 --seed 42
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import random
import re
import sys
from typing import Mapping, Sequence

from tools.ai.colab.config import (
    PROTECTED_PLACEHOLDER,
    PROTECTED_PLACEHOLDER_PREFIX,
)
from tools.ai.colab.verify import TokenizerLike
from tools.ai.zenz_prompt import (
    DEFAULT_CONTEXT_SIZE,
    DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
    ZENZ_END_TOKEN_ID,
    build_prompt_from_pair,
    normalize_reading_for_zenz,
    sanitize_condition_text,
    trim_left_context,
    trim_right_context,
    validate_training_output,
)

# Identity-critical ASCII/mixed-script tokens (at least one ASCII letter,
# not plain numbers), mirroring ClassifyProtectedAsciiSurface in session.cc.
_ASCII_IDENTITY_TOKEN_RE = re.compile(
    r"(?<![A-Za-z0-9_])[A-Za-z][A-Za-z0-9_.+-]{1,}(?![A-Za-z0-9_])"
)

# Katakana loanword runs (3+ katakana chars) appearing identically in reading
# and output, used as Tier-2 placeholder targets when Latin tokens are scarce.
_KATAKANA_RUN_RE = re.compile(r"[ァ-ヴー]{3,}")

# Natural grammatical prefixes used as Tier-3 fallback only when Tiers 1 & 2
# cannot satisfy the configured protected_placeholder_ratio.
_CARRIER_PREFIXES: tuple[tuple[str, str], ...] = (
    (f"{PROTECTED_PLACEHOLDER}ニツイテ、", f"{PROTECTED_PLACEHOLDER}について、"),
    (f"{PROTECTED_PLACEHOLDER}デハ、", f"{PROTECTED_PLACEHOLDER}では、"),
    (f"{PROTECTED_PLACEHOLDER}ノバアイ、", f"{PROTECTED_PLACEHOLDER}の場合、"),
    (f"{PROTECTED_PLACEHOLDER}ニカンシテハ、", f"{PROTECTED_PLACEHOLDER}に関しては、"),
)


def load_jsonl_pairs(
    path: Path,
    *,
    left_context_max_chars: int = DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    right_context_max_chars: int = DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
) -> list[dict[str, str]]:
    """Load train.jsonl or check.jsonl, enforcing reading normalization and output checks."""
    if not path.is_file():
        raise FileNotFoundError(f"JSONL file not found: {path}")

    rows: list[dict[str, str]] = []
    with path.open(encoding="utf-8-sig") as f:
        for line_no, raw in enumerate(f, start=1):
            line = raw.strip()
            if not line:
                continue
            try:
                obj = json.loads(line)
            except json.JSONDecodeError as exc:
                raise ValueError(
                    f"{path}:{line_no}: invalid JSON ({exc.msg})"
                ) from exc
            if not isinstance(obj, dict):
                raise ValueError(f"{path}:{line_no}: expected JSON object")

            raw_input = str(obj.get("input", "") or "").strip()
            raw_output = str(obj.get("output", "") or "").strip()
            if not raw_input or not raw_output:
                raise ValueError(
                    f"{path}:{line_no}: 'input' and 'output' must both be non-empty"
                )
            reason = validate_training_output(raw_output)
            if reason is not None:
                raise ValueError(
                    f"{path}:{line_no}: invalid training output ({reason})"
                )

            normalized_input = normalize_reading_for_zenz(raw_input).strip()
            if not normalized_input:
                raise ValueError(
                    f"{path}:{line_no}: normalized reading is empty"
                )

            left_ctx = trim_left_context(
                sanitize_condition_text(str(obj.get("context", "") or ""), 0),
                left_context_max_chars,
            )
            right_ctx = trim_right_context(
                sanitize_condition_text(str(obj.get("right_context", "") or ""), 0),
                right_context_max_chars,
            )
            record: dict[str, str] = {
                "context": left_ctx,
                "input": normalized_input,
                "output": raw_output,
            }
            if right_ctx:
                record["right_context"] = right_ctx
            for opt_key in ("profile", "topic", "style", "settings"):
                val = str(obj.get(opt_key, "") or "")
                if val:
                    record[opt_key] = val
            rows.append(record)

    if not rows:
        raise ValueError(f"{path}: JSONL contains 0 rows")
    return rows


@dataclass(frozen=True)
class PlaceholderStats:
    """Summary of protected-placeholder injection into training rows."""

    total_rows: int
    target_rows: int
    actual_rows: int
    already_present: int
    tier1_latin: int
    tier2_katakana: int
    tier3_carrier: int

    @property
    def actual_ratio(self) -> float:
        return (self.actual_rows / self.total_rows) if self.total_rows else 0.0


def _try_replace_latin_span(reading: str, output: str) -> tuple[str, str] | None:
    """Replace an identity-critical Latin token present in both reading and output."""
    candidates = sorted(
        {m.group(0) for m in _ASCII_IDENTITY_TOKEN_RE.finditer(output)},
        key=len,
        reverse=True,
    )
    for tok in candidates:
        if PROTECTED_PLACEHOLDER_PREFIX in tok:
            continue
        out_count = output.count(tok)
        in_count = reading.count(tok)
        if out_count > 0 and in_count == out_count:
            return (
                reading.replace(tok, PROTECTED_PLACEHOLDER),
                output.replace(tok, PROTECTED_PLACEHOLDER),
            )
        # Case-insensitive fallback (e.g. lowercase Latin in reading, mixed in output).
        tok_lower = tok.lower()
        if tok_lower != tok and reading.count(tok_lower) == out_count:
            return (
                reading.replace(tok_lower, PROTECTED_PLACEHOLDER),
                output.replace(tok, PROTECTED_PLACEHOLDER),
            )
    return None


def _try_replace_katakana_span(reading: str, output: str) -> tuple[str, str] | None:
    """Replace a shared katakana loanword span present in both reading and output."""
    candidates = sorted(
        {m.group(0) for m in _KATAKANA_RUN_RE.finditer(output)},
        key=len,
        reverse=True,
    )
    for tok in candidates:
        out_count = output.count(tok)
        if out_count > 0 and reading.count(tok) == out_count:
            # Ensure we do not replace the entire sentence.
            if len(tok) < len(output) - 1:
                return (
                    reading.replace(tok, PROTECTED_PLACEHOLDER),
                    output.replace(tok, PROTECTED_PLACEHOLDER),
                )
    return None


def apply_protected_placeholder_mix(
    rows: Sequence[Mapping[str, str]],
    *,
    ratio: float = 0.05,
    seed: int = 42,
) -> tuple[list[dict[str, str]], PlaceholderStats]:
    """Ensure roughly `ratio` of rows carry __MOZC_ZENZ_PROTECTED_0__ in input & output.

    Mirrors ZenzAdoptionPolicy::ProtectPromptKey (src/session/zenz_adoption_policy.cc):
      1. Tier 1: replace a shared ASCII/mixed-script token (e.g. GitHub, Python).
      2. Tier 2: replace a shared katakana loanword span (>=3 chars).
      3. Tier 3: prepend a grammatical Japanese carrier phrase carrying the
         placeholder when Tiers 1 and 2 cannot reach the target share.

    Returns a new list of dicts (inputs are never mutated) and PlaceholderStats.
    """
    if not (0.0 <= ratio <= 1.0):
        raise ValueError(f"ratio must be in [0.0, 1.0], got {ratio}")

    result = [dict(r) for r in rows]
    total = len(result)
    if total == 0:
        return result, PlaceholderStats(0, 0, 0, 0, 0, 0, 0)

    target = round(total * ratio)
    if ratio > 0.0 and target == 0:
        target = 1

    already_indices = {
        i
        for i, r in enumerate(result)
        if PROTECTED_PLACEHOLDER in r["input"] and PROTECTED_PLACEHOLDER in r["output"]
    }
    already_present = len(already_indices)

    if already_present >= target or ratio == 0.0:
        return result, PlaceholderStats(
            total_rows=total,
            target_rows=target,
            actual_rows=already_present,
            already_present=already_present,
            tier1_latin=0,
            tier2_katakana=0,
            tier3_carrier=0,
        )

    needed = target - already_present
    rng = random.Random(seed)
    eligible = [
        i
        for i, r in enumerate(result)
        if i not in already_indices
        and PROTECTED_PLACEHOLDER_PREFIX not in r["input"]
        and PROTECTED_PLACEHOLDER_PREFIX not in r["output"]
    ]
    rng.shuffle(eligible)

    tier1_candidates: list[tuple[int, str, str]] = []
    tier2_candidates: list[tuple[int, str, str]] = []
    tier3_candidates: list[int] = []

    for idx in eligible:
        r = result[idx]
        rep1 = _try_replace_latin_span(r["input"], r["output"])
        if rep1 is not None:
            tier1_candidates.append((idx, rep1[0], rep1[1]))
            continue
        rep2 = _try_replace_katakana_span(r["input"], r["output"])
        if rep2 is not None:
            tier2_candidates.append((idx, rep2[0], rep2[1]))
            continue
        tier3_candidates.append(idx)

    tier1_used = 0
    tier2_used = 0
    tier3_used = 0

    for idx, new_in, new_out in tier1_candidates:
        if needed <= 0:
            break
        result[idx]["input"] = normalize_reading_for_zenz(new_in)
        result[idx]["output"] = new_out
        tier1_used += 1
        needed -= 1

    for idx, new_in, new_out in tier2_candidates:
        if needed <= 0:
            break
        result[idx]["input"] = normalize_reading_for_zenz(new_in)
        result[idx]["output"] = new_out
        tier2_used += 1
        needed -= 1

    for idx in tier3_candidates:
        if needed <= 0:
            break
        in_prefix, out_prefix = _CARRIER_PREFIXES[tier3_used % len(_CARRIER_PREFIXES)]
        result[idx]["input"] = normalize_reading_for_zenz(in_prefix + result[idx]["input"])
        result[idx]["output"] = out_prefix + result[idx]["output"]
        tier3_used += 1
        needed -= 1

    actual = already_present + tier1_used + tier2_used + tier3_used
    return result, PlaceholderStats(
        total_rows=total,
        target_rows=target,
        actual_rows=actual,
        already_present=already_present,
        tier1_latin=tier1_used,
        tier2_katakana=tier2_used,
        tier3_carrier=tier3_used,
    )


def encode_training_example(
    pair: Mapping[str, str],
    tokenizer: TokenizerLike,
    *,
    max_seq_len: int = DEFAULT_CONTEXT_SIZE,
    left_context_max_chars: int = DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    right_context_max_chars: int = DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
    end_token_id: int = ZENZ_END_TOKEN_ID,
) -> dict[str, list[int]] | None:
    """Encode one pair into input_ids, attention_mask, and output-only labels.

    Prompt tokens are masked with -100 so cross-entropy loss is computed only on
    the output tokens and the terminating token ID 3 ('</s>'). Prompt and target
    are tokenized separately and concatenated so BPE merges never cross the
    U+EE01 boundary, matching llama-server inference exactly.

    Returns None when the encoded sequence exceeds max_seq_len (rather than
    truncating off the terminating </s> token).
    """
    normalized_pair = dict(pair)
    normalized_pair["input"] = normalize_reading_for_zenz(str(pair["input"]))
    prompt = build_prompt_from_pair(
        normalized_pair,
        left_context_max_chars=left_context_max_chars,
        right_context_max_chars=right_context_max_chars,
    )
    output = str(pair["output"])

    prompt_ids = list(tokenizer.encode(prompt, add_special_tokens=False))
    target_ids = list(tokenizer.encode(output, add_special_tokens=False))
    if not prompt_ids or not target_ids:
        return None

    input_ids = prompt_ids + target_ids + [end_token_id]
    if len(input_ids) > max_seq_len:
        return None

    labels = ([-100] * len(prompt_ids)) + target_ids + [end_token_id]
    attention_mask = [1] * len(input_ids)
    return {
        "input_ids": input_ids,
        "attention_mask": attention_mask,
        "labels": labels,
    }


@dataclass(frozen=True)
class EncodedDataset:
    """Encoded causal-LM examples plus drop statistics."""

    examples: list[dict[str, list[int]]]
    total_input: int
    kept: int
    dropped_over_length: int
    dropped_empty: int


def encode_pairs_for_causal_lm(
    pairs: Sequence[Mapping[str, str]],
    tokenizer: TokenizerLike,
    *,
    max_seq_len: int = DEFAULT_CONTEXT_SIZE,
    left_context_max_chars: int = DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    right_context_max_chars: int = DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
    end_token_id: int = ZENZ_END_TOKEN_ID,
) -> EncodedDataset:
    """Encode a list of JSONL pairs with output-only loss masking."""
    examples: list[dict[str, list[int]]] = []
    dropped_over_length = 0
    dropped_empty = 0

    for pair in pairs:
        normalized_pair = dict(pair)
        normalized_pair["input"] = normalize_reading_for_zenz(str(pair["input"]))
        prompt = build_prompt_from_pair(
            normalized_pair,
            left_context_max_chars=left_context_max_chars,
            right_context_max_chars=right_context_max_chars,
        )
        prompt_ids = list(tokenizer.encode(prompt, add_special_tokens=False))
        target_ids = list(tokenizer.encode(str(pair["output"]), add_special_tokens=False))
        if not prompt_ids or not target_ids:
            dropped_empty += 1
            continue
        input_ids = prompt_ids + target_ids + [end_token_id]
        if len(input_ids) > max_seq_len:
            dropped_over_length += 1
            continue
        examples.append(
            {
                "input_ids": input_ids,
                "attention_mask": [1] * len(input_ids),
                "labels": ([-100] * len(prompt_ids)) + target_ids + [end_token_id],
            }
        )

    return EncodedDataset(
        examples=examples,
        total_input=len(pairs),
        kept=len(examples),
        dropped_over_length=dropped_over_length,
        dropped_empty=dropped_empty,
    )


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(
        description="Inspect JSONL training data and protected-placeholder mix counts."
    )
    ap.add_argument("--train", type=Path, required=True, help="Path to train.jsonl")
    ap.add_argument("--ratio", type=float, default=0.05)
    ap.add_argument("--seed", type=int, default=42)
    args = ap.parse_args(argv)
    rows = load_jsonl_pairs(args.train)
    _, stats = apply_protected_placeholder_mix(rows, ratio=args.ratio, seed=args.seed)
    print(
        f"Loaded {stats.total_rows} rows; placeholder rows: "
        f"{stats.actual_rows}/{stats.total_rows} ({stats.actual_ratio:.2%}) "
        f"[already={stats.already_present}, latin={stats.tier1_latin}, "
        f"katakana={stats.tier2_katakana}, carrier={stats.tier3_carrier}]"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
