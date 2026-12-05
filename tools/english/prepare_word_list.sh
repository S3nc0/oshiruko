#!/bin/bash
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

# Downloads the English word list for English mode: a pinned commit of SymSpell,
# checked by size and SHA-256. The file stays out of Git. Its licences are in
# docs/dictionaries.md (MIT repository; Google Books Ngram CC BY 3.0 and SCOWL).
#
# Usage: tools/english/prepare_word_list.sh
# Needs: curl, network access.
set -Eeuo pipefail
trap 'echo "prepare_word_list.sh: failed at line $LINENO" >&2' ERR

REVISION=6b8efd7d5053b68013e0193357a79011aa648ce2
NAME=frequency_dictionary_en_82_765.txt
BYTES=1332881
SHA256=c604e1121e398ae7c7fbf777f11e0a0f2fa66eda932cb9fba1321466cf3acd7b

OUT="$(cd "$(dirname "$0")/../.." && pwd)/src/data/english/generated/$NAME"

check() {
  [ "$(stat -f %z "$1")" = "$BYTES" ] &&
    [ "$(shasum -a 256 "$1" | cut -d' ' -f1)" = "$SHA256" ]
}

if [ -f "$OUT" ] && check "$OUT"; then
  echo "Already there: $OUT"
  exit 0
fi
curl -fsSL --retry 3 -o "$OUT.part" \
  "https://raw.githubusercontent.com/wolfgarbe/SymSpell/$REVISION/SymSpell/$NAME"
if ! check "$OUT.part"; then
  rm -f "$OUT.part"
  echo "The downloaded file does not match the pinned size and SHA-256." >&2
  exit 1
fi
mv -f "$OUT.part" "$OUT"
echo "Wrote $OUT"
