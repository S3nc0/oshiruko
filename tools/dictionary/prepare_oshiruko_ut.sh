#!/bin/bash
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

# Builds the optional extra UT dictionaries (jawiki + neologd) for Oshiruko on
# macOS, pinned to tools/dictionary/locks/oshiruko_ut_sources.json, matched to
# this fork's id.def, and profiled/deduplicated against dictionary_oss and
# Mozkey's daily dictionary outputs.
#
# Run tools/dictionary/prepare_daily_dictionary.sh first.
# Usage: tools/dictionary/prepare_oshiruko_ut.sh
# Needs: python3, git, bunzip2, network access.
set -Eeuo pipefail
trap 'echo "prepare_oshiruko_ut.sh: failed at line $LINENO" >&2' ERR

REPO="$(cd "$(dirname "$0")/../.." && pwd)"
TOOLS="$REPO/tools/dictionary"
LOCK="$TOOLS/locks/oshiruko_ut_sources.json"
INPUTS="$TOOLS/oshiruko_ut_inputs.py"
PROFILER="$TOOLS/profile_oshiruko_ut.py"
OSS="$REPO/src/data/dictionary_oss"
PROFILED="$REPO/src/data/dictionary_koyasi/generated/profiled"
OUT_DIR="$REPO/src/data/dictionary_koyasi/generated/oshiruko"
OUT_FILE="$OUT_DIR/mozcdic-ut-jawiki-neologd.txt"

export PYTHONUTF8=1 PYTHONIOENCODING=utf-8
export SSL_CERT_FILE="${SSL_CERT_FILE:-/etc/ssl/cert.pem}"

# Remove any previous output first so a failed run never leaves stale data.
rm -f "$OUT_DIR/"*.txt

REQUIRED_DAILY=(
  "$PROFILED/mozcdic-ut-daily.txt"
  "$PROFILED/dic-nico-pixiv-delta.txt"
  "$PROFILED/mozcdic-ut-personal-names-daily.txt"
  "$PROFILED/koyasi-syntax-guard.txt"
)
for req in "${REQUIRED_DAILY[@]}"; do
  if [ ! -f "$req" ]; then
    echo "Missing daily dictionary file: $req" >&2
    echo "Run tools/dictionary/prepare_daily_dictionary.sh first." >&2
    exit 1
  fi
done

python3 "$INPUTS" --lock "$LOCK" validate
UPSTREAM="$(python3 "$INPUTS" --lock "$LOCK" print-field --key merge_ut.revision)"
EXPECTED_BLOB="$(python3 "$INPUTS" --lock "$LOCK" print-field --key merge_ut.merge_script_blob)"
WIKI="$(python3 "$INPUTS" --lock "$LOCK" stage-wiki --repo-root "$REPO" | tail -1)"

WORK="$REPO/dist/dictionary/oshiruko-ut/run-$(uuidgen | tr -d -)"
MERGE_WORK="$WORK/merge-ut-dictionaries"
MERGE="$MERGE_WORK/src/merge"
mkdir -p "$WORK" "$OUT_DIR"
trap 'rm -rf "$WORK"' EXIT

echo "== Fetching pinned merge-ut-dictionaries ($UPSTREAM)"
git init -q "$MERGE_WORK"
git -C "$MERGE_WORK" fetch -q --depth 1 \
  https://github.com/utuhiro78/merge-ut-dictionaries.git "$UPSTREAM"
git -C "$MERGE_WORK" checkout -q --detach FETCH_HEAD
[ "$(git -C "$MERGE_WORK" rev-parse HEAD)" = "$UPSTREAM" ]
[ "$(git hash-object "$MERGE/merge_dictionaries.py")" = "$EXPECTED_BLOB" ]

git -C "$MERGE_WORK" apply --unidiff-zero "$TOOLS/patches/merge_ut_mozkey_local.patch"
python3 "$TOOLS/tests/test_merge_ut_patch.py" --script "$MERGE/merge_dictionaries.py"
python3 "$INPUTS" --lock "$LOCK" patch-staged-merge \
  --make "$MERGE/make.sh" --merge-script "$MERGE/merge_dictionaries.py"

echo "== Building pinned jawiki + neologd via merge-ut-dictionaries"
(
  cd "$MERGE"
  MOZKEY_JAWIKI_INDEX_BZ2="$WIKI" MOZKEY_DICTIONARY_OSS_DIR="$OSS" \
    bash --noprofile --norc ./make.sh
)

python3 "$INPUTS" --lock "$LOCK" verify-children --merge-dir "$MERGE"
[ "$(head -1 "$MERGE/mozcdic-ut.txt" | awk -F'\t' '{print NF}')" = 5 ]

RAW_COUNT="$(wc -l < "$MERGE/mozcdic-ut.txt" | tr -d ' ')"
echo "Raw merged jawiki+neologd entries: $RAW_COUNT"

echo "== Profiling and deduplicating against base and daily dictionaries"
PROFILED_TMP="$WORK/mozcdic-ut-jawiki-neologd-daily-profiled.txt"
python3 "$TOOLS/profile_merge_ut.py" --profile daily \
  --input "$MERGE/mozcdic-ut.txt" \
  --output "$PROFILED_TMP"

python3 "$PROFILER" \
  --input "$PROFILED_TMP" \
  --output "$OUT_FILE"

shasum -a 256 "$OUT_FILE"
