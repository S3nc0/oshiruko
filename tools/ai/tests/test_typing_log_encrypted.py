#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""log_to_pairs.py reads the encrypted typing log through a reader program.

The records below are the ones that the KnownRecords case of
src/rewriter/typing_log_crypto_test.cc expects for the same made-up key, IV
and lines. Here they are made and read again with a second implementation of
the format (typing_log_record.py), so a change on either side shows. Change
both files together. The reader is fake_typing_log_reader.py, which knows
the made-up key only; no keychain is used.
"""

from __future__ import annotations

import json
import os
from pathlib import Path
import stat
import sys
import tempfile
import unittest
from unittest import mock

from tools.ai import log_to_pairs
from tools.ai.tests import typing_log_record
from tools.ai.tests.test_typing_log_format import LOG_LINE, REVERT_LINE

TEST_KEY = bytes(range(32))
TEST_IV = bytes(range(0xA0, 0xB0))
TEST_KEY_ID = "cfb9f3bd560e56d1"
LOG_RECORD = (
    '{"enc":1,"key":"cfb9f3bd560e56d1","seq":1,"data":"'
    "oKGio6SlpqeoqaqrrK2ur2WKO90NtM63PT+drWY4nFQ+ZGe9s75D5yHIIwr56NdnRoVmBrHrDh2Lx"
    "jn3Dz1k406HdPvw6w8encKT8bisIR9Hjyw2CPZ6DXMoB12Ye6gS/zxoPSgQX7WMlbpD/p6taYHgYb"
    "7xHPn4VuWzOym5+sYmd4OgbSUh11KMg6nMeAmD/ZPSTl1FzymsL2v+5vc1IO370AghZOtcQC5J+ou"
    "T6Dlm3p23Qs+28aZQ9xnOAP+Xp5nVC0B5+QJaBu67ule9msI43ahCSsrJiiB7AZzzt/K1X5t3eXnvG"
    '1eiNdYKYiuHjv0eum2himZ7DD7DStL7EqbCoWpMyhatGfuHMx3YSkk="}'
)
REVERT_RECORD = (
    '{"enc":1,"key":"cfb9f3bd560e56d1","seq":2,"data":"'
    "oKGio6SlpqeoqaqrrK2ur3ke+v/89vTl5wSdmNN6GmCr5iKZfeVorSKIdxBKRhOiTw62vi0ot7rs"
    'THefVMHLuQ=="}'
)
PAIR = {"context": "グリーンリーフ", "input": "センジツハキシャノ", "output": "先日は貴社の"}

FAKE_READER = Path(__file__).with_name("fake_typing_log_reader.py")


class RecordFormatTest(unittest.TestCase):
    def test_same_records_as_the_cpp_code(self) -> None:
        self.assertEqual(typing_log_record.key_id(TEST_KEY), TEST_KEY_ID)
        self.assertEqual(
            typing_log_record.encrypt_line(TEST_KEY, LOG_LINE.rstrip("\n"), TEST_IV),
            LOG_RECORD,
        )
        self.assertEqual(
            typing_log_record.encrypt_line(
                TEST_KEY, REVERT_LINE.rstrip("\n"), TEST_IV, seq=2),
            REVERT_RECORD,
        )
        self.assertEqual(
            typing_log_record.decrypt_line(TEST_KEY, LOG_RECORD), LOG_LINE.rstrip("\n")
        )

    def test_changed_record_is_refused(self) -> None:
        data = LOG_RECORD[:-10] + ("A" if LOG_RECORD[-10] != "A" else "B") + LOG_RECORD[-9:]
        with self.assertRaises(ValueError):
            typing_log_record.decrypt_line(TEST_KEY, data)
        with self.assertRaises(ValueError):
            typing_log_record.decrypt_line(bytes(32), LOG_RECORD)


class EncryptedLogTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.root = Path(self._tmp.name)
        self.log_dir = self.root / "typing_log"
        self.log_dir.mkdir()
        # The reader as a program, as log_to_pairs runs it.
        self.reader = self.root / "reader"
        self.reader.write_text(
            f'#!/bin/sh\nexec "{sys.executable}" "{FAKE_READER}" "$@"\n',
            encoding="utf-8",
        )
        self.reader.chmod(self.reader.stat().st_mode | stat.S_IXUSR)

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def _run(self, *extra: str) -> tuple[int, list[dict[str, str]]]:
        out = self.root / "out"
        rc = log_to_pairs.main(
            ["--log-dir", str(self.log_dir), "--out", str(out),
             "--no-testset-check", *extra]
        )
        pairs = []
        for name in ("train.jsonl", "check.jsonl"):
            path = out / name
            if path.exists():
                pairs += [json.loads(l) for l in path.read_text(encoding="utf-8").splitlines()]
        return rc, pairs

    def _write(self, name: str, text: str) -> None:
        (self.log_dir / name).write_text(text, encoding="utf-8")

    def test_encrypted_log_gives_the_same_pairs(self) -> None:
        self._write("typing-2026-12.jsonl", LOG_RECORD + "\n")
        rc, pairs = self._run("--reader", str(self.reader))
        self.assertEqual(rc, 0)
        self.assertEqual(pairs, [PAIR])

    def test_encrypted_revert_drops_the_entry(self) -> None:
        self._write("typing-2026-12.jsonl", LOG_RECORD + "\n" + REVERT_RECORD + "\n")
        rc, pairs = self._run("--reader", str(self.reader))
        self.assertEqual(rc, 0)
        self.assertEqual(pairs, [])

    def test_plain_and_encrypted_files_together(self) -> None:
        # The month before encryption, a revert of it in the encrypted file.
        self._write("typing-2026-11.jsonl", LOG_LINE)
        self._write("typing-2026-12.jsonl",
                    typing_log_record.encrypt_line(
                        TEST_KEY, '{"revert":102}', os.urandom(16)) + "\n")
        rc, pairs = self._run("--reader", str(self.reader))
        self.assertEqual(rc, 0)
        self.assertEqual(pairs, [PAIR])
        # Plain logs still work without a reader.
        (self.log_dir / "typing-2026-12.jsonl").unlink()
        rc, pairs = self._run("--force")
        self.assertEqual(rc, 0)
        self.assertEqual(pairs, [PAIR])

    def test_encrypted_log_needs_the_reader(self) -> None:
        self._write("typing-2026-12.jsonl", LOG_RECORD + "\n")
        rc, pairs = self._run()
        self.assertEqual(rc, 2)
        self.assertEqual(pairs, [])
        self.assertFalse((self.root / "out").exists())

    def test_lines_without_a_key_are_skipped(self) -> None:
        other = typing_log_record.encrypt_line(bytes(32), LOG_LINE.rstrip("\n"),
                                               os.urandom(16))
        self._write("typing-2026-12.jsonl", other + "\n" + LOG_RECORD + "\n")
        rc, pairs = self._run("--reader", str(self.reader))
        self.assertEqual(rc, 0)
        self.assertEqual(pairs, [PAIR])

    def test_failing_reader_stops_the_run(self) -> None:
        self._write("typing-2026-12.jsonl", LOG_RECORD + "\n")
        broken = self.root / "broken"
        broken.write_text("#!/bin/sh\nexit 1\n", encoding="utf-8")
        broken.chmod(0o700)
        rc, pairs = self._run("--reader", str(broken))
        self.assertEqual(rc, 2)
        self.assertFalse((self.root / "out").exists())

    def test_one_reader_run_for_all_files(self) -> None:
        # Two encrypted months and one plain one: the reader runs once, with
        # both encrypted files, so macOS asks at most once per key.
        self._write("typing-2026-10.jsonl", LOG_LINE)
        self._write("typing-2026-11.jsonl", LOG_RECORD + "\n")
        self._write("typing-2026-12.jsonl",
                    "\n" + typing_log_record.encrypt_line(
                        TEST_KEY, '{"revert":7}', os.urandom(16)) + "\n" +
                    typing_log_record.encrypt_line(
                        TEST_KEY, LOG_LINE.rstrip("\n"), os.urandom(16),
                        seq=2) + "\n")
        runs = self.root / "runs"
        with mock.patch.dict(os.environ,
                             {"FAKE_TYPING_LOG_READER_RUNS": str(runs)}):
            entries, reverted, bad, _ = log_to_pairs.load_entries(
                self.log_dir, self.reader)
        self.assertEqual(
            runs.read_text(encoding="utf-8").splitlines(),
            [f"--with-source {self.log_dir / 'typing-2026-11.jsonl'} "
             f"{self.log_dir / 'typing-2026-12.jsonl'}"])
        self.assertEqual(bad, 0)
        self.assertEqual(reverted, {7})
        # Line numbers are those of the files, also for decrypted lines.
        self.assertEqual(
            [e["_source_loc"] for e in entries],
            [f"{self.log_dir / 'typing-2026-10.jsonl'}:1",
             f"{self.log_dir / 'typing-2026-11.jsonl'}:1",
             f"{self.log_dir / 'typing-2026-12.jsonl'}:3"])

    def test_out_of_range_numbers_count_as_damaged(self) -> None:
        # Records the writer never makes: seq 0, a leading zero, more than 20
        # digits, above 2^64-1. Counted as unreadable, never read as text;
        # also a file holding only such lines goes to the reader.
        body = LOG_RECORD.split('"seq":1,', 1)[1]
        bad = [f'{{"enc":1,"key":"{TEST_KEY_ID}","seq":{seq},{body}'
               for seq in ("0", "01", "1" * 21, str(2**64))]
        self._write("typing-2026-11.jsonl", bad[0] + "\n")
        self._write("typing-2026-12.jsonl",
                    LOG_RECORD + "\n" + "\n".join(bad[1:]) + "\n")
        entries, reverted, bad_lines, deferred = log_to_pairs.load_entries(
            self.log_dir, self.reader)
        self.assertEqual(bad_lines, 4)
        self.assertEqual(deferred, 0)
        self.assertEqual([e["output"] for e in entries], ["先日は貴社の"])
        # 2^64-1 is a real number: that record is read (and here, damaged by
        # its tag, which the reader checks; not counted by the script).
        top = f'{{"enc":1,"key":"{TEST_KEY_ID}","seq":{2**64 - 1},{body}'
        self.assertFalse(log_to_pairs._is_damaged_record(top.encode()))

    def test_no_plain_copy_on_disk(self) -> None:
        self._write("typing-2026-12.jsonl", LOG_RECORD + "\n")
        before = sorted(p.relative_to(self.root) for p in self.root.rglob("*"))
        rc, _ = self._run("--reader", str(self.reader))
        self.assertEqual(rc, 0)
        after = sorted(p.relative_to(self.root) for p in self.root.rglob("*"))
        # Only the training files are new.
        self.assertEqual(
            sorted(set(after) - set(before)),
            [Path("out"), Path("out/check.jsonl"), Path("out/train.jsonl")],
        )
        self.assertEqual((self.log_dir / "typing-2026-12.jsonl").read_text(
            encoding="utf-8"), LOG_RECORD + "\n")


if __name__ == "__main__":
    unittest.main()
