#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Load time, peak memory and conversion latency of one GGUF on llama-server.

Japanese (default): Zenz prompt of the app, rows of the evaluation set with
readings of about 5, 15 and 30 kana; each request generates exactly as many
tokens as the expected text has in that model's tokenizer (ignore_eos), so
every model produces an answer of the same length; 15 kana are also timed
with 24 characters of left context (the app's default). Greedy, cache_prompt on,
like src/zenz_scorer/llama_http_client.cc. Also a typing run where the
reading grows by one kana per request (prefix reuse).

English (--english): next-word request of the app (n_predict 1, n_probs 20)
on made-up English text.

Usage:
  python3 bench_speed.py --server LLAMA_SERVER --model M.gguf --label NAME \
      --eval eval.tsv --out result.json [--runs 50] [--english] [--prefix STR]
"""

from __future__ import annotations

import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from common import Server, load_eval, pct, zenz_prompt  # noqa: E402

BUCKETS = {5: (4, 6), 15: (13, 17), 30: (26, 34)}

ENGLISH_TEXT = [
    "Thank you very", "I will see you", "Could you please send me the",
    "The meeting has been moved to", "Let me know if you have any",
    "I am looking forward to", "We need to finish the report before the",
    "She said that she would be late because the", "Happy birthday, I hope you have a",
    "Can we talk about this", "The weather today is", "I think we should",
    "Please find attached the", "It was nice to meet you at the",
    "Sorry for the late reply, I was", "Do you want to grab lunch",
    "The train was delayed by about", "My favourite kind of music is",
    "If it rains tomorrow we will", "He has been working on the new",
]


def timing_summary(samples):
    wall = [s["wall_ms"] for s in samples]
    srv = [s["prompt_ms"] + s["predicted_ms"] for s in samples]
    return {
        "n": len(samples),
        "wall_p50_ms": pct(wall, 50), "wall_p95_ms": pct(wall, 95),
        "server_p50_ms": pct(srv, 50), "server_p95_ms": pct(srv, 95),
        "prompt_tokens_mean": sum(s["prompt_n"] + s["cache_n"] for s in samples) / len(samples),
        "output_tokens_mean": sum(s["predicted_n"] for s in samples) / len(samples),
        "cache_n_mean": sum(s["cache_n"] for s in samples) / len(samples),
    }


def one(server, prompt, n_predict, **extra):
    body = {"prompt": prompt, "n_predict": n_predict, "temperature": 0.0,
            "top_k": 1, "top_p": 1.0, "stream": False, "cache_prompt": True}
    body.update(extra)
    d, wall = server.post("/completion", body)
    t = d.get("timings", {})
    return {"wall_ms": wall, "prompt_ms": t.get("prompt_ms", 0.0),
            "predicted_ms": t.get("predicted_ms", 0.0),
            "prompt_n": t.get("prompt_n", 0), "predicted_n": t.get("predicted_n", 0),
            "cache_n": t.get("cache_n", 0), "content": d.get("content", "")}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--server", required=True)
    ap.add_argument("--model", required=True)
    ap.add_argument("--label", required=True)
    ap.add_argument("--eval", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--runs", type=int, default=50)
    ap.add_argument("--english", action="store_true")
    ap.add_argument("--prefix", default="", help="English prompt prefix")
    args = ap.parse_args(argv)

    result = {"label": args.label, "model": args.model,
              "model_bytes": os.path.getsize(args.model)}
    srv = Server(args.server, args.model)
    result["load_s"] = srv.load_s
    rss_samples = []
    try:
        if args.english:
            one(srv, args.prefix + "Hello", 1, n_probs=20)
            samples = []
            for i in range(args.runs):
                text = ENGLISH_TEXT[i % len(ENGLISH_TEXT)]
                samples.append(one(srv, args.prefix + text, 1, n_probs=20))
            rss_samples.append(srv.rss_now_mb())
            result["next_word"] = timing_summary(samples)
        else:
            rows = load_eval(args.eval)
            for r, _, _ in rows[:3]:  # warm-up, not counted
                one(srv, zenz_prompt(r), 8, ignore_eos=True)
            for target, (lo, hi) in BUCKETS.items():
                pool = [x for x in rows if lo <= len(x[0]) <= hi]
                samples = []
                for i in range(args.runs):
                    reading, expected, _ = pool[i % len(pool)]
                    n = max(1, srv.n_tokens(expected))
                    samples.append(one(srv, zenz_prompt(reading), n,
                                       ignore_eos=True))
                rss_samples.append(srv.rss_now_mb())
                s = timing_summary(samples)
                s["rows_in_pool"] = len(pool)
                s["reading_chars_mean"] = sum(len(x[0]) for x in pool) / len(pool)
                result[f"kana_{target}"] = s
            # 15 kana with 24 characters of left context (app default, 1007).
            pool = [x for x in rows if 13 <= len(x[0]) <= 17]
            ctx_pool = [x[1] for x in rows if len(x[1]) >= 24]
            samples = []
            for i in range(args.runs):
                reading, expected, _ = pool[i % len(pool)]
                left = ctx_pool[i % len(ctx_pool)][-24:]
                n = max(1, srv.n_tokens(expected))
                samples.append(one(srv, zenz_prompt(reading, left), n,
                                   ignore_eos=True))
            result["kana_15_ctx24"] = timing_summary(samples)
            # Typing: the reading grows by one kana per request.
            pool = [x for x in rows if 13 <= len(x[0]) <= 17][:5]
            samples = []
            for reading, expected, _ in pool:
                n_full = max(1, srv.n_tokens(expected))
                for k in range(2, len(reading) + 1):
                    n = max(1, round(n_full * k / len(reading)))
                    samples.append(one(srv, zenz_prompt(reading[:k]), n,
                                       ignore_eos=True))
            result["typing_15"] = timing_summary(samples)
    finally:
        result.update(srv.stop())
    result["rss_during_mb_max"] = max(rss_samples) if rss_samples else None
    with open(args.out, "w", encoding="utf-8") as f:
        json.dump(result, f, ensure_ascii=False, indent=1)
    print(json.dumps({k: v for k, v in result.items()}, ensure_ascii=False, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
