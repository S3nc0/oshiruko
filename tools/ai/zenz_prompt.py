#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause
# Portions derived from Mozkey (koyasi777) and Mozc; BSD-3-Clause, see LICENSE

"""Shared Zenz v3 / v3.2 prompt formatter and output sanitizer.

Mirrors Mozkey's C++ prompt builder (src/session/zenz_prompt_builder.cc) and
HTTP completion client (src/zenz_scorer/llama_http_client.cc) so training
data, Colab fine-tuning (C3), and local scoring stay byte-for-byte aligned
with runtime inference.

Usage:
  python3 tools/ai/zenz_prompt.py --reading きょうはいいてんきです --context こんにちは。
"""

from __future__ import annotations

import argparse
import functools
from pathlib import Path
import sys
from typing import Mapping

_REPO_ROOT = Path(__file__).resolve().parents[2]
if str(_REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(_REPO_ROOT))

MOZC_FULLWIDTH_ASCII_TSV = (
    _REPO_ROOT / "src/data/preedit/fullwidthascii-halfwidthascii.tsv"
)

# Private-use control markers matching src/session/zenz_prompt_builder.cc.
ZENZ_READING_BEGIN = "\uee00"        # U+EE00 (UTF-8: EE B8 80)
ZENZ_OUTPUT_BEGIN = "\uee01"         # U+EE01 (UTF-8: EE B8 81)
ZENZ_CONTEXT_BEGIN = "\uee02"        # U+EE02 (UTF-8: EE B8 82)
ZENZ_PROFILE_BEGIN = "\uee03"        # U+EE03 (UTF-8: EE B8 83)
ZENZ_TOPIC_BEGIN = "\uee04"          # U+EE04 (UTF-8: EE B8 84)
ZENZ_STYLE_BEGIN = "\uee05"          # U+EE05 (UTF-8: EE B8 85)
ZENZ_SETTINGS_BEGIN = "\uee06"       # U+EE06 (UTF-8: EE B8 86)
ZENZ_RIGHT_CONTEXT_BEGIN = "\uee07"  # U+EE07 (UTF-8: EE B8 87)

# Empirically verified against zenz-v3.2-small-Q5_K_M.gguf via llama-server:
# even though GGUF metadata reports eos_token_id=2 ("<s>"), the model emits
# token id 3 ("</s>") immediately after every completed conversion (logprob
# ~ -0.0003) and llama-server stops with stop_type="eos" on token id 3.
ZENZ_END_TOKEN = "</s>"
ZENZ_END_TOKEN_ID = 3

# Condition caps and runtime defaults (src/session/zenz_prompt_builder.cc,
# src/protocol/config.proto fields 1007, 1016, 1017).
MAX_CONDITION_CHARS = 64
DEFAULT_LEFT_CONTEXT_MAX_CHARS = 24
DEFAULT_RIGHT_CONTEXT_MAX_CHARS = 6
DEFAULT_N_PREDICT = 64
DEFAULT_CONTEXT_SIZE = 256
DEFAULT_MAX_OUTPUT_CHARS = 256

# Stop strings passed to llama-server /completion (llama_http_client.cc:722-727).
LLAMA_STOP_STRINGS: tuple[str, ...] = tuple(
    [chr(cp) for cp in range(0xEE00, 0xEE10)] + ["\n", "\r"]
)

# Output stop markers trimmed on post-processing (llama_http_client.cc:688-695).
OUTPUT_TRIM_MARKERS: tuple[str, ...] = tuple(
    [chr(cp) for cp in range(0xEE00, 0xEE10)]
    + ["<s>", "</s>", "<unk>", "<|endoftext|>", "\r", "\n"]
)

# Special-token literals rejected in training targets (NB 13).
FORBIDDEN_OUTPUT_LITERALS: tuple[str, ...] = (
    "<s>",
    "</s>",
    "<unk>",
    "<pad>",
    "[UNK]",
    "[PAD]",
    "<|endoftext|>",
)


def is_zenz_control_codepoint(cp: int) -> bool:
    """Return True for U+EE00..U+EE0F (Zenz private-use control range)."""
    return 0xEE00 <= cp <= 0xEE0F


def is_unsafe_control_codepoint(cp: int) -> bool:
    """Return True for ASCII C0 controls (< 0x20) and DEL (0x7F)."""
    return cp < 0x20 or cp == 0x7F


@functools.lru_cache(maxsize=1)
def _load_fullwidth_ascii_table() -> dict[int, str]:
    """Load Mozc's authoritative fullwidth-to-halfwidth ASCII rule table."""
    mapping: dict[str, str] = {}
    with MOZC_FULLWIDTH_ASCII_TSV.open(encoding="utf-8") as f:
        for line_no, raw in enumerate(f, start=1):
            line = raw.rstrip("\r\n")
            if not line:
                continue
            parts = line.split("\t")
            if len(parts) != 2 or len(parts[0]) != 1:
                raise ValueError(
                    f"{MOZC_FULLWIDTH_ASCII_TSV}:{line_no}: unexpected rule format"
                )
            mapping[parts[0]] = parts[1]
    return str.maketrans(mapping)


def fullwidth_ascii_to_halfwidth_ascii(text: str) -> str:
    """Convert full-width ASCII letters, digits, symbols, and space to half-width.

    Loaded directly from src/data/preedit/fullwidthascii-halfwidthascii.tsv so
    readings match Mozc's Composer::GetQueryForConversion
    (src/composer/composer.cc:272-276) exactly. Preserves Latin letter case.
    """
    return text.translate(_load_fullwidth_ascii_table())


def normalize_reading_for_zenz(reading: str) -> str:
    """Normalize a reading to the exact form Mozkey sends into Zenz prompts.

    Applies Mozc's FullWidthAsciiToHalfWidthAscii (from
    src/data/preedit/fullwidthascii-halfwidthascii.tsv) followed by
    ZenzPromptBuilder::HiraganaToKatakana (U+3041..U+3096 only).
    """
    return hiragana_to_katakana(fullwidth_ascii_to_halfwidth_ascii(reading))


def hiragana_to_katakana(text: str) -> str:
    """Convert Hiragana U+3041..U+3096 (ぁ..ゖ) to Katakana U+30A1..U+30F6.

    Matches ZenzPromptBuilder::HiraganaToKatakana in
    src/session/zenz_prompt_builder.cc exactly (iteration marks ゝゞ and
    Latin letter case are intentionally left unchanged).
    """
    out: list[str] = []
    for ch in text:
        cp = ord(ch)
        if 0x3041 <= cp <= 0x3096:
            out.append(chr(cp + 0x60))
        else:
            out.append(ch)
    return "".join(out)


def validate_training_output(output: str) -> str | None:
    """Return a rejection reason if output contains control chars or special tokens."""
    if not output:
        return "empty_output"
    if "\ufffd" in output:
        return "replacement_char"
    for ch in output:
        cp = ord(ch)
        if is_zenz_control_codepoint(cp):
            return "zenz_control_char"
        if is_unsafe_control_codepoint(cp):
            return "control_char"
    for lit in FORBIDDEN_OUTPUT_LITERALS:
        if lit in output:
            return "special_token_literal"
    return None


def sanitize_condition_text(text: str, max_chars: int = 0) -> str:
    """Sanitize a context or condition field identically to C++.

    - Strips U+EE00..U+EE0F.
    - Replaces \\t, \\n, \\r with single ASCII space ' '.
    - Drops all other ASCII control characters (< 0x20 or 0x7F).
    - Truncates to max_chars Unicode codepoints when max_chars > 0.
    """
    out: list[str] = []
    for ch in text:
        if max_chars > 0 and len(out) >= max_chars:
            break
        cp = ord(ch)
        if is_zenz_control_codepoint(cp):
            continue
        if is_unsafe_control_codepoint(cp):
            if ch in ("\t", "\n", "\r"):
                out.append(" ")
            continue
        out.append(ch)
    return "".join(out)


def trim_left_context(
    text: str, max_chars: int | None = DEFAULT_LEFT_CONTEXT_MAX_CHARS
) -> str:
    """Keep at most the trailing max_chars characters of left context.

    Passing max_chars=None keeps the full text; max_chars <= 0 returns "".
    """
    if not text:
        return ""
    if max_chars is None:
        return text
    if max_chars <= 0:
        return ""
    return text[-max_chars:]


def trim_right_context(
    text: str, max_chars: int | None = DEFAULT_RIGHT_CONTEXT_MAX_CHARS
) -> str:
    """Keep at most the leading max_chars characters of right context.

    Passing max_chars=None keeps the full text; max_chars <= 0 returns "".
    """
    if not text:
        return ""
    if max_chars is None:
        return text
    if max_chars <= 0:
        return ""
    return text[:max_chars]


def build_prompt(
    reading: str,
    *,
    left_context: str = "",
    right_context: str = "",
    profile: str = "",
    topic: str = "",
    style: str = "",
    settings: str = "",
) -> str:
    """Build a Zenz v3 / v3.2 prompt matching ZenzPromptBuilder::Build.

    Exact order:
      U+EE02 + left_context
      [+ U+EE07 + right_context]
      [+ U+EE03 + profile]
      [+ U+EE04 + topic]
      [+ U+EE05 + style]
      [+ U+EE06 + settings]
      + U+EE00 + hiragana_to_katakana(reading)
      + U+EE01

    U+EE02 is always emitted even when left_context is empty.
    """
    left = sanitize_condition_text(left_context, 0)
    right = sanitize_condition_text(right_context, 0)
    prof = sanitize_condition_text(profile, MAX_CONDITION_CHARS)
    top = sanitize_condition_text(topic, MAX_CONDITION_CHARS)
    sty = sanitize_condition_text(style, MAX_CONDITION_CHARS)
    sett = sanitize_condition_text(settings, MAX_CONDITION_CHARS)
    reading_kata = hiragana_to_katakana(reading)

    parts = [ZENZ_CONTEXT_BEGIN, left]
    if right:
        parts.extend((ZENZ_RIGHT_CONTEXT_BEGIN, right))
    if prof:
        parts.extend((ZENZ_PROFILE_BEGIN, prof))
    if top:
        parts.extend((ZENZ_TOPIC_BEGIN, top))
    if sty:
        parts.extend((ZENZ_STYLE_BEGIN, sty))
    if sett:
        parts.extend((ZENZ_SETTINGS_BEGIN, sett))
    parts.extend((ZENZ_READING_BEGIN, reading_kata, ZENZ_OUTPUT_BEGIN))
    return "".join(parts)


def build_prompt_from_pair(
    pair: Mapping[str, str],
    *,
    left_context_max_chars: int | None = None,
    right_context_max_chars: int | None = None,
) -> str:
    """Build a Zenz prompt from a training/eval JSONL record.

    Expected keys:
      - "input": reading (katakana or hiragana)
      - "context": optional left context (default "")
      - "right_context", "profile", "topic", "style", "settings": optional
    """
    left = trim_left_context(pair.get("context", ""), left_context_max_chars)
    right = trim_right_context(
        pair.get("right_context", ""), right_context_max_chars
    )
    return build_prompt(
        pair["input"],
        left_context=left,
        right_context=right,
        profile=pair.get("profile", ""),
        topic=pair.get("topic", ""),
        style=pair.get("style", ""),
        settings=pair.get("settings", ""),
    )


def build_training_example(
    pair: Mapping[str, str],
    *,
    left_context_max_chars: int | None = None,
    right_context_max_chars: int | None = None,
    end_token: str = ZENZ_END_TOKEN,
) -> tuple[str, str]:
    """Return (prompt, full_text) for causal-LM fine-tuning.

    full_text is ``prompt + pair["output"] + end_token``. Training code should
    compute cross-entropy loss only on the tokens after ``prompt``.
    """
    prompt = build_prompt_from_pair(
        pair,
        left_context_max_chars=left_context_max_chars,
        right_context_max_chars=right_context_max_chars,
    )
    return prompt, f"{prompt}{pair['output']}{end_token}"


def trim_zenz_output(
    text: str, max_output_chars: int = DEFAULT_MAX_OUTPUT_CHARS
) -> str:
    """Trim raw llama-server completion output identically to llama_http_client.cc."""
    end = len(text)
    for marker in OUTPUT_TRIM_MARKERS:
        pos = text.find(marker)
        if pos != -1 and pos < end:
            end = pos
    trimmed = text[:end].strip(" \t\r\n")
    if max_output_chars > 0:
        return trimmed[:max_output_chars]
    return trimmed


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(
        description="Format a Zenz v3/v3.2 prompt from command-line fields."
    )
    ap.add_argument("--reading", required=True)
    ap.add_argument("--context", default="")
    ap.add_argument("--right-context", default="")
    ap.add_argument("--profile", default="")
    ap.add_argument("--topic", default="")
    ap.add_argument("--style", default="")
    ap.add_argument("--settings", default="")
    ap.add_argument("--repr", action="store_true", help="Print Python repr()")
    args = ap.parse_args(argv)
    prompt = build_prompt(
        args.reading,
        left_context=args.context,
        right_context=args.right_context,
        profile=args.profile,
        topic=args.topic,
        style=args.style,
        settings=args.settings,
    )
    print(repr(prompt) if args.repr else prompt)
    return 0


if __name__ == "__main__":
    sys.exit(main())
