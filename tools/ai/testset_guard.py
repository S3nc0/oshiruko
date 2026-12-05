#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Test-set TSV loaders, shared sentence splitter, and strict overlap guard.

Used by both make_japanese_pairs.py and log_to_pairs.py to guarantee that no
evaluation sentence leaks into train.jsonl or check.jsonl, and by the scoring
scripts to parse testset.tsv, general.tsv, and english.tsv consistently.

Usage:
  python3 tools/ai/testset_guard.py --pairs pairs/train.jsonl --testset testset.tsv
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import re
import sys
import unicodedata
from typing import Iterable, Mapping, Sequence

_REPO_ROOT = Path(__file__).resolve().parents[2]
if str(_REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(_REPO_ROOT))

_SENTENCE_TERMINATORS = frozenset("。！？")
_TRAILING_CLOSERS = frozenset("」』）】〉》”’)]\"")
_CLAUSE_SPLIT_RE = re.compile(r"[、，,]")
_ZERO_WIDTH_CHARS = frozenset("\u200b\u200c\u200d\u2060\ufeff")

DEFAULT_MIN_OVERLAP_CHARS = 8
DEFAULT_MIN_CLAUSE_CHARS = 4


@dataclass(frozen=True)
class JapaneseTestRow:
    line_no: int
    reading: str
    expected: str
    category: str
    context: str = ""
    right_context: str = ""
    source_path: Path | None = None


@dataclass(frozen=True)
class JapaneseTestSet:
    rows: list[JapaneseTestRow]
    has_right_context_column: bool


@dataclass(frozen=True)
class EnglishTestRow:
    line_no: int
    typed: str
    expected: str
    kind: str
    source_path: Path | None = None


@dataclass(frozen=True)
class OverlapMatch:
    pair_index: int
    testset_path: Path
    testset_line_no: int
    reason: str
    source_location: str = ""


class TestsetOverlapError(RuntimeError):
    """Raised when one or more training pairs overlap with a test set."""

    def __init__(self, matches: Sequence[OverlapMatch]) -> None:
        self.matches = list(matches)
        preview = ", ".join(
            f"{m.source_location or f'pair#{m.pair_index}'} <-> {m.testset_path}:{m.testset_line_no} ({m.reason})"
            for m in self.matches[:10]
        )
        suffix = "" if len(self.matches) <= 10 else f" (+{len(self.matches) - 10} more)"
        super().__init__(
            f"OVERLAP DETECTED: {len(self.matches)} training pair(s) overlap with test set(s): "
            f"{preview}{suffix}. Refusing to write training data."
        )


def split_paragraphs_and_sentences(text: str) -> list[list[str]]:
    """Split text into paragraphs, each containing sentences split at 。！？.

    Blank lines break paragraphs. Within a paragraph, each non-empty line is
    split at 。！？ so standalone English/code lines never glue onto adjacent
    Japanese sentences, while multi-line Japanese paragraphs retain context.
    """
    paragraphs: list[list[str]] = []
    raw_paragraphs = re.split(r"\n\s*\n+", text)
    for raw_para in raw_paragraphs:
        sentences: list[str] = []
        for raw_line in raw_para.splitlines():
            line = raw_line.strip()
            if not line:
                continue
            buf: list[str] = []
            i = 0
            n = len(line)
            while i < n:
                ch = line[i]
                buf.append(ch)
                if ch in _SENTENCE_TERMINATORS:
                    i += 1
                    while i < n and (
                        line[i] in _SENTENCE_TERMINATORS or line[i] in _TRAILING_CLOSERS
                    ):
                        buf.append(line[i])
                        i += 1
                    sent = "".join(buf).strip()
                    if sent:
                        sentences.append(sent)
                    buf = []
                    continue
                i += 1
            rem = "".join(buf).strip()
            if rem:
                sentences.append(rem)
        if sentences:
            paragraphs.append(sentences)
    return paragraphs


def canonical_overlap_key(text: str) -> str:
    """Build a canonical overlap key: NFKC, casefold, drop whitespace/punct/controls.

    Normalizes full-width/half-width letters, digits, and katakana, ignores
    letter case, removes spaces, zero-width characters, and all Unicode
    punctuation so cosmetic variants of the same sentence match reliably.
    """
    norm = unicodedata.normalize("NFKC", text).casefold()
    out: list[str] = []
    for ch in norm:
        if ch in _ZERO_WIDTH_CHARS or ch.isspace():
            continue
        cat = unicodedata.category(ch)
        if cat[0] in ("Z", "C", "P"):
            continue
        out.append(ch)
    return "".join(out)


def load_japanese_testset_with_meta(path: Path) -> JapaneseTestSet:
    """Load Japanese evaluation TSV and record whether a right_context column exists.

    Supported columns:
      reading<TAB>expected<TAB>category[<TAB>context[<TAB>right_context]]
    """
    rows: list[JapaneseTestRow] = []
    has_right_context = False
    first_data_seen = False

    with path.open(encoding="utf-8-sig") as f:
        for line_no, raw in enumerate(f, start=1):
            line = raw.rstrip("\r\n")
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) < 3:
                raise ValueError(
                    f"{path}:{line_no}: expected at least 3 tab-separated columns "
                    f"(reading, expected, category), got {len(parts)}"
                )
            reading = parts[0].strip()
            expected = parts[1].strip()
            category = parts[2].strip()
            context = parts[3].strip() if len(parts) >= 4 else ""
            right_context = parts[4].strip() if len(parts) >= 5 else ""

            if (
                not first_data_seen
                and reading.lower() == "reading"
                and expected.lower() == "expected"
            ):
                first_data_seen = True
                if len(parts) >= 5 and parts[4].strip().lower() == "right_context":
                    has_right_context = True
                continue
            first_data_seen = True

            if len(parts) >= 5 and right_context:
                has_right_context = True

            if not reading or not expected:
                raise ValueError(
                    f"{path}:{line_no}: reading and expected must be non-empty"
                )
            rows.append(
                JapaneseTestRow(
                    line_no=line_no,
                    reading=reading,
                    expected=expected,
                    category=category or "uncategorized",
                    context=context,
                    right_context=right_context,
                    source_path=path,
                )
            )

    if not rows:
        raise ValueError(f"{path}: test set contains 0 rows")

    return JapaneseTestSet(rows=rows, has_right_context_column=has_right_context)


def load_japanese_testset(path: Path) -> list[JapaneseTestRow]:
    """Load a Japanese evaluation TSV: reading<TAB>expected<TAB>category[<TAB>context[<TAB>right_context]]."""
    return load_japanese_testset_with_meta(path).rows


def load_english_testset(path: Path) -> list[EnglishTestRow]:
    """Load an English evaluation TSV: typed<TAB>expected<TAB>kind."""
    valid_kinds = {"completion", "typo", "next-word"}
    rows: list[EnglishTestRow] = []
    first_data_seen = False

    with path.open(encoding="utf-8-sig") as f:
        for line_no, raw in enumerate(f, start=1):
            line = raw.rstrip("\r\n")
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) < 3:
                raise ValueError(
                    f"{path}:{line_no}: expected 3 tab-separated columns "
                    f"(typed, expected, kind), got {len(parts)}"
                )
            typed = parts[0]
            expected = parts[1].strip()
            kind = parts[2].strip().lower()
            if (
                not first_data_seen
                and typed.strip().lower() == "typed"
                and expected.lower() == "expected"
            ):
                first_data_seen = True
                continue
            first_data_seen = True
            if kind not in valid_kinds:
                raise ValueError(
                    f"{path}:{line_no}: unknown kind {kind!r}; expected one of {sorted(valid_kinds)}"
                )
            if not typed.strip() or not expected:
                raise ValueError(
                    f"{path}:{line_no}: typed and expected must be non-empty"
                )
            rows.append(
                EnglishTestRow(
                    line_no=line_no,
                    typed=typed,
                    expected=expected,
                    kind=kind,
                    source_path=path,
                )
            )

    if not rows:
        raise ValueError(f"{path}: test set contains 0 rows")

    return rows


def find_testset_overlaps(
    pairs: Iterable[Mapping[str, str]],
    testset_paths: Sequence[Path],
    *,
    min_overlap_chars: int = DEFAULT_MIN_OVERLAP_CHARS,
    check_clauses: bool = False,
    min_clause_chars: int = DEFAULT_MIN_CLAUSE_CHARS,
    raw_contexts: Sequence[str] | None = None,
    source_locations: Sequence[str] | None = None,
) -> list[OverlapMatch]:
    """Return every overlap between candidate training pairs and test-set files.

    Checks NFKC+casefold+punctuation/whitespace-stripped canonical keys:
      - Exact match on full test row or any sentence split from a multi-sentence
        test row.
      - Containment in BOTH directions (test inside pair, or pair inside test)
        whenever the shorter canonical string has length >= min_overlap_chars.
      - Checks output, context, right_context, and optional untrimmed
        raw_contexts (pre-24-char cut).
      - When check_clauses=True (off by default), also splits test sentences at
        、 / ， / , and matches clauses of length >= min_clause_chars.
    """
    if not testset_paths:
        return []

    exact_targets: dict[str, tuple[Path, int]] = {}
    containment_targets: list[tuple[str, Path, int]] = []
    clause_targets: dict[str, tuple[Path, int]] = {}
    seen_containment: set[str] = set()

    for ts_path in testset_paths:
        for row in load_japanese_testset(ts_path):
            full_key = canonical_overlap_key(row.expected)
            if full_key:
                exact_targets.setdefault(full_key, (ts_path, row.line_no))
                if len(full_key) >= min_overlap_chars and full_key not in seen_containment:
                    seen_containment.add(full_key)
                    containment_targets.append((full_key, ts_path, row.line_no))

            # Split multi-sentence test rows using the same sentence splitter.
            for para in split_paragraphs_and_sentences(row.expected):
                for sent in para:
                    sent_key = canonical_overlap_key(sent)
                    if sent_key:
                        exact_targets.setdefault(sent_key, (ts_path, row.line_no))
                        if (
                            len(sent_key) >= min_overlap_chars
                            and sent_key not in seen_containment
                        ):
                            seen_containment.add(sent_key)
                            containment_targets.append((sent_key, ts_path, row.line_no))

                    if check_clauses:
                        for piece in _CLAUSE_SPLIT_RE.split(sent):
                            clause_key = canonical_overlap_key(piece)
                            if len(clause_key) >= min_clause_chars:
                                clause_targets.setdefault(
                                    clause_key, (ts_path, row.line_no)
                                )

    def _match_field(
        pair_idx: int, field_name: str, text: str, src_loc: str
    ) -> OverlapMatch | None:
        key = canonical_overlap_key(text)
        if not key:
            return None

        if key in exact_targets:
            ts_path, line_no = exact_targets[key]
            return OverlapMatch(
                pair_idx, ts_path, line_no, f"{field_name} canonical match", src_loc
            )

        if check_clauses and key in clause_targets:
            ts_path, line_no = clause_targets[key]
            return OverlapMatch(
                pair_idx, ts_path, line_no, f"{field_name} clause match", src_loc
            )

        if len(key) >= min_overlap_chars:
            for t_key, ts_path, line_no in containment_targets:
                if t_key in key:
                    return OverlapMatch(
                        pair_idx,
                        ts_path,
                        line_no,
                        f"{field_name} contains test sentence",
                        src_loc,
                    )
                if key in t_key:
                    return OverlapMatch(
                        pair_idx,
                        ts_path,
                        line_no,
                        f"{field_name} contained in test sentence",
                        src_loc,
                    )

        return None

    matches: list[OverlapMatch] = []
    for idx, pair in enumerate(pairs):
        src_loc = (
            source_locations[idx]
            if source_locations is not None and idx < len(source_locations)
            else ""
        )
        fields_to_check: list[tuple[str, str]] = [
            ("output", pair.get("output", "")),
            ("context", pair.get("context", "")),
        ]
        if raw_contexts is not None and idx < len(raw_contexts) and raw_contexts[idx]:
            fields_to_check.append(("raw_context", raw_contexts[idx]))
        if pair.get("right_context"):
            fields_to_check.append(("right_context", pair["right_context"]))

        for field_name, value in fields_to_check:
            hit = _match_field(idx, field_name, value, src_loc)
            if hit is not None:
                matches.append(hit)
                break

    return matches


def assert_no_testset_overlap(
    pairs: Iterable[Mapping[str, str]],
    testset_paths: Sequence[Path],
    *,
    min_overlap_chars: int = DEFAULT_MIN_OVERLAP_CHARS,
    check_clauses: bool = False,
    min_clause_chars: int = DEFAULT_MIN_CLAUSE_CHARS,
    raw_contexts: Sequence[str] | None = None,
    source_locations: Sequence[str] | None = None,
) -> None:
    """Raise TestsetOverlapError loudly if any pair overlaps any test set."""
    if not testset_paths:
        raise ValueError("At least one test set path is required for overlap checking")
    matches = find_testset_overlaps(
        pairs,
        testset_paths,
        min_overlap_chars=min_overlap_chars,
        check_clauses=check_clauses,
        min_clause_chars=min_clause_chars,
        raw_contexts=raw_contexts,
        source_locations=source_locations,
    )
    if matches:
        raise TestsetOverlapError(matches)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(
        description="Verify JSONL training pairs have zero overlap with test sets."
    )
    ap.add_argument(
        "--pairs",
        type=Path,
        action="append",
        required=True,
        help="Path to train.jsonl or check.jsonl (repeatable)",
    )
    ap.add_argument(
        "--testset",
        type=Path,
        action="append",
        required=True,
        help="Path to testset.tsv or general.tsv (repeatable)",
    )
    ap.add_argument(
        "--min-overlap-chars",
        type=int,
        default=DEFAULT_MIN_OVERLAP_CHARS,
        help=f"Min canonical length for bidirectional containment checks (default {DEFAULT_MIN_OVERLAP_CHARS})",
    )
    ap.add_argument(
        "--check-clause-overlap",
        action="store_true",
        help="Also split test sentences at 、/，/, and flag matching clauses (off by default)",
    )
    args = ap.parse_args(argv)

    all_pairs: list[dict[str, str]] = []
    source_locations: list[str] = []
    for p in args.pairs:
        with p.open(encoding="utf-8-sig") as f:
            for line_no, line in enumerate(f, start=1):
                line = line.strip()
                if line:
                    all_pairs.append(json.loads(line))
                    source_locations.append(f"{p}:{line_no}")

    try:
        assert_no_testset_overlap(
            all_pairs,
            args.testset,
            min_overlap_chars=args.min_overlap_chars,
            check_clauses=args.check_clause_overlap,
            source_locations=source_locations,
        )
    except (TestsetOverlapError, ValueError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2

    print(
        f"OK: {len(all_pairs)} pair(s) checked against {len(args.testset)} test set(s); 0 overlaps."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
