#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Scores a next-word model on src/data/english/next_word_test.tsv.

Starts the bundled llama-server with the given GGUF model on 127.0.0.1, sends
each line the same request the English scorer sends (one token, the 20 most
likely tokens with their log probabilities), picks up to 3 words with the same
rules as src/english/next_word.cc, and reports top-1 and top-3 accuracy and
the request time.

Usage:
  tools/english/eval_next_word.py --server PATH/llama-server \
      --model PATH/model.gguf --words PATH/frequency_dictionary_en_82_765.txt

Only the standard library is used. Nothing leaves the machine: the server
listens on 127.0.0.1 and the script talks only to it.
"""

import argparse
import json
import os
import secrets
import socket
import statistics
import subprocess
import sys
import time
import urllib.request

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEFAULT_TESTS = os.path.join(REPO, "src", "data", "english", "next_word_test.tsv")

# Keep in step with src/english/next_word.cc and the scorer.
N_PROBS = 20
MAX_ROWS = 3
MAX_CONTEXT_CHARS = 128


def load_words(path):
    words = set()
    with open(path, encoding="utf-8-sig") as f:
        for line in f:
            parts = line.split()
            if parts:
                words.add(parts[0].lower())
    return words


def build_prompt(context):
    """Returns (prompt, after_space) as the C++ does."""
    context = context[-MAX_CONTEXT_CHARS:]
    after_space = context.endswith((" ", "\t", "\n"))
    return context.rstrip(" \t\n"), after_space


def is_word(text):
    if not text or not text[0].isascii() or not text[0].isalpha():
        return False
    return all(c.isascii() and (c.isalpha() or c == "'") for c in text) and not text.endswith("'")


def pick(tokens, after_space, words):
    """tokens: list of token strings in model order."""
    rows = []
    seen = set()
    for token in tokens:
        if after_space:
            if not token.startswith(" ") or token.startswith("  "):
                continue
            word = token[1:]
        else:
            word = token[1:] if token.startswith(" ") and not token.startswith("  ") else token
        if not is_word(word) or word.lower() not in words or word.lower() in seen:
            continue
        seen.add(word.lower())
        rows.append(word)
        if len(rows) == MAX_ROWS:
            break
    return rows


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def post(port, key, body):
    request = urllib.request.Request(
        f"http://127.0.0.1:{port}/completion",
        data=json.dumps(body).encode(),
        headers={"Content-Type": "application/json", "Authorization": f"Bearer {key}"},
    )
    with urllib.request.urlopen(request, timeout=30) as response:
        return json.load(response)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--server", required=True)
    parser.add_argument("--model", required=True)
    parser.add_argument("--words", required=True)
    parser.add_argument("--tests", default=DEFAULT_TESTS)
    parser.add_argument("--threads", type=int, default=4)
    parser.add_argument("--show-misses", action="store_true")
    parser.add_argument("--prefix", default="<|endoftext|>")
    args = parser.parse_args()

    words = load_words(args.words)
    tests = []
    with open(args.tests, encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            context, expected = line.rstrip("\n").split("\t")
            tests.append((context, expected))

    port = free_port()
    key = secrets.token_hex(16)
    server = subprocess.Popen(
        [args.server, "-m", args.model, "-c", "256", "-t", str(args.threads),
         "--cache-ram", "0", "--host", "127.0.0.1", "--port", str(port), "--api-key", key],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        deadline = time.time() + 120
        while True:
            try:
                post(port, key, {"prompt": "Hello", "n_predict": 1})
                break
            except Exception:
                if time.time() > deadline or server.poll() is not None:
                    sys.exit("llama-server did not start")
                time.sleep(0.25)

        top1 = top3 = 0
        times = []
        misses = []
        for context, expected in tests:
            prompt, after_space = build_prompt(context)
            body = {"prompt": args.prefix + prompt, "n_predict": 1, "n_probs": N_PROBS,
                    "temperature": 0.0, "top_k": 1, "stream": False, "cache_prompt": True}
            start = time.perf_counter()
            result = post(port, key, body)
            times.append((time.perf_counter() - start) * 1000)
            probs = result.get("completion_probabilities") or [{}]
            tokens = [t["token"] for t in probs[0].get("top_logprobs", [])]
            rows = pick(tokens, after_space, words)
            if rows[:1] == [expected]:
                top1 += 1
            if expected in rows:
                top3 += 1
            else:
                misses.append((context, expected, rows))

        n = len(tests)
        times.sort()
        print(f"model: {os.path.basename(args.model)} ({os.path.getsize(args.model):,} bytes)")
        print(f"lines: {n}  top-1: {top1 / n:.1%}  top-3: {top3 / n:.1%}")
        print(f"request ms: median {statistics.median(times):.1f}  "
              f"p95 {times[int(0.95 * (n - 1))]:.1f}  max {times[-1]:.1f}")
        if args.show_misses:
            for context, expected, rows in misses:
                print(f"  miss: {context!r} -> {expected!r}, got {rows}")
    finally:
        server.terminate()
        server.wait()


if __name__ == "__main__":
    main()
