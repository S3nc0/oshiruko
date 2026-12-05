#!/bin/zsh
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

# Builds the public release package of Oshiruko for Apple Silicon.
#
#   tools/release/build_public_package.sh OUT_DIR [--entries FILE] [-- BAZEL_FLAGS...]
#
# The public package has the daily dictionaries (Mozc's dictionary, the
# mozcdic-ut place-names, sudachidict and personal-names dictionaries,
# dic-nico-intersection-pixiv and the syntax guard) but not the
# mozcdic-ut-jawiki and mozcdic-ut-neologd entries that
# tools/dictionary/prepare_oshiruko_ut.sh adds to the owner's own build.
#
#  1. Moves src/data/dictionary_koyasi/generated/oshiruko/*.txt to
#     OUT_DIR/held-out-oshiruko/ for the build and moves them back at the end.
#  2. Runs tools/check_incremental_build.sh and the package build of
#     docs/build_oshiruko_macos.md (step 4).
#  3. Copies src/bazel-bin/mac/Mozc.pkg to
#     OUT_DIR/Oshiruko-<commit>-arm64-public.pkg.
#  4. Checks the package: its notices (check_third_party_notices.py --pkg) and
#     that its dictionary has no jawiki or NEologd entry
#     (check_public_dictionary.py, which needs the jawiki/NEologd list: the
#     held-out file, or --entries when this checkout has none).
#  5. Prints the SHA-256 and what to attach to the GitHub Release.
#
# Nothing is installed, signed or published. The daily dictionaries, Qt, the
# Zenz runtime and the English models must be prepared as in the build guide.

set -u
set -o pipefail

REPO="${0:A:h:h:h}"
SRC="$REPO/src"
GENERATED="$SRC/data/dictionary_koyasi/generated"
QT_ARCHIVE="qtbase-everywhere-src-6.9.1.tar.xz"
QT_URL="https://download.qt.io/archive/qt/6.9/6.9.1/submodules/$QT_ARCHIVE"
QT_SHA256="40caedbf83cc9a1959610830563565889878bc95f115868bbf545d1914acf28e"

die() { print -u2 "ERROR: $*"; exit 1; }

(( $# >= 1 )) || die "usage: ${0:t} OUT_DIR [--entries FILE] [-- BAZEL_FLAGS...]"
OUT="${1:A}"
shift
ENTRIES=""
EXTRA=()
while (( $# )); do
  case "$1" in
    --entries) (( $# >= 2 )) || die "--entries needs a file"; ENTRIES="${2:A}"; shift 2 ;;
    --) shift; EXTRA=("$@"); break ;;
    *) die "unknown argument: $1" ;;
  esac
done

for f in dic-nico-pixiv-delta koyasi-syntax-guard mozcdic-ut-daily \
         mozcdic-ut-personal-names-daily; do
  [[ -s "$GENERATED/profiled/$f.txt" ]] ||
    die "$GENERATED/profiled/$f.txt is missing: run tools/dictionary/prepare_daily_dictionary.sh"
done

mkdir -p "$OUT" || die "cannot create $OUT"
HELD="$OUT/held-out-oshiruko"
[[ -e "$HELD" ]] &&
  die "$HELD exists from an earlier run: move its files back to $GENERATED/oshiruko/ first"

held=("$GENERATED"/oshiruko/*.txt(N))
restore() {
  if (( ${#held} )); then
    /bin/mv -f "$HELD"/*.txt "$GENERATED/oshiruko/" &&
      /bin/rmdir "$HELD" &&
      print "Moved the owner's jawiki/NEologd files back to $GENERATED/oshiruko/"
  fi
}
if (( ${#held} )); then
  mkdir -p "$HELD" && /bin/mv -f "${held[@]}" "$HELD/" ||
    die "cannot move ${held[*]} out of the build"
  trap restore EXIT
  trap 'exit 130' INT TERM
  print "Held out for this build: ${held[*]:t}"
  [[ -n "$ENTRIES" ]] || ENTRIES="$HELD/mozcdic-ut-jawiki-neologd.txt"
fi
[[ -n "$ENTRIES" && -s "$ENTRIES" ]] ||
  die "no jawiki/NEologd list to check against: pass --entries with the mozcdic-ut-jawiki-neologd.txt that prepare_oshiruko_ut.sh wrote"

FLAGS=(--config=oss_macos --config=release_build --macos_cpus=arm64
       --define=macos_zenz_runtime=1 --define=MOZKEY_INSTALLABLE=1 "${EXTRA[@]}")

"$REPO/tools/check_incremental_build.sh" "${FLAGS[@]}" ||
  die "Bazel would reuse old objects; see docs/build_oshiruko_macos.md#stale-objects"
(cd "$SRC" && bazelisk build "${FLAGS[@]}" //mac:package \
    //dictionary:dictionary_entry_probe --verbose_failures) ||
  die "package build failed"

commit="$(git -C "$REPO" rev-parse --short=9 HEAD)" || die "not a git checkout"
[[ -z "$(git -C "$REPO" status --porcelain --untracked-files=no)" ]] ||
  commit="$commit-dirty"
PKG="$OUT/Oshiruko-$commit-arm64-public.pkg"
/bin/cp -f "$SRC/bazel-bin/mac/Mozc.pkg" "$PKG" || die "cannot copy the package"

print "\n===== CHECK $PKG:t ====="
/usr/bin/python3 "$SRC/build_tools/check_third_party_notices.py" --pkg "$PKG" ||
  die "third-party notices check failed"
/usr/bin/python3 "$REPO/tools/release/check_public_dictionary.py" \
    --pkg "$PKG" --entries "$ENTRIES" --src "$SRC" \
    --probe "$SRC/bazel-bin/dictionary/dictionary_entry_probe" ||
  die "the package has jawiki or NEologd entries (or the check could not run)"

print "\nPublic package: $PKG"
print "SHA-256: $(/usr/bin/shasum -a 256 "$PKG" | /usr/bin/awk '{print $1}')"
print "\nBefore publishing, attach the Qt source the package was built from to"
print "the GitHub Release (or link to a stable copy of exactly this file):"
print "  $QT_ARCHIVE  SHA-256 $QT_SHA256"
print "  local copy: src/third_party_cache/$QT_ARCHIVE; source: $QT_URL"
print "See docs/release_licences.md for the rest of the release checklist."
