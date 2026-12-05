#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Score English mode engines on english.tsv (completion, typo, next-word).

Evaluates the three kinds defined in PROJECT_NOTES section 7:
  - completion: prefix lookup over a SymSpell frequency dictionary + optional
    personal word list, ranked by descending frequency.
  - typo: SymSpell delete-dictionary lookup (edit distance <= 2,
    Damerau-Levenshtein), applied only when the typed word is not already in
    the dictionary, ranked by (edit_distance, -frequency).
  - next-word: queries llama-server (/completion) with a SmolLM2 GGUF (or a
    --server-url, or a local loopback mock HTTP server via --mock-next-word).
    Trailing spaces are stripped before sending to /completion because GPT-2 /
    SmolLM2 BPE tokenizers attach leading spaces (Ġword) to the next token.

Whenever --mock-next-word, --mark-mock, or a server returning {"mock": true}
is used, next-word scores are reported as "n/a (mock)", Overall Top-1 / Top-K
are computed from REAL rows only, and stdout + Markdown carry an explicit
MOCK banner.

Usage:
  python3 tools/ai/score_english.py \\
    --testset ~/ime/testset/english.tsv \\
    --freq-dict path/to/frequency_dictionary_en_82_765.txt \\
    --personal-dict ~/ime/user-dicts/english-personal.txt \\
    --model ~/ime/models/SmolLM2-135M.gguf \\
    --llama-server ~/ime/models/zenz-runtime-llama-v0.7.0/llama-server \\
    --out ~/ime/results/2026-12-03-english-baseline.md

Mock verification (no SmolLM2 GGUF required):
  python3 tools/ai/score_english.py \\
    --testset sample_english.tsv \\
    --freq-dict sample_freq_en.txt \\
    --mock-next-word \\
    --out sample_english_mock.md
"""

from __future__ import annotations

import argparse
from collections import defaultdict
from dataclasses import dataclass
from datetime import date
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
from pathlib import Path
import re
import statistics
import sys
import threading
import time
from typing import Sequence

_REPO_ROOT = Path(__file__).resolve().parents[2]
if str(_REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(_REPO_ROOT))

from tools.ai.llama_server_client import (
    DEFAULT_LLAMA_SERVER,
    LlamaHttpError,
    LlamaServerClient,
    LlamaServerGoneError,
    pick_free_loopback_port,
)
from tools.ai.score_japanese import HostLoadInfo, percentile, sample_host_load
from tools.ai.testset_guard import EnglishTestRow, load_english_testset

_WORD_TOKEN_RE = re.compile(r"[A-Za-z][A-Za-z'-]*")


def damerau_levenshtein(a: str, b: str, max_dist: int = 2) -> int:
    """Optimal String Alignment distance (supports adjacent transpositions)."""
    if a == b:
        return 0
    la, lb = len(a), len(b)
    if abs(la - lb) > max_dist:
        return max_dist + 1
    d = [[0] * (lb + 1) for _ in range(la + 1)]
    for i in range(la + 1):
        d[i][0] = i
    for j in range(lb + 1):
        d[0][j] = j
    for i in range(1, la + 1):
        row_min = max_dist + 1
        for j in range(1, lb + 1):
            cost = 0 if a[i - 1] == b[j - 1] else 1
            val = min(
                d[i - 1][j] + 1,
                d[i][j - 1] + 1,
                d[i - 1][j - 1] + cost,
            )
            if i > 1 and j > 1 and a[i - 1] == b[j - 2] and a[i - 2] == b[j - 1]:
                val = min(val, d[i - 2][j - 2] + 1)
            d[i][j] = val
            if val < row_min:
                row_min = val
        if row_min > max_dist:
            return max_dist + 1
    return d[la][lb]


class SymSpellIndex:
    """In-memory SymSpell frequency dictionary for prefix completion and typo fixes."""

    def __init__(self, max_edit_distance: int = 2) -> None:
        self.max_edit_distance = max_edit_distance
        self.words: dict[str, int] = {}
        self.deletes: dict[str, list[str]] = defaultdict(list)
        self._sorted_words: list[tuple[str, int]] = []

    def add_word(self, word: str, freq: int) -> None:
        w = word.strip().lower()
        if not w:
            return
        self.words[w] = max(self.words.get(w, 0), freq)

    def load_frequency_file(self, path: Path) -> int:
        count = 0
        with path.open(encoding="utf-8-sig") as f:
            for raw in f:
                line = raw.strip()
                if not line or line.startswith("#"):
                    continue
                parts = line.split()
                if len(parts) >= 2:
                    word = parts[0]
                    try:
                        freq = int(parts[1])
                    except ValueError:
                        freq = 1
                else:
                    word, freq = parts[0], 1
                self.add_word(word, freq)
                count += 1
        return count

    def load_personal_file(self, path: Path, default_freq: int = 10_000_000) -> int:
        count = 0
        with path.open(encoding="utf-8-sig") as f:
            for raw in f:
                line = raw.strip()
                if not line or line.startswith("#"):
                    continue
                parts = line.split()
                word = parts[0]
                freq = int(parts[1]) if len(parts) >= 2 and parts[1].isdigit() else default_freq
                self.add_word(word, freq)
                count += 1
        return count

    def build(self) -> None:
        """Build SymSpell delete index and frequency-sorted list for completions."""
        self.deletes.clear()
        for word in sorted(self.words):
            for deleted in self._generate_deletes(word, self.max_edit_distance):
                self.deletes[deleted].append(word)
        self._sorted_words = sorted(
            self.words.items(), key=lambda kv: (-kv[1], kv[0])
        )

    @staticmethod
    def _generate_deletes(word: str, max_dist: int) -> set[str]:
        results: set[str] = set()
        queue = {word}
        for _ in range(max_dist):
            next_queue: set[str] = set()
            for item in queue:
                if len(item) <= 1:
                    continue
                for i in range(len(item)):
                    cand = item[:i] + item[i + 1 :]
                    if cand not in results:
                        results.add(cand)
                        next_queue.add(cand)
            queue = next_queue
        return results

    def complete_prefix(self, prefix: str, top_k: int = 5) -> list[str]:
        p = prefix.strip().lower()
        if not p:
            return []
        matches: list[str] = []
        for word, _freq in self._sorted_words:
            if word.startswith(p) and word != p:
                matches.append(word)
                if len(matches) >= top_k:
                    break
        return matches

    def suggest_typo(self, typed: str, top_k: int = 5) -> list[str]:
        """Return spelling fixes up to max_edit_distance when word is not in dict."""
        w = typed.strip().lower()
        if not w or w in self.words:
            return []

        candidate_set: set[str] = set()
        queries = {w} | self._generate_deletes(w, self.max_edit_distance)
        for q in queries:
            if q in self.words:
                candidate_set.add(q)
            for target in self.deletes.get(q, ()):
                candidate_set.add(target)

        scored: list[tuple[int, int, str]] = []
        for cand in candidate_set:
            dist = damerau_levenshtein(w, cand, self.max_edit_distance)
            if 1 <= dist <= self.max_edit_distance:
                scored.append((dist, -self.words[cand], cand))
        scored.sort()
        return [cand for _, _, cand in scored[:top_k]]


class _MockNextWordServer:
    """Local loopback HTTP server mocking llama-server /health, /props and /completion."""

    def __init__(self, responses: dict[str, str] | None = None) -> None:
        self._responses = responses or {}
        self._port = pick_free_loopback_port()
        self._httpd: HTTPServer | None = None
        self._thread: threading.Thread | None = None

    @property
    def url(self) -> str:
        return f"http://127.0.0.1:{self._port}"

    def start(self) -> None:
        responses = self._responses

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, format: str, *args: object) -> None:
                return

            def do_GET(self) -> None:
                if self.path == "/health":
                    body = b'{"status":"ok","mock":true}'
                elif self.path == "/props":
                    body = b'{"mock":true,"model_alias":"MOCK local HTTP server"}'
                else:
                    self.send_response(404)
                    self.end_headers()
                    return
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.end_headers()
                self.wfile.write(body)

            def do_POST(self) -> None:
                if self.path != "/completion":
                    self.send_response(404)
                    self.end_headers()
                    return
                length = int(self.headers.get("Content-Length", "0"))
                body = json.loads(self.rfile.read(length).decode("utf-8"))
                prompt = str(body.get("prompt", "")).strip().lower()
                reply = responses.get(prompt, "the")
                # Emit leading space like a GPT-2/SmolLM2 BPE model would.
                resp_obj = {
                    "content": f" {reply}",
                    "mock": True,
                    "completion_probabilities": [
                        {
                            "top_logprobs": [
                                {"token": f" {reply}", "logprob": -0.1},
                                {"token": " the", "logprob": -1.5},
                                {"token": " to", "logprob": -2.0},
                            ]
                        }
                    ],
                }
                encoded = json.dumps(resp_obj).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(encoded)))
                self.end_headers()
                self.wfile.write(encoded)

        self._httpd = HTTPServer(("127.0.0.1", self._port), Handler)
        self._thread = threading.Thread(target=self._httpd.serve_forever, daemon=True)
        self._thread.start()

    def stop(self) -> None:
        if self._httpd is not None:
            self._httpd.shutdown()
            self._httpd.server_close()
            self._httpd = None
        if self._thread is not None:
            self._thread.join(timeout=2)
            self._thread = None

    def __enter__(self) -> "_MockNextWordServer":
        self.start()
        return self

    def __exit__(self, *args: object) -> None:
        self.stop()


def format_next_word_prompt(typed: str) -> str:
    """Prepare next-word prompt for GPT-2/SmolLM2 BPE tokenizers.

    GPT-2 / SmolLM2 BPE encodes word-leading spaces (Ġword) as part of the
    NEXT token. Ending the prompt with a trailing space forces a standalone
    space token and degrades next-word probabilities, so trailing horizontal
    whitespace is stripped here.
    """
    return typed.rstrip(" \t")


def extract_next_word_candidates(resp: dict, top_k: int = 3) -> list[str]:
    """Extract up to top_k distinct next-word candidates from a llama-server response.

    The first candidate comes from the full greedy completion word; extra
    candidates come from first-token completion_probabilities as a fast
    single-pass approximation.
    """
    candidates: list[str] = []
    content = str(resp.get("content", ""))
    m = _WORD_TOKEN_RE.search(content)
    if m:
        candidates.append(m.group(0).lower())

    probs = resp.get("completion_probabilities")
    if isinstance(probs, list) and probs:
        first = probs[0]
        top_entries = first.get("top_logprobs") or first.get("probs") or []
        for entry in top_entries:
            tok = str(entry.get("token") or entry.get("tok_str") or "")
            wm = _WORD_TOKEN_RE.search(tok)
            if wm:
                word = wm.group(0).lower()
                if word not in candidates:
                    candidates.append(word)
            if len(candidates) >= top_k:
                break
    return candidates[:top_k]


@dataclass(frozen=True)
class EnglishRowResult:
    line_no: int
    kind: str
    top1_hit: bool
    topk_hit: bool
    latency_ms: float
    is_mock: bool = False
    had_error: bool = False


@dataclass(frozen=True)
class EnglishSummary:
    testset_path: str
    total: int
    mock_rows_excluded: int
    top1_correct: int
    topk_correct: int
    errors: int
    top1_pct: float | None
    topk_pct: float | None
    mean_ms: float
    p50_ms: float
    p95_ms: float
    is_mock: bool
    per_kind: dict[str, dict[str, float | int | bool | None]]


def evaluate_english(
    rows: Sequence[EnglishTestRow],
    *,
    symspell: SymSpellIndex,
    llama_client: LlamaServerClient | None,
    testset_path: Path,
    top_k: int = 5,
    top_k_next_word: int = 3,
    next_word_is_mock: bool = False,
) -> EnglishSummary:
    results: list[EnglishRowResult] = []
    detected_mock = next_word_is_mock or bool(llama_client and llama_client.detected_mock)

    for row in rows:
        expected = row.expected.strip().lower()
        t0 = time.perf_counter()
        had_error = False
        is_mock = False

        if row.kind == "completion":
            cands = symspell.complete_prefix(row.typed, top_k=top_k)
        elif row.kind == "typo":
            cands = symspell.suggest_typo(row.typed, top_k=top_k)
        elif row.kind == "next-word":
            if llama_client is None:
                raise RuntimeError(
                    "next-word rows require --model + --llama-server, --server-url, or --mock-next-word"
                )
            prompt = format_next_word_prompt(row.typed)
            try:
                resp = llama_client.complete(
                    prompt,
                    n_predict=8,
                    temperature=0.0,
                    top_k=1,
                    top_p=1.0,
                    stop=["\n", "\r", ".", ",", "!", "?"],
                    cache_prompt=False,
                    n_probs=max(5, top_k_next_word * 2),
                )
                if llama_client.detected_mock:
                    detected_mock = True
                cands = extract_next_word_candidates(resp, top_k=top_k_next_word)
            except (LlamaHttpError, TimeoutError):
                had_error = True
                cands = []
            is_mock = detected_mock
        else:
            raise ValueError(f"Unsupported kind: {row.kind}")
        elapsed_ms = (time.perf_counter() - t0) * 1000.0

        top1 = bool(cands) and cands[0] == expected
        topk = expected in cands
        results.append(
            EnglishRowResult(
                line_no=row.line_no,
                kind=row.kind,
                top1_hit=top1,
                topk_hit=topk,
                latency_ms=elapsed_ms,
                is_mock=is_mock,
                had_error=had_error,
            )
        )

    # If mock was detected mid-run, tag every next-word row as mock.
    if detected_mock:
        results = [
            EnglishRowResult(
                line_no=r.line_no,
                kind=r.kind,
                top1_hit=r.top1_hit,
                topk_hit=r.topk_hit,
                latency_ms=r.latency_ms,
                is_mock=(True if r.kind == "next-word" else r.is_mock),
                had_error=r.had_error,
            )
            for r in results
        ]

    return summarize_english(testset_path, results, any_mock=detected_mock)


def summarize_english(
    testset_path: Path, results: Sequence[EnglishRowResult], *, any_mock: bool
) -> EnglishSummary:
    real_results = [r for r in results if not r.is_mock]
    mock_excluded = len(results) - len(real_results)

    total_real = len(real_results)
    top1_correct = sum(1 for r in real_results if r.top1_hit)
    topk_correct = sum(1 for r in real_results if r.topk_hit)
    errors = sum(1 for r in results if r.had_error)
    real_latencies = [r.latency_ms for r in real_results]

    by_kind: dict[str, list[EnglishRowResult]] = defaultdict(list)
    for r in results:
        by_kind[r.kind].append(r)

    per_kind: dict[str, dict[str, float | int | bool | None]] = {}
    for kind in sorted(by_kind):
        items = by_kind[kind]
        kind_mock = any(r.is_mock for r in items)
        kind_errors = sum(1 for r in items if r.had_error)
        if kind_mock:
            # Never report mock accuracy as a score.
            per_kind[kind] = {
                "top1_correct": None,
                "topk_correct": None,
                "total": len(items),
                "errors": kind_errors,
                "top1_pct": None,
                "topk_pct": None,
                "mean_ms": round(statistics.mean(r.latency_ms for r in items), 3),
                "p95_ms": round(percentile([r.latency_ms for r in items], 95.0), 3),
                "is_mock": True,
            }
        else:
            t1 = sum(1 for r in items if r.top1_hit)
            tk = sum(1 for r in items if r.topk_hit)
            per_kind[kind] = {
                "top1_correct": t1,
                "topk_correct": tk,
                "total": len(items),
                "errors": kind_errors,
                "top1_pct": round(100.0 * t1 / len(items), 2),
                "topk_pct": round(100.0 * tk / len(items), 2),
                "mean_ms": round(statistics.mean(r.latency_ms for r in items), 3),
                "p95_ms": round(percentile([r.latency_ms for r in items], 95.0), 3),
                "is_mock": False,
            }

    return EnglishSummary(
        testset_path=str(testset_path),
        total=total_real,
        mock_rows_excluded=mock_excluded,
        top1_correct=top1_correct,
        topk_correct=topk_correct,
        errors=errors,
        top1_pct=round(100.0 * top1_correct / total_real, 2) if total_real else None,
        topk_pct=round(100.0 * topk_correct / total_real, 2) if total_real else None,
        mean_ms=round(statistics.mean(real_latencies), 3) if real_latencies else 0.0,
        p50_ms=round(percentile(real_latencies, 50.0), 3),
        p95_ms=round(percentile(real_latencies, 95.0), 3),
        is_mock=any_mock,
        per_kind=per_kind,
    )


def format_english_markdown(
    summary: EnglishSummary,
    *,
    model_label: str,
    dict_label: str,
    host_load: HostLoadInfo,
    run_date: str | None = None,
) -> str:
    today = run_date or date.today().isoformat()
    title = (
        f"# English scoring report — MOCK RESULT, NOT A REAL SCORE ({today})"
        if summary.is_mock
        else f"# English scoring report ({today})"
    )
    lines = [title, ""]
    if summary.is_mock:
        lines.extend(
            [
                "> **MOCK RESULT — NOT A REAL MODEL SCORE.** Next-word queries ran against a mock server to verify the pipeline only; next-word accuracy is reported as `n/a (mock)` and excluded from Overall.",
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

    overall_scope = (
        f"real rows only, excluding {summary.mock_rows_excluded} mock row(s)"
        if summary.mock_rows_excluded
        else "all rows"
    )
    top1_str = (
        f"**{summary.top1_correct}/{summary.total} ({summary.top1_pct:.2f}%)** ({overall_scope})"
        if summary.top1_pct is not None
        else "**n/a (no real rows)**"
    )
    topk_str = (
        f"**{summary.topk_correct}/{summary.total} ({summary.topk_pct:.2f}%)** ({overall_scope})"
        if summary.topk_pct is not None
        else "**n/a (no real rows)**"
    )

    lines.extend(
        [
            f"- Test set: `{summary.testset_path}`",
            f"- Frequency dictionary: `{dict_label}`",
            f"- Next-word model: `{model_label}`",
            f"- Host load: `{host_load.load_1m:.2f}, {host_load.load_5m:.2f}, {host_load.load_15m:.2f}` on `{host_load.cpu_count}` cores",
            f"- Overall Top-1: {top1_str}",
            f"- Overall Top-K: {topk_str}",
            f"- Server HTTP errors: **{summary.errors}**",
            f"- Real-row latency (Python reference lookup, not IME C++ speed): mean **{summary.mean_ms:.3f} ms**, p50 **{summary.p50_ms:.3f} ms**, p95 **{summary.p95_ms:.3f} ms**",
            "",
            "| Kind | Top-1 | Top-K | Total | Top-1 % | Top-K % | Mean ms | p95 ms | Note |",
            "| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |",
        ]
    )
    for kind, info in summary.per_kind.items():
        if info["is_mock"]:
            lines.append(
                f"| {kind} | n/a (mock) | n/a (mock) | {info['total']} | "
                f"n/a (mock) | n/a (mock) | {info['mean_ms']:.3f} | {info['p95_ms']:.3f} | MOCK (not a real score) |"
            )
        else:
            note = (
                "Python reference lookup (not IME C++ speed)"
                if kind in ("completion", "typo")
                else "llama-server model"
            )
            lines.append(
                f"| {kind} | {info['top1_correct']} | {info['topk_correct']} | {info['total']} | "
                f"{info['top1_pct']:.2f}% | {info['topk_pct']:.2f}% | {info['mean_ms']:.3f} | {info['p95_ms']:.3f} | {note} |"
            )
    lines.append("")
    return "\n".join(lines)


def _run(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--testset", type=Path, required=True, help="Path to english.tsv")
    ap.add_argument(
        "--freq-dict",
        type=Path,
        required=True,
        help="SymSpell frequency dictionary (word<space>freq)",
    )
    ap.add_argument(
        "--personal-dict",
        type=Path,
        help="Optional personal English word list (one word per line)",
    )
    ap.add_argument("--model", type=Path, help="SmolLM2 GGUF model path for next-word")
    ap.add_argument("--llama-server", type=Path, default=DEFAULT_LLAMA_SERVER)
    ap.add_argument("--server-url", help="Already-running llama-server URL for next-word")
    ap.add_argument(
        "--model-label",
        help="Label to print in the report (required with --server-url if /props does not report a model)",
    )
    ap.add_argument(
        "--mock-next-word",
        action="store_true",
        help="Run a local loopback mock HTTP server for next-word (result is labelled MOCK)",
    )
    ap.add_argument(
        "--mark-mock",
        action="store_true",
        help="Label --server-url results as MOCK (not a real model score)",
    )
    ap.add_argument("--top-k", type=int, default=5)
    ap.add_argument("--top-k-next-word", type=int, default=3)
    ap.add_argument("--ctx-size", type=int, default=256)
    ap.add_argument("--threads", type=int, default=4)
    ap.add_argument("--request-timeout", type=float, default=30.0)
    ap.add_argument("--busy-load-threshold", type=float, default=None)
    ap.add_argument("--out", type=Path, help="Markdown report output path")
    ap.add_argument("--out-json", type=Path, help="Optional JSON summary output path")
    args = ap.parse_args(argv)

    try:
        rows = load_english_testset(args.testset)
    except (ValueError, OSError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2

    has_next_word = any(r.kind == "next-word" for r in rows)

    symspell = SymSpellIndex(max_edit_distance=2)
    symspell.load_frequency_file(args.freq_dict)
    if args.personal_dict:
        symspell.load_personal_file(args.personal_dict)
    symspell.build()

    next_word_is_mock = bool(args.mock_next_word or args.mark_mock)
    model_label = "none"
    host_load = sample_host_load(args.busy_load_threshold)

    if has_next_word and not args.mock_next_word and not args.server_url and not args.model:
        ap.error(
            "english.tsv contains next-word rows: pass --model, --server-url, or --mock-next-word"
        )

    for out_path in (args.out, args.out_json):
        if out_path is not None and out_path.is_file():
            out_path.unlink()

    if args.mock_next_word:
        model_label = args.model_label or "MOCK local HTTP server (not a real model)"
        canned = {
            "thank you very": "much",
            "see you": "tomorrow",
            "good": "morning",
            "looking forward": "to",
        }
        with _MockNextWordServer(canned) as mock_srv:
            with LlamaServerClient(server_url=mock_srv.url) as client:
                summary = evaluate_english(
                    rows,
                    symspell=symspell,
                    llama_client=client,
                    testset_path=args.testset,
                    top_k=args.top_k,
                    top_k_next_word=args.top_k_next_word,
                    next_word_is_mock=True,
                )
    elif has_next_word:
        with LlamaServerClient(
            server_url=args.server_url,
            llama_server=args.llama_server,
            model_path=args.model,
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
                assert args.model is not None
                model_label = args.model.name

            summary = evaluate_english(
                rows,
                symspell=symspell,
                llama_client=client,
                testset_path=args.testset,
                top_k=args.top_k,
                top_k_next_word=args.top_k_next_word,
                next_word_is_mock=next_word_is_mock,
            )
    else:
        summary = evaluate_english(
            rows,
            symspell=symspell,
            llama_client=None,
            testset_path=args.testset,
            top_k=args.top_k,
            top_k_next_word=args.top_k_next_word,
            next_word_is_mock=False,
        )

    end_load = sample_host_load(args.busy_load_threshold)
    if end_load.load_1m > host_load.load_1m:
        host_load = end_load

    report_md = format_english_markdown(
        summary,
        model_label=model_label,
        dict_label=args.freq_dict.name,
        host_load=host_load,
    )
    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(report_md, encoding="utf-8")

    if args.out_json:
        args.out_json.parent.mkdir(parents=True, exist_ok=True)
        payload = {
            "testset": summary.testset_path,
            "model": model_label,
            "is_mock": summary.is_mock,
            "host_load": {
                "load_1m": host_load.load_1m,
                "load_5m": host_load.load_5m,
                "load_15m": host_load.load_15m,
                "cpu_count": host_load.cpu_count,
                "is_busy": host_load.is_busy,
            },
            "total": summary.total,
            "mock_rows_excluded": summary.mock_rows_excluded,
            "top1_correct": summary.top1_correct,
            "topk_correct": summary.topk_correct,
            "errors": summary.errors,
            "top1_pct": summary.top1_pct,
            "topk_pct": summary.topk_pct,
            "mean_ms": summary.mean_ms,
            "p50_ms": summary.p50_ms,
            "p95_ms": summary.p95_ms,
            "per_kind": summary.per_kind,
        }
        args.out_json.write_text(
            json.dumps(payload, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8",
        )

    if summary.is_mock:
        print("*** MOCK RESULT — NOT A REAL MODEL SCORE (next-word used a mock server) ***")
    if host_load.is_busy:
        print(
            f"NOTE: measured on a busy Mac, not a speed result "
            f"(load {host_load.load_1m:.2f}/{host_load.load_5m:.2f}/{host_load.load_15m:.2f} on {host_load.cpu_count} cores)"
        )
    if summary.top1_pct is not None and summary.topk_pct is not None:
        scope = (
            f"real rows only, excluding {summary.mock_rows_excluded} mock"
            if summary.mock_rows_excluded
            else "all rows"
        )
        print(
            f"[English] ({scope}) Top-1: {summary.top1_correct}/{summary.total} ({summary.top1_pct:.2f}%), "
            f"Top-K: {summary.topk_correct}/{summary.total} ({summary.topk_pct:.2f}%)"
        )
    else:
        print("[English] Overall: n/a (no real rows)")

    for kind, info in summary.per_kind.items():
        if info["is_mock"]:
            print(
                f"  - {kind} [MOCK]: n/a (mock) ({info['total']} rows, mean {info['mean_ms']:.3f}ms)"
            )
        else:
            print(
                f"  - {kind}: Top-1 {info['top1_correct']}/{info['total']} ({info['top1_pct']:.2f}%), "
                f"Top-K {info['topk_correct']}/{info['total']} ({info['topk_pct']:.2f}%), "
                f"mean {info['mean_ms']:.3f}ms"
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
