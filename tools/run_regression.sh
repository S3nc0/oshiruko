#!/bin/zsh
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

# One-command regression suite for Oshiruko (macOS, Apple Silicon).
#
#   tools/run_regression.sh [--quick] [--fresh] [--list] [--jobs N]
#                           [--ai-venv DIR] [--ai-train-venv DIR]
#
# Runs, in order:
#   1. preflight (toolchain, generated dictionary, Qt, dependencies)
#   2. incremental build check (tools/check_incremental_build.sh): without it
#      the tests could pass on objects older than the headers they use
#   3. every Bazel test that builds on macOS arm64 (unit tests, session
#      scenario tests and the input-flow tests of
#      src/session/session_handler_input_flow_test.cc)
#   4. the Python checks (offline audit, release preflight and postflight,
#      release and dictionary tools, AI data/scoring/Colab tools when their
#      virtualenvs are present, and the self-test of this script), and the
#      log privacy check (tools/check_log_privacy.py: no log line prints typed
#      text) with its self-test, and the third-party notices check
#      (src/build_tools/check_third_party_notices.py --source) with its
#      self-test; these last five also run with --quick
#
# Prints pass/fail counts and the run time, and exits 0 only if nothing
# failed unexpectedly. The Bazel run is judged by tools/regression_report.py
# from Bazel's build event JSON, not from the console log. It fails on any
# build error or crash, any failing test case, a Bazel exit status other than
# 0 or 3, every target skipped, a target that ran 0 cases, fewer targets or
# cases than the minimums below, or a missing input-flow test.
#
# tools/regression_known_failures.txt may excuse single test cases that fail
# on the unchanged fork. An entry is `//pkg:target  Suite.Case  reason` and
# matches that exact target and case only; it never hides a build error, a
# crash, a timeout or another failing case. An entry that no longer fails is
# itself an error, so the list cannot go stale.
#
# --quick              only the session, engine, composer and converter tests
# --fresh              re-run every test even if Bazel has a cached passing result
# --list               print the test targets (as --quick would select them with
#                      --quick) and exit; starts no build and leaves no files
# --jobs N             Bazel parallelism (default 4: the Mac has 16 GB of RAM);
#                      --jobs=N also works
# --ai-venv DIR        Python virtualenv with SudachiPy for tools/ai/tests
#                      (default: $OSHIRUKO_AI_VENV, or
#                      ${OSHIRUKO_BUILD_TOOLS_DIR:-$HOME/ime/build-tools}/venv-ai);
#                      skipped with SKIP when missing
# --ai-train-venv DIR  Python virtualenv with huggingface_hub and transformers
#                      for offline tools/ai/tests/test_colab_finetune.py checks
#                      (default: $OSHIRUKO_AI_TRAIN_VENV, or
#                      ${OSHIRUKO_BUILD_TOOLS_DIR:-$HOME/ime/build-tools}/venv-ai-train);
#                      skipped with SKIP when missing
#
# Setup that this script does not do for you (see docs/build_oshiruko_macos.md):
# tools/dictionary/prepare_daily_dictionary.sh, src/build_tools/update_deps.py
# and src/build_tools/build_qt.py. Preflight tells you which one is missing.
#
# Environment: REGRESSION_RESULTS_DIR receives the logs of each step (default:
# a timestamped folder under $TMPDIR). SSL_CERT_FILE defaults to
# /etc/ssl/cert.pem. OSHIRUKO_BUILD_TOOLS_DIR (default: $HOME/ime/build-tools),
# OSHIRUKO_AI_VENV and OSHIRUKO_AI_TRAIN_VENV override the AI test virtualenv
# locations.
#
# ---- Minimums (the evidence that enough tests ran) ----
# These are the numbers of the last full run that added tests (2026-12-05,
# the settings, dictionary tool, keymap editor, log privacy, renderer
# crash and placement, English smart rows, window size, candidate view and
# Qt binaries link, calculator precision, caret-move, window follow-up,
# review-note, word register reload and damaged-dictionary tests, the
# inactive window colour tests, the かな live conversion toggle tests, the
# session tests for turning live conversion off with Zenz or a delay, the
# typing log encryption tests, the licence notices tests and the typing log
# later-fix tests; the quick
# numbers are from a --quick --fresh run of the same tree). The baseline on
# the unchanged fork was 257 targets and 4711 cases. The run fails if fewer
# targets or cases ran. When you ADD tests, raise the numbers in the same
# commit. When tests are removed on purpose (for example an
# upstream merge), lower them in that merge commit and say why in its message;
# a drop nobody asked for is the thing this check exists to catch.
MIN_TARGETS_FULL=288        # test targets that ran (passed or failed) with //...
MIN_CASES_FULL=5261         # test cases that ran, from the test.xml of every shard
MAX_SKIPPED_FULL=10         # Linux-only and Qt-build targets Bazel skips on macOS
MIN_TARGETS_QUICK=78        # same, for --quick
MIN_CASES_QUICK=2045
# This target must pass with at least this many cases and none skipped.
REQUIRED_FLOW_TARGET="//session:session_handler_input_flow_test"
REQUIRED_FLOW_CASES=19
# Targets that pass with no runnable case on macOS, by design (Windows-only
# tests that call GTEST_SKIP, or have no test body here). Any other target that
# ran 0 cases fails. Add a target here only with the reason next to it.
ALLOWED_NO_CASES=(
  //session:zenz_named_pipe_client_test            # GTEST_SKIP: Windows named-pipe transport only
  //rewriter:zenz_feedback_candidate_rewriter_test # GTEST_SKIP: SkippedOnNonWindows
  //base:port_test                                 # 0 tests on this platform
)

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
BUILD_TOOLS_DIR="${OSHIRUKO_BUILD_TOOLS_DIR:-$HOME/ime/build-tools}"
AI_VENV="${OSHIRUKO_AI_VENV-$BUILD_TOOLS_DIR/venv-ai}"
AI_TRAIN_VENV="${OSHIRUKO_AI_TRAIN_VENV-$BUILD_TOOLS_DIR/venv-ai-train}"
while (( $# )); do
  case "$1" in
    --quick) QUICK=1 ;;
    --fresh) FRESH=1 ;;
    --list) LIST_ONLY=1 ;;
    --jobs) (( $# >= 2 )) || { print -u2 "--jobs needs a number"; exit 2; }; shift; JOBS="$1" ;;
    --jobs=*) JOBS="${1#--jobs=}" ;;
    --ai-venv) (( $# >= 2 )) || { print -u2 "--ai-venv needs a path"; exit 2; }; shift; AI_VENV="$1" ;;
    --ai-venv=*) AI_VENV="${1#--ai-venv=}" ;;
    --ai-train-venv) (( $# >= 2 )) || { print -u2 "--ai-train-venv needs a path"; exit 2; }; shift; AI_TRAIN_VENV="$1" ;;
    --ai-train-venv=*) AI_TRAIN_VENV="${1#--ai-train-venv=}" ;;
    -h|--help) sed -n '2,/^set -u/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) print -u2 "unknown option: $1"; exit 2 ;;
  esac
  shift
done
[[ "$JOBS" == <1-> ]] || { print -u2 "--jobs needs a positive number, got: $JOBS"; exit 2; }

export SSL_CERT_FILE="${SSL_CERT_FILE:-/etc/ssl/cert.pem}"

TEST_PATTERNS=('//...')
(( QUICK )) && TEST_PATTERNS=('//session/...' '//engine/...' '//composer/...' '//converter/...')

# --list must not build, create folders or hide errors.
if (( LIST_ONLY )); then
  cd "$SRC_DIR" || exit 1
  bazelisk query --config=oss_macos --noshow_progress --output=label "kind(\".*_test\", ${(j: + :)TEST_PATTERNS})"
  exit $?
fi

LOG_DIR="${REGRESSION_RESULTS_DIR:-${TMPDIR:-/tmp}/oshiruko-regression-$(date +%Y%m%d-%H%M%S)}"
mkdir -p "$LOG_DIR"

BAZEL_FLAGS=(--config=oss_macos --macos_cpus=arm64 "--jobs=$JOBS" -c opt)
(( FRESH )) && BAZEL_FLAGS+=(--nocache_test_results)

typeset -a STEP_NAMES STEP_RESULTS STEP_SECONDS STEP_NOTES
FAILED=0
START_ALL=$SECONDS

fail_step() { FAILED=1; }

record() {  # name result seconds [note]
  STEP_NAMES+=("$1"); STEP_RESULTS+=("$2"); STEP_SECONDS+=("$3"); STEP_NOTES+=("${4:-}")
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
  elif [[ ! -e "$SRC_DIR/third_party/qt/include/QtWidgets/QTextBrowser" ]]; then
    # The notices window needs QTextBrowser and Markdown, which an older
    # build_qt.py switched off; without them the About window does not compile.
    print -u2 "Qt was built without QTextBrowser and Markdown: rerun build_qt.py (build guide step 2)"; ok=0
  fi
  (( ok ))
}

t0=$SECONDS
if preflight; then record "preflight" PASS $(( SECONDS - t0 )); else
  record "preflight" FAIL $(( SECONDS - t0 )); fail_step
fi

# ---- 2. incremental build check ---------------------------------------------

if (( ! FAILED )); then
  t0=$SECONDS
  if "$SCRIPT_DIR/check_incremental_build.sh" "${(@)BAZEL_FLAGS:#--nocache_test_results}" \
      >"$LOG_DIR/incremental-build.log" 2>&1; then
    record "incremental build" PASS $(( SECONDS - t0 ))
  else
    grep '^FAIL' "$LOG_DIR/incremental-build.log" >&2
    record "incremental build" FAIL $(( SECONDS - t0 )); fail_step
  fi
fi

# ---- 3. Bazel tests ---------------------------------------------------------

BAZEL_REPORT=""

run_bazel_tests() {
  local log="$LOG_DIR/bazel-test.log" bep="$LOG_DIR/bep.json"
  rm -f "$bep"
  ( cd "$SRC_DIR" && bazelisk test "${BAZEL_FLAGS[@]}" --keep_going --build_tests_only \
      --color=no --test_output=errors --build_event_json_file="$bep" \
      "${TEST_PATTERNS[@]}" ) >"$log" 2>&1
  local rc=$?

  local -a judge_args=(--bep "$bep" --bazel-exit "$rc" --known "$KNOWN_FAILURES_FILE"
                       --require "$REQUIRED_FLOW_TARGET:min=$REQUIRED_FLOW_CASES")
  local allowed
  for allowed in "${ALLOWED_NO_CASES[@]}"; do judge_args+=(--allow-no-cases "$allowed"); done
  if (( QUICK )); then
    judge_args+=(--min-targets "$MIN_TARGETS_QUICK" --min-cases "$MIN_CASES_QUICK")
  else
    judge_args+=(--min-targets "$MIN_TARGETS_FULL" --min-cases "$MIN_CASES_FULL"
                 --max-skipped "$MAX_SKIPPED_FULL" --full)
  fi
  BAZEL_REPORT="$(python3 "$SCRIPT_DIR/regression_report.py" "${judge_args[@]}")"
  local verdict=$?
  print -r -- "$BAZEL_REPORT" >"$LOG_DIR/bazel-report.txt"
  return $verdict
}

if (( ! FAILED )); then
  t0=$SECONDS
  if run_bazel_tests; then record "bazel tests" PASS $(( SECONDS - t0 )); else
    record "bazel tests" FAIL $(( SECONDS - t0 )); fail_step
  fi
fi

# ---- 4. Python and shell checks ---------------------------------------------

typeset -i P_PASS=0 P_FAIL=0 P_SKIP=0
typeset -i RAN_CHECKS=0

run_check() {  # name command...
  local name="$1"; shift
  local t=$SECONDS
  RAN_CHECKS+=1
  if ( cd "$REPO_ROOT" && "$@" ) >"$LOG_DIR/check-${name}.log" 2>&1; then
    P_PASS+=1; record "check: $name" PASS $(( SECONDS - t ))
  else
    P_FAIL+=1; record "check: $name" FAIL $(( SECONDS - t )); fail_step
  fi
}

skip_check() {  # name reason
  local name="$1" reason="$2"
  P_SKIP+=1
  print -r -- "SKIP: $name ($reason)" >"$LOG_DIR/check-${name}.log"
  record "check: $name" SKIP 0 "$reason"
}

venv_python() {  # venv_dir
  local dir="$1"
  [[ -n "$dir" ]] || return 1
  if [[ -x "$dir/bin/python" ]]; then
    print -r -- "$dir/bin/python"
  elif [[ -x "$dir/bin/python3" ]]; then
    print -r -- "$dir/bin/python3"
  else
    return 1
  fi
}

run_venv_check() {  # name venv_dir required_modules_csv command_args...
  local name="$1" venv_dir="$2" req_mods="$3"; shift 3
  local py
  if ! py="$(venv_python "$venv_dir")"; then
    skip_check "$name" "venv not found: ${venv_dir:-<unset>}"
    return 0
  fi
  if [[ -n "$req_mods" ]]; then
    if ! "$py" -c 'import importlib.util, sys; mods = [m for m in sys.argv[1].split(",") if m]; sys.exit(0 if all(importlib.util.find_spec(m) is not None for m in mods) else 1)' "$req_mods" >/dev/null 2>&1; then
      skip_check "$name" "missing required package(s) ($req_mods) in $venv_dir"
      return 0
    fi
  fi
  run_check "$name" env HF_HUB_OFFLINE=1 TRANSFORMERS_OFFLINE=1 HF_HUB_DISABLE_TELEMETRY=1 "$py" "$@"
}

if command -v python3 >/dev/null; then
  # Self-test of this script's judging logic, with fake Bazel output.
  run_check regression-selftest python3 -m unittest tools/tests/test_run_regression.py
  # No log line may print typed text (docs/typing_logger.md, "Logs").
  run_check log-privacy python3 tools/check_log_privacy.py
  run_check log-privacy-selftest python3 -m unittest tools/tests/test_check_log_privacy.py
  # Every shipped component has an entry in THIRD_PARTY_NOTICES.md, the two
  # copies of it are identical and every MODULE.bazel dependency is listed.
  # //build_tools:third_party_notices_app_test checks the built Mozc.app.
  run_check third-party-notices python3 src/build_tools/check_third_party_notices.py --source
  run_check third-party-notices-selftest python3 -m unittest tools/tests/test_check_third_party_notices.py
fi
if (( ! QUICK )) && command -v python3 >/dev/null; then
  run_check offline-audit-tests python3 -m unittest discover -s tools/tests -p 'test_macos_offline_audit.py'
  run_check offline-source python3 tools/check_macos_offline_source.py
  run_check mac-preflight python3 src/mac/preflight_mozkey_release_test.py
  run_check mac-postflight python3 src/mac/test_postflight_mozkey_oss_filter.py
  run_check release-tools python3 -m unittest discover -s tools/release/tests -p 'test_*.py'
  run_check zenz-runtime-lock python3 -m unittest discover -s tools/zenz_runtime -p 'test_*.py'
  # English next-word papers training: Colab module, notebook, scorer (stdlib).
  run_check english-tools python3 -m unittest discover -s tools/english/tests -p 'test_*.py'
  # tools/dictionary/tests/test_merge_ut_patch.py needs the patched merge
  # script that prepare_daily_dictionary.sh creates; that script runs it.
  run_check dictionary-tools python3 -m unittest \
    tools/dictionary/tests/test_convert_nico_pixiv_pos.py \
    tools/dictionary/tests/test_pin_dictionary_inputs.py \
    tools/dictionary/tests/test_oshiruko_ut.py
fi
if (( ! QUICK )); then
  # Offline AI data/scoring/Colab unit tests (no downloads). Uses the pinned
  # virtualenvs (override with --ai-venv / --ai-train-venv or env vars);
  # records a clear SKIP (never PASS) when a virtualenv is missing.
  run_venv_check ai-tools "$AI_VENV" "sudachipy" \
    -m unittest discover -s tools/ai/tests -p 'test_*.py'
  run_venv_check ai-colab-tests "$AI_TRAIN_VENV" "huggingface_hub,transformers" \
    -m unittest tools/ai/tests/test_colab_finetune.py
fi

# ---- summary ----------------------------------------------------------------

print
print "=============== regression summary ==============="
for i in {1..${#STEP_NAMES}}; do
  if [[ -n "${STEP_NOTES[i]:-}" ]]; then
    printf '  %-28s %-5s %5ds  (%s)\n' "${STEP_NAMES[i]}" "${STEP_RESULTS[i]}" "${STEP_SECONDS[i]}" "${STEP_NOTES[i]}"
  else
    printf '  %-28s %-5s %5ds\n' "${STEP_NAMES[i]}" "${STEP_RESULTS[i]}" "${STEP_SECONDS[i]}"
  fi
done
[[ -n "$BAZEL_REPORT" ]] && print -r -- "$BAZEL_REPORT"
print "  Other checks:  $P_PASS passed, $P_FAIL failed, $P_SKIP skipped"
total=$(( SECONDS - START_ALL ))
printf '  Run time: %dm%02ds   Logs: %s\n' $(( total / 60 )) $(( total % 60 )) "$LOG_DIR"
if (( FAILED )); then print "RESULT: FAIL"; exit 1; fi
print "RESULT: PASS"
