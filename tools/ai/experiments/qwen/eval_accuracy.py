#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Exact-match and character accuracy of one GGUF on the made-up evaluation set.

Prompt styles:
  zenz    the app's Zenz prompt (U+EE02 U+EE00 reading U+EE01), app stop list
  fewshot an instruction and 8 made-up examples, then "読み: X\\n変換:", stop at \\n
  fewshot_hira the same with the readings in hiragana
Greedy decoding, n_predict 64, like the app. Character accuracy is
1 - (sum of edit distances / sum of expected lengths).

Usage:
  python3 eval_accuracy.py --server LLAMA_SERVER --model M.gguf --label NAME \
      --style zenz|fewshot --eval eval.tsv --out-prefix PATH
"""

from __future__ import annotations

import argparse
import collections
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from common import (ZENZ_STOP, Server, levenshtein, load_eval, pct,  # noqa: E402
                    zenz_prompt)

FEWSHOT_HEADER = "カタカナの読みを、自然な日本語の漢字かな交じり文に変換します。\n\n"
FEWSHOT_EXAMPLES = [  # made up; none of these sentences is in the eval set
    ("キョウハイイテンキデスネ", "今日はいい天気ですね"),
    ("カイシャニイクマエニコーヒーヲカッタ", "会社に行く前にコーヒーを買った"),
    ("ササキサンハ3ジニクルヨテイデス", "佐々木さんは3時に来る予定です"),
    ("シンブンヲヨミナガラパンヲタベル", "新聞を読みながらパンを食べる"),
    ("ソノケンニツイテハアトデカクニンシマス", "その件については後で確認します"),
    ("アタラシイパソコンノセッテイニジカンガカカッタ", "新しいパソコンの設定に時間がかかった"),
    ("エキノホームデトモダチヲマッテイル", "駅のホームで友達を待っている"),
    ("ハシノウエカラカワヲミタ", "橋の上から川を見た"),
]


def to_hiragana(text: str) -> str:
    return "".join(chr(ord(c) - 0x60) if 0x30A1 <= ord(c) <= 0x30F6 else c
                   for c in text)


def fewshot_prompt(reading: str, hiragana: bool = False) -> str:
    conv = to_hiragana if hiragana else (lambda x: x)
    header = FEWSHOT_HEADER.replace("カタカナ", "ひらがな") if hiragana else FEWSHOT_HEADER
    body = "".join(f"読み: {conv(r)}\n変換: {e}\n\n" for r, e in FEWSHOT_EXAMPLES)
    return header + body + f"読み: {conv(reading)}\n変換:"


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--server", required=True)
    ap.add_argument("--model", required=True)
    ap.add_argument("--label", required=True)
    ap.add_argument("--style", choices=["zenz", "fewshot", "fewshot_hira"], required=True)
    ap.add_argument("--eval", required=True)
    ap.add_argument("--out-prefix", required=True)
    args = ap.parse_args(argv)

    rows = load_eval(args.eval)
    examples = {e for _, e in FEWSHOT_EXAMPLES}
    if examples & {e for _, e, _ in rows}:
        raise SystemExit("few-shot example found in the eval set")
    ctx = 256 if args.style == "zenz" else 1024
    srv = Server(args.server, args.model, ctx=ctx)
    out_rows, lat = [], []
    try:
        for reading, expected, cat in rows:
            if args.style == "zenz":
                prompt, stop = zenz_prompt(reading), ZENZ_STOP
            else:
                prompt = fewshot_prompt(reading, args.style == "fewshot_hira")
                stop = ["\n"]
            d, wall = srv.post("/completion", {
                "prompt": prompt, "n_predict": 64, "temperature": 0.0,
                "top_k": 1, "top_p": 1.0, "stream": False,
                "cache_prompt": True, "stop": stop})
            got = d.get("content", "")
            for m in ZENZ_STOP + ["</s>", "<s>", "<|endoftext|>"]:
                i = got.find(m)
                if i >= 0:
                    got = got[:i]
            got = got.strip()
            lat.append(wall)
            out_rows.append((reading, expected, got, cat,
                             levenshtein(got, expected)))
    finally:
        mem = srv.stop()

    def summary(rs):
        n = len(rs)
        em = sum(r[2] == r[1] for r in rs)
        dist = sum(r[4] for r in rs)
        chars = sum(len(r[1]) for r in rs)
        return {"n": n, "exact": em, "exact_pct": 100.0 * em / n,
                "char_acc_pct": 100.0 * max(0.0, 1 - dist / chars)}

    by_cat = collections.defaultdict(list)
    for r in out_rows:
        by_cat[r[3]].append(r)
    res = {"label": args.label, "style": args.style, "ctx": ctx,
           "overall": summary(out_rows),
           "by_category": {c: summary(v) for c, v in sorted(by_cat.items())},
           "latency_p50_ms": pct(lat, 50), "latency_p95_ms": pct(lat, 95)}
    res.update(mem)
    with open(args.out_prefix + ".json", "w", encoding="utf-8") as f:
        json.dump(res, f, ensure_ascii=False, indent=1)
    with open(args.out_prefix + ".tsv", "w", encoding="utf-8") as f:
        f.write("reading\texpected\toutput\tcategory\tedit_distance\n")
        for r in out_rows:
            f.write("\t".join(map(str, r)) + "\n")
    o = res["overall"]
    print(f"{args.label} {args.style}: exact {o['exact']}/{o['n']} "
          f"({o['exact_pct']:.1f}%), char {o['char_acc_pct']:.1f}%, "
          f"p50 {res['latency_p50_ms']:.0f} ms")
    return 0


if __name__ == "__main__":
    sys.exit(main())
