#!/bin/zsh
# Checks that Bazel recompiles C++ code when only a header or a generated
# include file changed.
#
#   tools/check_incremental_build.sh [bazel build flags]
#
# If it does not, tests and packages are silently made from old objects (for
# example a package with the old dictionary). It builds the small probe in
# src/bazel/incremental_check, changes its header and its generated include,
# builds again and looks at what the program prints. Exits 0 only if both new
# values arrived. Run it with the flags of the build that must be trusted;
# other flags make Bazel analyse the build again.

set -u
set -o pipefail

SRC_DIR="${0:A:h:h}/src"
PROBE_DIR="$SRC_DIR/bazel/incremental_check"
FLAGS=("$@")
(( $# )) || FLAGS=(--config=oss_macos --macos_cpus=arm64 --jobs=4 -c opt)

cleanup() { rm -f "$PROBE_DIR/header_value.h" "$PROBE_DIR/generated_value.txt"; }
trap cleanup EXIT
trap 'exit 130' INT TERM

cd "$SRC_DIR" || exit 1

# Values no earlier run used, so that an old cached object cannot match.
base=$(( $(date +%s) % 100000000 * 10 ))

run_probe() {  # value
  local want="header=$1 generated=$(( $1 + 1 ))" got
  print -r -- "inline constexpr int kHeaderValue = $1;" >"$PROBE_DIR/header_value.h"
  print -r -- "$(( $1 + 1 ))" >"$PROBE_DIR/generated_value.txt"
  if ! got="$(bazelisk run "${FLAGS[@]}" --noshow_progress --ui_event_filters=-info \
      //bazel/incremental_check:probe)"; then
    print -u2 "FAIL: the probe did not build or run"
    return 1
  fi
  [[ "$got" == "$want" ]] && return 0
  print -u2 "FAIL: expected '$want', the program printed '$got'"
  print -u2 "Bazel did not recompile after a header change. Do not trust incremental"
  print -u2 "builds here: see docs/build_oshiruko_macos.md, \"Stale objects\"."
  return 1
}

run_probe "$base" && run_probe "$(( base + 2 ))" || exit 1
print "PASS: header and generated include changes are recompiled"
