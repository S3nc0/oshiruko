#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Build a made-up kana-kanji evaluation set and check every reading with SudachiPy.

The source file holds `expected<TAB>hiragana reading<TAB>category` rows
written by hand (lines starting with # are skipped). Each reading is
compared with SudachiPy's reading of the expected text (SudachiDict core,
split mode C); digits, punctuation and katakana are taken as typed. Rows
where the two disagree are listed and the script exits with status 1
unless --allow-mismatch names the row numbers that were looked at and kept.

Usage:
  python -I build_eval.py SOURCE.tsv OUT.tsv [--allow-mismatch 12,40]
Output: `reading (katakana, as the IME sends it)<TAB>expected<TAB>category`.
"""

from __future__ import annotations

import argparse
import sys
import unicodedata


def to_katakana(text: str) -> str:
    return "".join(chr(ord(c) + 0x60) if 0x3041 <= ord(c) <= 0x3096 else c
                   for c in text)


def sudachi_reading(tokenizer, mode, text: str) -> str:
    out = []
    for m in tokenizer.tokenize(text, mode):
        surface = m.surface()
        pos = m.part_of_speech()[0]
        if any(ch.isdigit() for ch in surface) or pos in ("補助記号", "空白"):
            out.append(surface)
        elif all(0x30A0 <= ord(c) <= 0x30FF for c in surface):
            out.append(surface)  # katakana word: typed as is
        else:
            out.append(m.reading_form())
    return "".join(out)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("source")
    ap.add_argument("out")
    ap.add_argument("--allow-mismatch", default="",
                    help="comma-separated source row numbers kept after review")
    args = ap.parse_args(argv)
    from sudachipy import dictionary, tokenizer as stok  # noqa: PLC0415
    tok = dictionary.Dictionary(dict="core").tokenizer()
    mode = stok.Tokenizer.SplitMode.C
    allowed = {int(x) for x in args.allow_mismatch.split(",") if x.strip()}

    rows, mismatches, seen = [], [], set()
    with open(args.source, encoding="utf-8") as f:
        n = 0
        for line in f:
            line = line.rstrip("\n")
            if not line or line.startswith("#"):
                continue
            n += 1
            expected, reading, category = line.split("\t")
            expected = unicodedata.normalize("NFC", expected)
            if expected in seen:
                raise SystemExit(f"duplicate row {n}: {expected}")
            seen.add(expected)
            mine = to_katakana(reading)
            tool = sudachi_reading(tok, mode, expected)
            if mine != tool:
                mismatches.append((n, expected, mine, tool))
            rows.append((mine, expected, category))

    bad = [m for m in mismatches if m[0] not in allowed]
    for n, e, mine, tool in mismatches:
        flag = "kept" if n not in [b[0] for b in bad] else "MISMATCH"
        print(f"{flag}\trow {n}\t{e}\tmine={mine}\tsudachi={tool}")
    print(f"rows={len(rows)} agree={len(rows) - len(mismatches)} "
          f"mismatch={len(mismatches)} unresolved={len(bad)}")
    if bad:
        return 1
    with open(args.out, "w", encoding="utf-8") as f:
        f.write("# reading\texpected\tcategory\n")
        for r in rows:
            f.write("\t".join(r) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
