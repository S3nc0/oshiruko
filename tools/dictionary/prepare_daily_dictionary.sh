#!/bin/bash
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

# Prepares the daily dictionary on macOS without PowerShell.
#
# Follows prepare_daily_dictionary.ps1 step by step, using the same lock file
# (locks/daily_sources.json), patch and Python tools. Only the provenance files
# merge-ut-source.json and dic-nico-intersection-pixiv-source.json are not
# written; they are not build inputs. Update this script when the .ps1 changes.
#
# Usage: tools/dictionary/prepare_daily_dictionary.sh
# Needs: python3, git, curl, bunzip2, network access.
set -Eeuo pipefail
trap 'echo "prepare_daily_dictionary.sh: failed at line $LINENO" >&2' ERR

REPO="$(cd "$(dirname "$0")/../.." && pwd)"
TOOLS="$REPO/tools/dictionary"
LOCK="$TOOLS/locks/daily_sources.json"
PIN="$TOOLS/pin_dictionary_inputs.py"
OSS="$REPO/src/data/dictionary_oss"
OUT="$REPO/src/data/dictionary_koyasi/generated"

export PYTHONUTF8=1 PYTHONIOENCODING=utf-8
# python.org builds of Python may have no CA certificates; use the macOS ones.
export SSL_CERT_FILE="${SSL_CERT_FILE:-/etc/ssl/cert.pem}"

# merge-ut's make.sh runs "python", which macOS does not provide.
SHIM="$(mktemp -d)"
trap 'rm -rf "$SHIM"' EXIT
printf '#!/bin/sh\nexec python3 "$@"\n' > "$SHIM/python"
chmod +x "$SHIM/python"
export PATH="$SHIM:$PATH"

# lock merge_ut.children.0.name -> value from the lock file
lock() {
  python3 - "$LOCK" "$1" <<'PY'
import json, sys
value = json.load(open(sys.argv[1], encoding='utf-8-sig'))
for key in sys.argv[2].split('.'):
    value = value[int(key)] if isinstance(value, list) else value[key]
print(value)
PY
}

# Value of a pinned constant in import_merge_ut.ps1
ps1_const() {
  sed -n "s/^\\\$$1 = \"\\([0-9a-f]*\\)\".*/\\1/p" "$TOOLS/import_merge_ut.ps1"
}

# fetch_pinned <lock section> <output file>: download, check size and SHA-256
fetch_pinned() {
  local url sha
  url="https://raw.githubusercontent.com/$(lock "$1.repository")/$(lock "$1.revision")/$(lock "$1.path")"
  sha="$(lock "$1.sha256" | tr 'A-F' 'a-f')"
  if ! (curl -fsSL --retry 3 -o "$2.part" "$url" &&
        [ "$(stat -f %z "$2.part")" = "$(lock "$1.bytes")" ] &&
        [ "$(shasum -a 256 "$2.part" | cut -d' ' -f1)" = "$sha" ]); then
    rm -f "$2.part"
    return 1
  fi
  mv -f "$2.part" "$2"
}

echo "== Step 1: merge-ut (place-names and sudachidict)"
UPSTREAM="$(ps1_const UpstreamRevision)"
[ "$(lock merge_ut.revision)" = "$UPSTREAM" ]
python "$PIN" --lock "$LOCK" validate
WIKI="$(python "$PIN" --lock "$LOCK" stage-wiki --repo-root "$REPO" | tail -1)"
RUN="$REPO/dist/dictionary/merge-ut/run-$(uuidgen | tr -d -)"
MERGE_REPO="$RUN/merge-ut-dictionaries"
MERGE="$MERGE_REPO/src/merge"
mkdir -p "$RUN" "$OUT/nico_pixiv" "$OUT/personal_names"
git init -q "$MERGE_REPO"
git -C "$MERGE_REPO" fetch -q --depth 1 \
  https://github.com/utuhiro78/merge-ut-dictionaries.git "$UPSTREAM"
git -C "$MERGE_REPO" checkout -q --detach FETCH_HEAD
[ "$(git -C "$MERGE_REPO" rev-parse HEAD)" = "$UPSTREAM" ]
[ "$(git hash-object "$MERGE/merge_dictionaries.py")" = "$(ps1_const ExpectedMergeScriptBlob)" ]
git -C "$MERGE_REPO" apply --unidiff-zero "$TOOLS/patches/merge_ut_mozkey_local.patch"
python "$TOOLS/tests/test_merge_ut_patch.py" --script "$MERGE/merge_dictionaries.py"

# Select the dictionaries of the "sample" import profile and stop on errors.
python - "$MERGE/make.sh" <<'PY'
import pathlib, re, sys
path = pathlib.Path(sys.argv[1])
text = path.read_text(encoding='utf-8')
enabled = ('place_names', 'sudachidict')
for flag in ('alt_cannadic', 'edict2', 'jawiki', 'neologd', 'personal_names',
             'place_names', 'skk_jisyo', 'sudachidict', 'generate_latest'):
    line = f'{flag}="true"'
    text, count = re.subn(rf'(?m)^#?{line}$',
                          line if flag in enabled else '#' + line, text)
    assert count == 1, f'make.sh changed: {flag} found {count} times'
shebang, rest = text.split('\n', 1)
assert shebang.startswith('#!')
path.write_text(f'{shebang}\nset -eo pipefail\n{rest}', encoding='utf-8')
PY
python "$PIN" --lock "$LOCK" patch-staged-merge \
  --make "$MERGE/make.sh" --merge-script "$MERGE/merge_dictionaries.py"
(
  cd "$MERGE"
  MOZKEY_JAWIKI_INDEX_BZ2="$WIKI" MOZKEY_DICTIONARY_OSS_DIR="$OSS" \
    bash --noprofile --norc ./make.sh
)
CHILD_LIST="$(python3 - "$LOCK" <<'PY'
import json, sys
data = json.load(open(sys.argv[1], encoding='utf-8-sig'))
for child in data['merge_ut']['children']:
    print(f"{child['name']}\t{child['revision']}")
PY
)"
[ -n "$CHILD_LIST" ]
printf '%s\n' "$CHILD_LIST" | while IFS=$'\t' read -r child_name child_rev; do
  [ -n "$child_name" ] && [ -n "$child_rev" ]
  [ "$(git -C "$MERGE/$child_name" rev-parse HEAD)" = "$child_rev" ]
done
[ "$(head -1 "$MERGE/mozcdic-ut.txt" | awk -F'\t' '{print NF}')" = 5 ]
mv -f "$MERGE/mozcdic-ut.txt" "$OUT/mozcdic-ut-safe.txt"
head -5000 "$OUT/mozcdic-ut-safe.txt" > "$OUT/mozcdic-ut-sample.txt"
rm -rf "$RUN"

echo "== Step 2: nico/pixiv and personal names"
fetch_pinned nico_pixiv "$OUT/nico_pixiv/dic-nico-intersection-pixiv-google.txt"
NAMES="$OUT/personal_names/mozcdic-ut-personal-names.txt"
fetch_pinned personal_names "$NAMES.bz2"
if ! bunzip2 -kc "$NAMES.bz2" > "$NAMES.part"; then
  rm -f "$NAMES.part"
  exit 1
fi
mv -f "$NAMES.part" "$NAMES"

echo "== Steps 3-6: profile, convert, check, syntax guard"
cd "$REPO"
python tools/dictionary/profile_merge_ut.py --profile daily
python tools/dictionary/convert_nico_pixiv.py
python tools/dictionary/profile_personal_names.py
python tools/dictionary/check_merge_ut_profile.py --profile daily
python tools/dictionary/generate_syntax_guard_dictionary.py

# Step 7 of the .ps1 selects the daily profile; here it must already be selected.
grep -q '"//data/dictionary_koyasi:mozcdic_ut_daily_local"' "$OSS/BUILD.bazel"

# Remove stale optional Oshiruko UT output so Bazel does not mix old extra data
# with freshly regenerated daily outputs.
if compgen -G "$OUT/oshiruko/*.txt" > /dev/null; then
  rm -f "$OUT/oshiruko/"*.txt
  echo "Removed stale optional Oshiruko UT output under $OUT/oshiruko/ (re-run tools/dictionary/prepare_oshiruko_ut.sh if needed)."
fi

echo "== Daily dictionary files"
cd "$OUT/profiled"
shasum -a 256 mozcdic-ut-daily.txt dic-nico-pixiv-delta.txt \
  koyasi-syntax-guard.txt mozcdic-ut-personal-names-daily.txt
