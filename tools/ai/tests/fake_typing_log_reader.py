#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Stands in for src/rewriter typing_log_reader in tests.

Same command line, output and exit codes, but the only key it knows is the
made-up TEST_KEY, so no keychain is used. Decrypts with the second
implementation of the format in typing_log_record.py. If the environment
variable FAKE_TYPING_LOG_READER_RUNS names a file, every run appends one line
to it, so that tests can count the runs.

usage: fake_typing_log_reader.py [--with-source] LOG_FILE...
"""

from __future__ import annotations

import os
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3]))

from tools.ai.tests import typing_log_record  # noqa: E402

TEST_KEY = bytes(range(32))


def main(argv: list[str]) -> int:
    runs = os.environ.get("FAKE_TYPING_LOG_READER_RUNS")
    if runs:
        with open(runs, "a", encoding="utf-8") as f:
            f.write(" ".join(argv) + "\n")
    with_source = bool(argv) and argv[0] == "--with-source"
    if with_source:
        argv = argv[1:]
    if not argv:
        print("usage: fake_typing_log_reader.py [--with-source] LOG_FILE...",
              file=sys.stderr)
        return 2
    missing = 0
    damaged = 0
    out = sys.stdout.buffer
    for index, name in enumerate(argv):
        try:
            data = Path(name).read_bytes().decode("utf-8")
        except OSError:
            print(f"cannot read {name}", file=sys.stderr)
            return 1
        for line_no, line in enumerate(data.split("\n"), start=1):
            if not line:
                continue
            m = typing_log_record.RECORD_RE.match(line)
            if typing_log_record.RECORD_FORM_RE.match(line) and (
                    not m or int(m.group(3)) > 2**64 - 1):
                damaged += 1  # "seq" out of range.
                continue
            if m:
                try:
                    line = typing_log_record.decrypt_line(TEST_KEY, line)
                except ValueError:
                    missing += 1
                    continue
            prefix = f"{index}\t{line_no}\t" if with_source else ""
            out.write((prefix + line + "\n").encode("utf-8"))
    out.flush()
    print(f"fake reader: {damaged} damaged", file=sys.stderr)
    return 3 if missing else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
