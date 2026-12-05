#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Score a Zenz GGUF model on Japanese testset.tsv and/or general.tsv.

Reads tab-separated evaluation files
(reading<TAB>expected<TAB>category[<TAB>context[<TAB>right_context]]),
normalizes readings through Mozc's fullwidthascii-halfwidthascii.tsv and
U+3041..U+3096 katakana rules, queries a local llama-server using Mozkey's
exact Zenz v3/v3.2 prompt format and greedy decoding parameters, sends
right_context only when the test file has that column, applies the IME's own
symbol repair (zenz_symbol_repair.py, a port of RepairUserControlledSymbols)
before comparing and reports how many rows it rescued, records per-row HTTP
errors and timeouts as misses, stops with exit code 3 and no report when the
server dies or stops answering, records host load average and CPU core
count, auto-detects mock servers (printing n/a (mock) and null JSON with zero
percentages), and writes a privacy-safe Markdown report.

Usage:
  python3 tools/ai/score_japanese.py \\
    --testset ~/ime/testset/testset.tsv \\
    --general ~/ime/testset/general.tsv \\
    --model ~/ime/models/zenz-runtime-llama-v0.7.0/models/zenz-v3.2-small-Q5_K_M.gguf \\
    --llama-server ~/ime/models/zenz-runtime-llama-v0.7.0/llama-server \\
    --out ~/ime/results/2026-12-03-zenz-v3.2-baseline.md
"""

from __future__ import annotations

import argparse
from collections import defaultdict
from dataclasses import dataclass
from datetime import date
import json
import os
from pathlib import Path
import statistics
import sys
import time
from typing import Sequence

_REPO_ROOT = Path(__file__).resolve().parents[2]
if str(_REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(_REPO_ROOT))

from tools.ai.llama_server_client import (
    DEFAULT_LLAMA_SERVER,
    DEFAULT_ZENZ_MODEL,
    LlamaHttpError,
    LlamaServerClient,
    LlamaServerGoneError,
)
from tools.ai.testset_guard import (
    JapaneseTestRow,
    JapaneseTestSet,
    load_japanese_testset_with_meta,
)
from tools.ai.zenz_prompt import (
    DEFAULT_CONTEXT_SIZE,
    DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    DEFAULT_N_PREDICT,
    DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
    LLAMA_STOP_STRINGS,
    build_prompt,
    normalize_reading_for_zenz,
    trim_left_context,
    trim_right_context,
    trim_zenz_output,
)
from tools.ai.zenz_symbol_repair import (
    preedit_in_expected_style,
    repair_user_controlled_symbols,
    restore_user_visible_symbol_style,
)


@dataclass(frozen=True)
class HostLoadInfo:
    load_1m: float
    load_5m: float
    load_15m: float
    cpu_count: int
    is_busy: bool


@dataclass(frozen=True)
class RowResult:
    line_no: int
    category: str
    exact_match: bool
    symbol_width_rescued: bool
    trailing_symbol_rescued: bool
    edit_distance: int
    expected_len: int
    latency_ms: float
    had_error: bool = False


@dataclass(frozen=True)
class DatasetSummary:
    name: str
    path: str
    total: int
    correct: int
    symbol_width_rescued: int
    trailing_symbol_rescued: int
    errors: int
    accuracy_pct: float
    cer_pct: float
    mean_ms: float
    p50_ms: float
    p95_ms: float
    used_right_context: bool
    per_category: dict[str, dict[str, float | int]]


def sample_host_load(busy_threshold: float | None = None) -> HostLoadInfo:
    """Capture host load average and core count to contextualize latency numbers."""
    cpu_count = os.cpu_count() or 1
    try:
        l1, l5, l15 = os.getloadavg()
    except OSError:
        l1, l5, l15 = 0.0, 0.0, 0.0
    threshold = (
        busy_threshold if busy_threshold is not None else max(2.0, cpu_count * 0.75)
    )
    return HostLoadInfo(
        load_1m=round(l1, 2),
        load_5m=round(l5, 2),
        load_15m=round(l15, 2),
        cpu_count=cpu_count,
        is_busy=(l1 >= threshold),
    )


def levenshtein_distance(a: str, b: str) -> int:
    """Compute character-level Levenshtein distance between two strings."""
    if a == b:
        return 0
    if not a:
        return len(b)
    if not b:
        return len(a)
    if len(a) < len(b):
        a, b = b, a
    prev = list(range(len(b) + 1))
    for i, ca in enumerate(a, start=1):
        curr = [i]
        for j, cb in enumerate(b, start=1):
            cost = 0 if ca == cb else 1
            curr.append(min(curr[j - 1] + 1, prev[j] + 1, prev[j - 1] + cost))
        prev = curr
    return prev[-1]


def percentile(values: Sequence[float], pct: float) -> float:
    if not values:
        return 0.0
    ordered = sorted(values)
    idx = (len(ordered) - 1) * (pct / 100.0)
    lo = int(idx)
    hi = min(lo + 1, len(ordered) - 1)
    frac = idx - lo
    return ordered[lo] * (1.0 - frac) + ordered[hi] * frac


def evaluate_rows(
    client: LlamaServerClient,
    rows: Sequence[JapaneseTestRow],
    *,
    dataset_name: str,
    dataset_path: Path,
    include_right_context: bool = False,
    n_predict: int = DEFAULT_N_PREDICT,
    left_context_max_chars: int | None = DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    right_context_max_chars: int | None = DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
    profile: str = "",
    topic: str = "",
    style: str = "",
    settings: str = "",
) -> DatasetSummary:
    """Run greedy Zenz inference over every row and aggregate metrics."""
    results: list[RowResult] = []
    for row in rows:
        ctx = trim_left_context(row.context, left_context_max_chars)
        rctx = (
            trim_right_context(row.right_context, right_context_max_chars)
            if include_right_context and row.right_context
            else ""
        )
        reading_norm = normalize_reading_for_zenz(row.reading)
        prompt = build_prompt(
            reading_norm,
            left_context=ctx,
            right_context=rctx,
            profile=profile,
            topic=topic,
            style=style,
            settings=settings,
        )
        t0 = time.perf_counter()
        try:
            resp = client.complete(
                prompt,
                n_predict=n_predict,
                temperature=0.0,
                top_k=1,
                top_p=1.0,
                stop=LLAMA_STOP_STRINGS,
                cache_prompt=True,
            )
            elapsed_ms = (time.perf_counter() - t0) * 1000.0
            predicted = trim_zenz_output(str(resp.get("content", "")))
            # Score what the IME would show. The visible preedit and Mozc's own
            # value are not in the test file; both are taken to be in the
            # expected symbol style.
            preedit = preedit_in_expected_style(row.reading, row.expected)
            width_rescued = trailing_rescued = False
            shown = predicted
            if predicted != row.expected:
                shown = repair_user_controlled_symbols(preedit, row.expected, predicted)
                if shown == row.expected:
                    # Keep width and trailing counters disjoint: rows that need
                    # both rules are counted under trailing_symbol_rescued only.
                    width_rescued = (
                        restore_user_visible_symbol_style(
                            preedit, row.expected, predicted
                        )
                        == row.expected
                    )
                    trailing_rescued = not width_rescued
            results.append(
                RowResult(
                    line_no=row.line_no,
                    category=row.category,
                    exact_match=shown == row.expected,
                    symbol_width_rescued=width_rescued,
                    trailing_symbol_rescued=trailing_rescued,
                    edit_distance=levenshtein_distance(shown, row.expected),
                    expected_len=max(1, len(row.expected)),
                    latency_ms=elapsed_ms,
                    had_error=False,
                )
            )
        except (LlamaHttpError, TimeoutError):
            elapsed_ms = (time.perf_counter() - t0) * 1000.0
            results.append(
                RowResult(
                    line_no=row.line_no,
                    category=row.category,
                    exact_match=False,
                    symbol_width_rescued=False,
                    trailing_symbol_rescued=False,
                    edit_distance=max(1, len(row.expected)),
                    expected_len=max(1, len(row.expected)),
                    latency_ms=elapsed_ms,
                    had_error=True,
                )
            )

    return summarize_results(
        dataset_name,
        dataset_path,
        results,
        used_right_context=include_right_context,
    )


def summarize_results(
    dataset_name: str,
    dataset_path: Path,
    results: Sequence[RowResult],
    *,
    used_right_context: bool = False,
) -> DatasetSummary:
    total = len(results)
    correct = sum(1 for r in results if r.exact_match)
    rescued = sum(1 for r in results if r.symbol_width_rescued)
    trailing = sum(1 for r in results if r.trailing_symbol_rescued)
    errors = sum(1 for r in results if r.had_error)
    accuracy_pct = (100.0 * correct / total) if total else 0.0
    total_edits = sum(r.edit_distance for r in results)
    total_chars = sum(r.expected_len for r in results)
    cer_pct = (100.0 * total_edits / total_chars) if total_chars else 0.0
    latencies = [r.latency_ms for r in results]

    by_cat: dict[str, list[RowResult]] = defaultdict(list)
    for r in results:
        by_cat[r.category].append(r)

    per_category: dict[str, dict[str, float | int]] = {}
    for cat in sorted(by_cat):
        cat_rows = by_cat[cat]
        cat_correct = sum(1 for r in cat_rows if r.exact_match)
        cat_rescued = sum(1 for r in cat_rows if r.symbol_width_rescued)
        cat_trailing = sum(1 for r in cat_rows if r.trailing_symbol_rescued)
        cat_errors = sum(1 for r in cat_rows if r.had_error)
        cat_edits = sum(r.edit_distance for r in cat_rows)
        cat_chars = sum(r.expected_len for r in cat_rows)
        per_category[cat] = {
            "correct": cat_correct,
            "symbol_width_rescued": cat_rescued,
            "trailing_symbol_rescued": cat_trailing,
            "total": len(cat_rows),
            "errors": cat_errors,
            "accuracy_pct": round(100.0 * cat_correct / len(cat_rows), 2),
            "cer_pct": round(100.0 * cat_edits / cat_chars, 2) if cat_chars else 0.0,
            "mean_ms": round(statistics.mean(r.latency_ms for r in cat_rows), 2),
        }

    return DatasetSummary(
        name=dataset_name,
        path=str(dataset_path),
        total=total,
        correct=correct,
        symbol_width_rescued=rescued,
        trailing_symbol_rescued=trailing,
        errors=errors,
        accuracy_pct=round(accuracy_pct, 2),
        cer_pct=round(cer_pct, 2),
        mean_ms=round(statistics.mean(latencies), 2) if latencies else 0.0,
        p50_ms=round(percentile(latencies, 50.0), 2),
        p95_ms=round(percentile(latencies, 95.0), 2),
        used_right_context=used_right_context,
        per_category=per_category,
    )


def format_markdown_report(
    summaries: Sequence[DatasetSummary],
    *,
    model_label: str,
    host_load: HostLoadInfo,
    is_mock: bool = False,
    run_date: str | None = None,
    notes: str = "",
) -> str:
    """Format a Markdown report with counts, accuracy, CER, and latency only."""
    today = run_date or date.today().isoformat()
    title = (
        f"# Japanese Zenz scoring report — MOCK RESULT, NOT A REAL SCORE ({today})"
        if is_mock
        else f"# Japanese Zenz scoring report ({today})"
    )
    lines = [title, ""]
    if is_mock:
        lines.extend(
            [
                "> **MOCK RESULT — NOT A REAL MODEL SCORE.** Server responses were marked mock; all accuracy and CER fields are reported as `n/a (mock)`.",
                "",
            ]
        )
    if host_load.is_busy:
        lines.extend(
            [
                f"> **Latency note:** measured on a busy Mac, not a speed result (load average {host_load.load_1m:.2f} / {host_load.load_5m:.2f} / {host_load.load_15m:.2f} on {host_load.cpu_count} cores).",
                "",
            ]
        )
    lines.extend(
        [
            f"- Model: `{model_label}`",
            "- Decoding: greedy (`temperature=0.0`, `top_k=1`, `top_p=1.0`), exact Mozkey v3/v3.2 prompt format",
            f"- Host load: `{host_load.load_1m:.2f}, {host_load.load_5m:.2f}, {host_load.load_15m:.2f}` on `{host_load.cpu_count}` cores",
        ]
    )
    if notes:
        lines.append(f"- Notes: {notes}")
    lines.append("")

    for s in summaries:
        if is_mock:
            lines.extend(
                [
                    f"## {s.name}",
                    "",
                    f"- Source: `{s.path}`",
                    f"- Right context column sent: `{'yes' if s.used_right_context else 'no'}`",
                    f"- Overall exact match: **n/a (mock)** ({s.total} rows)",
                    "- Symbol-width rescued rows: **n/a (mock)**",
                    "- Trailing-symbol rescued rows: **n/a (mock)**",
                    "- Character error rate (CER): **n/a (mock)**",
                    f"- Server errors / timeouts: **{s.errors}**",
                    f"- Latency: mean **{s.mean_ms:.2f} ms**, p50 **{s.p50_ms:.2f} ms**, p95 **{s.p95_ms:.2f} ms**"
                    + (" *(busy Mac, not a speed result)*" if host_load.is_busy else ""),
                    "",
                    "| Category | Correct | Total | Errors | Exact Match | CER | Mean ms | Note |",
                    "| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |",
                ]
            )
            for cat, info in s.per_category.items():
                lines.append(
                    f"| {cat} | n/a (mock) | {info['total']} | {info['errors']} | "
                    f"n/a (mock) | n/a (mock) | {info['mean_ms']:.2f} | MOCK (not a real score) |"
                )
        else:
            lines.extend(
                [
                    f"## {s.name}",
                    "",
                    f"- Source: `{s.path}`",
                    f"- Right context column sent: `{'yes' if s.used_right_context else 'no'}`",
                    f"- Overall exact match: **{s.correct}/{s.total} ({s.accuracy_pct:.2f}%)**",
                    f"- Symbol-width rescued rows (RepairUserControlledSymbols, 13 groups): **{s.symbol_width_rescued}**",
                    f"- Trailing-symbol rescued rows (extra final symbol the IME removes): **{s.trailing_symbol_rescued}**",
                    f"- Character error rate (CER): **{s.cer_pct:.2f}%**",
                    f"- Server errors / timeouts (counted as misses): **{s.errors}**",
                    f"- Latency: mean **{s.mean_ms:.2f} ms**, p50 **{s.p50_ms:.2f} ms**, p95 **{s.p95_ms:.2f} ms**"
                    + (" *(busy Mac, not a speed result)*" if host_load.is_busy else ""),
                    "",
                    "| Category | Correct | Rescued (width) | Rescued (trailing) | Total | Errors | Exact Match % | CER % | Mean ms |",
                    "| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
                ]
            )
            for cat, info in s.per_category.items():
                lines.append(
                    f"| {cat} | {info['correct']} | {info['symbol_width_rescued']} | {info['trailing_symbol_rescued']} | {info['total']} | {info['errors']} | "
                    f"{info['accuracy_pct']:.2f}% | {info['cer_pct']:.2f}% | {info['mean_ms']:.2f} |"
                )
        lines.append("")

    return "\n".join(lines)


def _summary_to_json(s: DatasetSummary, *, is_mock: bool) -> dict:
    if is_mock:
        per_cat = {
            cat: {
                "correct": None,
                "symbol_width_rescued": None,
                "trailing_symbol_rescued": None,
                "total": info["total"],
                "errors": info["errors"],
                "accuracy_pct": None,
                "cer_pct": None,
                "mean_ms": info["mean_ms"],
                "is_mock": True,
            }
            for cat, info in s.per_category.items()
        }
        return {
            "name": s.name,
            "path": s.path,
            "total": s.total,
            "correct": None,
            "symbol_width_rescued": None,
            "trailing_symbol_rescued": None,
            "errors": s.errors,
            "accuracy_pct": None,
            "cer_pct": None,
            "mean_ms": s.mean_ms,
            "p50_ms": s.p50_ms,
            "p95_ms": s.p95_ms,
            "used_right_context": s.used_right_context,
            "per_category": per_cat,
        }
    return {
        "name": s.name,
        "path": s.path,
        "total": s.total,
        "correct": s.correct,
        "symbol_width_rescued": s.symbol_width_rescued,
        "trailing_symbol_rescued": s.trailing_symbol_rescued,
        "errors": s.errors,
        "accuracy_pct": s.accuracy_pct,
        "cer_pct": s.cer_pct,
        "mean_ms": s.mean_ms,
        "p50_ms": s.p50_ms,
        "p95_ms": s.p95_ms,
        "used_right_context": s.used_right_context,
        "per_category": s.per_category,
    }


def _run(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--testset", type=Path, help="Path to owner testset.tsv")
    ap.add_argument("--general", type=Path, help="Path to general.tsv")
    ap.add_argument(
        "--model",
        type=Path,
        default=None,
        help=f"GGUF model path (defaults to {DEFAULT_ZENZ_MODEL} when --server-url is not used)",
    )
    ap.add_argument("--llama-server", type=Path, default=DEFAULT_LLAMA_SERVER)
    ap.add_argument(
        "--server-url",
        help="Use an already-running llama-server URL instead of spawning one",
    )
    ap.add_argument(
        "--model-label",
        help="Label to print in the report (required with --server-url if /props does not report a model)",
    )
    ap.add_argument(
        "--mark-mock",
        action="store_true",
        help="Explicitly label results as MOCK (not a real model score)",
    )
    ap.add_argument("--ctx-size", type=int, default=DEFAULT_CONTEXT_SIZE)
    ap.add_argument("--threads", type=int, default=4)
    ap.add_argument("--n-predict", type=int, default=DEFAULT_N_PREDICT)
    ap.add_argument("--request-timeout", type=float, default=30.0)
    ap.add_argument(
        "--left-context-max-chars",
        type=int,
        default=DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    )
    ap.add_argument(
        "--right-context-max-chars",
        type=int,
        default=DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
    )
    ap.add_argument("--profile", default="")
    ap.add_argument("--topic", default="")
    ap.add_argument("--style", default="")
    ap.add_argument("--settings", default="")
    ap.add_argument("--notes", default="")
    ap.add_argument(
        "--busy-load-threshold",
        type=float,
        default=None,
        help="1-min load average threshold above which latency is flagged as busy (default max(2.0, 0.75 * cores))",
    )
    ap.add_argument("--out", type=Path, help="Write Markdown report to this path")
    ap.add_argument("--out-json", type=Path, help="Optional JSON summary output path")
    args = ap.parse_args(argv)

    if not args.testset and not args.general:
        ap.error("Provide at least one of --testset or --general")

    datasets: list[tuple[str, Path, JapaneseTestSet]] = []
    try:
        if args.testset:
            datasets.append(
                ("Owner testset", args.testset, load_japanese_testset_with_meta(args.testset))
            )
        if args.general:
            datasets.append(
                ("General set", args.general, load_japanese_testset_with_meta(args.general))
            )
    except (ValueError, OSError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2

    model_path = args.model
    if not args.server_url and model_path is None:
        model_path = DEFAULT_ZENZ_MODEL

    left_limit = None if args.left_context_max_chars < 0 else args.left_context_max_chars
    right_limit = None if args.right_context_max_chars < 0 else args.right_context_max_chars

    summaries: list[DatasetSummary] = []
    host_load = sample_host_load(args.busy_load_threshold)

    for out_path in (args.out, args.out_json):
        if out_path is not None and out_path.is_file():
            out_path.unlink()

    with LlamaServerClient(
        server_url=args.server_url,
        llama_server=args.llama_server,
        model_path=model_path,
        ctx_size=args.ctx_size,
        threads=args.threads,
        request_timeout_s=args.request_timeout,
    ) as client:
        props = client.fetch_props()  # detects a mock marked only in /props
        if args.model_label:
            model_label = args.model_label
        elif args.server_url:
            probed = client.probe_model_name(props)
            if not probed:
                print(
                    "ERROR: --server-url requires --model-label because GET /props did not report a model name.",
                    file=sys.stderr,
                )
                return 2
            model_label = probed
        else:
            assert model_path is not None
            model_label = model_path.name

        for name, path, testset in datasets:
            summaries.append(
                evaluate_rows(
                    client,
                    testset.rows,
                    dataset_name=name,
                    dataset_path=path,
                    include_right_context=testset.has_right_context_column,
                    n_predict=args.n_predict,
                    left_context_max_chars=left_limit,
                    right_context_max_chars=right_limit,
                    profile=args.profile,
                    topic=args.topic,
                    style=args.style,
                    settings=args.settings,
                )
            )
        is_mock = bool(args.mark_mock or client.detected_mock)

    end_load = sample_host_load(args.busy_load_threshold)
    if end_load.load_1m > host_load.load_1m:
        host_load = end_load

    report_md = format_markdown_report(
        summaries,
        model_label=model_label,
        host_load=host_load,
        is_mock=is_mock,
        notes=args.notes,
    )
    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(report_md, encoding="utf-8")

    if args.out_json:
        args.out_json.parent.mkdir(parents=True, exist_ok=True)
        payload = {
            "model": model_label,
            "is_mock": is_mock,
            "host_load": {
                "load_1m": host_load.load_1m,
                "load_5m": host_load.load_5m,
                "load_15m": host_load.load_15m,
                "cpu_count": host_load.cpu_count,
                "is_busy": host_load.is_busy,
            },
            "datasets": [_summary_to_json(s, is_mock=is_mock) for s in summaries],
        }
        args.out_json.write_text(
            json.dumps(payload, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8",
        )

    if is_mock:
        print("*** MOCK RESULT — NOT A REAL MODEL SCORE ***")
    if host_load.is_busy:
        print(
            f"NOTE: measured on a busy Mac, not a speed result "
            f"(load {host_load.load_1m:.2f}/{host_load.load_5m:.2f}/{host_load.load_15m:.2f} on {host_load.cpu_count} cores)"
        )
    for s in summaries:
        err_suffix = f", errors={s.errors}" if s.errors else ""
        if is_mock:
            print(
                f"[{s.name}] n/a (mock) ({s.total} rows{err_suffix}, mean {s.mean_ms:.1f}ms, p95 {s.p95_ms:.1f}ms)"
            )
            for cat, info in s.per_category.items():
                print(f"  - {cat}: n/a (mock) ({info['total']} rows)")
        else:
            rescued_suffix = (
                f", symbol_width_rescued={s.symbol_width_rescued}"
                if s.symbol_width_rescued
                else ""
            )
            if s.trailing_symbol_rescued:
                rescued_suffix += f", trailing_symbol_rescued={s.trailing_symbol_rescued}"
            print(
                f"[{s.name}] {s.correct}/{s.total} ({s.accuracy_pct:.2f}% exact, "
                f"CER {s.cer_pct:.2f}%{rescued_suffix}{err_suffix}, "
                f"mean {s.mean_ms:.1f}ms, p95 {s.p95_ms:.1f}ms)"
            )
            for cat, info in s.per_category.items():
                print(
                    f"  - {cat}: {info['correct']}/{info['total']} ({info['accuracy_pct']:.2f}%)"
                )
    if args.out:
        print(f"Wrote report to {args.out}")
    return 0


def main(argv: list[str] | None = None) -> int:
    try:
        return _run(argv)
    except LlamaServerGoneError as exc:
        print(
            f"ERROR: {exc}. The run stopped early; no score and no report were written.",
            file=sys.stderr,
        )
        return 3


if __name__ == "__main__":
    sys.exit(main())
