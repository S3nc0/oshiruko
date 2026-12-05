#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause
"""Checks that a built package has no mozcdic-ut-jawiki or -neologd entries.

The public release package leaves out the two dictionaries that the owner's
own build adds with tools/dictionary/prepare_oshiruko_ut.sh. This check reads
the list that script wrote (mozcdic-ut-jawiki-neologd.txt), drops the entries
that the public build inputs have themselves (Mozc's dictionary, the daily
dictionaries and the manual word lists), and asks dictionary_entry_probe
whether any of the rest is in the system dictionary of the package's
MozcConverter. Any hit fails the check.

Usage:
  tools/release/check_public_dictionary.py --pkg Oshiruko-...-public.pkg \\
      --entries .../generated/oshiruko/mozcdic-ut-jawiki-neologd.txt

A run on the owner's own package is the positive control: it must report
every checked entry as found. Build the probe first:
  (cd src && bazelisk build --config=oss_macos --macos_cpus=arm64 -c opt \\
      //dictionary:dictionary_entry_probe)
"""
from __future__ import annotations

import argparse
import pathlib
import subprocess
import sys
import tempfile
from typing import Iterable

ROOT = pathlib.Path(__file__).resolve().parents[2]
SRC = ROOT / "src"
DEFAULT_PROBE = SRC / "bazel-bin/dictionary/dictionary_entry_probe"
CONVERTER = ("Mozc.pkg/Payload/Library/Input Methods/Mozc.app/Contents/"
             "Resources/MozcConverter.app/Contents/MacOS/MozcConverter")

# Text inputs of the public data set (see data/dictionary_oss/BUILD.bazel and
# data_manager/oss/BUILD.bazel), with the columns that hold the reading and
# the surface. Zip codes are generated and do not overlap with these lists.
FIVE_COLUMN_GLOBS = (
    "data/dictionary_oss/dictionary0*.txt",
    "data/dictionary_koyasi/generated/profiled/*.txt",
    "data/dictionary_manual/domain.txt",
    "data/dictionary_manual/general_override.txt",
)
TSV_INPUTS = (
    # (glob, reading column, surface column)
    ("data/dictionary_manual/*.tsv", 0, 1),
    ("data/dictionary_oss/aux_dictionary.tsv", 0, 1),
    # surface, reading that is corrected, correct reading
    ("data/dictionary_oss/reading_correction.tsv", 1, 0),
)


def _rows(path: pathlib.Path) -> Iterable[list[str]]:
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            if line.startswith("#"):
                continue
            yield line.rstrip("\n").split("\t")


def public_pairs(src: pathlib.Path) -> tuple[set[tuple[str, str]], list[str]]:
    """Returns the (reading, surface) pairs of the public inputs and files."""
    pairs: set[tuple[str, str]] = set()
    files: list[str] = []
    for pattern in FIVE_COLUMN_GLOBS:
        for path in sorted(src.glob(pattern)):
            files.append(str(path.relative_to(src)))
            for fields in _rows(path):
                if len(fields) >= 5:
                    pairs.add((fields[0], fields[4]))
    for pattern, reading, surface in TSV_INPUTS:
        for path in sorted(src.glob(pattern)):
            files.append(str(path.relative_to(src)))
            for fields in _rows(path):
                if len(fields) > max(reading, surface):
                    pairs.add((fields[reading], fields[surface]))
    return pairs, files


def owner_only_entries(entries: pathlib.Path,
                       public: set[tuple[str, str]]) -> tuple[list[str], int]:
    """Returns the entry lines not in the public inputs, and how many were."""
    kept: list[str] = []
    shared = 0
    for fields in _rows(entries):
        if len(fields) < 5 or not fields[0] or not fields[4]:
            continue
        if (fields[0], fields[4]) in public:
            shared += 1
        else:
            kept.append("\t".join(fields) + "\n")
    return kept, shared


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--pkg", type=pathlib.Path, help="built .pkg")
    target.add_argument("--binary", type=pathlib.Path,
                        help="MozcConverter (or a data set with --data_file)")
    parser.add_argument("--entries", type=pathlib.Path, required=True,
                        help="mozcdic-ut-jawiki-neologd.txt from "
                             "prepare_oshiruko_ut.sh")
    parser.add_argument("--src", type=pathlib.Path, default=SRC,
                        help="src/ of the checkout the package was built from")
    parser.add_argument("--probe", type=pathlib.Path, default=DEFAULT_PROBE)
    parser.add_argument("--expect-all", action="store_true",
                        help="positive control: every checked entry must be "
                             "found (the owner's own package)")
    args = parser.parse_args()

    if not args.probe.is_file():
        print(f"ERROR: {args.probe} is missing; build "
              "//dictionary:dictionary_entry_probe first.", file=sys.stderr)
        return 2
    if not args.entries.is_file():
        print(f"ERROR: {args.entries} is missing. It is written by "
              "tools/dictionary/prepare_oshiruko_ut.sh.", file=sys.stderr)
        return 2

    public, files = public_pairs(args.src)
    if not public:
        print(f"ERROR: no public dictionary inputs under {args.src}",
              file=sys.stderr)
        return 2
    kept, shared = owner_only_entries(args.entries, public)
    print(f"Public inputs read: {len(files)} files, {len(public)} entries")
    print(f"jawiki/NEologd entries: {len(kept) + shared}; "
          f"also in the public inputs (not checked): {shared}")
    if not kept:
        print("ERROR: no entries left to check", file=sys.stderr)
        return 2

    with tempfile.TemporaryDirectory(prefix="public-dictionary-") as tmp:
        tmp_dir = pathlib.Path(tmp)
        list_path = tmp_dir / "owner-only.txt"
        list_path.write_text("".join(kept), encoding="utf-8")
        if args.pkg is not None:
            expanded = tmp_dir / "pkg"
            subprocess.run(["/usr/sbin/pkgutil", "--expand-full",
                            str(args.pkg), str(expanded)], check=True)
            binary = expanded / CONVERTER
            if not binary.is_file():
                print(f"ERROR: {CONVERTER} is not in the package",
                      file=sys.stderr)
                return 2
        else:
            binary = args.binary
        command = [str(args.probe), f"--binary={binary}",
                   f"--entries={list_path}", "--show=10"]
        result = subprocess.run(command, capture_output=True, text=True)
        sys.stdout.write(result.stdout)
        sys.stderr.write(result.stderr)
        if result.returncode != 0:
            return 2
    summary = result.stdout.strip().splitlines()[-1]
    counts = dict(part.split("=", 1) for part in summary.split())
    checked, found = int(counts["checked"]), int(counts["found"])
    if args.expect_all:
        ok = found == checked
        print(f"Positive control (every entry found) = {'PASS' if ok else 'FAIL'}")
    else:
        ok = found == 0
        print(f"No jawiki/NEologd entries = {'PASS' if ok else 'FAIL'}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
