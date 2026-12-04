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
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self._count = 0

    def write(self, files: dict[str, str]) -> Path:
        self._count += 1
        src = Path(self._tmp.name) / str(self._count) / "src"
        for name, code in files.items():
            path = src / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(code, encoding="utf-8")
        return src

    def scan(self, files: dict[str, str]) -> list[str]:
        problems, _ = check_log_privacy.scan(self.write(files))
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

    def test_flags_string_typed_and_unknown_values(self) -> None:
        # Names the old name list missed (review of 2026-12-04): any streamed
        # value of a string-like type, or of a type the check cannot see, is
        # flagged, whatever its name.
        for decl, value in (
            ("std::string pos;", "pos"),
            ("const std::string &msg = Get();", "msg"),
            ("absl::string_view message;", "message"),
            ("std::string name;", "name"),
            ("const std::string comment = Get();", "comment"),
            ("absl::string_view s;", "s"),
            ("const char *token = Get();", "token"),
            ("char c = Get();", "c"),
            ("NSString *title = Get();", "[title UTF8String]"),
            ("std::u16string phrase;", "phrase"),
            ("std::string from;", "from.pos"),
            ("", "pos"),
            ("", "msg"),
            ("", "s"),
            ("", "entry_proto.DebugInfo()"),
            ("auto typed = Get();", "typed"),
            ("Foo prompt;", "prompt"),
            ("std::string response;", "absl::StrCat(\"a\", response)"),
            ("int n = 0; std::string s;", "static_cast<int>(s[n])"),
        ):
            with self.subTest(decl=decl, value=value):
                code = f"void F() {{\n  {decl}\n  LOG(INFO) << \"x: \" << {value};\n}}\n"
                problems = self.scan({"a/x.cc": code})
                self.assertEqual(len(problems), 1, problems)
                self.assertTrue(problems[0].startswith("src/a/x.cc:3:"), problems)

    def test_flags_string_members_from_the_header(self) -> None:
        problems = self.scan({
            "a/x.h": "class X {\n  std::string label_;\n  int count_;\n};\n",
            "a/x.cc": "void X::F() {\n  LOG(INFO) << count_ << label_;\n}\n",
        })
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("label_", problems[0])

    def test_allows_numbers_enums_paths_and_constants(self) -> None:
        code = "\n".join((
            "void F(int pos, size_t n, bool ok, const std::string &filename,",
            "       commands::CompositionMode mode, absl::Status status) {",
            "  uint32_t generation = 1;",
            "  double ratio = 0.5;",
            "  std::string user_dictionary_path = Get();",
            "  LOG(INFO) << pos << n << ok << generation << ratio;",
            "  LOG(ERROR) << \"cannot open \" << filename << \": \" << strerror(errno);",
            "  LOG(ERROR) << user_dictionary_path << kProductNameInEnglish << MOZC_MAX;",
            "  LOG(ERROR) << status << mode << static_cast<int>(mode);",
            "  LOG(INFO) << __FILE__ << \":\" << __LINE__ << std::endl;",
            "  LOG(INFO) << (ok ? \"yes\" : \"no\") << true << nullptr;",
            "}",
        ))
        self.assertEqual(self.scan({"a/x.cc": code}), [])

    def test_allowed_operand_needs_a_match(self) -> None:
        key = ("src/a/tool.cc", "label")
        allowed = dict(check_log_privacy.ALLOWED_OPERANDS)
        allowed[key] = "test"
        old = check_log_privacy.ALLOWED_OPERANDS
        check_log_privacy.ALLOWED_OPERANDS = allowed
        try:
            code = "void F(std::string label) {\n  LOG(INFO) << label;\n  LOG(INFO) << label;\n}\n"
            problems, used = check_log_privacy.scan(self.write({"a/tool.cc": code}))
            self.assertEqual(problems, [])
            self.assertIn(key, used)
            # Only for that file.
            self.assertEqual(len(self.scan({"a/other.cc": code})), 2)
        finally:
            check_log_privacy.ALLOWED_OPERANDS = old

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
            '  const int type = 0; LOG(INFO) << static_cast<int>(type);',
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
