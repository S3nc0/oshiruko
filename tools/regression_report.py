#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Judges one `bazelisk test` run for tools/run_regression.sh.

Input is Bazel's build event JSON (--build_event_json_file) and the test.xml
files it points to, plus the exit code of Bazel. Nothing is read from the
console log. The verdict is conservative: anything that is not clearly a pass
is a failure, and the known-failures file can excuse only individual test
cases of a target that really ran and failed.

Exit status: 0 = pass, 1 = fail, 2 = bad arguments or unreadable input.
"""

from __future__ import annotations

import argparse
import json
import sys
import urllib.parse
import xml.etree.ElementTree as ET
from dataclasses import dataclass, field
from pathlib import Path

# Bazel exit codes: 0 success, 3 tests failed. Everything else (1 build
# failure, 2 command line, 4 no tests found, 8 interrupted, ...) is an error.
EXIT_OK = 0
EXIT_TESTS_FAILED = 3

PASSING_STATUSES = {"PASSED", "FLAKY"}


@dataclass
class Case:
    name: str
    ran: bool
    failed: bool


@dataclass
class Target:
    label: str
    state: str = "unknown"  # passed failed skipped build_error no_result
    status: str = ""  # Bazel's overallStatus
    detail: str = ""
    xml_files: dict = field(default_factory=dict)  # shard -> (attempt, path)
    cases: list = field(default_factory=list)
    xml_problem: str = ""


def parse_known_failures(path: Path | None) -> dict[tuple[str, str], str]:
    """Lines: `//pkg:target  Suite.Case  reason`. Returns {(target, case): reason}."""
    known: dict[tuple[str, str], str] = {}
    if path is None or not path.exists():
        return known
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split(None, 2)
        if len(parts) < 2 or not parts[0].startswith("//"):
            raise ValueError(
                f"{path}:{number}: expected '//pkg:target  Suite.Case  reason', got: {line}")
        known[(parts[0], parts[1])] = parts[2] if len(parts) > 2 else ""
    return known


def read_events(path: Path):
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            line = line.strip()
            if line:
                yield json.loads(line)


def uri_to_path(uri: str) -> Path:
    parsed = urllib.parse.urlparse(uri)
    return Path(urllib.parse.unquote(parsed.path))


def parse_test_xml(path: Path) -> list[Case]:
    root = ET.parse(path).getroot()
    cases = []
    for element in root.iter("testcase"):
        name = f"{element.get('classname', '')}.{element.get('name', '')}".lstrip(".")
        failed = element.find("failure") is not None or element.find("error") is not None
        skipped = (element.find("skipped") is not None
                   or element.get("status") == "notrun"
                   or element.get("result") in ("skipped", "suppressed"))
        cases.append(Case(name=name, ran=not skipped and not failed, failed=failed))
    return cases


def collect(bep: Path):
    """Returns (targets, exit_code, exit_name, global_errors)."""
    targets: dict[str, Target] = {}
    exit_code = None
    exit_name = ""
    errors: list[str] = []

    def target(label: str) -> Target:
        return targets.setdefault(label, Target(label))

    for event in read_events(bep):
        event_id = event.get("id", {})
        if "targetConfigured" in event_id:
            kind = event.get("configured", {}).get("targetKind", "")
            if kind.endswith("test rule") or "test" in kind:
                target(event_id["targetConfigured"]["label"])
        elif "targetCompleted" in event_id:
            label = event_id["targetCompleted"]["label"]
            if label not in targets:
                continue  # a library, not a test
            t = targets[label]
            if "aborted" in event:
                reason = event["aborted"].get("reason", "")
                if reason == "SKIPPED":
                    t.state = "skipped"
                else:
                    t.state = "build_error"
                    t.detail = f"{reason}: {event['aborted'].get('description', '')}"
            elif event.get("completed", {}).get("success") is False:
                t.state = "build_error"
                t.detail = "target did not build"
        elif "testResult" in event_id:
            label = event_id["testResult"]["label"]
            t = target(label)
            shard = event_id["testResult"].get("shard", 1)
            attempt = event_id["testResult"].get("attempt", 1)
            for output in event.get("testResult", {}).get("testActionOutput", []):
                if output.get("name") == "test.xml":
                    previous = t.xml_files.get(shard)
                    if previous is None or attempt >= previous[0]:
                        t.xml_files[shard] = (attempt, uri_to_path(output["uri"]))
        elif "testSummary" in event_id:
            t = target(event_id["testSummary"]["label"])
            t.status = event.get("testSummary", {}).get("overallStatus", "")
            t.state = "passed" if t.status in PASSING_STATUSES else "failed"
        elif "buildFinished" in event_id:
            finished = event.get("finished", {})
            code = finished.get("exitCode", {})
            exit_code = code.get("code", 0)
            exit_name = code.get("name", "")
        elif "aborted" in event:
            reason = event["aborted"].get("reason", "")
            description = event["aborted"].get("description", "")
            errors.append(f"Bazel aborted ({reason}): {description}")

    for t in targets.values():
        if t.state == "unknown":
            t.state = "no_result"
        if t.state in ("passed", "failed"):
            if not t.xml_files:
                t.xml_problem = "no test.xml was produced"
            for _, (_, path) in sorted(t.xml_files.items()):
                try:
                    t.cases.extend(parse_test_xml(path))
                except (OSError, ET.ParseError) as error:
                    t.xml_problem = f"cannot read {path}: {error}"
    return targets, exit_code, exit_name, errors


def judge(args) -> tuple[bool, list[str]]:
    try:
        known = parse_known_failures(Path(args.known) if args.known else None)
    except ValueError as error:
        return False, [f"FAIL: {error}"]
    bep = Path(args.bep)
    if not bep.exists():
        return False, [f"FAIL: no build event file at {bep}: Bazel did not get as far as reporting"]
    try:
        targets, exit_code, exit_name, global_errors = collect(bep)
    except (OSError, json.JSONDecodeError) as error:
        return False, [f"FAIL: cannot read {bep}: {error}"]

    problems: list[str] = list(global_errors)
    notes: list[str] = []

    # 1. How Bazel itself ended.
    if exit_code is None:
        problems.append("the build event file has no buildFinished event: Bazel did not finish")
    if args.bazel_exit not in (EXIT_OK, EXIT_TESTS_FAILED):
        problems.append(f"Bazel exited with status {args.bazel_exit}"
                        f" ({exit_name or 'not a test failure'}); only 0 or 3 can be a test result")
    if exit_code is not None and exit_code != args.bazel_exit:
        problems.append(f"Bazel exit status {args.bazel_exit} differs from the event file's {exit_code}")

    passed = [t for t in targets.values() if t.state == "passed"]
    failed = [t for t in targets.values() if t.state == "failed"]
    skipped = [t for t in targets.values() if t.state == "skipped"]
    broken = [t for t in targets.values() if t.state in ("build_error", "no_result")]
    for t in broken:
        problems.append(f"{t.label}: {'build error' if t.state == 'build_error' else 'no result'}"
                        f" {t.detail}".rstrip())

    if args.bazel_exit == EXIT_TESTS_FAILED and not failed:
        problems.append("Bazel reported failing tests (exit 3) but no target has a failed result")
    if args.bazel_exit == EXIT_OK and failed:
        problems.append("Bazel exited 0 although a target has a failed result")

    # 2. Cases of each target; failed targets and the known-failures list.
    cases_ran = 0
    cases_failed = 0
    cases_skipped = 0
    excused: list[tuple[str, str]] = []
    failing_seen: set[tuple[str, str]] = set()
    for t in passed + failed:
        if t.xml_problem:
            problems.append(f"{t.label}: {t.xml_problem}")
        ran = [c for c in t.cases if c.ran]
        cases_ran += len(ran)
        cases_skipped += sum(1 for c in t.cases if not c.ran and not c.failed)
        bad = [c for c in t.cases if c.failed]
        cases_failed += len(bad)
        if t.state == "passed" and bad:
            problems.append(f"{t.label}: reported PASSED but its XML has failing cases: "
                            + ", ".join(c.name for c in bad))
        if t.state == "passed" and not ran and not t.xml_problem:
            if t.label in (args.allow_no_cases or []):
                notes.append(f"{t.label}: no case runs on this platform, by design")
            else:
                problems.append(f"{t.label}: PASSED but ran 0 test cases")
        if t.state == "failed":
            if t.status != "FAILED":
                problems.append(f"{t.label}: {t.status} (timeout, incomplete or crash is never excused)")
                continue
            real = [c for c in bad if c.name != t.label]  # Bazel names a synthetic case after the target
            synthetic = len(bad) != len(real)
            if not bad or synthetic or t.xml_problem:
                problems.append(f"{t.label}: FAILED without a failing test case (crash or build-style error)")
                continue
            for c in real:
                key = (t.label, c.name)
                failing_seen.add(key)
                if key in known:
                    excused.append(key)
                else:
                    problems.append(f"{t.label}: new failing case {c.name}")

    # 3. The known-failures list must stay true.
    for (label, case), reason in sorted(known.items()):
        t = targets.get(label)
        if t is None:
            if args.full:
                problems.append(f"known failure {label} {case}: the target is not in this run (renamed or deleted); remove it")
            continue
        if (label, case) not in failing_seen:
            problems.append(f"known failure {label} {case} did not fail ({t.state}); remove it from the list")

    # 4. Evidence that enough ran.
    ran_targets = len(passed) + len(failed)
    if not targets:
        problems.append("no test targets were found in the build event file")
    if ran_targets == 0:
        problems.append("no test target ran (all skipped, or none selected)")
    if len(skipped) and len(skipped) == len(targets):
        problems.append("every test target was skipped")
    if ran_targets < args.min_targets:
        problems.append(f"only {ran_targets} test targets ran; the minimum is {args.min_targets}")
    if cases_ran < args.min_cases:
        problems.append(f"only {cases_ran} test cases ran; the minimum is {args.min_cases}")
    if args.max_skipped is not None and len(skipped) > args.max_skipped:
        problems.append(f"{len(skipped)} targets were skipped; the maximum is {args.max_skipped}")
    for requirement in args.require or []:
        label, _, minimum = requirement.partition(":min=")
        t = targets.get(label)
        minimum_cases = int(minimum or 1)
        if t is None or t.state != "passed":
            problems.append(f"required target {label} did not pass ({'missing' if t is None else t.state})")
        elif sum(1 for c in t.cases if c.ran) < minimum_cases or any(not c.ran for c in t.cases):
            problems.append(f"required target {label} must run at least {minimum_cases} cases and skip none;"
                            f" it ran {sum(1 for c in t.cases if c.ran)}")
    lines = [
        f"  Bazel tests:   {len(passed)} passed, {len(failed)} failed"
        f" ({len({label for label, _ in excused})} of them only with known failures),"
        f" {len(skipped)} skipped (not for macOS), {len(broken)} did not build or report",
        f"  Test cases:    {cases_ran} ran, {cases_failed} failed ({len(excused)} known),"
        f" {cases_skipped} skipped or disabled",
    ]
    if excused:
        lines.append("  Known failures (excused, exact target and case):")
        lines += [f"    {label} {case}" for label, case in excused]
    if problems:
        lines.append("  Problems:")
        lines += [f"    {p}" for p in problems]
    return not problems, lines


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--bep", required=True, help="build event JSON file")
    parser.add_argument("--bazel-exit", type=int, required=True)
    parser.add_argument("--known", help="known failures file")
    parser.add_argument("--min-targets", type=int, default=1)
    parser.add_argument("--min-cases", type=int, default=1)
    parser.add_argument("--max-skipped", type=int)
    parser.add_argument("--require", action="append",
                        help="//target:min=N must pass with at least N cases and none skipped")
    parser.add_argument("--allow-no-cases", action="append", metavar="//TARGET",
                        help="a target that has no runnable case on macOS by design (a Windows-only"
                             " test); a failing case or a missing report is still an error")
    parser.add_argument("--full", action="store_true",
                        help="the whole tree was tested: known failures for unknown targets are errors")
    args = parser.parse_args(argv)
    ok, lines = judge(args)
    print("\n".join(lines))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
