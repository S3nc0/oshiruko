#!/usr/bin/env python3
"""Self-test of tools/check_log_privacy.py on small made-up source trees."""

from __future__ import annotations

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))

import check_log_privacy  # noqa: E402


class CheckLogPrivacyTest(unittest.TestCase):
    def scan(self, files: dict[str, str]) -> list[str]:
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "src"
            for name, code in files.items():
                path = src / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(code, encoding="utf-8")
            problems, _ = check_log_privacy.scan(src)
            return problems

    def test_flags_text(self) -> None:
        for line in (
            'MOZC_VLOG(2) << segments->DebugString();',
            'LOG(ERROR) << "Reverse conversion failed for " << text;',
            'MOZC_VLOG(1) << "key: "\n             << segment.key();',
            'DLOG(INFO) << output->Utf8DebugString();',
            'MOZC_VLOG(2) << command;',
            'LOG(WARNING) << "bad: " << absl::BytesToHexString(cvalue);',
            'MOZC_VLOG(2) << "rule " << segments_key << " ok";',
            'LOG_IF(INFO, x) << candidate->value;',
            'VLOG_IF(2, x) << text;',
            'ABSL_LOG(INFO) << preedit;',
            'PLOG(ERROR) << key;',
            'NSLog(@"%@", text);',
            'os_log_error(log, "%{public}s", key.c_str());',
            'MOZC_VLOG(2) << key_event.key_code();',
            'LOG(INFO) << preedit_str;',
            'LOG(INFO) << static_cast<int>(key_event.key_code());',
            'LOG(ERROR) << "Cannot create: " << import_data->name;',
            'LOG(ERROR) << [[exception reason] UTF8String];',
            'DLOG(INFO) << window_name;',
        ):
            with self.subTest(line=line):
                problems = self.scan({"a/x.cc": f"void F() {{\n  {line}\n}}\n"})
                self.assertEqual(len(problems), 1, problems)
                self.assertTrue(problems[0].startswith("src/a/x.cc:2:"), problems)

    def test_allows_sizes_types_and_literals(self) -> None:
        code = "\n".join((
            'void F() {',
            '  LOG(ERROR) << "Reverse conversion failed, chars: "',
            '             << Util::CharsLen(text);',
            '  MOZC_VLOG(1) << "key chars " << Util::CharsLen(segments->segment(0).key());',
            '  MOZC_VLOG(2) << "segments: " << segments->segments_size();',
            '  MOZC_VLOG(2) << "key bytes: " << key.size() << " " << cand->lid;',
            '  LOG(WARNING) << "Unknown command: " << command.type();',
            '  MOZC_VLOG(2) << DescribeCommandForLog(command);',
            '  LOG(ERROR) << KeyEvent::SpecialKey_Name(numpad_key);',
            '  LOG(ERROR) << "value size " << value_size_ << " " << key_filename;',
            '  NSLog(@"plain message");',
            '  LOG(INFO) << static_cast<int>(type);',
            '  LOG(INFO) << "a key; a value; a candidate";',
            "  const char c = u'0'; LOG(INFO) << \"ok\";",
            '  // LOG(INFO) << text;',
            '  /* MOZC_VLOG(2) << segments->DebugString(); */',
            '  MOZC_CANDIDATE_LOG(candidate, "in memory only");',
            '}',
        ))
        self.assertEqual(self.scan({"a/x.cc": code}), [])

    def test_skips_tests_and_other_platforms(self) -> None:
        bad = 'void F() { MOZC_VLOG(2) << text; }\n'
        self.assertEqual(
            self.scan({
                "a/x_test.cc": bad,
                "win32/x.cc": bad,
                "third_party/x.cc": bad,
            }),
            [],
        )

    def test_line_numbers_after_block_comment(self) -> None:
        code = "/* one\n two\n three */\nvoid F() {\n  LOG(INFO) << text;\n}\n"
        problems = self.scan({"a/x.cc": code})
        self.assertEqual(len(problems), 1, problems)
        self.assertTrue(problems[0].startswith("src/a/x.cc:5:"), problems)
        self.assertIn("LOG(INFO) << text;", problems[0])

    def test_allowed_piece_must_match_one_line(self) -> None:
        line = "  MOZC_VLOG(1) << input;\n"
        key = ("src/a/tool.cc", "MOZC_VLOG(1) << input")
        allowed = dict(check_log_privacy.ALLOWED)
        allowed[key] = "test"
        old = check_log_privacy.ALLOWED
        check_log_privacy.ALLOWED = allowed
        try:
            self.assertEqual(self.scan({"a/tool.cc": "void F() {\n" + line + "}\n"}), [])
            problems = self.scan({"a/tool.cc": "void F() {\n" + line + line + "}\n"})
            self.assertEqual(len(problems), 1, problems)
            self.assertIn("matches 2 log lines", problems[0])
        finally:
            check_log_privacy.ALLOWED = old

    def test_real_tree_passes(self) -> None:
        result = subprocess.run(
            [sys.executable, str(TOOLS / "check_log_privacy.py")],
            capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
