#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Integrity checks, end-token verification, tokenizer parity, and GGUF inspection.

Uses only the Python standard library so all verification routines can be
unit-tested without installing PyTorch or Transformers.

Usage:
  python3 -m tools.ai.colab.verify --gguf path/to/model.gguf
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import hashlib
from pathlib import Path
import random
import struct
import sys
from typing import Any, Mapping, Protocol, Sequence

from tools.ai.colab.config import (
    GGUF_FILE_TYPES,
    PROTECTED_PLACEHOLDER,
    ZENZ_PRETOKENIZER_NAME,
)
from tools.ai.zenz_prompt import (
    ZENZ_CONTEXT_BEGIN,
    ZENZ_END_TOKEN,
    ZENZ_END_TOKEN_ID,
    ZENZ_OUTPUT_BEGIN,
    ZENZ_PROFILE_BEGIN,
    ZENZ_READING_BEGIN,
    ZENZ_RIGHT_CONTEXT_BEGIN,
    ZENZ_SETTINGS_BEGIN,
    ZENZ_STYLE_BEGIN,
    ZENZ_TOPIC_BEGIN,
    build_prompt,
    build_prompt_from_pair,
    normalize_reading_for_zenz,
)

ZENZ_CONTROL_MARKERS: tuple[str, ...] = (
    ZENZ_READING_BEGIN,
    ZENZ_OUTPUT_BEGIN,
    ZENZ_CONTEXT_BEGIN,
    ZENZ_PROFILE_BEGIN,
    ZENZ_TOPIC_BEGIN,
    ZENZ_STYLE_BEGIN,
    ZENZ_SETTINGS_BEGIN,
    ZENZ_RIGHT_CONTEXT_BEGIN,
)


class TokenizerLike(Protocol):
    """Minimal tokenizer interface used by verification helpers."""

    def encode(self, text: str, add_special_tokens: bool = False) -> list[int]: ...


def sha256_file(path: Path) -> str:
    """Compute lowercase hexadecimal SHA-256 digest of a file."""
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def verify_file_sha256(path: Path, expected_sha256: str, label: str = "") -> str:
    """Verify file SHA-256 against expected_sha256; raise ValueError on mismatch."""
    if not path.is_file():
        raise FileNotFoundError(f"Expected file does not exist: {path}")
    actual = sha256_file(path)
    want = expected_sha256.strip().lower()
    if actual != want:
        name = label or path.name
        raise ValueError(
            f"SHA-256 mismatch for {name} ({path}): "
            f"expected {want}, got {actual}"
        )
    return actual


def verify_end_token(tokenizer: TokenizerLike) -> None:
    """Assert tokenizer.encode('</s>', add_special_tokens=False) == [3].

    Zenz v3/v3.2 models emit token ID 3 ('</s>') at the end of every conversion
    even though upstream config.json lists eos_token_id=2 ('<s>').
    """
    encoded = list(tokenizer.encode(ZENZ_END_TOKEN, add_special_tokens=False))
    if encoded != [ZENZ_END_TOKEN_ID]:
        raise RuntimeError(
            f"End-token check failed: tokenizer.encode({ZENZ_END_TOKEN!r}, "
            f"add_special_tokens=False) returned {encoded!r}, "
            f"expected [{ZENZ_END_TOKEN_ID}]."
        )


# Deterministic building blocks for synthetic Japanese / mixed / Zenz-prompt
# tokenizer check sentences (used to reach 1,000 sentences even on small samples).
_SYNTH_SUBJECTS: tuple[str, ...] = (
    "今日は",
    "明日の朝は",
    "昨日の会議では",
    "来週の予定では",
    "新しい設計では",
    "この手順では",
    "次の検証では",
    "手元の端末では",
    "古い記録では",
    "今の設定では",
    "先ほどの報告では",
    "今回の変更では",
    "通常の入力では",
    "英語モードでは",
    "日本語モードでは",
    "辞書更新の後では",
    "夜間バッチでは",
    "朝の通勤電車では",
    "静かな図書館では",
    "実験室の机では",
)

_SYNTH_TOPICS: tuple[str, ...] = (
    "貴社の提案",
    "汽車の時刻表",
    "情報工学の講義",
    "形態素解析の辞書",
    "変換候補の表示",
    "角の丸みと配色",
    "入力履歴の整理",
    "評価セットの採点",
    "量子化モデルの速度",
    "文脈に応じた変換",
    "漢字と仮名の割合",
    "半角記号の扱い",
    "全角括弧の補正",
    "研究レポートの草稿",
    "読書メモの要約",
    "プログラムの修正",
    "設定画面の切替",
    "音声ではなく文字",
    "季節の挨拶文",
    "計算結果の確認",
    f"{PROTECTED_PLACEHOLDER}の設定",
    f"{PROTECTED_PLACEHOLDER}の動作",
    "Python3のスクリプト",
    "macOSの入力ソース",
    "GitHubのブランチ",
)

_SYNTH_VERBS: tuple[str, ...] = (
    "を確認しました。",
    "を見直しています。",
    "について整理しました！",
    "は問題ありませんか？",
    "を（段階的に）試します。",
    "を: 3回ほど計測しました。",
    "は達成率80％を目指します。",
    "の温度は−5度まで下がります。",
    "の価格は￥1,200でした。",
    "を〜10分以内に終えます。",
    "を丁寧に書き直しました。",
    "の結果を一覧にまとめました。",
    "をもう一度確かめる予定です。",
    "が想定どおりに動きました。",
    "の差分を落ち着いて比べます。",
)


def build_tokenizer_check_sentences(
    pairs: Sequence[Mapping[str, str]] = (),
    *,
    target_count: int = 1000,
    seed: int = 42,
) -> list[str]:
    """Build target_count deterministic sentences for Base B tokenizer parity check.

    Draws from uploaded pairs first (prompts and outputs) and supplements with
    deterministic synthetic Japanese, symbol, Latin, placeholder, and Zenz
    v3/v3.2 prompt strings so even small smoke tests always verify 1,000 strings.
    """
    if target_count < 1:
        raise ValueError(f"target_count must be >= 1, got {target_count}")

    sentences: list[str] = []
    seen: set[str] = set()

    def _add(text: str) -> None:
        if text and text not in seen:
            seen.add(text)
            sentences.append(text)

    # Include real uploaded prompt/output shapes first when available.
    for pair in pairs:
        if len(sentences) >= target_count:
            break
        out = str(pair.get("output", "")).strip()
        if out:
            _add(out)
        if len(sentences) >= target_count:
            break
        inp = str(pair.get("input", "")).strip()
        if inp:
            normalized = normalize_reading_for_zenz(inp)
            prompt = build_prompt_from_pair(
                {**pair, "input": normalized},
                left_context_max_chars=24,
                right_context_max_chars=6,
            )
            _add(f"{prompt}{out}{ZENZ_END_TOKEN}")

    # Deterministic synthetic Japanese + Zenz prompt pool (no external dataset).
    rng = random.Random(seed)
    pool: list[str] = []
    for subj in _SYNTH_SUBJECTS:
        for topic in _SYNTH_TOPICS:
            for verb in _SYNTH_VERBS:
                pool.append(f"{subj}{topic}{verb}")
    rng.shuffle(pool)

    # Mix plain Japanese sentences and full Zenz v3/v3.2 control-marker prompts.
    for idx, sent in enumerate(pool):
        if len(sentences) >= target_count:
            break
        if idx % 3 == 0:
            reading = normalize_reading_for_zenz(sent)
            left = pool[(idx - 1) % len(pool)][-24:] if idx % 6 == 0 else ""
            right = pool[(idx + 1) % len(pool)][:6] if idx % 9 == 0 else ""
            prompt = build_prompt(
                reading,
                left_context=left,
                right_context=right,
            )
            _add(f"{prompt}{sent}{ZENZ_END_TOKEN}")
        else:
            _add(sent)

    # Extra fallback if caller asks for target_count > len(pool).
    counter = 0
    while len(sentences) < target_count:
        base = pool[counter % len(pool)]
        _add(f"番号{counter + 1}：{base}")
        counter += 1

    return sentences[:target_count]


@dataclass(frozen=True)
class TokenizerCheckResult:
    """Outcome of comparing Base B's GGUF tokenizer against Base A's tokenizer."""

    checked: int
    matches: int
    mismatches: int
    exact_match: bool
    first_mismatch_index: int | None
    first_candidate_len: int | None
    first_reference_len: int | None
    made_up_mismatch_examples: tuple[str, ...] = ()

    @property
    def summary(self) -> str:
        if self.exact_match:
            return (
                f"Tokenizer check PASS: {self.matches}/{self.checked} sentences "
                "produced identical token IDs."
            )
        base = (
            f"Tokenizer check DIFFERS: {self.mismatches}/{self.checked} sentences "
            f"differed (first at index {self.first_mismatch_index}: "
            f"candidate_len={self.first_candidate_len}, "
            f"reference_len={self.first_reference_len})."
        )
        if self.made_up_mismatch_examples:
            examples = "\n  ".join(self.made_up_mismatch_examples)
            return f"{base}\nMade-up examples that differed:\n  {examples}"
        return base


# Made-up probe sentences safe to include in diagnostic messages (never user text).
_MADE_UP_DIAGNOSTIC_PROBES: tuple[str, ...] = (
    "今日は良い天気です。",
    f"{ZENZ_CONTEXT_BEGIN}昨日の会議では{ZENZ_READING_BEGIN}キシャノテイアン{ZENZ_OUTPUT_BEGIN}貴社の提案{ZENZ_END_TOKEN}",
    f"{ZENZ_CONTEXT_BEGIN}{ZENZ_RIGHT_CONTEXT_BEGIN}を確認{ZENZ_READING_BEGIN}{PROTECTED_PLACEHOLDER}ノテスト!{ZENZ_OUTPUT_BEGIN}{PROTECTED_PLACEHOLDER}のテスト！{ZENZ_END_TOKEN}",
    "達成率は80％で、気温は−5度です。",
    "（注）Python3のスクリプトを3回確認しました？",
)


def compare_tokenizers(
    candidate_tokenizer: TokenizerLike,
    reference_tokenizer: TokenizerLike,
    sentences: Sequence[str],
    *,
    safe_to_display: Sequence[bool] | None = None,
    max_examples: int = 3,
) -> TokenizerCheckResult:
    """Compare token ID sequences of two tokenizers across sentences.

    Only made-up sentences (safe_to_display=True or built-in probes) may appear
    in mismatch examples so private training text never leaks into logs.
    """
    if not sentences:
        raise ValueError("sentences must not be empty")
    if safe_to_display is not None and len(safe_to_display) != len(sentences):
        raise ValueError("safe_to_display must match len(sentences)")

    matches = 0
    mismatches = 0
    first_idx: int | None = None
    first_cand_len: int | None = None
    first_ref_len: int | None = None
    examples: list[str] = []

    for idx, text in enumerate(sentences):
        cand_ids = list(candidate_tokenizer.encode(text, add_special_tokens=False))
        ref_ids = list(reference_tokenizer.encode(text, add_special_tokens=False))
        if cand_ids == ref_ids:
            matches += 1
        else:
            mismatches += 1
            if first_idx is None:
                first_idx = idx
                first_cand_len = len(cand_ids)
                first_ref_len = len(ref_ids)
            if (
                safe_to_display is not None
                and safe_to_display[idx]
                and len(examples) < max_examples
            ):
                examples.append(
                    f"text={text!r} -> gguf_ids={cand_ids[:12]!r} (len={len(cand_ids)}) "
                    f"vs v3.1_ids={ref_ids[:12]!r} (len={len(ref_ids)})"
                )

    if mismatches > 0 and not examples:
        # Only ever display built-in made-up probe sentences if they also differ.
        for probe in _MADE_UP_DIAGNOSTIC_PROBES:
            if len(examples) >= max_examples:
                break
            cand_ids = list(candidate_tokenizer.encode(probe, add_special_tokens=False))
            ref_ids = list(reference_tokenizer.encode(probe, add_special_tokens=False))
            if cand_ids != ref_ids:
                examples.append(
                    f"made-up probe={probe!r} -> gguf_ids={cand_ids[:12]!r} (len={len(cand_ids)}) "
                    f"vs v3.1_ids={ref_ids[:12]!r} (len={len(ref_ids)})"
                )

    return TokenizerCheckResult(
        checked=len(sentences),
        matches=matches,
        mismatches=mismatches,
        exact_match=(mismatches == 0),
        first_mismatch_index=first_idx,
        first_candidate_len=first_cand_len,
        first_reference_len=first_ref_len,
        made_up_mismatch_examples=tuple(examples),
    )


@dataclass(frozen=True)
class VocabParityResult:
    """Result of verifying exact 1:1 token-ID parity between GGUF and v3.1 vocab."""

    gguf_vocab_size: int
    reference_vocab_size: int
    exact_id_match: bool
    end_token_matches: bool
    marker_ids_match: bool
    first_diff: str | None = None


def verify_vocab_id_parity(
    gguf_tokens: Sequence[str],
    reference_vocab: Mapping[str, int],
    *,
    reference_tokenizer: TokenizerLike,
    candidate_tokenizer: TokenizerLike | None = None,
) -> VocabParityResult:
    """Verify GGUF tokens and reference tokenizer share the exact same ID for every token.

    Also verifies '</s>' maps to ID 3 and U+EE00..U+EE07 marker codepoints encode
    to valid, matching token IDs. Must pass before allowing v3.1 tokenizer fallback
    on Base B weights.
    """
    gguf_len = len(gguf_tokens)
    ref_len = len(reference_vocab)
    first_diff: str | None = None

    if gguf_len != ref_len:
        first_diff = f"vocab size mismatch: gguf={gguf_len}, v3.1={ref_len}"
        return VocabParityResult(
            gguf_vocab_size=gguf_len,
            reference_vocab_size=ref_len,
            exact_id_match=False,
            end_token_matches=False,
            marker_ids_match=False,
            first_diff=first_diff,
        )

    ref_by_id: dict[int, str] = {}
    for tok, idx in reference_vocab.items():
        ref_by_id[int(idx)] = tok

    for idx, gguf_tok in enumerate(gguf_tokens):
        ref_tok = ref_by_id.get(idx)
        if ref_tok != gguf_tok:
            first_diff = f"token id {idx}: gguf={gguf_tok!r} != v3.1={ref_tok!r}"
            break

    end_ok = (
        gguf_len > ZENZ_END_TOKEN_ID
        and gguf_tokens[ZENZ_END_TOKEN_ID] == ZENZ_END_TOKEN
        and list(reference_tokenizer.encode(ZENZ_END_TOKEN, add_special_tokens=False))
        == [ZENZ_END_TOKEN_ID]
    )
    if not end_ok and first_diff is None:
        first_diff = (
            f"end token mismatch: gguf[{ZENZ_END_TOKEN_ID}]="
            f"{gguf_tokens[ZENZ_END_TOKEN_ID] if gguf_len > ZENZ_END_TOKEN_ID else None!r}, "
            f"v3.1 encode({ZENZ_END_TOKEN!r})="
            f"{list(reference_tokenizer.encode(ZENZ_END_TOKEN, add_special_tokens=False))!r}"
        )

    # Check U+EE00..U+EE07 encode cleanly to valid in-range byte-level BPE IDs
    # whose token strings match between GGUF and reference vocab.
    markers_ok = True
    for marker in ZENZ_CONTROL_MARKERS:
        ref_ids = list(reference_tokenizer.encode(marker, add_special_tokens=False))
        if not ref_ids or any(i < 0 or i >= gguf_len for i in ref_ids):
            markers_ok = False
            if first_diff is None:
                first_diff = f"marker U+{ord(marker):04X} encoded to invalid ids {ref_ids!r}"
            break
        for i in ref_ids:
            if ref_by_id.get(i) != gguf_tokens[i]:
                markers_ok = False
                if first_diff is None:
                    first_diff = (
                        f"marker U+{ord(marker):04X} token id {i}: "
                        f"gguf={gguf_tokens[i]!r} != v3.1={ref_by_id.get(i)!r}"
                    )
                break
        if not markers_ok:
            break
        if candidate_tokenizer is not None:
            cand_ids = list(candidate_tokenizer.encode(marker, add_special_tokens=False))
            if cand_ids != ref_ids:
                markers_ok = False
                if first_diff is None:
                    first_diff = (
                        f"marker U+{ord(marker):04X} encode mismatch: "
                        f"gguf_tokenizer={cand_ids!r} != v3.1={ref_ids!r}"
                    )
                break

    exact = (first_diff is None) and end_ok and markers_ok
    return VocabParityResult(
        gguf_vocab_size=gguf_len,
        reference_vocab_size=ref_len,
        exact_id_match=exact,
        end_token_matches=end_ok,
        marker_ids_match=markers_ok,
        first_diff=first_diff,
    )


_GGUF_SCALAR_FMTS: dict[int, str] = {
    0: "<B",   # UINT8
    1: "<b",   # INT8
    2: "<H",   # UINT16
    3: "<h",   # INT16
    4: "<I",   # UINT32
    5: "<i",   # INT32
    6: "<f",   # FLOAT32
    7: "<?",   # BOOL
    10: "<Q",  # UINT64
    11: "<q",  # INT64
    12: "<d",  # FLOAT64
}


def read_gguf_metadata(path: Path) -> dict[str, Any]:
    """Read GGUF v2/v3 header and KV metadata using only the Python stdlib."""
    with path.open("rb") as f:
        magic = f.read(4)
        if magic != b"GGUF":
            raise ValueError(f"{path}: invalid GGUF magic {magic!r}")
        header = f.read(20)
        if len(header) != 20:
            raise ValueError(f"{path}: truncated GGUF header")
        version, n_tensors, n_kv = struct.unpack("<IQQ", header)
        if version < 2:
            raise ValueError(f"{path}: unsupported GGUF version {version}")

        def read_exact(n: int) -> bytes:
            data = f.read(n)
            if len(data) != n:
                raise ValueError(f"{path}: unexpected EOF while reading GGUF metadata")
            return data

        def read_str() -> str:
            n = struct.unpack("<Q", read_exact(8))[0]
            return read_exact(n).decode("utf-8", errors="replace")

        def read_val(vtype: int) -> Any:
            if vtype in _GGUF_SCALAR_FMTS:
                fmt = _GGUF_SCALAR_FMTS[vtype]
                return struct.unpack(fmt, read_exact(struct.calcsize(fmt)))[0]
            if vtype == 8:  # STRING
                return read_str()
            if vtype == 9:  # ARRAY
                elem_type, count = struct.unpack("<IQ", read_exact(12))
                return [read_val(elem_type) for _ in range(count)]
            raise ValueError(f"{path}: unknown GGUF value type {vtype}")

        kv: dict[str, Any] = {
            "_gguf_version": version,
            "_gguf_n_tensors": n_tensors,
            "_gguf_n_kv": n_kv,
        }
        for _ in range(n_kv):
            key = read_str()
            vtype = struct.unpack("<I", read_exact(4))[0]
            kv[key] = read_val(vtype)
        return kv


def verify_exported_gguf(
    path: Path,
    *,
    expected_quant_type: str = "Q5_K_M",
    require_eos_id_3: bool = True,
) -> dict[str, Any]:
    """Verify an exported Zenz GGUF matches Oshiruko's runtime expectations."""
    if not path.is_file():
        raise FileNotFoundError(f"Exported GGUF not found: {path}")
    kv = read_gguf_metadata(path)

    errors: list[str] = []
    if kv.get("general.architecture") != "gpt2":
        errors.append(
            f"general.architecture={kv.get('general.architecture')!r}, expected 'gpt2'"
        )
    if kv.get("gpt2.block_count") != 12:
        errors.append(f"gpt2.block_count={kv.get('gpt2.block_count')!r}, expected 12")
    if kv.get("gpt2.embedding_length") != 768:
        errors.append(
            f"gpt2.embedding_length={kv.get('gpt2.embedding_length')!r}, expected 768"
        )
    if kv.get("gpt2.attention.head_count") != 12:
        errors.append(
            f"gpt2.attention.head_count={kv.get('gpt2.attention.head_count')!r}, expected 12"
        )
    if kv.get("tokenizer.ggml.model") != "gpt2":
        errors.append(
            f"tokenizer.ggml.model={kv.get('tokenizer.ggml.model')!r}, expected 'gpt2'"
        )
    pre = kv.get("tokenizer.ggml.pre")
    if pre != ZENZ_PRETOKENIZER_NAME:
        errors.append(
            f"tokenizer.ggml.pre={pre!r}, expected {ZENZ_PRETOKENIZER_NAME!r}"
        )
    tokens = kv.get("tokenizer.ggml.tokens")
    if not isinstance(tokens, list) or len(tokens) != 6000:
        errors.append(
            f"tokenizer.ggml.tokens len={len(tokens) if isinstance(tokens, list) else None}, expected 6000"
        )
    elif tokens[ZENZ_END_TOKEN_ID] != ZENZ_END_TOKEN:
        errors.append(
            f"tokenizer.ggml.tokens[{ZENZ_END_TOKEN_ID}]={tokens[ZENZ_END_TOKEN_ID]!r}, "
            f"expected {ZENZ_END_TOKEN!r}"
        )
    if kv.get("tokenizer.ggml.add_bos_token") is True:
        errors.append("tokenizer.ggml.add_bos_token=True, expected False")
    eos_id = kv.get("tokenizer.ggml.eos_token_id")
    if require_eos_id_3 and eos_id != ZENZ_END_TOKEN_ID:
        errors.append(
            f"tokenizer.ggml.eos_token_id={eos_id!r}, expected {ZENZ_END_TOKEN_ID}"
        )

    want_ftype = GGUF_FILE_TYPES.get(expected_quant_type)
    actual_ftype = kv.get("general.file_type")
    if want_ftype is not None and actual_ftype != want_ftype:
        errors.append(
            f"general.file_type={actual_ftype!r}, expected {want_ftype} ({expected_quant_type})"
        )

    if errors:
        raise ValueError(
            f"Exported GGUF {path} failed verification:\n  - " + "\n  - ".join(errors)
        )

    return {
        "path": str(path),
        "size_bytes": path.stat().st_size,
        "sha256": sha256_file(path),
        "model_name": kv.get("general.name"),
        "architecture": kv.get("general.architecture"),
        "file_type": actual_ftype,
        "tokenizer_pre": pre,
        "vocab_size": len(tokens),
        "eos_token_id": eos_id,
        "bos_token_id": kv.get("tokenizer.ggml.bos_token_id"),
        "add_bos_token": kv.get("tokenizer.ggml.add_bos_token"),
        "n_tensors": kv.get("_gguf_n_tensors"),
    }


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Verify an exported Zenz GGUF file.")
    ap.add_argument("--gguf", type=Path, required=True, help="Path to .gguf file")
    ap.add_argument("--quant-type", default="Q5_K_M", help="Expected GGUF quant type")
    ap.add_argument(
        "--allow-stock-eos",
        action="store_true",
        help="Allow stock eos_token_id=2 (used when inspecting stock upstream GGUF)",
    )
    args = ap.parse_args(argv)
    summary = verify_exported_gguf(
        args.gguf,
        expected_quant_type=args.quant_type,
        require_eos_id_3=not args.allow_stock_eos,
    )
    for k, v in summary.items():
        print(f"{k}: {v}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
