#!/bin/zsh
# One-command regression suite for Oshiruko (macOS, Apple Silicon).
#
#   tools/run_regression.sh [--quick] [--fresh] [--list] [--jobs N]
#
# Runs, in order:
#   1. preflight (toolchain, generated dictionary, Qt, dependencies)
#   2. every Bazel test that builds on macOS arm64 (unit tests, session
#      scenario tests and the input-flow tests of
#      src/session/session_handler_input_flow_test.cc)
#   3. the Python checks (offline audit, release preflight and postflight,
#      release and dictionary tools)
#
# Prints pass/fail counts and the run time, and exits 0 only if nothing
# failed unexpectedly. Tests listed in tools/regression_known_failures.txt
# fail on the unchanged fork; they are reported separately, still run, and the
# suite fails if one of them starts passing (so the list gets cleaned up).
#
# --quick   only the session and engine tests (a few minutes)
# --fresh   re-run every test even if Bazel has a cached passing result
# --list    print the Bazel test targets and exit
# --jobs N  Bazel parallelism (default 4: the Mac has 16 GB of RAM)
#
# Setup that this script does not do for you (see docs/build_oshiruko_macos.md):
# tools/dictionary/prepare_daily_dictionary.sh, src/build_tools/update_deps.py
# and src/build_tools/build_qt.py. Preflight tells you which one is missing.
#
# Environment: REGRESSION_RESULTS_DIR (default build output under
# $TMPDIR) receives the logs of each step.

set -u
set -o pipefail

SCRIPT_DIR="${0:A:h}"
REPO_ROOT="${SCRIPT_DIR:h}"
SRC_DIR="$REPO_ROOT/src"
KNOWN_FAILURES_FILE="$SCRIPT_DIR/regression_known_failures.txt"

QUICK=0
FRESH=0
LIST_ONLY=0
JOBS=4
while (( $# )); do
  case "$1" in
    --quick) QUICK=1 ;;
    --fresh) FRESH=1 ;;
    --list) LIST_ONLY=1 ;;
    --jobs) shift; JOBS="${1:?--jobs needs a number}" ;;
    -h|--help) sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) print -u2 "unknown option: $1"; exit 2 ;;
  esac
  shift
done

export SSL_CERT_FILE="${SSL_CERT_FILE:-/etc/ssl/cert.pem}"
LOG_DIR="${REGRESSION_RESULTS_DIR:-${TMPDIR:-/tmp}/oshiruko-regression-$(date +%Y%m%d-%H%M%S)}"
mkdir -p "$LOG_DIR"

BAZEL_FLAGS=(--config=oss_macos --macos_cpus=arm64 "--jobs=$JOBS" -c opt)
(( FRESH )) && BAZEL_FLAGS+=(--nocache_test_results)

typeset -a STEP_NAMES STEP_RESULTS STEP_SECONDS
FAILED=0
START_ALL=$SECONDS

fail_step() { FAILED=1; }

record() {  # name result seconds
  STEP_NAMES+=("$1"); STEP_RESULTS+=("$2"); STEP_SECONDS+=("$3")
}

# ---- 1. preflight -----------------------------------------------------------

preflight() {
  local ok=1
  [[ "$(uname -s)" == Darwin && "$(uname -m)" == arm64 ]] || { print -u2 "needs macOS on Apple Silicon"; ok=0; }
  command -v bazelisk >/dev/null || { print -u2 "bazelisk not found"; ok=0; }
  command -v python3 >/dev/null || { print -u2 "python3 not found"; ok=0; }
  if [[ ! -f "$SRC_DIR/data/dictionary_koyasi/generated/profiled/mozcdic-ut-daily.txt" ]]; then
    print -u2 "daily dictionary missing: run tools/dictionary/prepare_daily_dictionary.sh"; ok=0
  fi
  if [[ ! -d "$SRC_DIR/third_party/qt" ]]; then
    print -u2 "Qt missing: run (cd src && python3 build_tools/update_deps.py && python3 build_tools/build_qt.py --release --confirm_license --macos_cpus=arm64)"; ok=0
  fi
  (( ok ))
}

if (( LIST_ONLY )); then
  cd "$SRC_DIR" && bazelisk query "${BAZEL_FLAGS[@]}" 'kind(".*_test", //...)' 2>/dev/null
  exit $?
fi

t0=$SECONDS
if preflight; then record "preflight" PASS $(( SECONDS - t0 )); else
  record "preflight" FAIL $(( SECONDS - t0 )); fail_step
fi

# ---- 2. Bazel tests ---------------------------------------------------------

typeset -i B_PASS=0 B_FAIL=0 B_SKIPPED=0 B_KNOWN=0
typeset -a UNEXPECTED_FAILS KNOWN_STILL_PASSING
CASES=

known_failures() {  # prints one target per line
  [[ -f "$KNOWN_FAILURES_FILE" ]] || return 0
  grep -v '^[[:space:]]*#' "$KNOWN_FAILURES_FILE" | awk 'NF {print $1}'
}

run_bazel_tests() {
  local targets=('//...')
  (( QUICK )) && targets=('//session/...' '//engine/...' '//composer/...' '//converter/...')
  local log="$LOG_DIR/bazel-test.log"
  ( cd "$SRC_DIR" && bazelisk test "${BAZEL_FLAGS[@]}" --keep_going --build_tests_only \
      --test_summary=short --test_output=errors "${targets[@]}" ) >"$log" 2>&1
  local rc=$?

  # Summary lines look like: //session:foo_test      PASSED in 0.4s
  local summary="$LOG_DIR/bazel-summary.txt"
  grep -E '^//.* (PASSED|FAILED|TIMEOUT|FLAKY|NO STATUS|FAILED TO BUILD|SKIPPED)' "$log" \
    | sed -E 's/\x1b\[[0-9;]*m//g' | sort -u >"$summary"
  B_PASS=$(grep -cE ' (PASSED|FLAKY)' "$summary")
  # SKIPPED = Bazel found the target incompatible with this platform (the
  # Linux ibus, Linux scorer and Qt build checks). Not a failure.
  B_SKIPPED=$(grep -cE ' SKIPPED' "$summary")
  local line target
  local -a known; known=("${(@f)$(known_failures)}")
  while IFS= read -r line; do
    target="${line%% *}"
    if [[ "$line" == *SKIPPED* ]]; then
      continue
    fi
    if [[ "$line" == *PASSED* || "$line" == *FLAKY* ]]; then
      if (( ${known[(Ie)$target]} )); then KNOWN_STILL_PASSING+=("$target"); fi
      continue
    fi
    if (( ${known[(Ie)$target]} )); then
      B_KNOWN+=1
    else
      B_FAIL+=1; UNEXPECTED_FAILS+=("$line")
    fi
  done <"$summary"
  # Build errors that stop a test from being listed at all.
  if (( rc != 0 && B_FAIL == 0 && B_KNOWN == 0 )); then
    B_FAIL=1; UNEXPECTED_FAILS+=("bazel exited $rc without a test summary (see $log)")
  fi
  # Individual test cases (gtest) behind the targets, from the XML reports.
  CASES=$(python3 - "$SRC_DIR/bazel-testlogs" "$summary" <<'PYEOF'
import sys, xml.etree.ElementTree as ET
logs, summary = sys.argv[1], sys.argv[2]
total = failed = skipped = 0
for line in open(summary):
    target = line.split()[0]  # //pkg:name
    pkg, _, name = target[2:].partition(":")
    try:
        root = ET.parse(f"{logs}/{pkg}/{name}/test.xml").getroot()
    except (OSError, ET.ParseError):
        continue
    total += int(root.get("tests", 0))
    failed += int(root.get("failures", 0)) + int(root.get("errors", 0))
    skipped += int(root.get("skipped", root.get("disabled", 0)))
print(f"{total} {failed} {skipped}")
PYEOF
  )
  return $(( B_FAIL > 0 || ${#KNOWN_STILL_PASSING} > 0 ))
}

if (( ! FAILED )); then
  t0=$SECONDS
  if run_bazel_tests; then record "bazel tests" PASS $(( SECONDS - t0 )); else
    record "bazel tests" FAIL $(( SECONDS - t0 )); fail_step
  fi
fi

# ---- 3. Python and shell checks ---------------------------------------------

typeset -i P_PASS=0 P_FAIL=0

run_check() {  # name command...
  local name="$1"; shift
  local t=$SECONDS
  if ( cd "$REPO_ROOT" && "$@" ) >"$LOG_DIR/check-${name}.log" 2>&1; then
    P_PASS+=1; record "check: $name" PASS $(( SECONDS - t ))
  else
    P_FAIL+=1; record "check: $name" FAIL $(( SECONDS - t )); fail_step
  fi
}

if (( ! QUICK )); then
  run_check offline-audit-tests python3 -m unittest discover -s tools/tests -p 'test_macos_offline_audit.py'
  run_check offline-source python3 tools/check_macos_offline_source.py
  run_check mac-preflight python3 src/mac/preflight_mozkey_release_test.py
  run_check mac-postflight python3 src/mac/test_postflight_mozkey_oss_filter.py
  run_check release-tools python3 -m unittest discover -s tools/release/tests -p 'test_*.py'
  # tools/dictionary/tests/test_merge_ut_patch.py needs the patched merge
  # script that prepare_daily_dictionary.sh creates; that script runs it.
  run_check dictionary-tools python3 -m unittest \
    tools/dictionary/tests/test_convert_nico_pixiv_pos.py \
    tools/dictionary/tests/test_pin_dictionary_inputs.py
fi

# ---- summary ----------------------------------------------------------------

print
print "=============== regression summary ==============="
for i in {1..${#STEP_NAMES}}; do
  printf '  %-28s %-5s %5ds\n' "${STEP_NAMES[i]}" "${STEP_RESULTS[i]}" "${STEP_SECONDS[i]}"
done
print "  Bazel tests:   $B_PASS passed, $B_FAIL failed, $B_KNOWN known failures, $B_SKIPPED skipped (not for macOS)"
print "  Test cases:    ${CASES:-unknown} (total, failed, skipped; from Bazel XML reports of the targets above)"
print "  Other checks:  $P_PASS passed, $P_FAIL failed"
if (( ${#UNEXPECTED_FAILS} )); then
  print "  Unexpected failures:"; printf '    %s\n' "${UNEXPECTED_FAILS[@]}"
fi
if (( ${#KNOWN_STILL_PASSING} )); then
  print "  Listed as known failures but now passing (remove from the list):"
  printf '    %s\n' "${KNOWN_STILL_PASSING[@]}"
fi
total=$(( SECONDS - START_ALL ))
printf '  Run time: %dm%02ds   Logs: %s\n' $(( total / 60 )) $(( total % 60 )) "$LOG_DIR"
if (( FAILED )); then print "RESULT: FAIL"; exit 1; fi
print "RESULT: PASS"
