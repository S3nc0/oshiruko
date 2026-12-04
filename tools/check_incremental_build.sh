#!/bin/zsh
# Checks that Bazel recompiles C++ code when only a header or only a generated
# include file changed.
#
#   tools/check_incremental_build.sh [bazel build flags]
#
# If it does not, tests and packages are silently made from old objects (for
# example a package with the old dictionary). It builds the small probe in
# src/bazel/incremental_check in three separate steps:
#   1. baseline with fresh header and generated-include values
#   2. change only header_value.h and check that the new header value arrives
#   3. change only generated_value.txt and check that the new generated value arrives
# Exits 0 only if all three steps match. Run it with the flags of the build
# that must be trusted; other flags make Bazel analyse the build again.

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
h1=$base
g1=$(( base + 1 ))
h2=$(( base + 2 ))
g2=$(( base + 3 ))

write_header() {
  print -r -- "inline constexpr int kHeaderValue = $1;" >"$PROBE_DIR/header_value.h"
}

write_generated() {
  print -r -- "$1" >"$PROBE_DIR/generated_value.txt"
}

check_probe() {  # step expected_header expected_generated
  local step="$1" want="header=$2 generated=$3" got
  if ! got="$(bazelisk run "${FLAGS[@]}" --noshow_progress --ui_event_filters=-info \
      //bazel/incremental_check:probe)"; then
    print -u2 "FAIL ($step): the probe did not build or run (another run may be using this folder)"
    return 1
  fi
  [[ "$got" == "$want" ]] && return 0
  print -u2 "FAIL ($step): expected '$want', the program printed '$got' (stale object, or another run may be using this folder)"
  if [[ "$step" == "baseline" ]]; then
    print -u2 "The probe printed an unexpected value (another run may be using this folder)."
  else
    print -u2 "Bazel did not recompile after a $step change (or another run may be using this folder)."
  fi
  print -u2 "Do not trust incremental builds here: see docs/build_oshiruko_macos.md, \"Stale objects\"."
  return 1
}

write_header "$h1"
write_generated "$g1"
check_probe "baseline" "$h1" "$g1" || exit 1

write_header "$h2"
check_probe "header" "$h2" "$g1" || exit 1

write_generated "$g2"
check_probe "generated include" "$h2" "$g2" || exit 1

print "PASS: header and generated include changes are recompiled"
