#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Time a short LoRA fine-tuning run of Qwen3.5-0.8B Base on this Mac.

Not a real training: it measures step time, tokens per second and memory
on made-up pairs (the evaluation set) in the Zenz prompt format, with the
loss on the answer only. LoRA is written out here (no extra packages):
rank-r adapters on every Linear layer of the decoder, base weights frozen.
Also prints the greedy continuation of a fixed prompt, to compare with the
converted GGUF on llama-server.

Usage:
  python -I finetune_probe.py --model-dir HF_DIR --pairs eval.tsv \
      [--device mps] [--steps 20] [--batch 8] [--rank 16] [--dtype bfloat16]
"""

from __future__ import annotations

import argparse
import json
import math
import os
import random
import resource
import sys
import time

import torch
from torch import nn

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from common import load_eval, zenz_prompt  # noqa: E402


class LoRALinear(nn.Module):
    def __init__(self, base: nn.Linear, r: int, alpha: int):
        super().__init__()
        self.base = base
        self.scale = alpha / r
        dev, dt = base.weight.device, base.weight.dtype
        self.a = nn.Parameter(torch.empty(r, base.in_features, device=dev, dtype=dt))
        self.b = nn.Parameter(torch.zeros(base.out_features, r, device=dev, dtype=dt))
        nn.init.kaiming_uniform_(self.a, a=math.sqrt(5))

    def forward(self, x):
        return self.base(x) + (x @ self.a.t() @ self.b.t()) * self.scale


def add_lora(model, r, alpha):
    layers = model.model.layers
    count = 0
    for layer in layers:
        for name, mod in list(layer.named_modules()):
            for cname, child in list(mod.named_children()):
                if isinstance(child, nn.Linear):
                    setattr(mod, cname, LoRALinear(child, r, alpha))
                    count += 1
    return count


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--model-dir", required=True)
    ap.add_argument("--pairs", required=True)
    ap.add_argument("--device", default="mps")
    ap.add_argument("--dtype", default="bfloat16")
    ap.add_argument("--steps", type=int, default=20)
    ap.add_argument("--warmup", type=int, default=3)
    ap.add_argument("--batch", type=int, default=8)
    ap.add_argument("--rank", type=int, default=16)
    ap.add_argument("--lr", type=float, default=2e-4)
    ap.add_argument("--out", default="")
    args = ap.parse_args(argv)

    os.environ.setdefault("HF_HUB_OFFLINE", "1")
    from transformers import AutoModelForCausalLM, AutoTokenizer  # noqa: PLC0415
    torch.manual_seed(0)
    random.seed(0)
    dtype = getattr(torch, args.dtype)
    t = time.perf_counter()
    tok = AutoTokenizer.from_pretrained(args.model_dir)
    model = AutoModelForCausalLM.from_pretrained(args.model_dir, dtype=dtype)
    model.to(args.device)
    load_s = time.perf_counter() - t
    n_params = sum(p.numel() for p in model.parameters())

    # Greedy continuation for the GGUF comparison.
    ids = tok("日本の首都は", return_tensors="pt").input_ids.to(args.device)
    with torch.no_grad():
        gen = model.generate(ids, max_new_tokens=16, do_sample=False)
    sample = tok.decode(gen[0, ids.shape[1]:])

    for p in model.parameters():
        p.requires_grad_(False)
    n_lora = add_lora(model, args.rank, 2 * args.rank)
    trainable = [p for p in model.parameters() if p.requires_grad]
    n_train = sum(p.numel() for p in trainable)
    opt = torch.optim.AdamW(trainable, lr=args.lr)
    model.train()

    eos = tok.eos_token or "<|endoftext|>"
    rows = load_eval(args.pairs)
    examples = []
    for reading, expected, _ in rows:
        p_ids = tok(zenz_prompt(reading), add_special_tokens=False).input_ids
        o_ids = tok(expected + eos, add_special_tokens=False).input_ids
        examples.append((p_ids, o_ids))
    pad = tok.pad_token_id if tok.pad_token_id is not None else 0

    def batch_at(step):
        rnd = random.Random(step)
        chosen = rnd.sample(examples, args.batch)
        width = max(len(p) + len(o) for p, o in chosen)
        inp = torch.full((args.batch, width), pad, dtype=torch.long)
        lab = torch.full((args.batch, width), -100, dtype=torch.long)
        att = torch.zeros((args.batch, width), dtype=torch.long)
        n_tok = 0
        for i, (p, o) in enumerate(chosen):
            seq = p + o
            inp[i, :len(seq)] = torch.tensor(seq)
            lab[i, len(p):len(seq)] = torch.tensor(o)
            att[i, :len(seq)] = 1
            n_tok += len(seq)
        return inp, lab, att, n_tok

    times, toks, losses = [], [], []
    for step in range(args.warmup + args.steps):
        inp, lab, att, n_tok = batch_at(step)
        inp, lab, att = (x.to(args.device) for x in (inp, lab, att))
        if args.device == "mps":
            torch.mps.synchronize()
        t = time.perf_counter()
        loss = model(input_ids=inp, attention_mask=att, labels=lab).loss
        loss.backward()
        opt.step()
        opt.zero_grad(set_to_none=True)
        if args.device == "mps":
            torch.mps.synchronize()
        dt = time.perf_counter() - t
        losses.append(float(loss))
        if step >= args.warmup:
            times.append(dt)
            toks.append(n_tok)

    res = {
        "device": args.device, "dtype": args.dtype, "load_s": load_s,
        "params": n_params, "lora_layers": n_lora, "lora_params": n_train,
        "rank": args.rank, "batch": args.batch, "steps_timed": len(times),
        "step_s_mean": sum(times) / len(times),
        "tokens_per_s": sum(toks) / sum(times),
        "tokens_per_step_mean": sum(toks) / len(toks),
        "loss_first": losses[0], "loss_last": losses[-1],
        "max_rss_mb": resource.getrusage(resource.RUSAGE_SELF).ru_maxrss / 1048576,
        "greedy_sample": sample,
    }
    if args.device == "mps":
        res["mps_driver_allocated_mb"] = torch.mps.driver_allocated_memory() / 1048576
    print(json.dumps(res, ensure_ascii=False, indent=1))
    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            json.dump(res, f, ensure_ascii=False, indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
