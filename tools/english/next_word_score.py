#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Scores English next-word models on everyday lines and paper passages (all
papers, and computer science papers), asking the model exactly the way the app
does.

For every scored word the text before it (up to 128 characters, ending with
the space after the previous word) goes through the rules of
english/next_word.cc (BuildNextWordPrompt), is sent with the <|endoftext|>
prefix to the runtime's llama-server as one-token request with the 20 most
likely tokens (zenz_scorer/llama_http_client.cc), and the rows are picked
with the rules of PickNextWords (whole words from the English word list,
after a space only tokens that start with their own space, no duplicates).

Reported per test set: top-1, top-3 (what the app shows), top-5, the share of
scored words in the word list, an estimate of keystrokes saved, request time,
and the server's memory.

Keystrokes saved: a word shown in the top 3 is taken with two keys (Tab or
down arrow, then Enter or its number) instead of typing its letters, so it
saves len(word) - 2 keys when that is positive; the total is divided by the
keys needed to type the scored words and their spaces.

Usage:
  python3 tools/english/next_word_score.py \\
      --server ~/ime/models/zenz-runtime-llama-v0.7.0/llama-server \\
      --words ~/ime/user-dicts/frequency_dictionary_en_82_765.txt \\
      --everyday EVERYDAY.txt --papers PAPERS.tsv [--cs CS.tsv] \\
      --model today=PATH/smollm2-135m-Q8_0.gguf [--model new=PATH/other.gguf] \\
      [--json OUT.json] [--markdown OUT.md]

Only the standard library is used. The server listens on 127.0.0.1 on a free
port with a random key, runs in a temporary folder, and is stopped at the end.
"""

from __future__ import annotations

import argparse
from dataclasses import asdict, dataclass, field
import json
import math
import os
from pathlib import Path
import re
import secrets
import socket
import statistics
import subprocess
import sys
import tempfile
import time
from typing import Iterable, Sequence
import urllib.request

# Keep in step with src/english/next_word.{h,cc}, src/zenz_scorer/main_posix.cc
# and src/zenz_scorer/llama_http_client.cc.
CONTEXT_CHARS = 128
N_PROBS = 20
APP_ROWS = 3
SCORED_ROWS = 5
PROMPT_PREFIX = "<|endoftext|>"
CONTEXT_SIZE = 256
THREADS = 4
PICK_KEYS = 2
PAPER_TARGETS_PER_PASSAGE = 8
PAPER_MIN_CONTEXT_CHARS = 40

_TOKEN_RE = re.compile(r"\S+")
_TRAILING = ".,;:!?\")]}"
_SENTENCE_MARKS = ",.!?;:"
_TYPED_WORD_RE = re.compile(r"[A-Za-z][A-Za-z'-]*")


# ---------------------------------------------------------------------------
# The app's rules
# ---------------------------------------------------------------------------


def load_words(path: Path) -> set[str]:
    words = set()
    with open(path, encoding="utf-8-sig") as f:
        for line in f:
            parts = line.split()
            if parts:
                words.add(parts[0].lower())
    return words


def is_word(text: str) -> bool:
    """english/next_word.cc IsWord: ASCII letters and apostrophes, starting
    with a letter, not ending with an apostrophe."""
    return (bool(text) and text[0].isascii() and text[0].isalpha() and not text.endswith("'")
            and all(c.isascii() and (c.isalpha() or c == "'") for c in text))


def is_known(word: str, words: set[str]) -> bool:
    """EnglishEngine::IsKnown: listed, or listed without a final 's."""
    lower = word.lower()
    return lower in words or (lower.endswith("'s") and lower[:-2] in words)


def build_prompt(text: str) -> tuple[str, bool] | None:
    """english::BuildNextWordPrompt: (prompt text, after_space) or None."""
    context = text[-CONTEXT_CHARS:]
    context = "".join(c if c == "\n" or not (ord(c) < 0x20 or ord(c) == 0x7F) else " " for c in context)
    context = context.replace("<|", "< ")
    if not context or not any(c.isascii() and c.isalpha() for c in context):
        return None
    last = context[-1]
    if last in " \t\n":
        context = context[:-1]
        if not context or context[-1] in " \t\n":
            return None
        return context, True
    if last not in _SENTENCE_MARKS or len(context) < 2 or not (
            context[-2].isascii() and context[-2].isalnum()):
        return None
    return context, False


def pick(tokens: Iterable[str], after_space: bool, words: set[str], rows: int = SCORED_ROWS) -> list[str]:
    """english::PickNextWords, returning the word of each row."""
    picked: list[str] = []
    for token in tokens:
        spaced = token.startswith(" ")
        if after_space and not spaced:
            continue
        word = token[1:] if spaced else token
        if not is_word(word) or not is_known(word, words) or any(p.lower() == word.lower() for p in picked):
            continue
        picked.append(word)
        if len(picked) == rows:
            break
    return picked


def request_body(prompt: str) -> dict:
    """The body llama_http_client.cc BuildJsonBody sends for next tokens."""
    return {"prompt": PROMPT_PREFIX + prompt, "n_predict": 1, "n_probs": N_PROBS,
            "temperature": 0.0, "top_k": 1, "top_p": 1.0, "stream": False, "cache_prompt": True}


# ---------------------------------------------------------------------------
# Test cases
# ---------------------------------------------------------------------------


@dataclass(frozen=True)
class Case:
    set_name: str
    item: int
    context: str
    expected: str


def word_targets(text: str) -> list[tuple[str, str]]:
    """(context ending with a space, expected word) for each word the app
    would be asked for: a whole word after a space that follows a typed word."""
    out = []
    matches = list(_TOKEN_RE.finditer(text))
    for prev, match in zip(matches, matches[1:]):
        if text[match.start() - 1] != " ":
            continue
        # The app asks only after a word typed in English mode (letters,
        # apostrophes, hyphens), alone or with one mark straight after it.
        previous = prev.group()
        core = previous[:-1] if previous[-1] in _SENTENCE_MARKS else previous
        if not _TYPED_WORD_RE.fullmatch(core):
            continue
        expected = match.group().rstrip(_TRAILING)
        if not is_word(expected):
            continue
        out.append((text[:match.start()], expected))
    return out


def spread(items: Sequence, count: int) -> list:
    """Up to `count` items evenly spread, first and last included."""
    if len(items) <= count:
        return list(items)
    if count == 1:
        return [items[0]]
    return [items[round(k * (len(items) - 1) / (count - 1))] for k in range(count)]


def read_everyday(path: Path) -> list[str]:
    with open(path, encoding="utf-8") as f:
        return [line.rstrip("\n") for line in f if line.strip() and not line.startswith("#")]


def read_papers(path: Path) -> list[tuple[str, str, str]]:
    rows = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            doc_id, source, passage = line.rstrip("\n").split("\t")
            rows.append((doc_id, source, passage))
    return rows


def everyday_cases(lines: Sequence[str]) -> list[Case]:
    return [Case("everyday", i, c, e) for i, line in enumerate(lines) for c, e in word_targets(line)]


def paper_cases(rows: Sequence[tuple[str, str, str]], name: str = "papers") -> list[Case]:
    cases = []
    for i, (_, _, passage) in enumerate(rows):
        targets = [t for t in word_targets(passage) if len(t[0]) >= PAPER_MIN_CONTEXT_CHARS]
        cases.extend(Case(name, i, c, e) for c, e in spread(targets, PAPER_TARGETS_PER_PASSAGE))
    return cases


# ---------------------------------------------------------------------------
# Server
# ---------------------------------------------------------------------------


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def rss_mb(pid: int) -> float | None:
    try:
        out = subprocess.run(["ps", "-o", "rss=", "-p", str(pid)], capture_output=True,
                             text=True, check=True).stdout.strip()
        return int(out) / 1024 if out else None
    except (subprocess.CalledProcessError, ValueError):
        return None


class Server:
    """llama-server with the app's flags, its own port, key and temp folder."""

    def __init__(self, server: Path, model: Path, threads: int = THREADS) -> None:
        self.server, self.model, self.threads = Path(server), Path(model), threads
        self.proc: subprocess.Popen | None = None
        self.port = 0
        self.key = ""
        self.tmp: tempfile.TemporaryDirectory | None = None
        self.load_seconds = 0.0

    def __enter__(self) -> "Server":
        self.tmp = tempfile.TemporaryDirectory(prefix="next-word-score-")
        self.port = free_port()
        self.key = secrets.token_hex(16)
        log = open(Path(self.tmp.name) / "server.log", "wb")
        started = time.monotonic()
        self.proc = subprocess.Popen(
            [str(self.server), "-m", str(self.model), "-c", str(CONTEXT_SIZE), "-t", str(self.threads),
             "--cache-ram", "0", "--host", "127.0.0.1", "--port", str(self.port), "--api-key", self.key],
            cwd=self.tmp.name, stdout=subprocess.DEVNULL, stderr=log,
            env={**os.environ, "HOME": self.tmp.name, "TMPDIR": self.tmp.name})
        log.close()
        deadline = time.monotonic() + 120
        while True:
            try:
                self.post({"prompt": PROMPT_PREFIX + "Thank you very", "n_predict": 1, "n_probs": N_PROBS})
                break
            except Exception:
                if time.monotonic() > deadline or self.proc.poll() is not None:
                    self.__exit__()
                    raise RuntimeError("llama-server did not start")
                time.sleep(0.2)
        self.load_seconds = time.monotonic() - started
        return self

    def post(self, body: dict) -> dict:
        request = urllib.request.Request(
            f"http://127.0.0.1:{self.port}/completion", data=json.dumps(body).encode(),
            headers={"Content-Type": "application/json", "Authorization": f"Bearer {self.key}"})
        with urllib.request.urlopen(request, timeout=30) as response:
            return json.load(response)

    def next_tokens(self, prompt: str) -> list[str]:
        result = self.post(request_body(prompt))
        probs = result.get("completion_probabilities") or [{}]
        return [t["token"] for t in probs[0].get("top_logprobs", [])]

    def __exit__(self, *args: object) -> None:
        if self.proc is not None and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        if self.tmp is not None:
            self.tmp.cleanup()
            self.tmp = None


# ---------------------------------------------------------------------------
# Scoring
# ---------------------------------------------------------------------------


@dataclass
class SetScore:
    cases: int
    top1: float
    top3: float
    top5: float
    in_word_list: float
    keystrokes_saved: float
    ranks: list[int] = field(repr=False, default_factory=list)  # -1 = not in the top 5


def summarize(cases: Sequence[Case], ranks: Sequence[int], words: set[str]) -> SetScore:
    n = len(cases)
    saved = sum(max(0, len(c.expected) - PICK_KEYS) for c, r in zip(cases, ranks) if 0 <= r < APP_ROWS)
    keys = sum(len(c.expected) + 1 for c in cases)
    return SetScore(
        cases=n,
        top1=sum(r == 0 for r in ranks) / n,
        top3=sum(0 <= r < 3 for r in ranks) / n,
        top5=sum(0 <= r < 5 for r in ranks) / n,
        in_word_list=sum(is_known(c.expected, words) for c in cases) / n,
        keystrokes_saved=saved / keys,
        ranks=list(ranks),
    )


def rank_of(expected: str, rows: Sequence[str]) -> int:
    return rows.index(expected) if expected in rows else -1


@dataclass
class ModelScore:
    label: str
    model: str
    model_bytes: int
    sets: dict[str, SetScore]
    median_ms: float
    p95_ms: float
    load_seconds: float
    rss_mb_loaded: float | None
    rss_mb_peak: float | None


def score_model(label: str, model: Path, server: Path, words: set[str],
                case_sets: dict[str, list[Case]], threads: int = THREADS) -> ModelScore:
    times: list[float] = []
    sets: dict[str, SetScore] = {}
    with Server(server, model, threads) as srv:
        rss_loaded = rss_mb(srv.proc.pid)
        rss_peak = rss_loaded
        for name, cases in case_sets.items():
            ranks = []
            for i, case in enumerate(cases):
                built = build_prompt(case.context)
                if built is None:
                    ranks.append(-1)
                    continue
                prompt, after_space = built
                start = time.perf_counter()
                tokens = srv.next_tokens(prompt)
                times.append((time.perf_counter() - start) * 1000)
                ranks.append(rank_of(case.expected, pick(tokens, after_space, words)))
                if i % 500 == 0:
                    now = rss_mb(srv.proc.pid)
                    if now is not None and (rss_peak is None or now > rss_peak):
                        rss_peak = now
            sets[name] = summarize(cases, ranks, words)
        now = rss_mb(srv.proc.pid)
        if now is not None and (rss_peak is None or now > rss_peak):
            rss_peak = now
        load_seconds = srv.load_seconds
    times.sort()
    return ModelScore(label, str(model), model.stat().st_size, sets, statistics.median(times),
                      times[int(0.95 * (len(times) - 1))], load_seconds, rss_loaded, rss_peak)


def sign_test(new_ranks: Sequence[int], old_ranks: Sequence[int], rows: int = APP_ROWS) -> tuple[int, int, float]:
    """(cases only the new model gets in the top `rows`, cases only the old
    one gets, one-sided p-value that the new model is not better)."""
    gained = sum(0 <= n < rows and not 0 <= o < rows for n, o in zip(new_ranks, old_ranks))
    lost = sum(0 <= o < rows and not 0 <= n < rows for n, o in zip(new_ranks, old_ranks))
    total = gained + lost
    if total == 0:
        return 0, 0, 1.0
    p = sum(math.comb(total, k) for k in range(gained, total + 1)) / 2 ** total
    return gained, lost, p


def compare_set(new: SetScore, old: SetScore, alpha: float = 0.05) -> tuple[str, int, int, float]:
    """'better' only if top-3 is higher and the paired sign test agrees."""
    gained, lost, p_better = sign_test(new.ranks, old.ranks)
    _, _, p_worse = sign_test(old.ranks, new.ranks)
    if new.top3 > old.top3 and p_better < alpha:
        return "better", gained, lost, p_better
    if new.top3 < old.top3 and p_worse < alpha:
        return "worse", gained, lost, p_better
    return "no clear difference", gained, lost, p_better


def verdict(cs: str, papers: str, everyday: str) -> str:
    """The new model against today's, from the result on each test set.

    BETTER ON ALL: better on computer science, all papers and everyday text;
    it could replace today's model. BETTER ON CS: better on computer science
    and not worse on everyday text; worth a setting (general / computer
    science model) with today's model as the default. Otherwise NOT BETTER.
    """
    if cs == "better" and papers == "better" and everyday == "better":
        return "BETTER ON ALL: could replace today's model"
    if cs == "better" and everyday != "worse":
        return "BETTER ON CS: worth a setting (general / computer science model); today's stays the default"
    if cs == "better":
        return "NOT BETTER: better on computer science but worse on everyday text; keep today's model"
    return "NOT BETTER: no clear gain on computer science; keep today's model"


def format_markdown(scores: Sequence[ModelScore], case_sets: dict[str, list[Case]]) -> str:
    lines = ["| Model | Set | Words | Top-1 | Top-3 | Top-5 | In word list | Keys saved |",
             "| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |"]
    for s in scores:
        for name, r in s.sets.items():
            lines.append(f"| {s.label} | {name} | {r.cases} | {r.top1:.1%} | {r.top3:.1%} | {r.top5:.1%} "
                         f"| {r.in_word_list:.1%} | {r.keystrokes_saved:.1%} |")
    lines += ["", "| Model | File | Median request | p95 | Start | Memory after load | Peak memory |",
              "| --- | ---: | ---: | ---: | ---: | ---: | ---: |"]
    for s in scores:
        rss = lambda v: f"{v:.0f} MB" if v is not None else "n/a"  # noqa: E731
        lines.append(f"| {s.label} | {s.model_bytes / 1e6:.1f} MB | {s.median_ms:.1f} ms | {s.p95_ms:.1f} ms "
                     f"| {s.load_seconds:.1f} s | {rss(s.rss_mb_loaded)} | {rss(s.rss_mb_peak)} |")
    return "\n".join(lines)


def build_case_sets(everyday: Path | None, papers: Path | None, cs: Path | None = None) -> dict[str, list[Case]]:
    sets: dict[str, list[Case]] = {}
    if cs:
        sets["cs"] = paper_cases(read_papers(cs), "cs")
    if papers:
        sets["papers"] = paper_cases(read_papers(papers))
    if everyday:
        sets["everyday"] = everyday_cases(read_everyday(everyday))
    return sets


def to_json(scores: Sequence[ModelScore]) -> list[dict]:
    return [asdict(s) for s in scores]


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--server", required=True, type=Path)
    parser.add_argument("--words", required=True, type=Path)
    parser.add_argument("--everyday", type=Path)
    parser.add_argument("--papers", type=Path)
    parser.add_argument("--cs", type=Path, help="computer science passages (same format as --papers)")
    parser.add_argument("--model", action="append", required=True, help="LABEL=PATH")
    parser.add_argument("--threads", type=int, default=THREADS)
    parser.add_argument("--json", type=Path)
    parser.add_argument("--markdown", type=Path)
    args = parser.parse_args(argv)

    words = load_words(args.words)
    case_sets = build_case_sets(args.everyday, args.papers, args.cs)
    scores = []
    for spec in args.model:
        label, _, path = spec.partition("=")
        scores.append(score_model(label, Path(path), args.server, words, case_sets, args.threads))
    table = format_markdown(scores, case_sets)
    print(table)
    if args.json:
        args.json.write_text(json.dumps(to_json(scores)) + "\n")
    if args.markdown:
        args.markdown.write_text(table + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
