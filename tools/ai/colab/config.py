#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Pinned model revisions, hashes, licences, and training configuration for Colab fine-tuning.

Usage:
  python3 -m tools.ai.colab.config
"""

from __future__ import annotations

from dataclasses import asdict, dataclass
import json
from typing import Literal

from tools.ai.zenz_prompt import (
    DEFAULT_CONTEXT_SIZE,
    DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
)

# Protected placeholder injected by Mozc's Session / ZenzAdoptionPolicy for
# identity-critical Latin or mixed-script tokens (src/session/session.cc).
PROTECTED_PLACEHOLDER = "__MOZC_ZENZ_PROTECTED_0__"
PROTECTED_PLACEHOLDER_PREFIX = "__MOZC_ZENZ_PROTECTED_"

# Pre-tokenizer name expected by Mozkey's patched llama.cpp runtime.
ZENZ_PRETOKENIZER_NAME = "gpt2-small-japanese-char"

# Pinned llama.cpp source contract matching src/mac/installer/zenz_runtime/README.md.
LLAMA_CPP_REPO = "https://github.com/ggml-org/llama.cpp.git"
LLAMA_CPP_TAG = "v0.7.0"
LLAMA_CPP_COMMIT = "620d2225cc436ab0b001e3200e590e3b286ef9ab"
LLAMA_CPP_LICENSE = "MIT"
LLAMA_VOCAB_PATCH_REL_PATH = (
    "src/mac/installer/zenz_runtime/patches/llama-vocab-gpt2-small-japanese-char.patch"
)
LLAMA_VOCAB_PATCH_SHA256 = (
    "6db5c11b2da8415d6b37200ec6aa4f3fdcdde8efb1e7a71375fe331a7b0e829a"
)

# Pinned Colab Python package versions (PyTorch comes pre-installed on Colab).
PINNED_PYTHON_PACKAGES: tuple[str, ...] = (
    "transformers==5.25.1",
    "datasets==5.2.0",
    "accelerate==1.16.0",
    "safetensors==0.8.0",
    "huggingface-hub==2.5.0",
    "gguf==0.19.0",
)

# Quantization file_type codes in GGUF metadata (llama.cpp llama_ftype).
GGUF_FILE_TYPES: dict[str, int] = {
    "F32": 0,
    "F16": 1,
    "Q4_0": 2,
    "Q4_1": 3,
    "Q8_0": 7,
    "Q5_0": 8,
    "Q5_1": 9,
    "Q2_K": 10,
    "Q3_K_S": 11,
    "Q3_K_M": 12,
    "Q3_K_L": 13,
    "Q4_K_S": 14,
    "Q4_K_M": 15,
    "Q5_K_S": 16,
    "Q5_K_M": 17,
    "Q6_K": 18,
    "BF16": 32,
}


@dataclass(frozen=True)
class ModelSpec:
    """Pinned upstream model source, licence, and file SHA-256 hashes."""

    base_key: Literal["A", "B"]
    repo_id: str
    revision: str
    license: str
    source_format: Literal["safetensors", "gguf"]
    files_sha256: dict[str, str]
    gguf_filename: str = ""


# Base A: clean full-precision safetensors weights.
# Licence verified directly from Miwa-Keita/zenz-v3.1-small README.md.
BASE_A_SPEC = ModelSpec(
    base_key="A",
    repo_id="Miwa-Keita/zenz-v3.1-small",
    revision="344612e331bf3ba752a9bfef6633c93c6b933ebb",
    license="CC BY-SA 4.0 (cc-by-sa-4.0)",
    source_format="safetensors",
    files_sha256={
        "config.json": "1d8a326f5f6d20036467e37391239bf32d23e8a52c651242c6518bc5b85b17cd",
        "generation_config.json": "7f1c883b529b8c416a112354cc8bf4d659ee2953ae94c8f536e8b241f15c020e",
        "merges.txt": "dde8cf4cc72f4d6eb7461a1c7dde6847916f0ad405395238aaf67501e2803ca7",
        "model.safetensors": "e167291de8e276ec30c5753a58fa5de39222a3829ff3ff433d347499f17b5e8f",
        "special_tokens_map.json": "f17f705b191ddb9aef0b42e40869d325d79b2a1e229e0d51d72698b5d3e4fc90",
        "tokenizer_config.json": "bd7ac21f1da24ee416971702ffdd9c8489f0327914a067c65561f59c142f848d",
        "vocab.json": "67fd752abb091e649a9bb08bcb2b52b27cd6e3893ff5ee6e391e5555c0a90e0f",
    },
)

# Tokenizer-only file subset of Base A (shared vocab/merges with Base B).
BASE_A_TOKENIZER_FILES: tuple[str, ...] = (
    "merges.txt",
    "special_tokens_map.json",
    "tokenizer_config.json",
    "vocab.json",
)

# Base B: zenz-v3.2-small loaded from its pinned Q5_K_M GGUF (experimental).
# Revision and SHA-256 match src/mac/installer/zenz_runtime/README.md.
# Licence verified directly from Miwa-Keita/zenz-v3.2-small-gguf README.md.
BASE_B_SPEC = ModelSpec(
    base_key="B",
    repo_id="Miwa-Keita/zenz-v3.2-small-gguf",
    revision="c67e03e07d215c869f591b274c1631170d3e11fe",
    license="CC BY-SA 4.0 (cc-by-sa-4.0)",
    source_format="gguf",
    gguf_filename="ggml-model-Q5_K_M.gguf",
    files_sha256={
        "ggml-model-Q5_K_M.gguf": "29c223d4c23327b80fd13ebb5ab2555057a46317997d5da391584ffbef0db673",
    },
)


def get_model_spec(base: str) -> ModelSpec:
    """Return the pinned ModelSpec for BASE 'A' or 'B'."""
    key = base.strip().upper()
    if key == "A":
        return BASE_A_SPEC
    if key == "B":
        return BASE_B_SPEC
    raise ValueError(f"Unsupported BASE={base!r}; expected 'A' or 'B'")


@dataclass
class FineTuneConfig:
    """Shared hyperparameters and settings used identically for Base A and B."""

    base: Literal["A", "B"] = "A"
    seed: int = 42
    protected_placeholder_ratio: float = 0.05
    max_seq_len: int = DEFAULT_CONTEXT_SIZE
    left_context_max_chars: int = DEFAULT_LEFT_CONTEXT_MAX_CHARS
    right_context_max_chars: int = DEFAULT_RIGHT_CONTEXT_MAX_CHARS
    learning_rate: float = 2e-5
    dropout: float = 0.0
    weight_decay: float = 0.01
    warmup_ratio: float = 0.05
    num_train_epochs: float = 2.0
    max_steps: int = -1
    per_device_train_batch_size: int = 16
    per_device_eval_batch_size: int = 16
    gradient_accumulation_steps: int = 2
    max_grad_norm: float = 1.0
    eval_steps: int = 200
    save_steps: int = 200
    save_total_limit: int = 2
    logging_steps: int = 20
    tokenizer_check_count: int = 1000
    use_v31_tokenizer_if_gguf_differs: bool = False
    quant_type: str = "Q5_K_M"
    output_gguf_name: str = ""

    def validate(self) -> None:
        if self.base not in ("A", "B"):
            raise ValueError(f"base must be 'A' or 'B', got {self.base!r}")
        if not (0.0 <= self.protected_placeholder_ratio <= 1.0):
            raise ValueError(
                "protected_placeholder_ratio must be in [0.0, 1.0], "
                f"got {self.protected_placeholder_ratio}"
            )
        if self.max_seq_len < 32 or self.max_seq_len > 1024:
            raise ValueError(
                f"max_seq_len must be in [32, 1024], got {self.max_seq_len}"
            )
        if self.learning_rate <= 0.0:
            raise ValueError(f"learning_rate must be > 0, got {self.learning_rate}")
        if not (0.0 <= self.dropout < 1.0):
            raise ValueError(f"dropout must be in [0.0, 1.0), got {self.dropout}")
        if self.weight_decay < 0.0:
            raise ValueError(f"weight_decay must be >= 0, got {self.weight_decay}")
        if not (0.0 <= self.warmup_ratio < 1.0):
            raise ValueError(
                f"warmup_ratio must be in [0.0, 1.0), got {self.warmup_ratio}"
            )
        if self.num_train_epochs <= 0.0 and self.max_steps <= 0:
            raise ValueError("num_train_epochs or max_steps must be positive")
        if self.per_device_train_batch_size < 1 or self.per_device_eval_batch_size < 1:
            raise ValueError("batch sizes must be >= 1")
        if self.gradient_accumulation_steps < 1:
            raise ValueError("gradient_accumulation_steps must be >= 1")
        if self.tokenizer_check_count < 1:
            raise ValueError("tokenizer_check_count must be >= 1")
        if self.quant_type not in GGUF_FILE_TYPES:
            raise ValueError(
                f"Unsupported quant_type={self.quant_type!r}; "
                f"known types: {sorted(GGUF_FILE_TYPES)}"
            )

    @property
    def resolved_model_name(self) -> str:
        return (
            "oshiruko-zenz-v3.1-small-ft-A"
            if self.base == "A"
            else "oshiruko-zenz-v3.2-small-ft-B"
        )

    @property
    def resolved_gguf_filename(self) -> str:
        if self.output_gguf_name:
            name = self.output_gguf_name.strip()
            return name if name.endswith(".gguf") else f"{name}.gguf"
        tag = "zenz-v3.1-small-ft-A" if self.base == "A" else "zenz-v3.2-small-ft-B"
        return f"{tag}-{self.quant_type}.gguf"

    def to_dict(self) -> dict:
        data = asdict(self)
        data["resolved_model_name"] = self.resolved_model_name
        data["resolved_gguf_filename"] = self.resolved_gguf_filename
        return data


if __name__ == "__main__":
    print(
        json.dumps(
            {
                "base_A": asdict(BASE_A_SPEC),
                "base_B": asdict(BASE_B_SPEC),
                "llama_cpp": {
                    "repo": LLAMA_CPP_REPO,
                    "tag": LLAMA_CPP_TAG,
                    "commit": LLAMA_CPP_COMMIT,
                    "license": LLAMA_CPP_LICENSE,
                    "patch": LLAMA_VOCAB_PATCH_REL_PATH,
                    "patch_sha256": LLAMA_VOCAB_PATCH_SHA256,
                },
                "pinned_packages": list(PINNED_PYTHON_PACKAGES),
                "default_config": FineTuneConfig().to_dict(),
            },
            indent=2,
            ensure_ascii=False,
        )
    )
