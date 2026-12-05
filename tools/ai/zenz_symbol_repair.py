#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause
# Portions derived from Mozkey (koyasi777) and Mozc; BSD-3-Clause, see LICENSE

"""Python port of ZenzOutputValidator::RepairUserControlledSymbols.

The IME repairs some symbols of the model's answer before showing it
(src/session/session.cc calls src/session/zenz_output_validator.cc). The scorer
runs the same steps so that it counts exactly what the IME would show.

This is NOT the reading-side width table. Readings use
fullwidthascii-halfwidthascii.tsv (see zenz_prompt.py), which covers many
symbols the IME never repairs afterwards (％ ＋ − ／ ￥ and more).

tools/ai/tests/test_review3_regressions.py compares this file with the groups
in the C++ source and with the compiled C++ functions.

Usage:
  Imported as a library by tools/ai/score_japanese.py.
"""

from __future__ import annotations

# RestoreUserVisibleSymbolStyle: (variants, avoid_ascii_token_fallback_when_widening).
STYLE_GROUPS: tuple[tuple[str, bool], ...] = (
    ("~～〜", False),
    ("(（", True),
    (")）", True),
    ("[［", True),
    ("]］", True),
    ("{｛", True),
    ("}｝", True),
    ("!！", False),
    ("?？", False),
    (":：", True),
    (";；", True),
    (",，", True),
    (".．", True),
)

# UserControlledTrailingSymbolGroups.
TRAILING_GROUPS: tuple[str, ...] = ("!！", "?？", ".．。", "~～〜", "…‥")

_ASCII_TOKEN_CHARS = frozenset(
    "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-.+#/\\"
)


def _restore_group(source: str, value: str, variants: str, avoid_widening: bool) -> str:
    """RestoreSymbolGroupStyle."""
    source_counts = [source.count(v) for v in variants]
    value_counts = [value.count(v) for v in variants]
    missing = [max(0, s - z) for s, z in zip(source_counts, value_counts)]
    excess = [max(0, z - s) for s, z in zip(source_counts, value_counts)]
    if not any(missing):
        return value
    single_style = sum(1 for c in source_counts if c) == 1

    out: list[str] = []
    for i, ch in enumerate(value):
        current = variants.find(ch)
        target = -1
        if current >= 0:
            at_same_position = variants.find(source[i]) if i < len(source) else -1
            if (
                at_same_position >= 0
                and at_same_position != current
                and missing[at_same_position] > 0
            ):
                target = at_same_position
            elif excess[current] > 0 and single_style:
                near_ascii = any(
                    c in _ASCII_TOKEN_CHARS
                    for c in value[max(0, i - 1) : i] + value[i + 1 : i + 2]
                )
                for j, variant in enumerate(variants):
                    if missing[j] <= 0:
                        continue
                    widening = ch.isascii() and not variant.isascii()
                    if avoid_widening and widening and near_ascii:
                        continue
                    target = j
                    break
        if target < 0:
            out.append(ch)
            continue
        out.append(variants[target])
        missing[target] -= 1
        if excess[current] > 0:
            excess[current] -= 1
    return "".join(out)


def restore_user_visible_symbol_style(key: str, mozc_value: str, zenz_value: str) -> str:
    """RestoreUserVisibleSymbolStyle."""
    for variants, avoid_widening in STYLE_GROUPS:
        for source in (key, mozc_value):
            if any(v in source for v in variants):
                zenz_value = _restore_group(source, zenz_value, variants, avoid_widening)
                break
    return zenz_value


def _trailing_group(ch: str) -> int:
    return next((i for i, g in enumerate(TRAILING_GROUPS) if ch in g), -1)


def _trailing_counts(text: str) -> list[int]:
    counts = [0] * len(TRAILING_GROUPS)
    for ch in reversed(text):
        group = _trailing_group(ch)
        if group < 0:
            break
        counts[group] += 1
    return counts


def suppress_unrequested_trailing_symbols(
    key: str, mozc_value: str, zenz_value: str
) -> str:
    """SuppressUnrequestedTrailingSymbols."""
    allowed = [
        max(k, m) for k, m in zip(_trailing_counts(key), _trailing_counts(mozc_value))
    ]
    counts = _trailing_counts(zenz_value)
    kept = list(zenz_value)
    for i in range(len(zenz_value) - 1, -1, -1):
        group = _trailing_group(zenz_value[i])
        if group < 0:
            break
        if counts[group] > allowed[group]:
            kept[i] = ""
            counts[group] -= 1
    return "".join(kept)


def repair_user_controlled_symbols(key: str, mozc_value: str, zenz_value: str) -> str:
    """RepairUserControlledSymbols."""
    restored = restore_user_visible_symbol_style(key, mozc_value, zenz_value)
    return suppress_unrequested_trailing_symbols(key, mozc_value, restored)


def preedit_in_expected_style(reading: str, expected: str) -> str:
    """Return the reading as an owner who wants ``expected`` would have typed it.

    The IME takes the symbol style from the visible preedit. A test file may
    write the same reading with half-width symbols, so each repairable symbol
    takes the style it has in ``expected``, in order of appearance.
    """
    chars = list(reading)
    for variants, _ in STYLE_GROUPS:
        wanted = [c for c in expected if c in variants]
        if not wanted:
            continue
        positions = [i for i, c in enumerate(chars) if c in variants]
        for n, i in enumerate(positions):
            chars[i] = wanted[min(n, len(wanted) - 1)]
    return "".join(chars)
