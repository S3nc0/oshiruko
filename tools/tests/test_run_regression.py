#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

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
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
REPORT = TOOLS / "regression_report.py"
SCRIPT = TOOLS / "run_regression.sh"
INC_SCRIPT = TOOLS / "check_incremental_build.sh"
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
    """Script option handling, incremental-check gating, and AI venv checks."""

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
        for var in ("REGRESSION_RESULTS_DIR", "OSHIRUKO_BUILD_TOOLS_DIR",
                    "OSHIRUKO_AI_VENV", "OSHIRUKO_AI_TRAIN_VENV"):
            self.env.pop(var, None)

    def run_script(self, *args, script=None, env=None):
        return subprocess.run(
            [str(script or SCRIPT), *args],
            capture_output=True, text=True, env=env if env is not None else self.env,
        )

    def _make_sandbox_repo(self, *, inc_script_body: str, bazel_marker: Path | None = None,
                           qt_text_browser: bool = True):
        """Create a minimal temp checkout copy of run_regression.sh with stub checks."""
        repo = Path(self._tmp.name) / f"repo-{len(list(Path(self._tmp.name).iterdir()))}"
        (repo / "tools" / "tests").mkdir(parents=True)
        (repo / "tools" / "release" / "tests").mkdir(parents=True)
        (repo / "tools" / "zenz_runtime").mkdir(parents=True)
        (repo / "tools" / "english" / "tests").mkdir(parents=True)
        (repo / "tools" / "dictionary" / "tests").mkdir(parents=True)
        (repo / "src" / "mac").mkdir(parents=True)
        (repo / "src" / "build_tools").mkdir(parents=True)
        (repo / "src" / "third_party" / "qt" / "include" / "QtWidgets").mkdir(parents=True)
        if qt_text_browser:
            (repo / "src" / "third_party" / "qt" / "include" / "QtWidgets" / "QTextBrowser").write_text(
                '#include "qtextbrowser.h"\n')
        (repo / "src" / "data" / "dictionary_koyasi" / "generated" / "profiled").mkdir(parents=True)
        (repo / "src" / "data" / "dictionary_koyasi" / "generated" / "profiled" / "mozcdic-ut-daily.txt").write_text("")

        copied = repo / "tools" / "run_regression.sh"
        shutil.copy2(SCRIPT, copied)
        copied.chmod(0o755)

        inc = repo / "tools" / "check_incremental_build.sh"
        inc.write_text(inc_script_body)
        inc.chmod(0o755)

        (repo / "tools" / "regression_known_failures.txt").write_text("")
        (repo / "tools" / "regression_report.py").write_text(
            "#!/usr/bin/env python3\nprint('  Bazel tests:   1 passed, 0 failed')\n"
        )
        ok_test = (
            "import unittest\n"
            "class T(unittest.TestCase):\n"
            "    def test_ok(self): pass\n"
            "if __name__ == '__main__': unittest.main()\n"
        )
        for rel in (
            "tools/tests/test_run_regression.py",
            "tools/tests/test_macos_offline_audit.py",
            "tools/release/tests/test_stub.py",
            "tools/zenz_runtime/test_stub.py",
            "tools/english/tests/test_stub.py",
            "tools/dictionary/tests/test_convert_nico_pixiv_pos.py",
            "tools/dictionary/tests/test_pin_dictionary_inputs.py",
            "tools/dictionary/tests/test_oshiruko_ut.py",
            "tools/tests/test_check_log_privacy.py",
            "tools/tests/test_check_third_party_notices.py",
        ):
            (repo / rel).write_text(ok_test)
        for rel in (
            "tools/check_macos_offline_source.py",
            "tools/check_log_privacy.py",
            "src/build_tools/check_third_party_notices.py",
            "src/mac/preflight_mozkey_release_test.py",
            "src/mac/test_postflight_mozkey_oss_filter.py",
        ):
            (repo / rel).write_text("import sys; sys.exit(0)\n")

        shim_bin = repo / "_bin"
        shim_bin.mkdir()
        bazel_shim = shim_bin / "bazelisk"
        marker_line = f'echo "$*" >> "{bazel_marker}"\n' if bazel_marker else ""
        bazel_shim.write_text(f"#!/bin/sh\n{marker_line}exit 0\n")
        bazel_shim.chmod(0o755)

        log_dir = repo / "_logs"
        env = dict(self.env, PATH=f"{shim_bin}:{os.environ['PATH']}", REGRESSION_RESULTS_DIR=str(log_dir))
        return repo, copied, log_dir, env

    def _make_fake_venv(self, path: Path, *, packages: set[str], rc: int = 0, call_log: Path | None = None):
        """Create a fake virtualenv with bin/python supporting find_spec and unittest."""
        (path / "bin").mkdir(parents=True)
        py = path / "bin" / "python"
        pkgs_literal = repr(sorted(packages))
        log_literal = repr(str(call_log)) if call_log else "None"
        py.write_text(
            f"#!{sys.executable}\n"
            "import json, os, sys\n"
            f"PACKAGES = set({pkgs_literal})\n"
            f"CALL_LOG = {log_literal}\n"
            "if len(sys.argv) >= 3 and sys.argv[1] == '-c' and 'find_spec' in sys.argv[2]:\n"
            "    mods = [m for m in sys.argv[3].split(',') if m]\n"
            "    sys.exit(0 if all(m in PACKAGES for m in mods) else 1)\n"
            "if CALL_LOG:\n"
            "    with open(CALL_LOG, 'a', encoding='utf-8') as f:\n"
            "        f.write(json.dumps({\n"
            "            'argv': sys.argv[1:],\n"
            "            'HF_HUB_OFFLINE': os.environ.get('HF_HUB_OFFLINE'),\n"
            "            'TRANSFORMERS_OFFLINE': os.environ.get('TRANSFORMERS_OFFLINE'),\n"
            "            'HF_HUB_DISABLE_TELEMETRY': os.environ.get('HF_HUB_DISABLE_TELEMETRY'),\n"
            "        }) + '\\n')\n"
            f"sys.exit({rc})\n"
        )
        py.chmod(0o755)
        return path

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
        self.assertIn("--ai-venv", done.stdout)
        self.assertIn("--ai-train-venv", done.stdout)
        self.assertIn("OSHIRUKO_AI_VENV", done.stdout)
        self.assertIn("Minimums", done.stdout)

    def test_unknown_option_and_bad_args_exit_2(self):
        self.assertEqual(self.run_script("--nope").returncode, 2)
        self.assertEqual(self.run_script("--jobs=x").returncode, 2)
        self.assertEqual(self.run_script("--jobs").returncode, 2)
        self.assertEqual(self.run_script("--ai-venv").returncode, 2)
        self.assertEqual(self.run_script("--ai-train-venv").returncode, 2)

    def test_jobs_equals_form_is_accepted(self):
        self.assertEqual(self.run_script("--jobs=3", "--list").returncode, 0)

    def test_minimums_are_stored_in_the_script(self):
        text = SCRIPT.read_text()
        for name in ("MIN_TARGETS_FULL", "MIN_CASES_FULL", "MAX_SKIPPED_FULL", "REQUIRED_FLOW_TARGET"):
            self.assertRegex(text, rf"(?m)^{name}=\S+")

    def test_failing_incremental_check_stops_before_bazel_tests(self):
        marker = Path(self._tmp.name) / "bazel-called.txt"
        _, copied, log_dir, env = self._make_sandbox_repo(
            inc_script_body="#!/bin/sh\necho 'FAIL (header): stale object' >&2\nexit 1\n",
            bazel_marker=marker,
        )
        done = self.run_script("--quick", script=copied, env=env)
        self.assertEqual(done.returncode, 1, done.stdout + done.stderr)
        self.assertRegex(done.stdout, r"incremental build\s+FAIL")
        self.assertIn("FAIL (header): stale object", done.stderr)
        self.assertIn("RESULT: FAIL", done.stdout)
        self.assertFalse(marker.exists(), "Bazel tests must not run when incremental check fails")
        self.assertFalse((log_dir / "bazel-test.log").exists())

    def test_qt_without_text_browser_fails_in_preflight(self):
        # A Qt from the older build_qt.py has no QTextBrowser header; the run
        # must say to rebuild Qt before any build starts.
        marker = Path(self._tmp.name) / "bazel-called-qt.txt"
        inc_marker = Path(self._tmp.name) / "inc-called-qt.txt"
        _, copied, log_dir, env = self._make_sandbox_repo(
            inc_script_body=f"#!/bin/sh\ntouch '{inc_marker}'\nexit 0\n",
            bazel_marker=marker,
            qt_text_browser=False,
        )
        done = self.run_script("--quick", script=copied, env=env)
        self.assertEqual(done.returncode, 1, done.stdout + done.stderr)
        self.assertIn(
            "Qt was built without QTextBrowser and Markdown: rerun build_qt.py (build guide step 2)",
            done.stderr)
        self.assertRegex(done.stdout, r"preflight\s+FAIL")
        self.assertIn("RESULT: FAIL", done.stdout)
        self.assertFalse(inc_marker.exists(), "the incremental check must not run after a failed preflight")
        self.assertFalse(marker.exists(), "Bazel must not run after a failed preflight")
        self.assertFalse((log_dir / "bazel-test.log").exists())

    def test_qt_with_text_browser_passes_preflight(self):
        _, copied, _, env = self._make_sandbox_repo(inc_script_body="#!/bin/sh\nexit 0\n")
        done = self.run_script("--quick", script=copied, env=env)
        self.assertRegex(done.stdout, r"preflight\s+PASS", done.stdout + done.stderr)
        self.assertNotIn("QTextBrowser", done.stderr)

    def test_missing_ai_venvs_record_skip_never_silent_pass(self):
        _, copied, log_dir, env = self._make_sandbox_repo(
            inc_script_body="#!/bin/sh\necho 'PASS'\nexit 0\n",
        )
        missing_root = Path(self._tmp.name) / "does-not-exist"
        env["OSHIRUKO_BUILD_TOOLS_DIR"] = str(missing_root)
        done = self.run_script(script=copied, env=env)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertRegex(done.stdout, r"check: ai-tools\s+SKIP")
        self.assertRegex(done.stdout, r"check: ai-colab-tests\s+SKIP")
        self.assertNotRegex(done.stdout, r"check: ai-tools\s+PASS")
        self.assertNotRegex(done.stdout, r"check: ai-colab-tests\s+PASS")
        self.assertIn("2 skipped", done.stdout)
        self.assertIn("SKIP: ai-tools", (log_dir / "check-ai-tools.log").read_text())
        self.assertIn("SKIP: ai-colab-tests", (log_dir / "check-ai-colab-tests.log").read_text())

    def test_incomplete_ai_venv_records_skip_not_silent_pass(self):
        _, copied, _, env = self._make_sandbox_repo(
            inc_script_body="#!/bin/sh\necho 'PASS'\nexit 0\n",
        )
        empty_ai = self._make_fake_venv(Path(self._tmp.name) / "empty-ai", packages=set())
        empty_train = self._make_fake_venv(Path(self._tmp.name) / "empty-train", packages={"transformers"})
        done = self.run_script(
            f"--ai-venv={empty_ai}", f"--ai-train-venv={empty_train}", script=copied, env=env,
        )
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertRegex(done.stdout, r"check: ai-tools\s+SKIP.*missing required package")
        self.assertRegex(done.stdout, r"check: ai-colab-tests\s+SKIP.*missing required package")
        self.assertIn("2 skipped", done.stdout)

    def test_present_ai_venvs_run_offline_and_propagate_failures(self):
        _, copied, _, env = self._make_sandbox_repo(
            inc_script_body="#!/bin/sh\necho 'PASS'\nexit 0\n",
        )
        call_log = Path(self._tmp.name) / "venv-calls.jsonl"
        ai_venv = self._make_fake_venv(
            Path(self._tmp.name) / "venv-ai", packages={"sudachipy"}, rc=0, call_log=call_log,
        )
        train_venv = self._make_fake_venv(
            Path(self._tmp.name) / "venv-ai-train",
            packages={"huggingface_hub", "transformers"}, rc=0, call_log=call_log,
        )
        done = self.run_script(
            "--ai-venv", str(ai_venv), "--ai-train-venv", str(train_venv),
            script=copied, env=env,
        )
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertRegex(done.stdout, r"check: ai-tools\s+PASS")
        self.assertRegex(done.stdout, r"check: ai-colab-tests\s+PASS")
        self.assertIn("0 skipped", done.stdout)
        calls = [json.loads(line) for line in call_log.read_text().splitlines()]
        self.assertEqual(len(calls), 2)
        for call in calls:
            self.assertEqual(call["HF_HUB_OFFLINE"], "1")
            self.assertEqual(call["TRANSFORMERS_OFFLINE"], "1")
            self.assertEqual(call["HF_HUB_DISABLE_TELEMETRY"], "1")
        self.assertIn("tools/ai/tests", calls[0]["argv"])
        self.assertIn("tools/ai/tests/test_colab_finetune.py", calls[1]["argv"])

        # A failing AI test fails the regression suite.
        bad_ai = self._make_fake_venv(Path(self._tmp.name) / "venv-ai-bad", packages={"sudachipy"}, rc=1)
        done_fail = self.run_script(
            f"--ai-venv={bad_ai}", f"--ai-train-venv={train_venv}",
            script=copied, env=env,
        )
        self.assertEqual(done_fail.returncode, 1, done_fail.stdout + done_fail.stderr)
        self.assertRegex(done_fail.stdout, r"check: ai-tools\s+FAIL")
        self.assertIn("RESULT: FAIL", done_fail.stdout)


class IncrementalCheckTest(unittest.TestCase):
    """Self-test of tools/check_incremental_build.sh with a fake bazelisk."""

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        tmp = Path(self._tmp.name)
        self.repo = tmp / "repo"
        (self.repo / "tools").mkdir(parents=True)
        self.probe_dir = self.repo / "src" / "bazel" / "incremental_check"
        self.probe_dir.mkdir(parents=True)
        self.qt_widgets = self.repo / "src" / "third_party" / "qt" / "include" / "QtWidgets"
        self.qt_widgets.mkdir(parents=True)
        (self.qt_widgets / "QTextBrowser").write_text('#include "qtextbrowser.h"\n')
        self.script = self.repo / "tools" / "check_incremental_build.sh"
        shutil.copy2(INC_SCRIPT, self.script)
        self.script.chmod(0o755)
        self.bin = tmp / "bin"
        self.bin.mkdir()
        self.trace = tmp / "trace.jsonl"

    def _install_fake_bazel(self, mode: str):
        bazel = self.bin / "bazelisk"
        bazel.write_text(
            f"#!{sys.executable}\n"
            "import json, os, re, sys\n"
            "from pathlib import Path\n"
            f"MODE = {mode!r}\n"
            f"TRACE = Path({str(self.trace)!r})\n"
            "probe = Path.cwd() / 'bazel' / 'incremental_check'\n"
            "h_path = probe / 'header_value.h'\n"
            "g_path = probe / 'generated_value.txt'\n"
            "h_txt = h_path.read_text()\n"
            "g_txt = g_path.read_text()\n"
            "h_val = int(re.search(r'kHeaderValue = (\\d+);', h_txt).group(1))\n"
            "g_val = int(g_txt.strip())\n"
            "entries = [json.loads(l) for l in TRACE.read_text().splitlines()] if TRACE.exists() else []\n"
            "step = len(entries) + 1\n"
            "entries.append({\n"
            "    'step': step, 'h': h_val, 'g': g_val,\n"
            "    'h_mtime': h_path.stat().st_mtime_ns, 'g_mtime': g_path.stat().st_mtime_ns,\n"
            "})\n"
            "TRACE.write_text('\\n'.join(json.dumps(e) for e in entries) + '\\n')\n"
            "if MODE == 'build_fail':\n"
            "    sys.exit(1)\n"
            "if MODE == 'stale_header' and step == 2:\n"
            "    h_val = entries[0]['h']\n"
            "if MODE == 'stale_generated' and step == 3:\n"
            "    g_val = entries[1]['g']\n"
            "print(f'header={h_val} generated={g_val}')\n"
        )
        bazel.chmod(0o755)

    def _run_inc(self):
        env = dict(os.environ, PATH=f"{self.bin}:{os.environ['PATH']}")
        return subprocess.run([str(self.script)], capture_output=True, text=True, env=env)

    def test_changes_header_and_generated_in_separate_steps(self):
        self._install_fake_bazel("ok")
        done = self._run_inc()
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertIn("PASS:", done.stdout)
        entries = [json.loads(line) for line in self.trace.read_text().splitlines()]
        self.assertEqual(len(entries), 3)
        # Step 2 changes only header_value.h (generated_value.txt untouched).
        self.assertNotEqual(entries[1]["h"], entries[0]["h"])
        self.assertEqual(entries[1]["g"], entries[0]["g"])
        self.assertEqual(entries[1]["g_mtime"], entries[0]["g_mtime"])
        # Step 3 changes only generated_value.txt (header_value.h untouched).
        self.assertEqual(entries[2]["h"], entries[1]["h"])
        self.assertEqual(entries[2]["h_mtime"], entries[1]["h_mtime"])
        self.assertNotEqual(entries[2]["g"], entries[1]["g"])
        # Both temporary probe inputs are cleaned up on exit.
        self.assertFalse((self.probe_dir / "header_value.h").exists())
        self.assertFalse((self.probe_dir / "generated_value.txt").exists())

    def test_detects_stale_header_only(self):
        self._install_fake_bazel("stale_header")
        done = self._run_inc()
        self.assertEqual(done.returncode, 1)
        self.assertIn("FAIL (header):", done.stderr)
        self.assertIn("another run may be using this folder", done.stderr)
        self.assertFalse((self.probe_dir / "header_value.h").exists())
        self.assertFalse((self.probe_dir / "generated_value.txt").exists())

    def test_detects_stale_generated_include_only(self):
        self._install_fake_bazel("stale_generated")
        done = self._run_inc()
        self.assertEqual(done.returncode, 1)
        self.assertIn("FAIL (generated include):", done.stderr)
        self.assertIn("another run may be using this folder", done.stderr)
        self.assertFalse((self.probe_dir / "header_value.h").exists())
        self.assertFalse((self.probe_dir / "generated_value.txt").exists())

    def test_build_failure_mentions_concurrent_run(self):
        self._install_fake_bazel("build_fail")
        done = self._run_inc()
        self.assertEqual(done.returncode, 1)
        self.assertIn("FAIL (baseline):", done.stderr)
        self.assertIn("another run may be using this folder", done.stderr)
        self.assertFalse((self.probe_dir / "header_value.h").exists())
        self.assertFalse((self.probe_dir / "generated_value.txt").exists())

    def test_qt_without_text_browser_fails_before_bazel(self):
        (self.qt_widgets / "QTextBrowser").unlink()
        self._install_fake_bazel("ok")
        done = self._run_inc()
        self.assertEqual(done.returncode, 1)
        self.assertIn(
            "FAIL (Qt): Qt was built without QTextBrowser and Markdown: rerun build_qt.py (build guide step 2)",
            done.stderr)
        self.assertFalse(self.trace.exists(), "Bazel must not run without the Qt header")

    def test_missing_qt_fails_before_bazel(self):
        shutil.rmtree(self.repo / "src" / "third_party")
        self._install_fake_bazel("ok")
        done = self._run_inc()
        self.assertEqual(done.returncode, 1)
        self.assertIn("FAIL (Qt): Qt missing", done.stderr)
        self.assertFalse(self.trace.exists())


if __name__ == "__main__":
    unittest.main()
