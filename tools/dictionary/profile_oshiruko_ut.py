#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause
# Portions derived from Mozkey (koyasi777); BSD-3-Clause, see LICENSE

"""Profile and deduplicate Oshiruko optional UT (jawiki + neologd) entries.

Applies a weaker cost policy modeled after profile_personal_names.py so new
Wikipedia/NEologd entries remain available as candidates without displacing
established base/daily spellings or interfering with Mozc's number rewriter.
"""
from __future__ import annotations

import argparse
from collections import Counter
import dataclasses
import pathlib
import re
import sys
import unicodedata


@dataclasses.dataclass(frozen=True)
class Entry:
    key: str
    lid: int
    rid: int
    cost: int
    value: str


@dataclasses.dataclass(frozen=True)
class CostDecision:
    cost: int
    modifiers: tuple[str, ...]


URL_RE = re.compile(r"^(https?://|www\.)", re.IGNORECASE)
LEADING_DIGIT_RE = re.compile(r"^[0-9]+")

# Base cost policy for optional jawiki+neologd entries: shifted weaker than
# base/daily dictionary entries while preserving relative frequency ordering.
OSHIRUKO_COST_OFFSET = 6500
OSHIRUKO_BASE_COST = 14500
OSHIRUKO_EXISTING_READING_FLOOR = 16500
OSHIRUKO_EXISTING_READING_MARGIN = 1000
OSHIRUKO_MAX_COST = 20000

DANGEROUS_READING_SUFFIXES = (
    "したい",
    "について",
    "において",
    "によって",
    "として",
    "ように",
    "ために",
    "られる",
    "ました",
    "ません",
    "るな",
    "たい",
    "ない",
    "ます",
    "した",
    "して",
    "してる",
    "してた",
    "てる",
    "でる",
    "れる",
    "には",
    "にも",
    "では",
    "とは",
    "から",
    "まで",
    "より",
    "のに",
)


def configure_stdio() -> None:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    if hasattr(sys.stderr, "reconfigure"):
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")


def repo_root() -> pathlib.Path:
    return pathlib.Path(__file__).resolve().parents[2]


def normalize_text(text: str) -> str:
    return unicodedata.normalize("NFKC", text.strip())


def has_control_char(text: str) -> bool:
    return any(unicodedata.category(ch).startswith("C") for ch in text)


def is_symbol_or_punctuation_only(text: str) -> bool:
    has_visible = False
    for ch in text:
        if ch.isspace():
            continue
        has_visible = True
        cat = unicodedata.category(ch)
        if not (cat.startswith("P") or cat.startswith("S")):
            return False
    return has_visible


def has_symbol_or_punctuation(text: str) -> bool:
    for ch in text:
        cat = unicodedata.category(ch)
        if cat.startswith("P") or cat.startswith("S"):
            return True
    return False


def is_ascii_value(text: str) -> bool:
    return bool(text) and all(ord(ch) < 128 for ch in text)


def is_hiragana_text(text: str) -> bool:
    return bool(text) and all(
        "HIRAGANA" in unicodedata.name(ch, "") or ch == "ー" for ch in text
    )


def is_katakana_text(text: str) -> bool:
    return bool(text) and all(
        "KATAKANA" in unicodedata.name(ch, "") or ch == "ー" for ch in text
    )


def is_kana_only_value(text: str) -> bool:
    if not text:
        return False
    for ch in text:
        if ch == "ー":
            continue
        name = unicodedata.name(ch, "")
        if "HIRAGANA" in name or "KATAKANA" in name:
            continue
        return False
    return True


def has_dangerous_reading_suffix(key: str) -> bool:
    for suffix in DANGEROUS_READING_SUFFIXES:
        if key.endswith(suffix) and len(key) >= len(suffix) + 2:
            return True
    return False


def parse_system_line(line: str) -> Entry | None:
    cols = line.rstrip("\n\r").split("\t")
    if len(cols) != 5:
        return None
    key, lid_s, rid_s, cost_s, value = cols
    key = normalize_text(key)
    value = normalize_text(value)
    if not key or not value:
        return None
    try:
        return Entry(
            key=key,
            lid=int(lid_s),
            rid=int(rid_s),
            cost=int(cost_s),
            value=value,
        )
    except ValueError:
        return None


def load_base_dictionary_paths(root: pathlib.Path) -> list[pathlib.Path]:
    oss_dir = root / "src" / "data" / "dictionary_oss"
    paths = sorted(oss_dir.glob("dictionary[0-9][0-9].txt"))
    if not paths:
        raise FileNotFoundError(f"No dictionary0*.txt files found under {oss_dir}")
    return paths


def default_daily_paths(root: pathlib.Path) -> list[pathlib.Path]:
    profiled = root / "src" / "data" / "dictionary_koyasi" / "generated" / "profiled"
    return [
        profiled / "mozcdic-ut-daily.txt",
        profiled / "dic-nico-pixiv-delta.txt",
        profiled / "mozcdic-ut-personal-names-daily.txt",
        profiled / "koyasi-syntax-guard.txt",
    ]


def load_existing_index(
    paths: list[pathlib.Path],
) -> tuple[set[tuple[str, str]], dict[str, int]]:
    """Return (existing (key, value) pairs, max cost per existing reading).

    Fails closed if any required existing dictionary file is missing.
    """
    pairs: set[tuple[str, str]] = set()
    reading_max_cost: dict[str, int] = {}

    for path in paths:
        if not path.is_file():
            raise FileNotFoundError(f"Required existing dictionary missing: {path}")
        with path.open("r", encoding="utf-8-sig", errors="replace", newline="") as f:
            for line in f:
                entry = parse_system_line(line)
                if entry is None:
                    continue
                pairs.add((entry.key, entry.value))
                prev = reading_max_cost.get(entry.key)
                if prev is None or entry.cost > prev:
                    reading_max_cost[entry.key] = entry.cost

    return pairs, reading_max_cost


def reject_reason(
    entry: Entry,
    existing_pairs: set[tuple[str, str]],
    existing_readings: dict[str, int],
    seen_new: set[tuple[str, str]],
) -> str | None:
    if "\ufffd" in entry.key or "\ufffd" in entry.value:
        return "replacement_char"
    if has_control_char(entry.key) or has_control_char(entry.value):
        return "control_char"
    if URL_RE.search(entry.value):
        return "url"
    if is_symbol_or_punctuation_only(entry.value):
        return "symbol_only"

    pair = (entry.key, entry.value)
    if pair in existing_pairs:
        return "duplicate_existing"
    if pair in seen_new:
        return "duplicate_new"

    if entry.key == entry.value and is_hiragana_text(entry.value):
        return "same_hiragana_key_value"

    if is_kana_only_value(entry.value) and entry.key in existing_readings:
        return "kana_only_existing_reading"

    if LEADING_DIGIT_RE.match(entry.value) and entry.key in existing_readings:
        return "leading_digit_existing_reading"

    return None


def cost_for(entry: Entry, existing_reading_max_cost: int | None) -> CostDecision:
    modifiers: list[str] = []
    cost = max(entry.cost + OSHIRUKO_COST_OFFSET, OSHIRUKO_BASE_COST)
    if cost > entry.cost:
        modifiers.append("base_weaken")

    key_len = len(entry.key)
    if key_len <= 1:
        cost = max(cost + 5000, 19000)
        modifiers.append("short_reading_len_1")
    elif key_len == 2:
        cost = max(cost + 4000, 18000)
        modifiers.append("short_reading_len_2")
    elif key_len == 3:
        cost = max(cost + 3000, 17000)
        modifiers.append("short_reading_len_3")
    elif key_len == 4:
        cost = max(cost + 1500, 16000)
        modifiers.append("short_reading_len_4")

    if existing_reading_max_cost is not None:
        cost = max(
            cost + 1500,
            existing_reading_max_cost + OSHIRUKO_EXISTING_READING_MARGIN,
            OSHIRUKO_EXISTING_READING_FLOOR,
        )
        modifiers.append("existing_reading")

    if LEADING_DIGIT_RE.match(entry.value):
        cost = max(cost + 3000, 18000)
        modifiers.append("leading_digit_value")

    if is_hiragana_text(entry.value):
        cost += 2500
        modifiers.append("hiragana_value")
    elif is_katakana_text(entry.value):
        cost += 1000
        modifiers.append("katakana_value")
    elif is_kana_only_value(entry.value):
        cost += 1500
        modifiers.append("mixed_kana_value")

    if is_ascii_value(entry.value):
        cost += 1000
        modifiers.append("ascii_value")

    if has_symbol_or_punctuation(entry.value):
        cost += 1500
        modifiers.append("symbol_or_punctuation_value")

    if len(entry.value) >= 12:
        cost += 2000
        modifiers.append("long_value")

    if has_dangerous_reading_suffix(entry.key):
        cost += 3000
        modifiers.append("dangerous_reading_suffix")

    cost = max(0, min(cost, OSHIRUKO_MAX_COST))
    return CostDecision(cost=cost, modifiers=tuple(modifiers))


def profile_dictionary(
    input_path: pathlib.Path,
    output_path: pathlib.Path,
    existing_paths: list[pathlib.Path],
) -> Counter[str]:
    existing_pairs, existing_readings = load_existing_index(existing_paths)
    stats: Counter[str] = Counter()
    seen_new: set[tuple[str, str]] = set()

    output_path.parent.mkdir(parents=True, exist_ok=True)
    tmp_out = output_path.with_suffix(".txt.part")

    try:
        with input_path.open("r", encoding="utf-8-sig", errors="replace", newline="") as fin, \
             tmp_out.open("w", encoding="utf-8", newline="\n") as fout:
            for line in fin:
                stats["input"] += 1
                entry = parse_system_line(line)
                if entry is None:
                    stats["dropped_invalid_line"] += 1
                    continue

                reason = reject_reason(entry, existing_pairs, existing_readings, seen_new)
                if reason is not None:
                    stats[f"dropped_{reason}"] += 1
                    continue

                seen_new.add((entry.key, entry.value))
                decision = cost_for(entry, existing_readings.get(entry.key))
                if decision.cost > entry.cost:
                    stats["demoted"] += 1
                for mod in decision.modifiers:
                    stats[f"modifier_{mod}"] += 1

                fout.write(
                    f"{entry.key}\t{entry.lid}\t{entry.rid}\t{decision.cost}\t{entry.value}\n"
                )
                stats["kept"] += 1

        tmp_out.replace(output_path)
    finally:
        tmp_out.unlink(missing_ok=True)

    return stats


def print_stats(input_path: pathlib.Path, output_path: pathlib.Path, stats: Counter[str]) -> None:
    dropped = stats["input"] - stats["kept"]
    print(f"Input:   {input_path}")
    print(f"Output:  {output_path}")
    print(f"Summary: input={stats['input']}, kept={stats['kept']}, dropped={dropped}, demoted={stats['demoted']}")
    for key in sorted(stats):
        if key in ("input", "kept", "demoted"):
            continue
        print(f"  {key}: {stats[key]}")


def main(argv: list[str] | None = None) -> int:
    configure_stdio()
    root = repo_root()

    ap = argparse.ArgumentParser(
        description="Profile and deduplicate Oshiruko jawiki+neologd UT dictionary."
    )
    ap.add_argument("--input", type=pathlib.Path, required=True)
    ap.add_argument(
        "--output",
        type=pathlib.Path,
        default=root / "src" / "data" / "dictionary_koyasi" / "generated" / "oshiruko" / "mozcdic-ut-jawiki-neologd.txt",
    )
    ap.add_argument(
        "--existing",
        type=pathlib.Path,
        action="append",
        default=None,
        help="Explicit existing dictionary paths (defaults to dictionary0*.txt + daily files).",
    )
    args = ap.parse_args(argv)

    if not args.input.is_file():
        print(f"error: input file not found: {args.input}", file=sys.stderr)
        return 1

    if args.existing:
        existing_paths = list(args.existing)
    else:
        existing_paths = load_base_dictionary_paths(root) + default_daily_paths(root)

    try:
        stats = profile_dictionary(args.input, args.output, existing_paths)
    except (FileNotFoundError, OSError, ValueError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    print_stats(args.input, args.output, stats)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
