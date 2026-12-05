# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Helpers for Google Colab fine-tuning and GGUF export of Zenz models."""

from __future__ import annotations

from tools.ai.colab.config import (
    BASE_A_SPEC,
    BASE_B_SPEC,
    FineTuneConfig,
    LLAMA_CPP_COMMIT,
    LLAMA_CPP_REPO,
    LLAMA_CPP_TAG,
    LLAMA_VOCAB_PATCH_REL_PATH,
    LLAMA_VOCAB_PATCH_SHA256,
    PINNED_PYTHON_PACKAGES,
    PROTECTED_PLACEHOLDER,
    ZENZ_PRETOKENIZER_NAME,
)
from tools.ai.colab.data import (
    EncodedDataset,
    PlaceholderStats,
    apply_protected_placeholder_mix,
    encode_pairs_for_causal_lm,
    encode_training_example,
    load_jsonl_pairs,
)
from tools.ai.colab.verify import (
    TokenizerCheckResult,
    VocabParityResult,
    build_tokenizer_check_sentences,
    compare_tokenizers,
    read_gguf_metadata,
    sha256_file,
    verify_end_token,
    verify_exported_gguf,
    verify_file_sha256,
    verify_vocab_id_parity,
)

__all__ = [
    "BASE_A_SPEC",
    "BASE_B_SPEC",
    "EncodedDataset",
    "FineTuneConfig",
    "LLAMA_CPP_COMMIT",
    "LLAMA_CPP_REPO",
    "LLAMA_CPP_TAG",
    "LLAMA_VOCAB_PATCH_REL_PATH",
    "LLAMA_VOCAB_PATCH_SHA256",
    "PINNED_PYTHON_PACKAGES",
    "PROTECTED_PLACEHOLDER",
    "PlaceholderStats",
    "TokenizerCheckResult",
    "VocabParityResult",
    "ZENZ_PRETOKENIZER_NAME",
    "apply_protected_placeholder_mix",
    "build_tokenizer_check_sentences",
    "compare_tokenizers",
    "encode_pairs_for_causal_lm",
    "encode_training_example",
    "load_jsonl_pairs",
    "read_gguf_metadata",
    "sha256_file",
    "verify_end_token",
    "verify_exported_gguf",
    "verify_file_sha256",
    "verify_vocab_id_parity",
]
