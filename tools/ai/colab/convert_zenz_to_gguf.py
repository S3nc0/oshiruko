#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Convert a fine-tuned Zenz Hugging Face checkpoint to F16 GGUF via llama.cpp v0.7.0.

Upstream llama.cpp v0.7.0's conversion/base.py does not list the BPE pre-tokenizer
hash for ku-nlp/gpt2-small-japanese-char, so convert_hf_to_gguf.py stops with
NotImplementedError on Zenz checkpoints. This driver verifies that the checkpoint's
vocab.json and merges.txt match Zenz's pinned SHA-256 digests, registers
'gpt2-small-japanese-char' for that verified tokenizer in memory (leaving the
pinned llama.cpp checkout clean), and invokes convert_hf_to_gguf.main().

Usage:
  python3 tools/ai/colab/convert_zenz_to_gguf.py \
    --llama-dir /content/llama.cpp \
    --hf-dir /content/final_hf \
    --outfile /content/zenz-f16.gguf \
    --outtype f16
"""

from __future__ import annotations

import argparse
from pathlib import Path
import sys

_REPO_ROOT = Path(__file__).resolve().parents[3]
if str(_REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(_REPO_ROOT))

from tools.ai.colab.config import BASE_A_SPEC, ZENZ_PRETOKENIZER_NAME
from tools.ai.colab.verify import verify_file_sha256


def verify_zenz_tokenizer_files(hf_dir: Path) -> None:
    """Confirm vocab.json and merges.txt in hf_dir match Zenz's pinned digests."""
    for fname in ("vocab.json", "merges.txt"):
        verify_file_sha256(
            hf_dir / fname,
            BASE_A_SPEC.files_sha256[fname],
            label=f"Zenz tokenizer {fname}",
        )


def convert_hf_to_gguf_with_zenz_pretokenizer(
    *,
    llama_dir: Path,
    hf_dir: Path,
    outfile: Path,
    outtype: str = "f16",
    model_name: str | None = None,
) -> None:
    """Run llama.cpp's converter with verified Zenz pre-tokenizer classification."""
    verify_zenz_tokenizer_files(hf_dir)

    llama_root = llama_dir.resolve()
    gguf_py = llama_root / "gguf-py"
    if not (llama_root / "convert_hf_to_gguf.py").is_file():
        raise FileNotFoundError(
            f"convert_hf_to_gguf.py not found under {llama_root}"
        )

    for entry in (str(gguf_py), str(llama_root)):
        if entry not in sys.path:
            sys.path.insert(0, entry)

    import conversion.base as llama_conv_base  # type: ignore[import-not-found]
    import convert_hf_to_gguf  # type: ignore[import-not-found]

    target_cls = (
        llama_conv_base.TextModel
        if hasattr(llama_conv_base, "TextModel")
        and hasattr(llama_conv_base.TextModel, "get_vocab_base_pre")
        else llama_conv_base.ModelBase
    )
    original_get_pre = target_cls.get_vocab_base_pre

    def _zenz_aware_get_vocab_base_pre(self, tokenizer):  # type: ignore[no-untyped-def]
        try:
            return original_get_pre(self, tokenizer)
        except NotImplementedError:
            # Only return the Zenz pre-tokenizer name for our verified HF dir.
            if Path(self.dir_model).resolve() == hf_dir.resolve():
                verify_zenz_tokenizer_files(Path(self.dir_model))
                return ZENZ_PRETOKENIZER_NAME
            raise

    target_cls.get_vocab_base_pre = _zenz_aware_get_vocab_base_pre
    saved_argv = list(sys.argv)
    try:
        argv_cmd = [
            str(llama_root / "convert_hf_to_gguf.py"),
            str(hf_dir),
            "--outfile",
            str(outfile),
            "--outtype",
            outtype,
        ]
        if model_name:
            argv_cmd.extend(["--model-name", model_name])
        sys.argv = argv_cmd
        convert_hf_to_gguf.main()
    finally:
        target_cls.get_vocab_base_pre = original_get_pre
        sys.argv = saved_argv


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--llama-dir", type=Path, required=True)
    ap.add_argument("--hf-dir", type=Path, required=True)
    ap.add_argument("--outfile", type=Path, required=True)
    ap.add_argument("--outtype", default="f16", choices=("f16", "f32", "bf16"))
    ap.add_argument("--model-name", default=None, help="GGUF general.name metadata value")
    args = ap.parse_args(argv)
    convert_hf_to_gguf_with_zenz_pretokenizer(
        llama_dir=args.llama_dir,
        hf_dir=args.hf_dir,
        outfile=args.outfile,
        outtype=args.outtype,
        model_name=args.model_name,
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
