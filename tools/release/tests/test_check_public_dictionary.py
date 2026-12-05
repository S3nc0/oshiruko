# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause
"""Tests for the filtering in check_public_dictionary.py."""
from __future__ import annotations

import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import check_public_dictionary as check


def _write(path: pathlib.Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


class PublicPairsTests(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.src = pathlib.Path(self._tmp.name)
        _write(self.src / "data/dictionary_oss/dictionary00.txt",
               "あい\t1\t1\t100\t愛\n")
        _write(self.src / "data/dictionary_koyasi/generated/profiled/x.txt",
               "かき\t1\t1\t100\t柿\n")
        _write(self.src / "data/dictionary_manual/general_override.txt",
               "# comment\nあいあいふぼ\t1\t1\t100\t哀哀父母\n")
        _write(self.src / "data/dictionary_manual/words.tsv",
               "べきとうせい\t冪等性\t名詞\n")
        _write(self.src / "data/dictionary_oss/aux_dictionary.tsv",
               "よろしくおねがいします\tよろしくお願いします\tx\tx\t-1\n")
        _write(self.src / "data/dictionary_oss/reading_correction.tsv",
               "千載一遇\tせんさいいちぐう\tせんざいいちぐう\n")
        # Not a public input: the owner's own build output.
        _write(self.src / "data/dictionary_koyasi/generated/oshiruko/u.txt",
               "ねお\t1\t1\t100\tネオ\n")

    def tearDown(self):
        self._tmp.cleanup()

    def test_reads_every_public_input_with_its_columns(self):
        pairs, files = check.public_pairs(self.src)
        self.assertEqual({
            ("あい", "愛"),
            ("かき", "柿"),
            ("あいあいふぼ", "哀哀父母"),
            ("べきとうせい", "冪等性"),
            ("よろしくおねがいします", "よろしくお願いします"),
            ("せんさいいちぐう", "千載一遇"),
        }, pairs)
        self.assertNotIn("data/dictionary_koyasi/generated/oshiruko/u.txt",
                         files)

    def test_keeps_only_entries_the_public_inputs_lack(self):
        pairs, _ = check.public_pairs(self.src)
        entries = self.src / "entries.txt"
        _write(entries, "あい\t1\t1\t5\t愛\n"
                        "あい\t1\t1\t5\t藍\n"
                        "せんさいいちぐう\t1\t1\t5\t千載一遇\n"
                        "broken line\n")
        kept, shared = check.owner_only_entries(entries, pairs)
        self.assertEqual(["あい\t1\t1\t5\t藍\n"], kept)
        self.assertEqual(2, shared)


if __name__ == "__main__":
    unittest.main()
