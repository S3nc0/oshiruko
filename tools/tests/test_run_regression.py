#!/usr/bin/env python3
"""Self-test of tools/run_regression.sh and tools/regression_report.py.

The judging logic is fed fake Bazel build event files (the same JSON lines
Bazel writes with --build_event_json_file) and fake test.xml files. The
script itself is run only for options that start no build (--list, --help,
bad arguments), with a fake `bazelisk` on PATH.

No Bazel, Qt or dictionary is needed, and the test takes about a second.
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
REPORT = TOOLS / "regression_report.py"
SCRIPT = TOOLS / "run_regression.sh"
FLOW = "//session:session_handler_input_flow_test"


class Fake:
    """Builds a fake Bazel invocation in a temp directory."""

    def __init__(self, root: Path):
        self.root = root
        self.events: list[dict] = []
        self.known_lines: list[str] = []
        self.exit_code = 0
        self.exit_name = "SUCCESS"
        self.finished = True
        self.count = 0

    # -- events ---------------------------------------------------------
    def _configured(self, label):
        self.events.append({"id": {"targetConfigured": {"label": label}},
                            "configured": {"targetKind": "cc_test rule"}})

    def _xml(self, label, cases, shard):
        self.count += 1
        path = self.root / f"t{self.count}-{shard}.xml"
        body = []
        for classname, name, outcome in cases:
            if outcome == "ok":
                body.append(f'<testcase name="{name}" classname="{classname}" status="run" result="completed"/>')
            elif outcome == "fail":
                body.append(f'<testcase name="{name}" classname="{classname}" status="run" result="completed">'
                            '<failure message="x"/></testcase>')
            elif outcome == "disabled":
                body.append(f'<testcase name="{name}" classname="{classname}" status="notrun" result="suppressed"/>')
        path.write_text(f'<?xml version="1.0"?><testsuites>{"".join(body)}</testsuites>')
        return path

    def passed(self, label, n=3, status="PASSED"):
        self.ran(label, [("Suite", f"Case{i}", "ok") for i in range(n)], status)

    def ran(self, label, cases, status):
        self._configured(label)
        self.events.append({"id": {"targetCompleted": {"label": label}}, "completed": {"success": True}})
        path = self._xml(label, cases, 1)
        self.events.append({
            "id": {"testResult": {"label": label, "run": 1, "shard": 1, "attempt": 1}},
            "testResult": {"testActionOutput": [{"name": "test.xml", "uri": path.as_uri()}]}})
        self.events.append({"id": {"testSummary": {"label": label}},
                            "testSummary": {"overallStatus": status, "totalRunCount": 1}})

    def failed(self, label, failing=("Suite.Bad",), others=2, status="FAILED"):
        cases = [("Suite", f"Fine{i}", "ok") for i in range(others)]
        for full in failing:
            classname, _, name = full.rpartition(".")
            cases.append((classname, name, "fail"))
        self.ran(label, cases, status)
        if self.exit_code == 0:
            self.exit_code, self.exit_name = 3, "TESTS_FAILED"

    def crashed(self, label):
        """Bazel's own synthetic report for a test that died: one case named after the target."""
        self.ran(label, [("", label, "fail")], "FAILED")
        if self.exit_code == 0:
            self.exit_code, self.exit_name = 3, "TESTS_FAILED"

    def skipped(self, label):
        self._configured(label)
        self.events.append({"id": {"targetCompleted": {"label": label}},
                            "aborted": {"reason": "SKIPPED", "description": "skipped"}})

    def build_error(self, label):
        self._configured(label)
        self.events.append({"id": {"targetCompleted": {"label": label}},
                            "aborted": {"reason": "ANALYSIS_FAILURE", "description": "compile error"}})
        self.exit_code, self.exit_name = 1, "BUILD_FAILURE"

    def loading_error(self):
        self.events.append({"id": {"pattern": {"pattern": ["//x:y"]}},
                            "aborted": {"reason": "LOADING_FAILURE", "description": "BUILD syntax error"}})
        self.exit_code, self.exit_name = 1, "BUILD_FAILURE"

    # -- running --------------------------------------------------------
    def judge(self, *extra, min_targets=1, min_cases=1, require=True, full=False, bazel_exit=None):
        bep = self.root / "bep.json"
        events = list(self.events)
        if self.finished:
            code = {"name": self.exit_name}
            if self.exit_code:
                code["code"] = self.exit_code
            events.append({"id": {"buildFinished": {}}, "finished": {"exitCode": code}})
        bep.write_text("\n".join(json.dumps(e) for e in events) + "\n")
        known = self.root / "known.txt"
        known.write_text("# comment\n" + "\n".join(self.known_lines) + "\n")
        args = [sys.executable, str(REPORT), "--bep", str(bep),
                "--bazel-exit", str(self.exit_code if bazel_exit is None else bazel_exit),
                "--known", str(known), "--min-targets", str(min_targets),
                "--min-cases", str(min_cases)]
        if require:
            args += ["--require", f"{FLOW}:min=3"]
        if full:
            args.append("--full")
        args += list(extra)
        done = subprocess.run(args, capture_output=True, text=True)
        return done.returncode, done.stdout + done.stderr


class JudgeTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.fake = Fake(Path(self._tmp.name))
        self.fake.passed(FLOW, n=10)

    def assertFails(self, rc, out, *fragments):
        self.assertEqual(rc, 1, out)
        for fragment in fragments:
            self.assertIn(fragment, out)

    # -- the eight scenarios of the task --------------------------------
    def test_all_pass(self):
        self.fake.passed("//a:one_test")
        self.fake.skipped("//unix/ibus:ibus_utils_test")
        rc, out = self.fake.judge(min_targets=2, min_cases=13)
        self.assertEqual(rc, 0, out)
        self.assertIn("2 passed, 0 failed", out)
        self.assertIn("1 skipped", out)

    def test_one_failure_fails_the_run(self):
        self.fake.failed("//a:one_test", failing=("Suite.Broken",))
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "//a:one_test: new failing case Suite.Broken")

    def test_build_error_fails_the_run(self):
        self.fake.build_error("//a:one_test")
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "//a:one_test: build error", "Bazel exited with status 1")

    def test_crash_fails_the_run(self):
        self.fake.crashed("//a:one_test")
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "//a:one_test: FAILED without a failing test case")

    def test_all_skipped_fails_the_run(self):
        self.fake = Fake(Path(self._tmp.name))
        self.fake.skipped("//unix/ibus:a_test")
        self.fake.skipped("//unix/ibus:b_test")
        rc, out = self.fake.judge(require=False)
        self.assertFails(rc, out, "every test target was skipped", "no test target ran")

    def test_zero_cases_fails_the_run(self):
        self.fake.ran("//a:empty_test", [], "PASSED")
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "//a:empty_test: PASSED but ran 0 test cases")

    def test_target_whose_cases_all_skip_by_design_can_be_allowed(self):
        self.fake.ran("//w:windows_only_test", [("S", "SkippedOutsideWindows", "disabled")], "PASSED")
        rc, out = self.fake.judge("--allow-no-cases", "//w:windows_only_test")
        self.assertEqual(rc, 0, out)
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "//w:windows_only_test: PASSED but ran 0 test cases")

    def test_allowance_for_no_cases_does_not_cover_a_failing_case_or_a_missing_report(self):
        self.fake.failed("//w:windows_only_test", failing=("S.Bad",))
        rc, out = self.fake.judge("--allow-no-cases", "//w:windows_only_test")
        self.assertFails(rc, out, "new failing case S.Bad")

    def test_allowance_for_no_cases_allows_an_empty_report_only_for_that_target(self):
        self.fake.ran("//w:windows_only_test", [], "PASSED")
        self.fake.ran("//w:other_test", [], "PASSED")
        rc, out = self.fake.judge("--allow-no-cases", "//w:windows_only_test")
        self.assertFails(rc, out, "//w:other_test: PASSED but ran 0 test cases")
        self.assertNotIn("//w:windows_only_test: PASSED but ran 0", out)

    def test_known_failure_is_excused_and_reported(self):
        self.fake.failed("//a:one_test", failing=("Suite.Known",))
        self.fake.known_lines = ["//a:one_test Suite.Known fails upstream too"]
        rc, out = self.fake.judge()
        self.assertEqual(rc, 0, out)
        self.assertIn("//a:one_test Suite.Known", out)
        self.assertIn("1 known", out)

    def test_known_failure_plus_a_new_one_fails(self):
        self.fake.failed("//a:one_test", failing=("Suite.Known", "Suite.Fresh"))
        self.fake.known_lines = ["//a:one_test Suite.Known fails upstream too"]
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "new failing case Suite.Fresh")
        self.assertNotIn("new failing case Suite.Known", out)

    # -- what the review reproduced --------------------------------------
    def test_known_failure_cannot_hide_a_build_error_elsewhere(self):
        self.fake.failed("//a:one_test", failing=("Suite.Known",))
        self.fake.known_lines = ["//a:one_test Suite.Known x"]
        self.fake.build_error("//b:other_test")
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "//b:other_test: build error")

    def test_known_failure_cannot_hide_a_loading_error(self):
        self.fake.failed("//a:one_test", failing=("Suite.Known",))
        self.fake.known_lines = ["//a:one_test Suite.Known x"]
        self.fake.loading_error()
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "LOADING_FAILURE")

    def test_known_target_that_crashes_is_not_excused(self):
        self.fake.crashed("//a:one_test")
        self.fake.known_lines = ["//a:one_test Suite.Known x"]
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "FAILED without a failing test case")

    def test_known_target_that_times_out_is_not_excused(self):
        self.fake.failed("//a:one_test", failing=("Suite.Known",), status="TIMEOUT")
        self.fake.known_lines = ["//a:one_test Suite.Known x"]
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "TIMEOUT")

    def test_known_failure_that_now_passes_is_an_error(self):
        self.fake.passed("//a:one_test")
        self.fake.known_lines = ["//a:one_test Suite.Case0 x"]
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "did not fail", "remove it")

    def test_known_failure_for_a_missing_target_is_an_error_on_a_full_run(self):
        self.fake.known_lines = ["//gone:gone_test Suite.Case x"]
        rc, out = self.fake.judge(full=True)
        self.assertFails(rc, out, "not in this run")
        rc, out = self.fake.judge(full=False)
        self.assertEqual(rc, 0, out)

    def test_known_failure_matches_target_exactly(self):
        self.fake.failed("//a:one_test", failing=("Suite.Known",))
        self.fake.known_lines = ["//b:other_test Suite.Known x"]
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "//a:one_test: new failing case Suite.Known")

    def test_target_name_containing_a_status_word_is_still_a_failure(self):
        self.fake.failed("//session:foo_PASSED_test", failing=("Suite.Broken",))
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "//session:foo_PASSED_test: new failing case")

    def test_exit_status_other_than_0_or_3_fails_even_with_all_green_targets(self):
        self.fake.exit_code, self.fake.exit_name = 1, "BUILD_FAILURE"
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "Bazel exited with status 1")

    def test_missing_finish_event_fails(self):
        self.fake.finished = False
        rc, out = self.fake.judge(bazel_exit=0)
        self.assertFails(rc, out, "no buildFinished event")

    def test_missing_event_file_fails(self):
        done = subprocess.run([sys.executable, str(REPORT), "--bep", str(Path(self._tmp.name) / "none.json"),
                               "--bazel-exit", "0"], capture_output=True, text=True)
        self.assertEqual(done.returncode, 1)
        self.assertIn("no build event file", done.stdout)

    def test_fewer_targets_than_the_minimum_fails(self):
        rc, out = self.fake.judge(min_targets=2)
        self.assertFails(rc, out, "only 1 test targets ran; the minimum is 2")

    def test_fewer_cases_than_the_minimum_fails(self):
        rc, out = self.fake.judge(min_cases=11)
        self.assertFails(rc, out, "only 10 test cases ran; the minimum is 11")

    def test_too_many_skipped_targets_fails(self):
        self.fake.skipped("//a:flow_test")
        rc, out = self.fake.judge("--max-skipped", "0")
        self.assertFails(rc, out, "1 targets were skipped; the maximum is 0")

    def test_required_target_missing_fails(self):
        self.fake = Fake(Path(self._tmp.name))
        self.fake.passed("//a:one_test")
        rc, out = self.fake.judge()
        self.assertFails(rc, out, f"required target {FLOW} did not pass (missing)")

    def test_required_target_skipped_fails(self):
        self.fake = Fake(Path(self._tmp.name))
        self.fake.skipped(FLOW)
        self.fake.passed("//a:one_test")
        rc, out = self.fake.judge()
        self.assertFails(rc, out, f"required target {FLOW} did not pass (skipped)")

    def test_required_target_with_disabled_cases_fails(self):
        self.fake = Fake(Path(self._tmp.name))
        self.fake.ran(FLOW, [("S", "A", "ok"), ("S", "B", "ok"), ("S", "C", "ok"), ("S", "D", "disabled")], "PASSED")
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "skip none")

    def test_required_target_with_too_few_cases_fails(self):
        self.fake = Fake(Path(self._tmp.name))
        self.fake.passed(FLOW, n=2)
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "at least 3 cases")

    def test_malformed_known_failures_line_fails(self):
        self.fake.known_lines = ["//a:one_test"]
        rc, out = self.fake.judge()
        self.assertFails(rc, out, "expected '//pkg:target  Suite.Case  reason'")

    def test_flaky_target_passes(self):
        self.fake.passed("//a:flaky_test", status="FLAKY")
        rc, out = self.fake.judge()
        self.assertEqual(rc, 0, out)


class ScriptTest(unittest.TestCase):
    """Options that must not start a build."""

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        tmp = Path(self._tmp.name)
        self.bin = tmp / "bin"
        self.bin.mkdir()
        shim = self.bin / "bazelisk"
        shim.write_text('#!/bin/sh\necho "$@" > "$SHIM_ARGS"\n'
                        'echo //session:a_test\necho //engine:b_test\n')
        shim.chmod(0o755)
        self.args_file = tmp / "args.txt"
        self.tmpdir = tmp / "tmp"
        self.tmpdir.mkdir()
        self.env = dict(os.environ, PATH=f"{self.bin}:{os.environ['PATH']}",
                        TMPDIR=str(self.tmpdir), SHIM_ARGS=str(self.args_file))
        self.env.pop("REGRESSION_RESULTS_DIR", None)

    def run_script(self, *args):
        return subprocess.run([str(SCRIPT), *args], capture_output=True, text=True, env=self.env)

    def test_list_prints_targets_and_leaves_nothing_behind(self):
        done = self.run_script("--list")
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(done.stdout.split(), ["//session:a_test", "//engine:b_test"])
        self.assertEqual(list(self.tmpdir.iterdir()), [])
        args = self.args_file.read_text()
        self.assertIn("query", args)
        self.assertNotIn("--macos_cpus", args)  # `bazel query` rejects build flags
        self.assertIn("//...", args)

    def test_list_respects_quick(self):
        done = self.run_script("--list", "--quick")
        self.assertEqual(done.returncode, 0, done.stderr)
        args = self.args_file.read_text()
        self.assertIn("//session/...", args)
        self.assertNotIn("//...", args)

    def test_list_reports_a_bazel_error(self):
        (self.bin / "bazelisk").write_text('#!/bin/sh\necho "ERROR: boom" >&2\nexit 7\n')
        done = self.run_script("--list")
        self.assertEqual(done.returncode, 7)
        self.assertIn("boom", done.stderr)

    def test_help_exits_0(self):
        done = self.run_script("--help")
        self.assertEqual(done.returncode, 0)
        self.assertIn("--fresh", done.stdout)
        self.assertIn("Minimums", done.stdout)

    def test_unknown_option_and_bad_jobs_exit_2(self):
        self.assertEqual(self.run_script("--nope").returncode, 2)
        self.assertEqual(self.run_script("--jobs=x").returncode, 2)

    def test_jobs_equals_form_is_accepted(self):
        self.assertEqual(self.run_script("--jobs=3", "--list").returncode, 0)

    def test_minimums_are_stored_in_the_script(self):
        text = SCRIPT.read_text()
        for name in ("MIN_TARGETS_FULL", "MIN_CASES_FULL", "MAX_SKIPPED_FULL", "REQUIRED_FLOW_TARGET"):
            self.assertRegex(text, rf"(?m)^{name}=\S+")


if __name__ == "__main__":
    unittest.main()
