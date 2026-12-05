#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""End-to-end fine-tuning and GGUF export pipeline for Zenz (Base A and Base B).

Imports PyTorch, Transformers, and Hugging Face Hub lazily so configuration,
data formatting, padding/masking collators, and verification logic can be
unit-tested with only the Python standard library.

Usage:
  python3 -m tools.ai.colab.pipeline \
    --base A \
    --train train.jsonl \
    --check check.jsonl \
    --work-dir /tmp/zenz-work \
    --checkpoint-dir /tmp/zenz-ckpt \
    --llama-dir /tmp/llama.cpp \
    --out-gguf /tmp/zenz-v3.1-small-ft-A-Q5_K_M.gguf
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import hashlib
import inspect
import json
import os
from pathlib import Path
import random
import re
import shutil
import subprocess
import sys
from typing import Any, Sequence

from tools.ai.colab.config import (
    BASE_A_SPEC,
    BASE_A_TOKENIZER_FILES,
    BASE_B_SPEC,
    FineTuneConfig,
    LLAMA_CPP_COMMIT,
    LLAMA_CPP_REPO,
    LLAMA_CPP_TAG,
    LLAMA_VOCAB_PATCH_REL_PATH,
    LLAMA_VOCAB_PATCH_SHA256,
    PROTECTED_PLACEHOLDER,
    get_model_spec,
)
from tools.ai.colab.data import (
    PlaceholderStats,
    apply_protected_placeholder_mix,
    encode_pairs_for_causal_lm,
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
from tools.ai.zenz_prompt import (
    ZENZ_END_TOKEN,
    ZENZ_END_TOKEN_ID,
    build_prompt,
    normalize_reading_for_zenz,
    trim_zenz_output,
)

_REPO_ROOT = Path(__file__).resolve().parents[3]


class BaseBGgufLoadError(RuntimeError):
    """Raised when the experimental Transformers GGUF loader fails for Base B."""


class BaseBTokenizerMismatchError(RuntimeError):
    """Raised when Base B's GGUF tokenizer differs and fallback is not opted in."""


class BaseBTokenizerVocabMismatchError(RuntimeError):
    """Raised when v3.1 fallback is requested but vocab IDs do not match GGUF."""


class RunFingerprintMismatchError(RuntimeError):
    """Raised when checkpoint_dir belongs to a run with different data or settings."""


RUN_FINGERPRINT_FILENAME = "oshiruko_run_fingerprint.json"
_CHECKPOINT_DIR_RE = re.compile(r"^checkpoint-(\d+)$")


def enable_offline_mode() -> None:
    """Enforce Hugging Face and Transformers offline mode in the current process.

    huggingface_hub caches HF_HUB_OFFLINE at import time inside
    huggingface_hub.constants, so updating os.environ alone has no effect once
    the library is imported. Update both os.environ and the live module flags.
    """
    os.environ["HF_HUB_OFFLINE"] = "1"
    os.environ["TRANSFORMERS_OFFLINE"] = "1"
    try:
        import huggingface_hub.constants as hf_constants

        hf_constants.HF_HUB_OFFLINE = True
    except ImportError:
        pass
    try:
        import transformers.utils.hub as tf_hub

        if hasattr(tf_hub, "_is_offline_mode"):
            tf_hub._is_offline_mode = True
    except ImportError:
        pass


_EXPORT_ONLY_SETTINGS = frozenset(
    ("quant_type", "output_gguf_name", "resolved_gguf_filename", "resolved_model_name")
)


def compute_run_fingerprint(
    cfg: FineTuneConfig,
    *,
    train_jsonl: Path,
    check_jsonl: Path,
) -> dict[str, Any]:
    """Build a hash-only fingerprint of the data files and training settings.

    Contains only SHA-256 digests and hyperparameter values (never training text).
    """
    payload = {
        "train_jsonl_sha256": sha256_file(train_jsonl),
        "check_jsonl_sha256": sha256_file(check_jsonl),
        # Export-only settings do not change training, so they may differ on resume.
        "config": {
            k: v
            for k, v in cfg.to_dict().items()
            if k not in _EXPORT_ONLY_SETTINGS
        },
    }
    canonical = json.dumps(payload, sort_keys=True, ensure_ascii=False).encode("utf-8")
    return {
        "fingerprint_sha256": hashlib.sha256(canonical).hexdigest(),
        **payload,
    }


def _describe_fingerprint_diffs(
    existing: dict[str, Any], current: dict[str, Any]
) -> list[str]:
    diffs: list[str] = []
    if existing.get("train_jsonl_sha256") != current.get("train_jsonl_sha256"):
        diffs.append("train.jsonl hash changed")
    if existing.get("check_jsonl_sha256") != current.get("check_jsonl_sha256"):
        diffs.append("check.jsonl hash changed")
    old_cfg = existing.get("config")
    new_cfg = current.get("config")
    if isinstance(old_cfg, dict) and isinstance(new_cfg, dict):
        changed_keys = sorted(
            k for k in set(old_cfg) | set(new_cfg) if old_cfg.get(k) != new_cfg.get(k)
        )
        if changed_keys:
            diffs.append(f"settings changed ({', '.join(changed_keys)})")
    elif old_cfg != new_cfg:
        diffs.append("settings metadata changed")
    return diffs or ["fingerprint hash changed"]


def check_and_write_run_fingerprint(
    checkpoint_dir: Path,
    fingerprint: dict[str, Any],
) -> None:
    """Refuse to resume when checkpoint_dir holds checkpoints from different data/settings."""
    fp_path = checkpoint_dir / RUN_FINGERPRINT_FILENAME
    has_existing_ckpts = checkpoint_dir.is_dir() and any(
        entry.is_dir() and _CHECKPOINT_DIR_RE.match(entry.name)
        for entry in checkpoint_dir.iterdir()
    )

    # With no checkpoint yet there is nothing to reuse: a fingerprint left by a
    # run that stopped early (bad upload, out of GPU memory) is simply replaced.
    if fp_path.exists() and has_existing_ckpts:
        try:
            existing = json.loads(fp_path.read_text(encoding="utf-8"))
        except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
            raise RunFingerprintMismatchError(
                f"Existing run fingerprint at {fp_path} is unreadable ({type(exc).__name__}). "
                f"To start fresh, delete {checkpoint_dir} (or choose a new checkpoint folder) "
                "and run again."
            ) from exc
        if not isinstance(existing, dict) or (
            existing.get("fingerprint_sha256") != fingerprint.get("fingerprint_sha256")
        ):
            reason = (
                "; ".join(_describe_fingerprint_diffs(existing, fingerprint))
                if isinstance(existing, dict)
                else "invalid fingerprint format"
            )
            raise RunFingerprintMismatchError(
                f"Checkpoint directory {checkpoint_dir} belongs to a different run ({reason}). "
                "Refusing to reuse incompatible checkpoints (for example from a smoke test or "
                f"older training pairs). To start fresh, delete {checkpoint_dir} (or use a new "
                "checkpoint directory) and run again."
            )
        return

    if has_existing_ckpts:
        raise RunFingerprintMismatchError(
            f"Checkpoint directory {checkpoint_dir} already contains checkpoint-* folders "
            f"without {RUN_FINGERPRINT_FILENAME}, so data/settings compatibility cannot be "
            f"verified. To start fresh, delete {checkpoint_dir} (or use a new checkpoint "
            "directory) and run again."
        )

    checkpoint_dir.mkdir(parents=True, exist_ok=True)
    tmp_path = fp_path.with_suffix(".tmp")
    tmp_path.write_text(
        json.dumps(fingerprint, indent=2, sort_keys=True, ensure_ascii=False) + "\n",
        encoding="utf-8",
    )
    tmp_path.replace(fp_path)


def _has_nonempty_weights(ckpt_dir: Path) -> bool:
    single = ckpt_dir / "model.safetensors"
    if single.is_file() and single.stat().st_size > 0:
        return True
    index_file = ckpt_dir / "model.safetensors.index.json"
    if index_file.is_file() and index_file.stat().st_size > 0:
        try:
            index_data = json.loads(index_file.read_text(encoding="utf-8"))
            weight_map = index_data.get("weight_map")
            if isinstance(weight_map, dict) and weight_map:
                shards = set(weight_map.values())
                return all(
                    (ckpt_dir / shard).is_file()
                    and (ckpt_dir / shard).stat().st_size > 0
                    for shard in shards
                )
        except (OSError, UnicodeDecodeError, json.JSONDecodeError):
            return False
    legacy_bin = ckpt_dir / "pytorch_model.bin"
    return legacy_bin.is_file() and legacy_bin.stat().st_size > 0


def _has_nonempty_optimizer(ckpt_dir: Path) -> bool:
    for fname in ("optimizer.pt", "optimizer.bin"):
        p = ckpt_dir / fname
        if p.is_file() and p.stat().st_size > 0:
            return True
    return False


def is_valid_checkpoint(ckpt_dir: Path) -> tuple[bool, str]:
    """Validate that a checkpoint-* directory is complete enough to resume safely."""
    state_path = ckpt_dir / "trainer_state.json"
    if not state_path.is_file() or state_path.stat().st_size == 0:
        return False, "missing or empty trainer_state.json"
    try:
        state = json.loads(state_path.read_text(encoding="utf-8"))
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
        return False, f"corrupt trainer_state.json ({type(exc).__name__})"
    if not isinstance(state, dict) or not isinstance(state.get("global_step"), int):
        return False, "trainer_state.json lacks integer global_step"
    if state["global_step"] < 0:
        return False, "trainer_state.json has negative global_step"
    if not _has_nonempty_weights(ckpt_dir):
        return False, "missing or empty model weights (model.safetensors)"
    if not _has_nonempty_optimizer(ckpt_dir):
        return False, "missing or empty optimizer state (optimizer.pt)"
    return True, "ok"


def find_latest_checkpoint(checkpoint_dir: Path) -> Path | None:
    """Return the highest-step valid checkpoint-* dir under checkpoint_dir, if any.

    Validates trainer_state.json (parsable JSON with global_step), non-empty
    model weights, and non-empty optimizer state. Skips half-saved checkpoints
    with a warning and falls back to the next older valid checkpoint, or returns
    None (with a clear message) to start fresh when none are valid.
    """
    if not checkpoint_dir.is_dir():
        return None
    candidates: list[tuple[int, Path]] = []
    for entry in checkpoint_dir.iterdir():
        if not entry.is_dir():
            continue
        m = _CHECKPOINT_DIR_RE.match(entry.name)
        if not m:
            continue
        candidates.append((int(m.group(1)), entry))
    if not candidates:
        return None

    candidates.sort(key=lambda item: item[0], reverse=True)
    skipped = 0
    for _, ckpt in candidates:
        ok, reason = is_valid_checkpoint(ckpt)
        if ok:
            return ckpt
        skipped += 1
        print(f"WARNING: skipping incomplete checkpoint {ckpt.name} ({reason}).")

    if skipped:
        print(
            f"No valid checkpoints remained under {checkpoint_dir}; starting training from step 0."
        )
    return None


def pad_causal_lm_batch(
    features: Sequence[dict[str, list[int]]],
    *,
    pad_token_id: int = 1,
) -> dict[str, list[list[int]]]:
    """Pad variable-length causal-LM examples with pad_token_id and label -100."""
    if not features:
        raise ValueError("features must not be empty")
    max_len = max(len(f["input_ids"]) for f in features)
    batch_input_ids: list[list[int]] = []
    batch_attention_mask: list[list[int]] = []
    batch_labels: list[list[int]] = []
    for f in features:
        pad_n = max_len - len(f["input_ids"])
        batch_input_ids.append(list(f["input_ids"]) + [pad_token_id] * pad_n)
        batch_attention_mask.append(list(f["attention_mask"]) + [0] * pad_n)
        batch_labels.append(list(f["labels"]) + [-100] * pad_n)
    return {
        "input_ids": batch_input_ids,
        "attention_mask": batch_attention_mask,
        "labels": batch_labels,
    }


class CausalLMDataCollator:
    """Data collator that pads input_ids with pad_token_id and labels with -100."""

    def __init__(self, pad_token_id: int = 1) -> None:
        self.pad_token_id = pad_token_id

    def __call__(self, features: Sequence[dict[str, list[int]]]) -> dict[str, Any]:
        import torch

        padded = pad_causal_lm_batch(features, pad_token_id=self.pad_token_id)
        return {
            "input_ids": torch.tensor(padded["input_ids"], dtype=torch.long),
            "attention_mask": torch.tensor(padded["attention_mask"], dtype=torch.long),
            "labels": torch.tensor(padded["labels"], dtype=torch.long),
        }


def _download_hf_file(
    repo_id: str,
    revision: str,
    filename: str,
    dest_dir: Path,
    expected_sha256: str,
) -> Path:
    """Download one pinned file from Hugging Face Hub and verify its SHA-256."""
    from huggingface_hub import hf_hub_download

    dest_dir.mkdir(parents=True, exist_ok=True)
    target = dest_dir / filename
    if target.is_file():
        try:
            verify_file_sha256(target, expected_sha256, label=f"{repo_id}/{filename}")
            return target
        except ValueError:
            target.unlink()

    os.environ.setdefault("HF_HUB_DISABLE_TELEMETRY", "1")
    downloaded = Path(
        hf_hub_download(
            repo_id=repo_id,
            filename=filename,
            revision=revision,
            local_dir=str(dest_dir),
            token=False,
        )
    )
    verify_file_sha256(downloaded, expected_sha256, label=f"{repo_id}/{filename}")
    return downloaded


def download_base_a(cache_dir: Path) -> Path:
    """Download and SHA-256-verify all pinned Base A (zenz-v3.1-small) files."""
    dest = cache_dir / "base-A-zenz-v3.1-small"
    for fname, expected in BASE_A_SPEC.files_sha256.items():
        _download_hf_file(
            BASE_A_SPEC.repo_id,
            BASE_A_SPEC.revision,
            fname,
            dest,
            expected,
        )
    return dest


def download_v31_tokenizer_files(cache_dir: Path) -> Path:
    """Download and SHA-256-verify only zenz-v3.1-small's tokenizer files."""
    dest = cache_dir / "zenz-v3.1-tokenizer"
    for fname in BASE_A_TOKENIZER_FILES:
        _download_hf_file(
            BASE_A_SPEC.repo_id,
            BASE_A_SPEC.revision,
            fname,
            dest,
            BASE_A_SPEC.files_sha256[fname],
        )
    return dest


def download_base_b_gguf(
    cache_dir: Path, *, local_gguf_path: Path | None = None
) -> Path:
    """Acquire and SHA-256-verify the pinned Base B (zenz-v3.2-small) GGUF."""
    expected = BASE_B_SPEC.files_sha256[BASE_B_SPEC.gguf_filename]
    dest_dir = cache_dir / "base-B-zenz-v3.2-small-gguf"
    dest_file = dest_dir / BASE_B_SPEC.gguf_filename

    if local_gguf_path is not None:
        verify_file_sha256(
            local_gguf_path, expected, label=f"local Base B GGUF ({local_gguf_path.name})"
        )
        dest_dir.mkdir(parents=True, exist_ok=True)
        if not dest_file.is_file() or sha256_file(dest_file) != expected:
            shutil.copy2(local_gguf_path, dest_file)
        verify_file_sha256(dest_file, expected, label="staged Base B GGUF")
        return dest_file

    return _download_hf_file(
        BASE_B_SPEC.repo_id,
        BASE_B_SPEC.revision,
        BASE_B_SPEC.gguf_filename,
        dest_dir,
        expected,
    )


@dataclass
class LoadedBaseModel:
    """Loaded model, verified tokenizer, and Base B tokenizer-check details."""

    base: str
    model: Any
    tokenizer: Any
    tokenizer_source: str
    tokenizer_check: TokenizerCheckResult | None = None
    v31_tokenizer_dir: Path | None = None


def _dtype_kwarg(transformers_module: Any, dtype: Any) -> dict[str, Any]:
    """Return {'dtype': ...} on transformers >= 5 and {'torch_dtype': ...} on < 5."""
    try:
        major = int(str(getattr(transformers_module, "__version__", "5")).split(".")[0])
    except ValueError:
        major = 5
    return {"dtype": dtype} if major >= 5 else {"torch_dtype": dtype}


def resolve_base_b_tokenizer(
    *,
    gguf_path: Path,
    v31_tokenizer: Any,
    gguf_tokenizer: Any | None,
    gguf_tokenizer_error: Exception | None,
    check_sentences: Sequence[str],
    safe_to_display: Sequence[bool] | None = None,
    use_v31_tokenizer_if_gguf_differs: bool = False,
) -> tuple[Any, str, TokenizerCheckResult | None, VocabParityResult | None]:
    """Validate Base B's GGUF tokenizer against v3.1-small and enforce fallback policy.

    Policy:
      - By default (use_v31_tokenizer_if_gguf_differs=False), stop loudly if the
        GGUF-rebuilt tokenizer differs on any of the 1,000 check sentences or
        fails to rebuild, naming USE_V31_TOKENIZER_IF_GGUF_DIFFERS = True and
        showing made-up examples only.
      - When use_v31_tokenizer_if_gguf_differs=True, first verify 1:1 vocab ID
        parity (same size, same token string for every ID, U+EE00..U+EE07
        markers, and '</s>' == 3) between the GGUF metadata and v3.1's vocab.
        Refuse loudly if any ID differs.
    """
    tok_check: TokenizerCheckResult | None = None
    if gguf_tokenizer is not None:
        tok_check = compare_tokenizers(
            gguf_tokenizer,
            v31_tokenizer,
            check_sentences,
            safe_to_display=safe_to_display,
        )
        print(tok_check.summary)
        if tok_check.exact_match:
            verify_end_token(gguf_tokenizer)
            return (
                gguf_tokenizer,
                f"GGUF rebuilt ({gguf_path.name})",
                tok_check,
                None,
            )

    if not use_v31_tokenizer_if_gguf_differs:
        if tok_check is not None:
            raise BaseBTokenizerMismatchError(
                f"{tok_check.summary}\n"
                "Stopped because USE_V31_TOKENIZER_IF_GGUF_DIFFERS is False. "
                "To opt in to zenz-v3.1-small's tokenizer files (after an exact "
                "token-ID parity check against the GGUF vocabulary), set "
                "USE_V31_TOKENIZER_IF_GGUF_DIFFERS = True, or switch to BASE = 'A'."
            )
        raise BaseBTokenizerMismatchError(
            f"Base B GGUF tokenizer rebuild failed ({type(gguf_tokenizer_error).__name__}: "
            f"{gguf_tokenizer_error}).\n"
            "Stopped because USE_V31_TOKENIZER_IF_GGUF_DIFFERS is False. "
            "To opt in to zenz-v3.1-small's tokenizer files (after an exact "
            "token-ID parity check against the GGUF vocabulary), set "
            "USE_V31_TOKENIZER_IF_GGUF_DIFFERS = True, or switch to BASE = 'A'."
        )

    # Opt-in fallback: verify exact 1:1 vocab size and token ID parity first.
    gguf_meta = read_gguf_metadata(gguf_path)
    gguf_tokens = gguf_meta.get("tokenizer.ggml.tokens")
    if not isinstance(gguf_tokens, list):
        raise BaseBTokenizerVocabMismatchError(
            f"Refusing v3.1 tokenizer fallback: {gguf_path.name} has no tokenizer.ggml.tokens array."
        )
    ref_vocab = v31_tokenizer.get_vocab()
    parity = verify_vocab_id_parity(
        gguf_tokens,
        ref_vocab,
        reference_tokenizer=v31_tokenizer,
        candidate_tokenizer=None,
    )
    if not parity.exact_id_match:
        raise BaseBTokenizerVocabMismatchError(
            f"Refusing v3.1 tokenizer fallback because GGUF and v3.1 vocabularies "
            f"do not share identical token IDs ({parity.first_diff}). "
            "Training with mismatched token IDs would corrupt Base B weights; "
            "continue with BASE = 'A'."
        )

    verify_end_token(v31_tokenizer)
    reason = (
        f"{tok_check.mismatches}/{tok_check.checked} sentences differed"
        if tok_check is not None
        else f"GGUF tokenizer rebuild failed: {type(gguf_tokenizer_error).__name__}"
    )
    source = (
        f"v3.1-small fallback ({BASE_A_SPEC.repo_id}@{BASE_A_SPEC.revision}; "
        f"exact 1:1 vocab parity verified on {parity.reference_vocab_size} tokens; "
        f"reason: {reason})"
    )
    print(f"Using tokenizer: {source}")
    return v31_tokenizer, source, tok_check, parity


def load_model_and_tokenizer(
    cfg: FineTuneConfig,
    *,
    cache_dir: Path,
    check_sentences: Sequence[str],
    safe_to_display: Sequence[bool] | None = None,
    local_gguf_path: Path | None = None,
) -> LoadedBaseModel:
    """Load Base A (safetensors) or Base B (GGUF dequantized to fp32) and verify tokenizer."""
    import torch
    import transformers
    from transformers import AutoModelForCausalLM, AutoTokenizer

    os.environ.setdefault("HF_HUB_DISABLE_TELEMETRY", "1")
    cfg.validate()
    spec = get_model_spec(cfg.base)
    dtype_kw = _dtype_kwarg(transformers, torch.float32)
    print(f"Loading BASE={cfg.base}: {spec.repo_id} @ {spec.revision} ({spec.license})")

    if cfg.base == "A":
        base_dir = download_base_a(cache_dir)
        enable_offline_mode()
        tokenizer = AutoTokenizer.from_pretrained(
            str(base_dir),
            local_files_only=True,
            trust_remote_code=False,
        )
        verify_end_token(tokenizer)
        model = AutoModelForCausalLM.from_pretrained(
            str(base_dir),
            use_safetensors=True,
            local_files_only=True,
            trust_remote_code=False,
            **dtype_kw,
        )
        _apply_finetune_dropout(model, cfg.dropout)
        _align_zenz_special_token_ids(model)
        return LoadedBaseModel(
            base="A",
            model=model,
            tokenizer=tokenizer,
            tokenizer_source=f"{BASE_A_SPEC.repo_id}@{BASE_A_SPEC.revision}",
            tokenizer_check=None,
            v31_tokenizer_dir=base_dir,
        )

    # Base B: experimental GGUF loading via transformers (dequantized to fp32).
    gguf_path = download_base_b_gguf(cache_dir, local_gguf_path=local_gguf_path)
    v31_tok_dir = download_v31_tokenizer_files(cache_dir)
    enable_offline_mode()
    v31_tokenizer = AutoTokenizer.from_pretrained(
        str(v31_tok_dir),
        local_files_only=True,
        trust_remote_code=False,
    )
    verify_end_token(v31_tokenizer)

    try:
        import gguf as gguf_pkg

        gguf_ver = getattr(gguf_pkg, "__version__", "unknown")
    except Exception:
        gguf_ver = "not-installed"

    try:
        model = AutoModelForCausalLM.from_pretrained(
            str(gguf_path.parent),
            gguf_file=gguf_path.name,
            local_files_only=True,
            trust_remote_code=False,
            **dtype_kw,
        )
    except Exception as exc:
        raise BaseBGgufLoadError(
            f"Base B GGUF model loader failed for {gguf_path.name} "
            f"(transformers={transformers.__version__}, gguf={gguf_ver}): "
            f"{type(exc).__name__}: {exc}\n"
            "This GGUF loader is experimental. Report this exact error and "
            "continue with BASE = 'A' (zenz-v3.1-small safetensors)."
        ) from exc

    gguf_tokenizer = None
    gguf_tok_err: Exception | None = None
    try:
        gguf_tokenizer = AutoTokenizer.from_pretrained(
            str(gguf_path.parent),
            gguf_file=gguf_path.name,
            local_files_only=True,
            trust_remote_code=False,
        )
    except Exception as exc:
        gguf_tok_err = exc

    active_tokenizer, tok_source, tok_check, _ = resolve_base_b_tokenizer(
        gguf_path=gguf_path,
        v31_tokenizer=v31_tokenizer,
        gguf_tokenizer=gguf_tokenizer,
        gguf_tokenizer_error=gguf_tok_err,
        check_sentences=check_sentences,
        safe_to_display=safe_to_display,
        use_v31_tokenizer_if_gguf_differs=cfg.use_v31_tokenizer_if_gguf_differs,
    )
    verify_end_token(active_tokenizer)
    _align_zenz_tokenizer_specials(active_tokenizer)
    model = _materialize_dequantized_fp32_model(model)
    _apply_finetune_dropout(model, cfg.dropout)
    _align_zenz_special_token_ids(model)
    return LoadedBaseModel(
        base="B",
        model=model,
        tokenizer=active_tokenizer,
        tokenizer_source=tok_source,
        tokenizer_check=tok_check,
        v31_tokenizer_dir=v31_tok_dir,
    )


def _materialize_dequantized_fp32_model(model: Any) -> Any:
    """Copy a GGUF-dequantized fp32 model into a clean dense model without quantizer flags.

    transformers' GGUF loader dequantizes every weight to dense float32
    nn.Parameters, but leaves is_quantized=True and GgufConfig attached, which
    causes Trainer to reject full fine-tuning and leaves stale quantization
    metadata in saved config.json.
    """
    import torch

    non_fp = [
        (name, p.dtype)
        for name, p in model.named_parameters()
        if not p.is_floating_point()
    ]
    if non_fp:
        raise BaseBGgufLoadError(
            f"Base B GGUF loader left non-floating-point parameters: {non_fp[:5]}"
        )

    config_dict = model.config.to_dict()
    config_dict.pop("quantization_config", None)
    clean_config = model.config.__class__.from_dict(config_dict)
    clean_model = model.__class__(clean_config).to(dtype=torch.float32)
    clean_model.load_state_dict(model.state_dict(), strict=True)
    for p in clean_model.parameters():
        p.requires_grad_(True)
    return clean_model


def _apply_finetune_dropout(model: Any, dropout: float) -> None:
    """Set GPT-2 dropout config fields and live nn.Dropout layers to dropout."""
    import torch

    for attr in ("attn_pdrop", "embd_pdrop", "resid_pdrop"):
        if hasattr(model.config, attr):
            setattr(model.config, attr, float(dropout))
    for module in model.modules():
        if isinstance(module, torch.nn.Dropout):
            module.p = float(dropout)


def _align_zenz_tokenizer_specials(tokenizer: Any) -> None:
    """Align tokenizer special-token attributes with Zenz's verified IDs (eos=3 '</s>')."""
    if hasattr(tokenizer, "unk_token"):
        tokenizer.unk_token = "[UNK]"
    if hasattr(tokenizer, "pad_token"):
        tokenizer.pad_token = "[PAD]"
    if hasattr(tokenizer, "bos_token"):
        tokenizer.bos_token = "<s>"
    if hasattr(tokenizer, "eos_token"):
        tokenizer.eos_token = ZENZ_END_TOKEN


def _align_zenz_special_token_ids(model: Any) -> None:
    """Align model config with Zenz's verified special tokens (eos=3 '</s>')."""
    model.config.unk_token_id = 0
    model.config.pad_token_id = 1
    model.config.bos_token_id = 2
    model.config.eos_token_id = ZENZ_END_TOKEN_ID
    if getattr(model, "generation_config", None) is not None:
        model.generation_config.pad_token_id = 1
        model.generation_config.bos_token_id = 2
        model.generation_config.eos_token_id = ZENZ_END_TOKEN_ID


def _set_all_seeds(seed: int) -> None:
    import numpy as np
    import torch
    from transformers import set_seed

    random.seed(seed)
    np.random.seed(seed)
    torch.manual_seed(seed)
    if torch.cuda.is_available():
        torch.cuda.manual_seed_all(seed)
    set_seed(seed)


def _select_precision() -> dict[str, bool]:
    """Use bf16 on Ampere+ CUDA GPUs, fp16 on older CUDA GPUs, fp32 on CPU/MPS."""
    import torch

    if torch.cuda.is_available():
        if torch.cuda.is_bf16_supported():
            return {"bf16": True, "fp16": False}
        return {"bf16": False, "fp16": True}
    return {"bf16": False, "fp16": False}


def _run_placeholder_sanity_check(model: Any, tokenizer: Any) -> dict[str, Any]:
    """Verify the fine-tuned model still copies __MOZC_ZENZ_PROTECTED_0__ and emits </s>."""
    import torch

    reading = normalize_reading_for_zenz(f"{PROTECTED_PLACEHOLDER}ノテストデス。")
    prompt = build_prompt(reading)
    prompt_ids = tokenizer.encode(prompt, add_special_tokens=False)
    device = next(model.parameters()).device
    input_ids = torch.tensor([prompt_ids], dtype=torch.long, device=device)
    attention_mask = torch.ones_like(input_ids)

    model.eval()
    with torch.no_grad():
        generated = model.generate(
            input_ids=input_ids,
            attention_mask=attention_mask,
            max_new_tokens=64,
            do_sample=False,
            eos_token_id=ZENZ_END_TOKEN_ID,
            pad_token_id=1,
        )
    new_tokens = generated[0][len(prompt_ids) :].tolist()
    decoded = trim_zenz_output(tokenizer.decode(new_tokens, skip_special_tokens=False))
    return {
        "generated_token_count": len(new_tokens),
        "emitted_end_token_3": ZENZ_END_TOKEN_ID in new_tokens,
        "copied_placeholder": PROTECTED_PLACEHOLDER in decoded,
    }


def _copy_verified_tokenizer_files(src_dir: Path, dst_dir: Path) -> None:
    """Ensure saved HF directory carries Zenz's verified vocab.json & merges.txt."""
    fast_tok = dst_dir / "tokenizer.json"
    if fast_tok.exists():
        fast_tok.unlink()
    for fname in BASE_A_TOKENIZER_FILES:
        src = src_dir / fname
        if src.is_file():
            verify_file_sha256(src, BASE_A_SPEC.files_sha256[fname], label=fname)
            shutil.copy2(src, dst_dir / fname)


@dataclass
class FineTuneSummary:
    """Structured summary of a fine-tune run (contains no private training text)."""

    base: str
    seed: int
    train_rows_loaded: int
    check_rows_loaded: int
    train_examples_kept: int
    train_examples_dropped_over_length: int
    check_examples_kept: int
    check_examples_dropped_over_length: int
    placeholder_stats: PlaceholderStats
    tokenizer_source: str
    tokenizer_check_summary: str | None
    train_loss: float | None
    eval_loss: float | None
    resumed_from_checkpoint: str | None
    final_hf_dir: str
    sanity_check: dict[str, Any]


def run_finetune(
    cfg: FineTuneConfig,
    *,
    train_jsonl: Path,
    check_jsonl: Path,
    work_dir: Path,
    checkpoint_dir: Path,
    local_gguf_path: Path | None = None,
) -> FineTuneSummary:
    """Run deterministic output-only causal-LM fine-tuning on train.jsonl / check.jsonl."""
    from datasets import Dataset
    from transformers import Trainer, TrainingArguments

    cfg.validate()
    _set_all_seeds(cfg.seed)

    work_dir.mkdir(parents=True, exist_ok=True)
    cache_dir = work_dir / "model-cache"
    final_hf_dir = work_dir / f"final-hf-{cfg.base}"

    # Verify data/settings fingerprint before reusing or creating checkpoints.
    run_fp = compute_run_fingerprint(
        cfg, train_jsonl=train_jsonl, check_jsonl=check_jsonl
    )
    check_and_write_run_fingerprint(checkpoint_dir, run_fp)

    train_raw = load_jsonl_pairs(
        train_jsonl,
        left_context_max_chars=cfg.left_context_max_chars,
        right_context_max_chars=cfg.right_context_max_chars,
    )
    check_raw = load_jsonl_pairs(
        check_jsonl,
        left_context_max_chars=cfg.left_context_max_chars,
        right_context_max_chars=cfg.right_context_max_chars,
    )

    train_mixed, ph_stats = apply_protected_placeholder_mix(
        train_raw,
        ratio=cfg.protected_placeholder_ratio,
        seed=cfg.seed,
    )
    print(
        f"Prepared train={len(train_mixed)}, check={len(check_raw)}; "
        f"placeholder rows={ph_stats.actual_rows}/{ph_stats.total_rows} "
        f"({ph_stats.actual_ratio:.2%}; already={ph_stats.already_present}, "
        f"latin={ph_stats.tier1_latin}, katakana={ph_stats.tier2_katakana}, "
        f"carrier={ph_stats.tier3_carrier})"
    )

    # Build 1,000 deterministic made-up check sentences (safe to display on mismatch;
    # never echoes user training text).
    synthetic_check = build_tokenizer_check_sentences(
        (),
        target_count=cfg.tokenizer_check_count,
        seed=cfg.seed,
    )
    safe_flags = [True] * len(synthetic_check)

    loaded = load_model_and_tokenizer(
        cfg,
        cache_dir=cache_dir,
        check_sentences=synthetic_check,
        safe_to_display=safe_flags,
        local_gguf_path=local_gguf_path,
    )
    model = loaded.model
    tokenizer = loaded.tokenizer

    enc_train = encode_pairs_for_causal_lm(
        train_mixed,
        tokenizer,
        max_seq_len=cfg.max_seq_len,
        left_context_max_chars=cfg.left_context_max_chars,
        right_context_max_chars=cfg.right_context_max_chars,
        end_token_id=ZENZ_END_TOKEN_ID,
    )
    enc_check = encode_pairs_for_causal_lm(
        check_raw,
        tokenizer,
        max_seq_len=cfg.max_seq_len,
        left_context_max_chars=cfg.left_context_max_chars,
        right_context_max_chars=cfg.right_context_max_chars,
        end_token_id=ZENZ_END_TOKEN_ID,
    )
    if enc_train.kept == 0:
        raise RuntimeError(
            "0 training examples remained after encoding (all exceeded max_seq_len)."
        )
    if enc_check.kept == 0:
        raise RuntimeError(
            "0 check examples remained after encoding (all exceeded max_seq_len)."
        )
    print(
        f"Encoded examples: train={enc_train.kept} "
        f"(dropped_over_len={enc_train.dropped_over_length}), "
        f"check={enc_check.kept} (dropped_over_len={enc_check.dropped_over_length})"
    )

    train_ds = Dataset.from_list(enc_train.examples)
    eval_ds = Dataset.from_list(enc_check.examples)

    import torch

    os.environ.setdefault("WANDB_DISABLED", "true")
    precision = _select_precision()
    ta_params = inspect.signature(TrainingArguments.__init__).parameters
    eval_key = "eval_strategy" if "eval_strategy" in ta_params else "evaluation_strategy"
    eff_eval_steps = min(cfg.eval_steps, cfg.max_steps) if cfg.max_steps > 0 else cfg.eval_steps
    eff_save_steps = min(cfg.save_steps, cfg.max_steps) if cfg.max_steps > 0 else cfg.save_steps
    eff_log_steps = min(cfg.logging_steps, cfg.max_steps) if cfg.max_steps > 0 else cfg.logging_steps

    ta_kwargs: dict[str, Any] = {
        "output_dir": str(checkpoint_dir),
        "seed": cfg.seed,
        "data_seed": cfg.seed,
        "learning_rate": cfg.learning_rate,
        "weight_decay": cfg.weight_decay,
        "lr_scheduler_type": "cosine",
        "num_train_epochs": cfg.num_train_epochs,
        "max_steps": cfg.max_steps,
        "per_device_train_batch_size": cfg.per_device_train_batch_size,
        "per_device_eval_batch_size": cfg.per_device_eval_batch_size,
        "gradient_accumulation_steps": cfg.gradient_accumulation_steps,
        "max_grad_norm": cfg.max_grad_norm,
        eval_key: "steps",
        "eval_steps": eff_eval_steps,
        "save_strategy": "steps",
        "save_steps": eff_save_steps,
        "save_total_limit": cfg.save_total_limit,
        "logging_steps": eff_log_steps,
        "report_to": "none",
        "remove_unused_columns": False,
        "dataloader_pin_memory": bool(torch.cuda.is_available()),
        **precision,
    }
    if "warmup_ratio" in ta_params:
        ta_kwargs["warmup_ratio"] = cfg.warmup_ratio
    elif "warmup_steps" in ta_params and cfg.warmup_ratio > 0.0:
        ta_kwargs["warmup_steps"] = cfg.warmup_ratio
    if "save_safetensors" in ta_params:
        ta_kwargs["save_safetensors"] = True

    training_args = TrainingArguments(**ta_kwargs)
    trainer_params = inspect.signature(Trainer.__init__).parameters
    tok_kw = "processing_class" if "processing_class" in trainer_params else "tokenizer"

    trainer = Trainer(
        model=model,
        args=training_args,
        train_dataset=train_ds,
        eval_dataset=eval_ds,
        data_collator=CausalLMDataCollator(pad_token_id=1),
        **{tok_kw: tokenizer},
    )

    resume_ckpt = find_latest_checkpoint(checkpoint_dir)
    if resume_ckpt is not None:
        print(f"Resuming training from checkpoint: {resume_ckpt}")
        train_result = trainer.train(resume_from_checkpoint=str(resume_ckpt))
    else:
        train_result = trainer.train()
    eval_metrics = trainer.evaluate()

    if final_hf_dir.exists():
        shutil.rmtree(final_hf_dir)
    final_hf_dir.mkdir(parents=True, exist_ok=True)

    _align_zenz_special_token_ids(model)
    model.save_pretrained(str(final_hf_dir), safe_serialization=True)
    tokenizer.save_pretrained(str(final_hf_dir))
    if loaded.v31_tokenizer_dir is not None:
        _copy_verified_tokenizer_files(loaded.v31_tokenizer_dir, final_hf_dir)

    sanity = _run_placeholder_sanity_check(model, tokenizer)
    print(f"Post-training sanity check: {sanity}")

    return FineTuneSummary(
        base=cfg.base,
        seed=cfg.seed,
        train_rows_loaded=len(train_raw),
        check_rows_loaded=len(check_raw),
        train_examples_kept=enc_train.kept,
        train_examples_dropped_over_length=enc_train.dropped_over_length,
        check_examples_kept=enc_check.kept,
        check_examples_dropped_over_length=enc_check.dropped_over_length,
        placeholder_stats=ph_stats,
        tokenizer_source=loaded.tokenizer_source,
        tokenizer_check_summary=(
            loaded.tokenizer_check.summary if loaded.tokenizer_check else None
        ),
        train_loss=getattr(train_result, "training_loss", None),
        eval_loss=eval_metrics.get("eval_loss"),
        resumed_from_checkpoint=str(resume_ckpt) if resume_ckpt is not None else None,
        final_hf_dir=str(final_hf_dir),
        sanity_check=sanity,
    )


def _run_cmd(cmd: Sequence[str], *, cwd: Path | None = None, nice_level: int = 0) -> None:
    full_cmd = (["nice", "-n", str(nice_level)] + list(cmd)) if nice_level > 0 else list(cmd)
    subprocess.run(full_cmd, cwd=str(cwd) if cwd else None, check=True)


def setup_llama_cpp(
    llama_dir: Path,
    *,
    repo_root: Path = _REPO_ROOT,
    jobs: int = 2,
    nice_level: int = 0,
) -> Path:
    """Clone pinned llama.cpp v0.7.0, apply tracked Zenz patch, and build llama-quantize."""
    llama_dir = llama_dir.resolve()
    patch_path = (repo_root / LLAMA_VOCAB_PATCH_REL_PATH).resolve()
    verify_file_sha256(
        patch_path, LLAMA_VOCAB_PATCH_SHA256, label="llama-vocab Zenz patch"
    )

    if not (llama_dir / ".git").exists():
        llama_dir.parent.mkdir(parents=True, exist_ok=True)
        _run_cmd(
            [
                "git",
                "clone",
                "--depth",
                "1",
                "--branch",
                LLAMA_CPP_TAG,
                LLAMA_CPP_REPO,
                str(llama_dir),
            ]
        )

    actual_commit = subprocess.check_output(
        ["git", "-C", str(llama_dir), "rev-parse", "HEAD"], text=True
    ).strip()
    if actual_commit != LLAMA_CPP_COMMIT:
        raise RuntimeError(
            f"llama.cpp commit mismatch in {llama_dir}: "
            f"expected {LLAMA_CPP_COMMIT}, got {actual_commit}"
        )

    # Apply Mozkey's tracked gpt2-small-japanese-char patch if not yet applied.
    vocab_cpp = (llama_dir / "src/llama-vocab.cpp").read_text(encoding="utf-8")
    if "gpt2-small-japanese-char" not in vocab_cpp:
        _run_cmd(["git", "-C", str(llama_dir), "apply", "--check", str(patch_path)])
        _run_cmd(["git", "-C", str(llama_dir), "apply", str(patch_path)])

    build_dir = llama_dir / "build-quantize"
    quantize_bin = build_dir / "bin" / "llama-quantize"
    if not quantize_bin.is_file():
        _run_cmd(
            [
                "cmake",
                "-S",
                str(llama_dir),
                "-B",
                str(build_dir),
                "-DCMAKE_BUILD_TYPE=Release",
                "-DBUILD_SHARED_LIBS=OFF",
                "-DLLAMA_BUILD_COMMON=ON",
                "-DLLAMA_BUILD_EXAMPLES=OFF",
                "-DLLAMA_BUILD_MTMD=OFF",
                "-DLLAMA_BUILD_SERVER=OFF",
                "-DLLAMA_BUILD_TESTS=OFF",
                "-DLLAMA_BUILD_TOOLS=ON",
                "-DLLAMA_BUILD_UI=OFF",
                "-DLLAMA_LLGUIDANCE=OFF",
                "-DLLAMA_OPENSSL=OFF",
                "-DLLAMA_USE_PREBUILT_UI=OFF",
            ],
            nice_level=nice_level,
        )
        _run_cmd(
            [
                "cmake",
                "--build",
                str(build_dir),
                "--config",
                "Release",
                "--target",
                "llama-quantize",
                "--parallel",
                str(max(1, jobs)),
            ],
            nice_level=nice_level,
        )
    if not quantize_bin.is_file():
        raise FileNotFoundError(f"llama-quantize binary missing at {quantize_bin}")
    return quantize_bin


def convert_and_quantize_to_gguf(
    hf_dir: Path,
    *,
    llama_dir: Path,
    out_gguf_path: Path,
    quant_type: str = "Q5_K_M",
    model_name: str | None = None,
    quantize_bin: Path | None = None,
    python_exe: str | None = None,
    keep_f16: bool = False,
) -> dict[str, Any]:
    """Convert HF checkpoint to F16 GGUF, quantize to quant_type, and verify header."""
    hf_dir = hf_dir.resolve()
    llama_dir = llama_dir.resolve()
    out_gguf_path = out_gguf_path.resolve()
    out_gguf_path.parent.mkdir(parents=True, exist_ok=True)

    f16_path = out_gguf_path.with_name(f"{out_gguf_path.stem}.tmp-f16.gguf")
    converter_script = Path(__file__).resolve().parent / "convert_zenz_to_gguf.py"
    py = python_exe or sys.executable
    resolved_name = model_name or out_gguf_path.stem

    _run_cmd(
        [
            py,
            str(converter_script),
            "--llama-dir",
            str(llama_dir),
            "--hf-dir",
            str(hf_dir),
            "--outfile",
            str(f16_path),
            "--outtype",
            "f16",
            "--model-name",
            resolved_name,
        ]
    )

    if quant_type.upper() == "F16":
        shutil.move(str(f16_path), str(out_gguf_path))
    else:
        qbin = quantize_bin or (llama_dir / "build-quantize" / "bin" / "llama-quantize")
        if not qbin.is_file():
            raise FileNotFoundError(f"llama-quantize not found at {qbin}")
        _run_cmd([str(qbin), str(f16_path), str(out_gguf_path), quant_type])
        if not keep_f16 and f16_path.exists():
            f16_path.unlink()

    return verify_exported_gguf(out_gguf_path, expected_quant_type=quant_type)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--base", choices=("A", "B"), required=True)
    ap.add_argument("--train", type=Path, required=True)
    ap.add_argument("--check", type=Path, required=True)
    ap.add_argument("--work-dir", type=Path, required=True)
    ap.add_argument("--checkpoint-dir", type=Path, required=True)
    ap.add_argument("--llama-dir", type=Path, required=True)
    ap.add_argument("--out-gguf", type=Path, required=True)
    ap.add_argument("--local-gguf", type=Path, default=None)
    ap.add_argument("--seed", type=int, default=42)
    ap.add_argument("--placeholder-ratio", type=float, default=0.05)
    ap.add_argument("--learning-rate", type=float, default=2e-5)
    ap.add_argument("--dropout", type=float, default=0.0)
    ap.add_argument("--epochs", type=float, default=2.0)
    ap.add_argument("--max-steps", type=int, default=-1)
    ap.add_argument("--save-steps", type=int, default=200)
    ap.add_argument("--batch-size", type=int, default=16)
    ap.add_argument("--grad-accum", type=int, default=2)
    ap.add_argument(
        "--use-v31-tokenizer-if-gguf-differs",
        action="store_true",
        help="For Base B, allow falling back to zenz-v3.1-small tokenizer after verifying 1:1 vocab ID parity",
    )
    ap.add_argument("--quant-type", default="Q5_K_M")
    ap.add_argument("--build-jobs", type=int, default=2)
    ap.add_argument("--nice", type=int, default=0)
    args = ap.parse_args(argv)

    cfg = FineTuneConfig(
        base=args.base,
        seed=args.seed,
        protected_placeholder_ratio=args.placeholder_ratio,
        learning_rate=args.learning_rate,
        dropout=args.dropout,
        num_train_epochs=args.epochs,
        max_steps=args.max_steps,
        save_steps=args.save_steps,
        per_device_train_batch_size=args.batch_size,
        per_device_eval_batch_size=args.batch_size,
        gradient_accumulation_steps=args.grad_accum,
        use_v31_tokenizer_if_gguf_differs=args.use_v31_tokenizer_if_gguf_differs,
        quant_type=args.quant_type,
        output_gguf_name=args.out_gguf.name,
    )

    try:
        summary = run_finetune(
            cfg,
            train_jsonl=args.train,
            check_jsonl=args.check,
            work_dir=args.work_dir,
            checkpoint_dir=args.checkpoint_dir,
            local_gguf_path=args.local_gguf,
        )
    except (
        BaseBGgufLoadError,
        BaseBTokenizerMismatchError,
        BaseBTokenizerVocabMismatchError,
        RunFingerprintMismatchError,
    ) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 4

    qbin = setup_llama_cpp(
        args.llama_dir,
        jobs=args.build_jobs,
        nice_level=args.nice,
    )
    gguf_info = convert_and_quantize_to_gguf(
        Path(summary.final_hf_dir),
        llama_dir=args.llama_dir,
        out_gguf_path=args.out_gguf,
        quant_type=cfg.quant_type,
        model_name=cfg.resolved_model_name,
        quantize_bin=qbin,
    )
    print(
        json.dumps(
            {
                "base": summary.base,
                "train_loss": summary.train_loss,
                "eval_loss": summary.eval_loss,
                "resumed_from_checkpoint": summary.resumed_from_checkpoint,
                "tokenizer_source": summary.tokenizer_source,
                "tokenizer_check": summary.tokenizer_check_summary,
                "sanity_check": summary.sanity_check,
                "gguf": gguf_info,
            },
            indent=2,
            ensure_ascii=False,
        )
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
