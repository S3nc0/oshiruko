#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Convert IME typing logs into Zenz v3/v3.2 training pairs.

Reads every typing-*.jsonl file in --log-dir, drops conversions that were
undone ({"revert": id}), normalizes readings with Mozc's
fullwidthascii-halfwidthascii.tsv and U+3041..U+3096 katakana conversion
(leaving outputs as written), trims context lengths to runtime defaults, drops
excluded words, invalid outputs, and duplicates, enforces a strict overlap
check against --testset (unless --no-testset-check is passed; pass
--drop-overlaps to drop overlapping rows instead of stopping), refuses to
overwrite existing output files without --force, and writes owner-only files
(0600, and 0700 for newly created output directories):

  train.jsonl  95% of pairs  {"context", "input", "output"}
  check.jsonl   5% of pairs  (stable SHA-1 hold-out keyed on input+output only)

English-mode log entries are not yet emitted by the IME (A2/B1 have not
defined the English log schema). Entries marked non-Japanese (e.g.
{"mode": "en"}) or lacking a Japanese "reading" field are counted and skipped
for now; once the English typing-log format exists, extend load_entries().

The IME writes the log encrypted (one record per line, see
docs/typing_logger.md). Pass --reader with the typing_log_reader program
built from src/rewriter: it is started once for all encrypted files, so macOS
asks at most once per key in a run, and the plain lines stay in memory;
nothing plain is written to disk. Files written before encryption are read as
they are.

Usage:
  python3 tools/ai/log_to_pairs.py \\
    --reader src/bazel-bin/rewriter/typing_log_reader \\
    --log-dir "~/Library/Application Support/Mozc/typing_log" \\
    --out ~/ime/pairs/typing-log \\
    --exclude ~/ime/exclude.txt \\
    --testset ~/ime/testset/testset.tsv \\
    --testset ~/ime/testset/general.tsv
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from typing import Sequence

_REPO_ROOT = Path(__file__).resolve().parents[2]
if str(_REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(_REPO_ROOT))

from tools.ai.testset_guard import (
    DEFAULT_MIN_OVERLAP_CHARS,
    TestsetOverlapError,
    assert_no_testset_overlap,
    find_testset_overlaps,
)
from tools.ai.zenz_prompt import (
    DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
    hiragana_to_katakana,
    normalize_reading_for_zenz,
    sanitize_condition_text,
    trim_left_context,
    trim_right_context,
    validate_training_output,
)

DEFAULT_LOG_DIR = Path.home() / "Library/Application Support/Mozc/typing_log"

# One encrypted record (src/rewriter/typing_log_crypto.h).
_RECORD_RE = re.compile(
    rb'^\{"enc":[0-9]+,"key":"[0-9a-f]{16}","seq":[1-9][0-9]{0,19},'
    rb'"data":"[A-Za-z0-9+/]+={0,2}"\}\r?\n?$'
)
# The form of a record with any digits as "seq". A line of this form that is
# not a valid record (seq 0, a leading zero, more than 20 digits, above
# 2^64-1) was changed by hand: it is counted as damaged, never read as text.
_RECORD_FORM_RE = re.compile(
    rb'^\{"enc":[0-9]+,"key":"[0-9a-f]{16}","seq":[0-9]+,'
    rb'"data":"[A-Za-z0-9+/]+={0,2}"\}\r?\n?$'
)
_SEQ_RE = re.compile(rb'"seq":([0-9]+),')
_MAX_SEQ = 2**64 - 1
# typing_log_reader exit codes: 3 = some lines had no usable key.
_READER_MISSING_KEY = 3


class EncryptedLogError(Exception):
    """An encrypted log file was found, but no --reader was given."""


class ReaderError(Exception):
    """The reader program failed."""


def _split_lines(data: bytes) -> list[bytes]:
    """Like iterating over a binary file: split after each b"\\n" only."""
    parts = data.split(b"\n")
    lines = [part + b"\n" for part in parts[:-1]]
    if parts[-1]:
        lines.append(parts[-1])
    return lines


def _is_encrypted(lines: list[bytes]) -> bool:
    return any(_RECORD_FORM_RE.match(line) for line in lines)


def _is_damaged_record(line: bytes) -> bool:
    """A record line whose "seq" the writer never makes."""
    if not _RECORD_FORM_RE.match(line):
        return False
    if not _RECORD_RE.match(line):
        return True  # 0, a leading zero or more than 20 digits.
    m = _SEQ_RE.search(line)
    return m is None or int(m.group(1)) > _MAX_SEQ


def _read_encrypted(
    paths: list[Path], reader: Path
) -> dict[Path, list[tuple[int, bytes]]]:
    """Plain lines of every encrypted file, from one run of `reader`.

    One run reads each key from the Keychain once, so macOS asks at most once
    per key. The output (`<file index>\\t<line number>\\t<text>`) is kept in
    memory only; the reader's own messages (counts, missing keys, missing or
    repeated lines) go to stderr.
    """
    proc = subprocess.run(
        [str(reader), "--with-source", *[str(p) for p in paths]],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE,
        check=False,
    )
    if proc.returncode == _READER_MISSING_KEY:
        print(
            "WARNING: some encrypted lines could not be read (key missing or "
            "not allowed); they are skipped.",
            file=sys.stderr,
        )
    elif proc.returncode != 0:
        raise ReaderError(f"{reader} failed (exit {proc.returncode})")
    out: dict[Path, list[tuple[int, bytes]]] = {p: [] for p in paths}
    for line in _split_lines(proc.stdout):
        parts = line.split(b"\t", 2)
        if len(parts) != 3 or not parts[0].isdigit() or not parts[1].isdigit():
            raise ReaderError(f"{reader} printed a line of an unknown form")
        index = int(parts[0])
        if index >= len(paths):
            raise ReaderError(f"{reader} printed a line of an unknown file")
        out[paths[index]].append((int(parts[1]), parts[2]))
    return out


def _stable_split_bucket(reading_kata: str, output: str) -> int:
    """Hash only (input, output) so context/seed changes never move hold-out rows."""
    payload = json.dumps((reading_kata, output), ensure_ascii=False)
    return int(hashlib.sha1(payload.encode("utf-8")).hexdigest(), 16) % 100


def _should_drop_context(key: tuple[str, ...], empty_context_ratio: float) -> bool:
    if empty_context_ratio <= 0.0:
        return False
    if empty_context_ratio >= 1.0:
        return True
    digest = hashlib.sha1(
        ("empty_ctx:" + json.dumps(key, ensure_ascii=False)).encode("utf-8")
    ).hexdigest()
    value = int(digest[:8], 16) / 0x100000000
    return value < empty_context_ratio


def _ensure_out_dir(out_dir: Path) -> None:
    """Create out_dir and any missing parent dirs with mode 0700; never chmod existing dirs."""
    missing: list[Path] = []
    cur = out_dir
    while not cur.exists():
        missing.append(cur)
        parent = cur.parent
        if parent == cur:
            break
        cur = parent
    for d in reversed(missing):
        d.mkdir(mode=0o700, exist_ok=True)
        os.chmod(d, 0o700)


def _write_owner_only_jsonl(
    out_dir: Path, filename: str, rows: Sequence[dict[str, str]]
) -> None:
    path = out_dir / filename
    fd = os.open(str(path), os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    try:
        os.chmod(path, 0o600)
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            for row in rows:
                f.write(json.dumps(row, ensure_ascii=False) + "\n")
    except Exception:
        try:
            os.close(fd)
        except OSError:
            pass
        raise


def load_entries(
    log_dir: Path, reader: Path | None = None
) -> tuple[list[dict], set[int | str], int, int]:
    """Load typing-*.jsonl files resiliently.

    Encrypted files are read through `reader` (EncryptedLogError without it).
    Invalid UTF-8 bytes, malformed JSON, or unhashable revert values are
    counted as unreadable lines rather than crashing the run.
    Returns (japanese_entries, reverted_ids, bad_lines, english_deferred).
    """
    entries: list[dict] = []
    reverted: set[int | str] = set()
    bad = 0
    english_deferred = 0

    files: list[tuple[Path, list[tuple[int, bytes]] | None]] = []
    for path in sorted(log_dir.glob("typing-*.jsonl")):
        lines = _split_lines(path.read_bytes())
        if _is_encrypted(lines):
            if reader is None:
                raise EncryptedLogError(str(path))
            # The reader leaves these out and counts them as damaged too.
            damaged = sum(1 for line in lines if _is_damaged_record(line))
            if damaged:
                print(
                    f"WARNING: {path}: {damaged} encrypted lines are damaged "
                    "(line number out of range); they are skipped.",
                    file=sys.stderr,
                )
                bad += damaged
            files.append((path, None))
        else:
            files.append((path, list(enumerate(lines, start=1))))
    encrypted = [path for path, lines in files if lines is None]
    decrypted = _read_encrypted(encrypted, reader) if encrypted else {}

    for path, plain in files:
        numbered = decrypted[path] if plain is None else plain
        for line_no, raw_bytes in numbered:
            try:
                line = raw_bytes.decode("utf-8")
            except UnicodeDecodeError:
                bad += 1
                continue
            if line_no == 1 and line.startswith("\ufeff"):
                line = line[1:]
            line = line.strip()
            if not line:
                continue
            try:
                obj = json.loads(line)
            except json.JSONDecodeError:
                bad += 1
                continue
            if not isinstance(obj, dict):
                bad += 1
                continue
            if "revert" in obj:
                rv = obj["revert"]
                if isinstance(rv, (int, str)) and not isinstance(rv, bool):
                    reverted.add(rv)
                else:
                    bad += 1
            elif str(obj.get("mode", "")).lower() in ("en", "english"):
                # Deferred until A2/B1 defines the English typing-log format.
                english_deferred += 1
            elif "reading" in obj and "output" in obj:
                obj["_source_loc"] = f"{path}:{line_no}"
                entries.append(obj)
            else:
                english_deferred += 1
    return entries, reverted, bad, english_deferred


def _matches_exclude(
    texts: Sequence[str],
    exclude_raw: Sequence[str],
    exclude_kata: Sequence[str],
) -> bool:
    if not exclude_raw:
        return False
    for text in texts:
        if not text:
            continue
        text_kata = hiragana_to_katakana(text)
        for w_raw, w_kata in zip(exclude_raw, exclude_kata):
            if w_raw in text or w_kata in text_kata:
                return True
    return False


def build_pairs_from_entries(
    entries: list[dict],
    reverted: set[int | str],
    *,
    exclude: list[str] | None = None,
    left_context_max_chars: int | None = DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    right_context_max_chars: int | None = DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
    empty_context_ratio: float = 0.0,
    check_percent: int = 5,
) -> tuple[
    list[dict[str, str]],
    list[dict[str, str]],
    list[str],
    list[str],
    list[str],
    list[str],
    dict[str, int],
]:
    """Filter, normalize, deduplicate, and stably split typing-log entries.

    Returns (train, check, train_raw_ctx, check_raw_ctx, train_locs, check_locs, dropped).
    """
    exclude_raw = [w for w in (exclude or []) if w]
    exclude_kata = [hiragana_to_katakana(w) for w in exclude_raw]

    seen: set[tuple[str, ...]] = set()
    train: list[dict[str, str]] = []
    check: list[dict[str, str]] = []
    train_raw_ctx: list[str] = []
    check_raw_ctx: list[str] = []
    train_locs: list[str] = []
    check_locs: list[str] = []
    dropped = {
        "undone": 0,
        "excluded": 0,
        "duplicate": 0,
        "empty": 0,
        "invalid_output": 0,
    }

    for e in entries:
        entry_id = e.get("id")
        if (
            isinstance(entry_id, (int, str))
            and not isinstance(entry_id, bool)
            and entry_id in reverted
        ):
            dropped["undone"] += 1
            continue

        src_loc = str(e.get("_source_loc", "") or "")
        raw_context = str(e.get("context", "") or "")
        raw_right = str(e.get("right_context", "") or "")
        raw_reading = str(e.get("reading", "") or "")
        output = str(e.get("output", "") or "").strip()
        reading_norm = normalize_reading_for_zenz(raw_reading).strip()

        if not reading_norm or not output:
            dropped["empty"] += 1
            continue

        if (
            validate_training_output(output) is not None
            or "\ufffd" in reading_norm
            or "\ufffd" in raw_context
        ):
            dropped["invalid_output"] += 1
            continue

        if _matches_exclude(
            (output, raw_context, raw_right, raw_reading, reading_norm),
            exclude_raw,
            exclude_kata,
        ):
            dropped["excluded"] += 1
            continue

        context = trim_left_context(
            sanitize_condition_text(raw_context, 0), left_context_max_chars
        )
        right_context = trim_right_context(
            sanitize_condition_text(raw_right, 0), right_context_max_chars
        )

        effective_raw_ctx = raw_context
        if (context or right_context) and _should_drop_context(
            (context, reading_norm, output), empty_context_ratio
        ):
            context = ""
            right_context = ""
            effective_raw_ctx = ""

        pair: dict[str, str] = {
            "context": context,
            "input": reading_norm,
            "output": output,
        }
        if right_context:
            pair["right_context"] = right_context
        for field in ("profile", "topic", "style", "settings"):
            val = str(e.get(field, "") or "").strip()
            if val:
                pair[field] = val

        key = tuple(
            pair.get(k, "")
            for k in (
                "context",
                "right_context",
                "profile",
                "topic",
                "style",
                "settings",
                "input",
                "output",
            )
        )
        if key in seen:
            dropped["duplicate"] += 1
            continue
        seen.add(key)

        bucket = _stable_split_bucket(pair["input"], pair["output"])
        if bucket < check_percent:
            check.append(pair)
            check_raw_ctx.append(effective_raw_ctx)
            check_locs.append(src_loc)
        else:
            train.append(pair)
            train_raw_ctx.append(effective_raw_ctx)
            train_locs.append(src_loc)

    return train, check, train_raw_ctx, check_raw_ctx, train_locs, check_locs, dropped


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--log-dir", type=Path, default=DEFAULT_LOG_DIR)
    ap.add_argument(
        "--reader",
        type=Path,
        help="typing_log_reader program for encrypted logs "
        "(src/bazel-bin/rewriter/typing_log_reader); macOS may ask you to "
        "allow it to read the key from the Keychain",
    )
    ap.add_argument("--out", type=Path, default=Path("pairs/typing-log"))
    ap.add_argument(
        "--exclude",
        type=Path,
        help="text file, one word per line: drop any pair containing it",
    )
    ap.add_argument(
        "--testset",
        type=Path,
        action="append",
        default=[],
        help="TSV test set (testset.tsv / general.tsv) to check for overlap (repeatable, required unless --no-testset-check)",
    )
    ap.add_argument(
        "--no-testset-check",
        action="store_true",
        help="Explicitly skip train/test overlap checking (prints a warning)",
    )
    ap.add_argument(
        "--drop-overlaps",
        action="store_true",
        help="Drop rows that overlap --testset and print how many were dropped (off by default; default stops the run)",
    )
    ap.add_argument(
        "--min-overlap-chars",
        type=int,
        default=DEFAULT_MIN_OVERLAP_CHARS,
        help=f"Min canonical length for bidirectional overlap containment (default {DEFAULT_MIN_OVERLAP_CHARS})",
    )
    ap.add_argument(
        "--check-clause-overlap",
        action="store_true",
        help="Also check clauses split at 、/，/, against test sets (off by default)",
    )
    ap.add_argument(
        "--force",
        action="store_true",
        help="Allow overwriting existing train.jsonl / check.jsonl in --out",
    )
    ap.add_argument(
        "--left-context-max-chars",
        type=int,
        default=DEFAULT_LEFT_CONTEXT_MAX_CHARS,
        help=f"max trailing left-context chars (default {DEFAULT_LEFT_CONTEXT_MAX_CHARS}; <0 for unlimited)",
    )
    ap.add_argument(
        "--right-context-max-chars",
        type=int,
        default=DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
        help=f"max leading right-context chars (default {DEFAULT_RIGHT_CONTEXT_MAX_CHARS}; <0 for unlimited)",
    )
    ap.add_argument(
        "--empty-context-ratio",
        type=float,
        default=0.0,
        help="fraction of rows whose context is cleared to empty string (default 0.0)",
    )
    ap.add_argument("--check-percent", type=int, default=5)
    args = ap.parse_args(argv)

    if not args.testset and not args.no_testset_check:
        print(
            "ERROR: --testset is required to guard against test-set leakage "
            "(pass --no-testset-check only when intentionally skipping).",
            file=sys.stderr,
        )
        return 2

    if args.no_testset_check and not args.testset:
        print(
            "WARNING: --no-testset-check set; skipping train/test overlap verification.",
            file=sys.stderr,
        )

    if not args.log_dir.is_dir():
        print(f"No log folder at {args.log_dir}", file=sys.stderr)
        return 1

    if not args.force:
        for fname in ("train.jsonl", "check.jsonl"):
            existing = args.out / fname
            if existing.exists():
                print(
                    f"ERROR: refusing to overwrite existing file {existing} (pass --force or use a separate --out directory).",
                    file=sys.stderr,
                )
                return 1

    exclude: list[str] = []
    if args.exclude:
        exclude = [
            w.strip()
            for w in args.exclude.read_text(encoding="utf-8-sig").splitlines()
            if w.strip() and not w.lstrip().startswith("#")
        ]

    left_limit = None if args.left_context_max_chars < 0 else args.left_context_max_chars
    right_limit = None if args.right_context_max_chars < 0 else args.right_context_max_chars

    try:
        entries, reverted, bad, english_deferred = load_entries(
            args.log_dir, args.reader
        )
    except EncryptedLogError as e:
        print(
            f"ERROR: {e} is encrypted. Build the reader "
            "(cd src && bazelisk build --config oss_macos "
            "//rewriter:typing_log_reader) and pass "
            "--reader src/bazel-bin/rewriter/typing_log_reader.",
            file=sys.stderr,
        )
        return 2
    except (ReaderError, OSError) as e:
        print(f"ERROR: {e}", file=sys.stderr)
        return 2
    (
        train,
        check,
        train_raw_ctx,
        check_raw_ctx,
        train_locs,
        check_locs,
        dropped,
    ) = build_pairs_from_entries(
        entries,
        reverted,
        exclude=exclude,
        left_context_max_chars=left_limit,
        right_context_max_chars=right_limit,
        empty_context_ratio=args.empty_context_ratio,
        check_percent=args.check_percent,
    )

    overlaps_dropped = 0
    if args.testset:
        try:
            combined_pairs = train + check
            combined_ctx = train_raw_ctx + check_raw_ctx
            combined_locs = train_locs + check_locs
            if args.drop_overlaps:
                matches = find_testset_overlaps(
                    combined_pairs,
                    args.testset,
                    min_overlap_chars=args.min_overlap_chars,
                    check_clauses=args.check_clause_overlap,
                    raw_contexts=combined_ctx,
                    source_locations=combined_locs,
                )
                bad_indices = {m.pair_index for m in matches}
                overlaps_dropped = len(bad_indices)
                n_train = len(train)
                train = [p for i, p in enumerate(train) if i not in bad_indices]
                check = [
                    p for j, p in enumerate(check) if (n_train + j) not in bad_indices
                ]
                train_raw_ctx = [
                    c for i, c in enumerate(train_raw_ctx) if i not in bad_indices
                ]
                check_raw_ctx = [
                    c for j, c in enumerate(check_raw_ctx) if (n_train + j) not in bad_indices
                ]
                train_locs = [
                    loc for i, loc in enumerate(train_locs) if i not in bad_indices
                ]
                check_locs = [
                    loc for j, loc in enumerate(check_locs) if (n_train + j) not in bad_indices
                ]
                # Re-verify zero overlaps remain.
                assert_no_testset_overlap(
                    train + check,
                    args.testset,
                    min_overlap_chars=args.min_overlap_chars,
                    check_clauses=args.check_clause_overlap,
                    raw_contexts=train_raw_ctx + check_raw_ctx,
                    source_locations=train_locs + check_locs,
                )
            else:
                assert_no_testset_overlap(
                    combined_pairs,
                    args.testset,
                    min_overlap_chars=args.min_overlap_chars,
                    check_clauses=args.check_clause_overlap,
                    raw_contexts=combined_ctx,
                    source_locations=combined_locs,
                )
        except (TestsetOverlapError, ValueError) as exc:
            print(f"ERROR: {exc}", file=sys.stderr)
            return 2

    _ensure_out_dir(args.out)
    _write_owner_only_jsonl(args.out, "train.jsonl", train)
    _write_owner_only_jsonl(args.out, "check.jsonl", check)

    print(f"Read {len(entries)} Japanese conversions from {args.log_dir}")
    print(
        f"Dropped: {dropped['undone']} undone, {dropped['excluded']} excluded, "
        f"{dropped['duplicate']} duplicates, {dropped['empty']} empty, "
        f"{dropped['invalid_output']} invalid_output, {overlaps_dropped} testset_overlaps, "
        f"{english_deferred} non-Japanese/English-deferred, {bad} unreadable lines"
    )
    if args.drop_overlaps and args.testset:
        print(f"Dropped {overlaps_dropped} overlapping pair(s) via --drop-overlaps")
    print(
        f"Testsets checked: {len(args.testset)}"
        + (" (0 overlaps remaining)" if args.testset else " (SKIPPED via --no-testset-check)")
    )
    print(
        f"Wrote {len(train)} to {args.out / 'train.jsonl'}, "
        f"{len(check)} to {args.out / 'check.jsonl'}"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
