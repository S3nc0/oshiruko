#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Unit tests for C3 Colab fine-tuning helpers and notebook integrity.

Runs using only the Python standard library (no PyTorch or Transformers needed).
"""

from __future__ import annotations

import ast
import importlib.util
import json
import os
from pathlib import Path
import re
import struct
import tempfile
import unittest

from tools.ai.colab.config import (
    BASE_A_SPEC,
    BASE_B_SPEC,
    FineTuneConfig,
    GGUF_FILE_TYPES,
    LLAMA_CPP_COMMIT,
    LLAMA_VOCAB_PATCH_REL_PATH,
    LLAMA_VOCAB_PATCH_SHA256,
    PROTECTED_PLACEHOLDER,
    ZENZ_PRETOKENIZER_NAME,
    get_model_spec,
)
from tools.ai.colab.data import (
    apply_protected_placeholder_mix,
    encode_pairs_for_causal_lm,
    encode_training_example,
    load_jsonl_pairs,
)
from tools.ai.colab.pipeline import (
    BaseBTokenizerMismatchError,
    BaseBTokenizerVocabMismatchError,
    RUN_FINGERPRINT_FILENAME,
    RunFingerprintMismatchError,
    check_and_write_run_fingerprint,
    compute_run_fingerprint,
    enable_offline_mode,
    find_latest_checkpoint,
    is_valid_checkpoint,
    pad_causal_lm_batch,
    resolve_base_b_tokenizer,
)
from tools.ai.colab.verify import (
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
    ZENZ_CONTEXT_BEGIN,
    ZENZ_END_TOKEN,
    ZENZ_END_TOKEN_ID,
    ZENZ_OUTPUT_BEGIN,
    ZENZ_READING_BEGIN,
    ZENZ_RIGHT_CONTEXT_BEGIN,
)

REPO_ROOT = Path(__file__).resolve().parents[3]
NOTEBOOK_PATH = REPO_ROOT / "tools/ai/colab/finetune_zenz.ipynb"
RUNTIME_README = REPO_ROOT / "src/mac/installer/zenz_runtime/README.md"


class _ByteTokenizer:
    """Deterministic byte-level fake tokenizer with Zenz special token IDs 0..3."""

    def __init__(
        self,
        *,
        eos_id: int = 3,
        vocab_size: int = 6000,
        shift_ascii_a: bool = False,
        override_token: tuple[int, str] | None = None,
    ) -> None:
        self.eos_id = eos_id
        self.shift_ascii_a = shift_ascii_a
        self._tokens = ["[UNK]", "[PAD]", "<s>", "</s>"]
        for b in range(256):
            self._tokens.append(f"<byte_{b:02x}>")
        while len(self._tokens) < vocab_size:
            self._tokens.append(f"<extra_{len(self._tokens)}>")
        if override_token is not None:
            idx, tok = override_token
            self._tokens[idx] = tok
        self._vocab = {tok: i for i, tok in enumerate(self._tokens)}

    @property
    def token_list(self) -> list[str]:
        return list(self._tokens)

    def get_vocab(self) -> dict[str, int]:
        return dict(self._vocab)

    def encode(self, text: str, add_special_tokens: bool = False) -> list[int]:
        if text == ZENZ_END_TOKEN:
            return [self.eos_id]
        ids: list[int] = []
        pos = 0
        while pos < len(text):
            if text.startswith(ZENZ_END_TOKEN, pos):
                ids.append(self.eos_id)
                pos += len(ZENZ_END_TOKEN)
                continue
            ch = text[pos]
            for b in ch.encode("utf-8"):
                if self.shift_ascii_a and b == ord("a"):
                    ids.append(4 + ord("b"))
                else:
                    ids.append(4 + b)
            pos += 1
        return ids


def _write_minimal_gguf(
    path: Path,
    *,
    tokens: list[str],
    eos_token_id: int = 3,
    pre: str = ZENZ_PRETOKENIZER_NAME,
    file_type: int = GGUF_FILE_TYPES["Q5_K_M"],
    add_bos_token: bool = False,
) -> None:
    """Write a minimal valid GGUF v3 header with KV metadata (0 tensors)."""
    kvs: list[tuple[str, int, object]] = [
        ("general.architecture", 8, "gpt2"),
        ("gpt2.block_count", 4, 12),
        ("gpt2.embedding_length", 4, 768),
        ("gpt2.attention.head_count", 4, 12),
        ("general.file_type", 4, file_type),
        ("tokenizer.ggml.model", 8, "gpt2"),
        ("tokenizer.ggml.pre", 8, pre),
        ("tokenizer.ggml.tokens", 9, (8, tokens)),
        ("tokenizer.ggml.bos_token_id", 4, 2),
        ("tokenizer.ggml.eos_token_id", 4, eos_token_id),
        ("tokenizer.ggml.add_bos_token", 7, add_bos_token),
    ]

    def pack_str(s: str) -> bytes:
        b = s.encode("utf-8")
        return struct.pack("<Q", len(b)) + b

    out = bytearray()
    out.extend(b"GGUF")
    out.extend(struct.pack("<IQQ", 3, 149, len(kvs)))
    for key, vtype, val in kvs:
        out.extend(pack_str(key))
        out.extend(struct.pack("<I", vtype))
        if vtype == 4:
            out.extend(struct.pack("<I", int(val)))  # type: ignore[arg-type]
        elif vtype == 7:
            out.extend(struct.pack("<?", bool(val)))
        elif vtype == 8:
            out.extend(pack_str(str(val)))
        elif vtype == 9:
            elem_type, items = val  # type: ignore[misc]
            out.extend(struct.pack("<IQ", elem_type, len(items)))
            for item in items:
                out.extend(pack_str(str(item)))
    path.write_bytes(bytes(out))


class ConfigAndPinsTest(unittest.TestCase):
    """Cross-check pinned hashes/commits against tracked runtime docs and patch."""

    def test_pins_match_runtime_readme_and_patch(self) -> None:
        readme = RUNTIME_README.read_text(encoding="utf-8")
        self.assertIn(LLAMA_CPP_COMMIT, readme)
        self.assertIn(LLAMA_VOCAB_PATCH_SHA256, readme)
        self.assertIn(BASE_B_SPEC.revision, readme)
        self.assertIn(
            BASE_B_SPEC.files_sha256[BASE_B_SPEC.gguf_filename], readme
        )
        patch_path = REPO_ROOT / LLAMA_VOCAB_PATCH_REL_PATH
        self.assertEqual(sha256_file(patch_path), LLAMA_VOCAB_PATCH_SHA256)
        hex64 = re.compile(r"^[0-9a-f]{64}$")
        self.assertRegex(LLAMA_VOCAB_PATCH_SHA256, hex64)
        for spec in (BASE_A_SPEC, BASE_B_SPEC):
            for fname, digest in spec.files_sha256.items():
                self.assertRegex(
                    digest, hex64, f"Invalid SHA-256 length/format for {spec.repo_id}/{fname}"
                )

    def test_config_validation_and_defaults(self) -> None:
        cfg_a = FineTuneConfig(base="A")
        cfg_a.validate()
        self.assertFalse(cfg_a.use_v31_tokenizer_if_gguf_differs)
        self.assertEqual(cfg_a.protected_placeholder_ratio, 0.05)
        self.assertEqual(cfg_a.dropout, 0.0)
        self.assertEqual(cfg_a.resolved_model_name, "oshiruko-zenz-v3.1-small-ft-A")
        self.assertEqual(cfg_a.resolved_gguf_filename, "zenz-v3.1-small-ft-A-Q5_K_M.gguf")

        cfg_b = FineTuneConfig(base="B")
        cfg_b.validate()
        self.assertEqual(cfg_b.resolved_model_name, "oshiruko-zenz-v3.2-small-ft-B")
        self.assertEqual(cfg_b.resolved_gguf_filename, "zenz-v3.2-small-ft-B-Q5_K_M.gguf")

        self.assertEqual(get_model_spec("A"), BASE_A_SPEC)
        self.assertEqual(get_model_spec("B"), BASE_B_SPEC)

        with self.assertRaises(ValueError):
            FineTuneConfig(base="C").validate()  # type: ignore[arg-type]
        with self.assertRaises(ValueError):
            FineTuneConfig(protected_placeholder_ratio=1.5).validate()
        with self.assertRaises(ValueError):
            FineTuneConfig(learning_rate=0.0).validate()
        with self.assertRaises(ValueError):
            FineTuneConfig(dropout=-0.1).validate()
        with self.assertRaises(ValueError):
            FineTuneConfig(dropout=1.0).validate()
        with self.assertRaises(ValueError):
            FineTuneConfig(quant_type="UNKNOWN").validate()

    def _make_valid_ckpt(self, parent: Path, name: str, step: int) -> Path:
        ckpt = parent / name
        ckpt.mkdir(parents=True, exist_ok=True)
        (ckpt / "trainer_state.json").write_text(
            json.dumps({"global_step": step}), encoding="utf-8"
        )
        (ckpt / "model.safetensors").write_bytes(b"weights")
        (ckpt / "optimizer.pt").write_bytes(b"optim")
        return ckpt

    def test_find_latest_checkpoint_validates_and_falls_back(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            self.assertIsNone(find_latest_checkpoint(root / "missing"))
            ckpt_root = root / "ckpts"
            ckpt_root.mkdir()
            self.assertIsNone(find_latest_checkpoint(ckpt_root))

            # Valid checkpoints: numeric sort picks checkpoint-100 over checkpoint-20.
            self._make_valid_ckpt(ckpt_root, "checkpoint-5", 5)
            self._make_valid_ckpt(ckpt_root, "checkpoint-20", 20)
            self._make_valid_ckpt(ckpt_root, "checkpoint-100", 100)
            # Non-matching dirs/files and missing-state dirs are ignored.
            (ckpt_root / "checkpoint-latest").mkdir()
            (ckpt_root / "checkpoint-500").write_text("not a dir", encoding="utf-8")
            (ckpt_root / "checkpoint-999").mkdir()
            self.assertEqual(find_latest_checkpoint(ckpt_root), ckpt_root / "checkpoint-100")

            # Half-saved checkpoint-200 with truncated trainer_state.json falls back to 100.
            bad_json = self._make_valid_ckpt(ckpt_root, "checkpoint-200", 200)
            (bad_json / "trainer_state.json").write_text('{"global_step": ', encoding="utf-8")
            self.assertFalse(is_valid_checkpoint(bad_json)[0])
            self.assertEqual(find_latest_checkpoint(ckpt_root), ckpt_root / "checkpoint-100")

            # Half-saved checkpoint-210 with empty model.safetensors falls back to 100.
            empty_weights = self._make_valid_ckpt(ckpt_root, "checkpoint-210", 210)
            (empty_weights / "model.safetensors").write_bytes(b"")
            self.assertFalse(is_valid_checkpoint(empty_weights)[0])
            self.assertEqual(find_latest_checkpoint(ckpt_root), ckpt_root / "checkpoint-100")

            # Half-saved checkpoint-220 with missing optimizer.pt falls back to 100.
            no_opt = self._make_valid_ckpt(ckpt_root, "checkpoint-220", 220)
            (no_opt / "optimizer.pt").unlink()
            self.assertFalse(is_valid_checkpoint(no_opt)[0])
            self.assertEqual(find_latest_checkpoint(ckpt_root), ckpt_root / "checkpoint-100")

            # If ALL checkpoints are incomplete/corrupt, returns None cleanly (starts fresh).
            only_bad = root / "only_bad"
            only_bad.mkdir()
            broken = self._make_valid_ckpt(only_bad, "checkpoint-10", 10)
            (broken / "trainer_state.json").write_text("corrupt", encoding="utf-8")
            self.assertIsNone(find_latest_checkpoint(only_bad))

    def test_run_fingerprint_blocks_mismatched_data_or_settings(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            train_a = root / "train_a.jsonl"
            train_b = root / "train_b.jsonl"
            check_a = root / "check_a.jsonl"
            secret_text = "秘密の訓練テキストです。"
            train_a.write_text(
                json.dumps({"context": "", "input": "ヒミツ", "output": secret_text}, ensure_ascii=False)
                + "\n",
                encoding="utf-8",
            )
            train_b.write_text(
                json.dumps({"context": "", "input": "ベツ", "output": "別の文章です。"}, ensure_ascii=False)
                + "\n",
                encoding="utf-8",
            )
            check_a.write_text(
                json.dumps({"context": "", "input": "テスト", "output": "テストです。"}, ensure_ascii=False)
                + "\n",
                encoding="utf-8",
            )

            ckpt_dir = root / "checkpoints-base-A"
            cfg_smoke = FineTuneConfig(base="A", max_steps=30)
            fp_smoke = compute_run_fingerprint(
                cfg_smoke, train_jsonl=train_a, check_jsonl=check_a
            )
            check_and_write_run_fingerprint(ckpt_dir, fp_smoke)

            # Fingerprint file exists and contains only hashes/config, never training text.
            fp_raw = (ckpt_dir / RUN_FINGERPRINT_FILENAME).read_text(encoding="utf-8")
            self.assertNotIn(secret_text, fp_raw)
            self.assertIn(fp_smoke["fingerprint_sha256"], fp_raw)

            # Exact same data + settings passes cleanly (allows resume).
            check_and_write_run_fingerprint(ckpt_dir, fp_smoke)

            # Once a checkpoint exists, other data or settings are refused.
            self._make_valid_ckpt(ckpt_dir, "checkpoint-4", 4)

            # Switching from smoke test (max_steps=30) to full run (max_steps=-1) stops loudly.
            cfg_full = FineTuneConfig(base="A", max_steps=-1)
            fp_full = compute_run_fingerprint(
                cfg_full, train_jsonl=train_a, check_jsonl=check_a
            )
            with self.assertRaises(RunFingerprintMismatchError) as ctx_cfg:
                check_and_write_run_fingerprint(ckpt_dir, fp_full)
            self.assertIn("max_steps", str(ctx_cfg.exception))
            self.assertIn(str(ckpt_dir), str(ctx_cfg.exception))

            # Switching train.jsonl stops loudly without echoing text.
            fp_new_data = compute_run_fingerprint(
                cfg_smoke, train_jsonl=train_b, check_jsonl=check_a
            )
            with self.assertRaises(RunFingerprintMismatchError) as ctx_data:
                check_and_write_run_fingerprint(ckpt_dir, fp_new_data)
            self.assertIn("train.jsonl hash changed", str(ctx_data.exception))
            self.assertNotIn(secret_text, str(ctx_data.exception))

            # Existing checkpoint-* dir without a fingerprint file also stops loudly.
            legacy_dir = root / "legacy_ckpts"
            self._make_valid_ckpt(legacy_dir, "checkpoint-4", 4)
            with self.assertRaises(RunFingerprintMismatchError):
                check_and_write_run_fingerprint(legacy_dir, fp_smoke)

    def test_run_fingerprint_is_replaced_when_no_checkpoint_exists(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            train = root / "train.jsonl"
            check = root / "check.jsonl"
            for path, text in ((train, "練習です。"), (check, "確認です。")):
                path.write_text(
                    json.dumps({"context": "", "input": "レンシュウ", "output": text}, ensure_ascii=False)
                    + "\n",
                    encoding="utf-8",
                )
            ckpt_dir = root / "checkpoints-base-A"
            first = compute_run_fingerprint(
                FineTuneConfig(base="A", per_device_train_batch_size=16), train_jsonl=train, check_jsonl=check
            )
            check_and_write_run_fingerprint(ckpt_dir, first)
            # The run stopped before its first checkpoint; a smaller batch is allowed.
            smaller = compute_run_fingerprint(
                FineTuneConfig(base="A", per_device_train_batch_size=8), train_jsonl=train, check_jsonl=check
            )
            check_and_write_run_fingerprint(ckpt_dir, smaller)
            stored = json.loads((ckpt_dir / RUN_FINGERPRINT_FILENAME).read_text(encoding="utf-8"))
            self.assertEqual(stored["fingerprint_sha256"], smaller["fingerprint_sha256"])

    def test_run_fingerprint_ignores_export_only_settings(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            train = root / "train.jsonl"
            check = root / "check.jsonl"
            for path in (train, check):
                path.write_text('{"context": "", "input": "ア", "output": "あ"}\n', encoding="utf-8")
            a = compute_run_fingerprint(
                FineTuneConfig(base="A", quant_type="Q5_K_M"), train_jsonl=train, check_jsonl=check
            )
            b = compute_run_fingerprint(
                FineTuneConfig(base="A", quant_type="Q8_0"), train_jsonl=train, check_jsonl=check
            )
            self.assertEqual(a["fingerprint_sha256"], b["fingerprint_sha256"])

    @unittest.skipUnless(
        importlib.util.find_spec("huggingface_hub") is not None
        and importlib.util.find_spec("transformers") is not None,
        "huggingface_hub/transformers not installed",
    )
    def test_enable_offline_mode_enforces_local_only(self) -> None:
        import huggingface_hub
        import huggingface_hub.constants as hf_constants
        from huggingface_hub.errors import LocalEntryNotFoundError, OfflineModeIsEnabled
        import transformers.utils.hub as tf_hub

        prev_hf_env = os.environ.get("HF_HUB_OFFLINE")
        prev_tf_env = os.environ.get("TRANSFORMERS_OFFLINE")
        prev_hf_const = hf_constants.HF_HUB_OFFLINE
        prev_tf_const = getattr(tf_hub, "_is_offline_mode", None)
        try:
            os.environ.pop("HF_HUB_OFFLINE", None)
            os.environ.pop("TRANSFORMERS_OFFLINE", None)
            hf_constants.HF_HUB_OFFLINE = False
            if prev_tf_const is not None:
                tf_hub._is_offline_mode = False
            self.assertFalse(huggingface_hub.is_offline_mode())
            self.assertFalse(tf_hub.is_offline_mode())

            enable_offline_mode()
            self.assertEqual(os.environ.get("HF_HUB_OFFLINE"), "1")
            self.assertEqual(os.environ.get("TRANSFORMERS_OFFLINE"), "1")
            self.assertTrue(huggingface_hub.is_offline_mode())
            self.assertTrue(tf_hub.is_offline_mode())

            with tempfile.TemporaryDirectory() as td:
                with self.assertRaises((LocalEntryNotFoundError, OfflineModeIsEnabled)):
                    huggingface_hub.hf_hub_download(
                        repo_id="nonexistent-org-oshiruko/offline-probe",
                        filename="config.json",
                        local_files_only=False,
                        cache_dir=td,
                    )
        finally:
            if prev_hf_env is None:
                os.environ.pop("HF_HUB_OFFLINE", None)
            else:
                os.environ["HF_HUB_OFFLINE"] = prev_hf_env
            if prev_tf_env is None:
                os.environ.pop("TRANSFORMERS_OFFLINE", None)
            else:
                os.environ["TRANSFORMERS_OFFLINE"] = prev_tf_env
            hf_constants.HF_HUB_OFFLINE = prev_hf_const
            if prev_tf_const is not None:
                tf_hub._is_offline_mode = prev_tf_const


class DataAndPlaceholderMixTest(unittest.TestCase):
    """Test JSONL loading, half-width reading normalization, placeholder mix, and loss masking."""

    def test_load_jsonl_normalizes_readings_and_rejects_bad_rows(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "train.jsonl"
            p.write_text(
                json.dumps(
                    {
                        "context": "前の文です。",
                        "right_context": "次の文",
                        "input": "きょうは（テスト）！？",
                        "output": "今日は（テスト）！？",
                    },
                    ensure_ascii=False,
                )
                + "\n",
                encoding="utf-8",
            )
            rows = load_jsonl_pairs(p)
            self.assertEqual(len(rows), 1)
            # Full-width symbols in reading become half-width; hiragana becomes katakana.
            self.assertEqual(rows[0]["input"], "キョウハ(テスト)!?")
            # Output stays as written.
            self.assertEqual(rows[0]["output"], "今日は（テスト）！？")
            self.assertEqual(rows[0]["right_context"], "次の文")

            bad = Path(td) / "bad.jsonl"
            bad.write_text(
                json.dumps({"input": "テスト", "output": "テスト</s>"}, ensure_ascii=False) + "\n",
                encoding="utf-8",
            )
            with self.assertRaises(ValueError):
                load_jsonl_pairs(bad)

    def test_placeholder_mix_default_5_percent_and_configurable_ratios(self) -> None:
        base_rows = []
        for i in range(200):
            if i % 20 == 0:
                # Tier 1: Latin word in both input and output
                base_rows.append(
                    {
                        "context": "",
                        "input": f"GitHubノブランチ{i}ヲカクニンシマシタ。",
                        "output": f"GitHubのブランチ{i}を確認しました。",
                    }
                )
            elif i % 10 == 0:
                # Tier 2: shared katakana loanword
                base_rows.append(
                    {
                        "context": "",
                        "input": f"サーバーノセッテイ{i}ヲミ直シマシタ。",
                        "output": f"サーバーの設定{i}を見直しました。",
                    }
                )
            else:
                # Tier 3: pure Japanese (no shared Latin/katakana run)
                base_rows.append(
                    {
                        "context": "",
                        "input": f"キョウハヨイテンキデス{i}。",
                        "output": f"今日は良い天気です{i}。",
                    }
                )

        # Default 5%: exactly 10/200 rows.
        mixed_5, stats_5 = apply_protected_placeholder_mix(base_rows, ratio=0.05, seed=42)
        self.assertEqual(stats_5.actual_rows, 10)
        self.assertAlmostEqual(stats_5.actual_ratio, 0.05, places=6)
        self.assertEqual(stats_5.tier1_latin, 10)
        # Deterministic with same seed.
        mixed_5_again, _ = apply_protected_placeholder_mix(base_rows, ratio=0.05, seed=42)
        self.assertEqual(mixed_5, mixed_5_again)
        # Every placeholder row carries __MOZC_ZENZ_PROTECTED_0__ in BOTH input and output.
        ph_rows = [
            r
            for r in mixed_5
            if PROTECTED_PLACEHOLDER in r["input"] or PROTECTED_PLACEHOLDER in r["output"]
        ]
        self.assertEqual(len(ph_rows), 10)
        for r in ph_rows:
            self.assertIn(PROTECTED_PLACEHOLDER, r["input"])
            self.assertIn(PROTECTED_PLACEHOLDER, r["output"])

        # Higher share (25% = 50 rows) exercises all three tiers cleanly.
        mixed_25, stats_25 = apply_protected_placeholder_mix(base_rows, ratio=0.25, seed=42)
        self.assertEqual(stats_25.actual_rows, 50)
        self.assertGreater(stats_25.tier1_latin, 0)
        self.assertGreater(stats_25.tier2_katakana, 0)
        self.assertGreater(stats_25.tier3_carrier, 0)
        for r in mixed_25:
            in_has = PROTECTED_PLACEHOLDER in r["input"]
            out_has = PROTECTED_PLACEHOLDER in r["output"]
            self.assertEqual(in_has, out_has)

        # 0% leaves rows untouched.
        mixed_0, stats_0 = apply_protected_placeholder_mix(base_rows, ratio=0.0, seed=42)
        self.assertEqual(stats_0.actual_rows, 0)
        self.assertEqual(mixed_0, base_rows)

    def test_output_only_loss_masking_and_end_token_id_3(self) -> None:
        tok = _ByteTokenizer(eos_id=ZENZ_END_TOKEN_ID)
        pair = {
            "context": "昨日は",
            "right_context": "です",
            "input": "きょうは（あめ）!",
            "output": "今日は（雨）！",
        }
        ex = encode_training_example(pair, tok, max_seq_len=256)
        assert ex is not None
        expected_prompt = (
            f"{ZENZ_CONTEXT_BEGIN}昨日は"
            f"{ZENZ_RIGHT_CONTEXT_BEGIN}です"
            f"{ZENZ_READING_BEGIN}キョウハ(アメ)!"
            f"{ZENZ_OUTPUT_BEGIN}"
        )
        prompt_ids = tok.encode(expected_prompt, add_special_tokens=False)
        target_ids = tok.encode("今日は（雨）！", add_special_tokens=False)

        self.assertEqual(ex["input_ids"], prompt_ids + target_ids + [3])
        self.assertEqual(ex["labels"][: len(prompt_ids)], [-100] * len(prompt_ids))
        self.assertEqual(ex["labels"][len(prompt_ids) :], target_ids + [3])
        self.assertEqual(ex["labels"][-1], 3)
        self.assertEqual(ex["input_ids"][-1], 3)

        # Over-length sequences are dropped rather than truncating off </s>.
        enc = encode_pairs_for_causal_lm([pair], tok, max_seq_len=len(ex["input_ids"]) - 1)
        self.assertEqual(enc.kept, 0)
        self.assertEqual(enc.dropped_over_length, 1)

        # Collator pads input_ids with 1, attention_mask with 0, labels with -100.
        short = encode_training_example({"context": "", "input": "ア", "output": "亜"}, tok)
        assert short is not None
        batch = pad_causal_lm_batch([ex, short], pad_token_id=1)
        max_len = len(ex["input_ids"])
        pad_n = max_len - len(short["input_ids"])
        self.assertGreater(pad_n, 0)
        self.assertEqual(batch["input_ids"][1][-pad_n:], [1] * pad_n)
        self.assertEqual(batch["attention_mask"][1][-pad_n:], [0] * pad_n)
        self.assertEqual(batch["labels"][1][-pad_n:], [-100] * pad_n)


class VerificationAndBaseBPolicyTest(unittest.TestCase):
    """Test end-token check, 1,000-sentence parity, vocab ID parity, and GGUF inspection."""

    def test_verify_end_token_requires_id_3(self) -> None:
        verify_end_token(_ByteTokenizer(eos_id=3))
        with self.assertRaises(RuntimeError):
            verify_end_token(_ByteTokenizer(eos_id=2))

    def test_verify_file_sha256(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            f = Path(td) / "sample.bin"
            f.write_bytes(b"oshiruko")
            digest = sha256_file(f)
            self.assertEqual(verify_file_sha256(f, digest), digest)
            with self.assertRaises(ValueError):
                verify_file_sha256(f, "0" * 64)

    def test_1000_sentence_check_and_privacy_in_mismatch_message(self) -> None:
        sentences = build_tokenizer_check_sentences((), target_count=1000, seed=42)
        self.assertEqual(len(sentences), 1000)
        self.assertEqual(len(set(sentences)), 1000)
        self.assertEqual(
            sentences, build_tokenizer_check_sentences((), target_count=1000, seed=42)
        )

        ref = _ByteTokenizer(eos_id=3, shift_ascii_a=False)
        same = _ByteTokenizer(eos_id=3, shift_ascii_a=False)
        res_ok = compare_tokenizers(same, ref, sentences)
        self.assertTrue(res_ok.exact_match)
        self.assertEqual(res_ok.matches, 1000)

        # Private user sentence marked safe_to_display=False must never appear in summary.
        diff = _ByteTokenizer(eos_id=3, shift_ascii_a=True)
        private_secret = "SECRET_PRIVATE_alpha_text"
        res_diff = compare_tokenizers(
            diff,
            ref,
            [private_secret] + sentences[:999],
            safe_to_display=[False] + [True] * 999,
        )
        self.assertFalse(res_diff.exact_match)
        self.assertGreater(res_diff.mismatches, 0)
        self.assertNotIn(private_secret, res_diff.summary)
        self.assertIn("Made-up examples that differed", res_diff.summary)

    def test_base_b_tokenizer_policy_stops_by_default_and_checks_vocab_on_opt_in(self) -> None:
        sentences = build_tokenizer_check_sentences((), target_count=1000, seed=42)
        safe = [True] * len(sentences)
        v31_tok = _ByteTokenizer(eos_id=3, shift_ascii_a=False)
        bad_gguf_tok = _ByteTokenizer(eos_id=3, shift_ascii_a=True)

        with tempfile.TemporaryDirectory() as td:
            good_gguf = Path(td) / "good.gguf"
            _write_minimal_gguf(good_gguf, tokens=v31_tok.token_list, eos_token_id=3)

            # 1. Default False -> stops loudly naming USE_V31_TOKENIZER_IF_GGUF_DIFFERS = True.
            with self.assertRaises(BaseBTokenizerMismatchError) as ctx:
                resolve_base_b_tokenizer(
                    gguf_path=good_gguf,
                    v31_tokenizer=v31_tok,
                    gguf_tokenizer=bad_gguf_tok,
                    gguf_tokenizer_error=None,
                    check_sentences=sentences,
                    safe_to_display=safe,
                    use_v31_tokenizer_if_gguf_differs=False,
                )
            msg = str(ctx.exception)
            self.assertIn("USE_V31_TOKENIZER_IF_GGUF_DIFFERS = True", msg)
            self.assertIn("/1000 sentences differed", msg)
            self.assertIn("Made-up examples that differed", msg)

            # 2. Opt-in True with matching 1:1 vocab IDs -> succeeds and records source.
            tok, source, check_res, parity = resolve_base_b_tokenizer(
                gguf_path=good_gguf,
                v31_tokenizer=v31_tok,
                gguf_tokenizer=bad_gguf_tok,
                gguf_tokenizer_error=None,
                check_sentences=sentences,
                safe_to_display=safe,
                use_v31_tokenizer_if_gguf_differs=True,
            )
            self.assertIs(tok, v31_tok)
            self.assertIn("v3.1-small fallback", source)
            assert check_res is not None and not check_res.exact_match
            assert parity is not None and parity.exact_id_match

            # 3. Opt-in True with mismatched vocab token ID -> MUST REFUSE loudly.
            mismatched_tokens = list(v31_tok.token_list)
            mismatched_tokens[100], mismatched_tokens[101] = (
                mismatched_tokens[101],
                mismatched_tokens[100],
            )
            bad_vocab_gguf = Path(td) / "bad_vocab.gguf"
            _write_minimal_gguf(bad_vocab_gguf, tokens=mismatched_tokens, eos_token_id=3)
            with self.assertRaises(BaseBTokenizerVocabMismatchError):
                resolve_base_b_tokenizer(
                    gguf_path=bad_vocab_gguf,
                    v31_tokenizer=v31_tok,
                    gguf_tokenizer=bad_gguf_tok,
                    gguf_tokenizer_error=None,
                    check_sentences=sentences,
                    safe_to_display=safe,
                    use_v31_tokenizer_if_gguf_differs=True,
                )

            # 4. Exact-match GGUF tokenizer -> uses GGUF tokenizer directly.
            tok_ok, source_ok, check_ok, parity_ok = resolve_base_b_tokenizer(
                gguf_path=good_gguf,
                v31_tokenizer=v31_tok,
                gguf_tokenizer=_ByteTokenizer(eos_id=3, shift_ascii_a=False),
                gguf_tokenizer_error=None,
                check_sentences=sentences,
                safe_to_display=safe,
                use_v31_tokenizer_if_gguf_differs=False,
            )
            self.assertIn("GGUF rebuilt", source_ok)
            assert check_ok is not None and check_ok.exact_match
            self.assertIsNone(parity_ok)

    def test_vocab_id_parity_catches_size_and_eos_mismatch(self) -> None:
        v31_tok = _ByteTokenizer(eos_id=3)
        parity_ok = verify_vocab_id_parity(
            v31_tok.token_list, v31_tok.get_vocab(), reference_tokenizer=v31_tok
        )
        self.assertTrue(parity_ok.exact_id_match)
        self.assertTrue(parity_ok.end_token_matches)
        self.assertTrue(parity_ok.marker_ids_match)

        parity_size = verify_vocab_id_parity(
            v31_tok.token_list[:-1], v31_tok.get_vocab(), reference_tokenizer=v31_tok
        )
        self.assertFalse(parity_size.exact_id_match)
        self.assertIn("vocab size mismatch", parity_size.first_diff or "")

        bad_eos_tok = _ByteTokenizer(eos_id=2)
        parity_eos = verify_vocab_id_parity(
            bad_eos_tok.token_list,
            bad_eos_tok.get_vocab(),
            reference_tokenizer=bad_eos_tok,
        )
        self.assertFalse(parity_eos.exact_id_match)
        self.assertFalse(parity_eos.end_token_matches)

    def test_gguf_metadata_reader_and_verifier(self) -> None:
        v31_tok = _ByteTokenizer(eos_id=3)
        with tempfile.TemporaryDirectory() as td:
            good = Path(td) / "model.gguf"
            _write_minimal_gguf(good, tokens=v31_tok.token_list, eos_token_id=3)
            meta = read_gguf_metadata(good)
            self.assertEqual(meta["general.architecture"], "gpt2")
            summary = verify_exported_gguf(good, expected_quant_type="Q5_K_M")
            self.assertEqual(summary["vocab_size"], 6000)
            self.assertEqual(summary["eos_token_id"], 3)

            bad_eos = Path(td) / "bad_eos.gguf"
            _write_minimal_gguf(bad_eos, tokens=v31_tok.token_list, eos_token_id=2)
            with self.assertRaises(ValueError):
                verify_exported_gguf(bad_eos, expected_quant_type="Q5_K_M")
            # Allowed when explicitly inspecting stock upstream GGUF.
            verify_exported_gguf(
                bad_eos, expected_quant_type="Q5_K_M", require_eos_id_3=False
            )

            # Wrong pre-tokenizer ('gpt-2') must be rejected strictly.
            bad_pre = Path(td) / "bad_pre.gguf"
            _write_minimal_gguf(
                bad_pre, tokens=v31_tok.token_list, eos_token_id=3, pre="gpt-2"
            )
            with self.assertRaises(ValueError):
                verify_exported_gguf(bad_pre, expected_quant_type="Q5_K_M")


class NotebookIntegrityTest(unittest.TestCase):
    """Verify finetune_zenz.ipynb is valid, clean, stripped of outputs, and safe."""

    def test_notebook_structure_syntax_and_privacy(self) -> None:
        self.assertTrue(NOTEBOOK_PATH.is_file(), f"Missing {NOTEBOOK_PATH}")
        raw = NOTEBOOK_PATH.read_text(encoding="utf-8")
        nb = json.loads(raw)
        self.assertEqual(nb.get("nbformat"), 4)
        cells = nb.get("cells", [])
        self.assertGreaterEqual(len(cells), 8)

        all_source = []
        for idx, cell in enumerate(cells):
            src = "".join(cell.get("source", []))
            all_source.append(src)
            if cell.get("cell_type") == "code":
                self.assertEqual(
                    cell.get("outputs"), [], f"Cell {idx} has non-empty outputs"
                )
                self.assertIsNone(
                    cell.get("execution_count"), f"Cell {idx} has execution_count"
                )
                ast.parse(src, filename=f"{NOTEBOOK_PATH.name}#cell-{idx}")

        joined = "\n".join(all_source)
        self.assertIn('BASE = "A"', joined)
        self.assertIn("USE_V31_TOKENIZER_IF_GGUF_DIFFERS = False", joined)
        self.assertIn("PROTECTED_PLACEHOLDER_RATIO = 0.05", joined)
        self.assertIn("FINETUNE_DROPOUT = 0.0", joined)
        self.assertIn("RunFingerprintMismatchError", joined)
        self.assertIn("model_name=cfg.resolved_model_name", joined)
        self.assertIn("summary.resumed_from_checkpoint", joined)
        self.assertIn("train.jsonl", joined)
        self.assertIn("check.jsonl", joined)
        self.assertIn("files.download", joined)
        self.assertIn("Delete `train.jsonl` and `check.jsonl`", joined)
        self.assertIn("Disconnect and delete runtime", joined)
        self.assertIn("/content/train.jsonl", joined)
        # No internal task IDs (such as C3/C4/B4) in public notebook or guide.
        guide_text = (REPO_ROOT / "docs/fine_tune_colab.md").read_text(encoding="utf-8")
        self.assertIsNone(re.search(r"\b[ABCD][1-4][a-z]?\b", joined))
        self.assertIsNone(re.search(r"\b[ABCD][1-4][a-z]?\b", guide_text))
        # No personal paths or secret tokens.
        self.assertNotIn("/Users/", joined)
        self.assertIsNone(re.search(r"\bhf_[A-Za-z0-9]{10,}", joined))
        self.assertIsNone(re.search(r"\bghp_[A-Za-z0-9]{10,}", joined))
        self.assertNotIn("BEGIN PRIVATE KEY", joined)


if __name__ == "__main__":
    unittest.main()
