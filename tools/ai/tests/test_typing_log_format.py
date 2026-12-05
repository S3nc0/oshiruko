#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""log_to_pairs.py reads the lines that the IME's typing logger writes.

LOG_LINE and REVERT_LINE are the output that the LineFormat case of
src/rewriter/typing_log_rewriter_test.cc expects (made-up text). Change both
files together.
"""

from __future__ import annotations

import json
from pathlib import Path
import tempfile
import unittest

from tools.ai import log_to_pairs

LOG_LINE = (
    '{"t":"2026-12-03T08:40:01+00:00","id":101,'
    '"context":"グリーンリーフ",'
    '"reading":"せんじつはきしゃの","output":"先日は貴社の",'
    '"segs":[["せんじつは","先日は"],["きしゃの","貴社の"]]}\n'
)
REVERT_LINE = '{"revert":101}\n'


class TypingLogFormatTest(unittest.TestCase):
    def _convert(self, log: str) -> list[dict[str, str]]:
        with tempfile.TemporaryDirectory() as tmp:
            log_dir = Path(tmp) / "typing_log"
            log_dir.mkdir()
            (log_dir / "typing-2026-12.jsonl").write_text(log, encoding="utf-8")
            out = Path(tmp) / "out"
            rc = log_to_pairs.main(
                ["--log-dir", str(log_dir), "--out", str(out), "--no-testset-check"]
            )
            self.assertEqual(rc, 0)
            lines = [
                line
                for name in ("train.jsonl", "check.jsonl")
                for line in (out / name).read_text(encoding="utf-8").splitlines()
            ]
            return [json.loads(line) for line in lines]

    def test_log_line_becomes_one_pair(self) -> None:
        self.assertEqual(
            self._convert(LOG_LINE),
            [
                {
                    "context": "グリーンリーフ",
                    "input": "センジツハキシャノ",
                    "output": "先日は貴社の",
                }
            ],
        )

    def test_reverted_line_is_dropped(self) -> None:
        self.assertEqual(self._convert(LOG_LINE + REVERT_LINE), [])

    def test_largest_id_is_matched_exactly(self) -> None:
        # Ids are random 64-bit numbers, beyond what a double can hold.
        big = str(2**64 - 1)
        kept = LOG_LINE.replace("101", str(2**64 - 2))
        self.assertEqual(len(self._convert(kept + REVERT_LINE.replace("101", big))), 1)
        self.assertEqual(
            self._convert((LOG_LINE + REVERT_LINE).replace("101", big)), []
        )


if __name__ == "__main__":
    unittest.main()
