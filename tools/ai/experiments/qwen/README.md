# Qwen3.5 conversion experiment (measure only)

Scripts used to check whether Qwen3.5-0.8B Base could replace zenz-v3.2-small
for kana-kanji conversion, and how it compares with SmolLM2 for English
next-word suggestions. They change nothing in the app; they start their own
`llama-server` on a free loopback port with the app's settings
(`-c 256 -t 4 --cache-ram 0`, default GPU offload) and stop it afterwards.
Models, evaluation data and results stay outside Git (`~/ime/models/`,
`~/ime/results/`).

| Script | What it does |
| --- | --- |
| `build_eval.py` | Builds the made-up evaluation set and checks each reading against SudachiPy |
| `bench_speed.py` | Load time, peak memory and conversion latency (5, 15, 30 kana; with left context; typing) or English next-word latency |
| `eval_accuracy.py` | Exact match and character accuracy with the Zenz prompt or a few-shot prompt |
| `load_time.py` | Start-up time only (cold after a restart, then warm) |
| `finetune_probe.py` | Times a short LoRA run on made-up pairs (MPS or CPU) and checks the GGUF against the original weights |
| `common.py` | Server wrapper, prompt and scoring helpers |
