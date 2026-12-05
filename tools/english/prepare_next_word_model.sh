#!/bin/bash
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

# Builds the model for English next-word suggestions: SmolLM2-135M (Apache 2.0)
# from a pinned Hugging Face revision, converted to GGUF and quantized to Q8_0
# with the same llama.cpp version as the bundled runtime. Every downloaded file
# and the final GGUF are checked by SHA-256. The model stays out of Git; the
# package build checks the hash again (mac/installer/zenz_runtime/checked).
#
# Usage:
#   LLAMA_CPP_DIR=/path/to/llama.cpp PYTHON=/path/to/python \
#     tools/english/prepare_next_word_model.sh WORK_DIR
#
#   LLAMA_CPP_DIR  llama.cpp checkout at tag v0.7.0 (620d2225), with
#                  build-quantize/bin/llama-quantize built (or set QUANTIZE)
#   PYTHON         a Python with numpy, torch, safetensors, sentencepiece and
#                  transformers, for convert_hf_to_gguf.py
#   WORK_DIR       where the download and the f16 model are kept
#
# Needs network access only for the download; no account or token. The
# conversion runs with Hugging Face offline mode and telemetry off.
set -Eeuo pipefail
trap 'echo "prepare_next_word_model.sh: failed at line $LINENO" >&2' ERR

REPO=HuggingFaceTB/SmolLM2-135M
REVISION=93efa2f097d58c2a74874c7e644dbc9b0cee75a2
LLAMA_CPP_COMMIT=620d2225cc436ab0b001e3200e590e3b286ef9ab
QUANT=Q8_0
NAME=smollm2-135m-Q8_0.gguf
SHA256=698cd0168a9b28c2b899215a9184d1d4d993e90a4157ae488ac3cc514d3df5f9

# File name and SHA-256 of every file used from the pinned revision.
FILES=(
  "README.md d1ba68cae64a89b6b434b11526e6e2271ee5ffd2c914ec35ed515f9d84c6085c"
  "config.json 1d556eab73b69c7f11f64c557a2f9c6f440bd4c6b89bb2584a6b498c92603843"
  "generation_config.json 2056c988e990b0d13670f63f2f3b87b3b6d07edaf7a3416998ba27dab2d8a059"
  "merges.txt 0b54e8aa4e53d5383e2e4bc635a56b43f9647f7b13832d5d9ecd8f82dac4f510"
  "model.safetensors 80521b40281d6ce74e35c9282c22539e75aa0ac8578892b2a59955ef78d55da1"
  "special_tokens_map.json e786b595b9a23148bf1630df78d9037a048ea671e48bfd3549a1e3c233742bb3"
  "tokenizer.json 9ca9acddb6525a194ec8ac7a87f24fbba7232a9a15ffa1af0c1224fcd888e47c"
  "tokenizer_config.json 4bb9af56a342753d39374f4016a16574cab299fe088e896f425ce3c433f61424"
  "vocab.json 82b84012e3add4d01d12ba14442026e49b8cbbaead1f79ecf3d919784f82dc79"
)

if [ $# -ne 1 ] || [ -z "${LLAMA_CPP_DIR:-}" ] || [ -z "${PYTHON:-}" ]; then
  sed -n '2,20p' "$0" >&2
  exit 2
fi
WORK="$1"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$ROOT/src/mac/installer/zenz_runtime/models/$NAME"
QUANTIZE="${QUANTIZE:-$LLAMA_CPP_DIR/build-quantize/bin/llama-quantize}"

sha() { shasum -a 256 "$1" | cut -d' ' -f1; }

if [ -f "$OUT" ] && [ "$(sha "$OUT")" = "$SHA256" ]; then
  echo "Already there: $OUT"
  exit 0
fi

if [ "$(git -C "$LLAMA_CPP_DIR" rev-parse HEAD)" != "$LLAMA_CPP_COMMIT" ]; then
  echo "LLAMA_CPP_DIR is not at llama.cpp $LLAMA_CPP_COMMIT" >&2
  exit 1
fi
[ -x "$QUANTIZE" ] || { echo "llama-quantize not found: $QUANTIZE" >&2; exit 1; }

# The folder name becomes the model name inside the GGUF, so it is fixed.
SOURCE="$WORK/$REVISION/SmolLM2-135M"
mkdir -p "$SOURCE"
for entry in "${FILES[@]}"; do
  file="${entry%% *}"
  hash="${entry##* }"
  if [ -f "$SOURCE/$file" ] && [ "$(sha "$SOURCE/$file")" = "$hash" ]; then
    continue
  fi
  curl -fsSL --retry 3 -o "$SOURCE/$file.part" \
    "https://huggingface.co/$REPO/resolve/$REVISION/$file"
  if [ "$(sha "$SOURCE/$file.part")" != "$hash" ]; then
    rm -f "$SOURCE/$file.part"
    echo "$file does not match its pinned SHA-256." >&2
    exit 1
  fi
  mv -f "$SOURCE/$file.part" "$SOURCE/$file"
done

F16="$WORK/smollm2-135m-f16.gguf"
HF_HOME="$WORK/hf-home" HF_HUB_OFFLINE=1 TRANSFORMERS_OFFLINE=1 \
  HF_HUB_DISABLE_TELEMETRY=1 \
  "$PYTHON" "$LLAMA_CPP_DIR/convert_hf_to_gguf.py" "$SOURCE" \
  --outtype f16 --outfile "$F16"
"$QUANTIZE" "$F16" "$WORK/$NAME" "$QUANT"

if [ "$(sha "$WORK/$NAME")" != "$SHA256" ]; then
  echo "The converted model does not match the pinned SHA-256 $SHA256:" >&2
  echo "  got $(sha "$WORK/$NAME")" >&2
  exit 1
fi
mkdir -p "$(dirname "$OUT")"
cp -f "$WORK/$NAME" "$OUT.part"
mv -f "$OUT.part" "$OUT"
echo "Wrote $OUT"
