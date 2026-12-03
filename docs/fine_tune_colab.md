# Fine-tuning Zenz on Google Colab and exporting GGUF

This guide covers the Colab notebook (`tools/ai/colab/finetune_zenz.ipynb`) and
its importable helper modules (`tools/ai/colab/`), which fine-tune Japanese
Zenz conversion models on cleaned training pairs and export a quantized
`Q5_K_M` `.gguf` file for local macOS inference.

> **Status:** the notebook and helpers have been proved end-to-end on a small
> made-up sample for both Base A and Base B (including `Q5_K_M` GGUF export and
> local `llama-server` smoke testing). Full training runs on personal data and
> the three-way model comparison are **planned**.

## Models, pinned revisions, hashes, and licences

No external training datasets are downloaded by the notebook; it reads only the
uploaded `train.jsonl` and `check.jsonl` prepared locally by
`tools/ai/make_japanese_pairs.py`.

| Component | Source | Pinned revision / version | Licence (verified on source page) |
| --- | --- | --- | --- |
| Base A | `Miwa-Keita/zenz-v3.1-small` (safetensors) | `344612e331bf3ba752a9bfef6633c93c6b933ebb` | `CC BY-SA 4.0` (`cc-by-sa-4.0`) |
| Base B | `Miwa-Keita/zenz-v3.2-small-gguf` (`ggml-model-Q5_K_M.gguf`) | `c67e03e07d215c869f591b274c1631170d3e11fe` | `CC BY-SA 4.0` (`cc-by-sa-4.0`) |
| Converter & quantizer | `ggml-org/llama.cpp` | tag `v0.7.0`, commit `620d2225cc436ab0b001e3200e590e3b286ef9ab` | `MIT` |

SHA-256 verification enforced automatically before loading or applying:

*   Base A (`Miwa-Keita/zenz-v3.1-small`): `model.safetensors` (`e167291de8e276ec30c5753a58fa5de39222a3829ff3ff433d347499f17b5e8f`), `config.json`, `generation_config.json`, `tokenizer_config.json`, `special_tokens_map.json`, `vocab.json`, and `merges.txt`. Weights are loaded with `use_safetensors=True` and `trust_remote_code=False` (no pickle files).
*   Base B (`Miwa-Keita/zenz-v3.2-small-gguf`): `ggml-model-Q5_K_M.gguf` (`29c223d4c23327b80fd13ebb5ab2555057a46317997d5da391584ffbef0db673`), matching `src/mac/installer/zenz_runtime/README.md`.
*   Tracked tokenizer patch: `src/mac/installer/zenz_runtime/patches/llama-vocab-gpt2-small-japanese-char.patch` (`6db5c11b2da8415d6b37200ec6aa4f3fdcdde8efb1e7a71375fe331a7b0e829a`).

Pinned Python packages installed on Colab (PyTorch comes pre-installed on Colab):

```text
transformers==5.25.1
datasets==5.2.0
accelerate==1.16.0
safetensors==0.8.0
huggingface-hub==2.5.0
gguf==0.19.0
```

Fine-tuned models inherit `CC BY-SA 4.0` from Zenz and contain traces of the
owner's writing: keep them private and for personal use only.

## Training format and safeguards

All formatting reuses `tools/ai/zenz_prompt.py` directly so training stays
byte-for-byte aligned with runtime inference:

1.  **Prompt format**: `\uEE02{left_context}[\uEE07{right_context}][\uEE03...]\uEE00{reading_katakana}\uEE01`, followed by `{output}</s>`.
2.  **Half-width readings**: every reading in `train.jsonl` and `check.jsonl` is normalized through `src/data/preedit/fullwidthascii-halfwidthascii.tsv` and Hiragana `U+3041..U+3096` -> Katakana conversion while outputs are kept as written.
3.  **End token ID `3` (`</s>`)**: `verify_end_token()` asserts `tokenizer.encode("</s>", add_special_tokens=False) == [3]` before training starts. Model and tokenizer special-token configs are aligned to `eos_token_id = 3` (`</s>`), `bos_token_id = 2` (`<s>`), `pad_token_id = 1` (`[PAD]`), `unk_token_id = 0` (`[UNK]`).
4.  **Output-only loss masking**: prompt tokens are masked with `-100` in `labels` so cross-entropy loss is computed only on output tokens and the terminating token ID `3`. Prompt and output are tokenized separately and concatenated so BPE merges never cross the `U+EE01` boundary. Rows longer than `MAX_SEQ_LEN` (default `256`) are dropped rather than truncating off `</s>`.
5.  **Protected placeholder share (`PROTECTED_PLACEHOLDER_RATIO`)**: default `0.05` (~5% of training rows) carry `__MOZC_ZENZ_PROTECTED_0__` identically in both `input` and `output`, matching `ZenzAdoptionPolicy::ProtectPromptKey` (`src/session/zenz_adoption_policy.cc`). Replacement prefers shared ASCII/mixed-script tokens first, then shared katakana loanwords, then grammatical Japanese carrier prefixes if needed.
6.  **Dropout (`FINETUNE_DROPOUT`, default `0.0`)**: stock Zenz's `config.json` lists `0.1` for `attn_pdrop`, `embd_pdrop`, and `resid_pdrop`, but stock weights are very sensitive to dropout (loss jumps roughly 10× when dropout is enabled). Fine-tuning sets all three to `0.0` (both in `model.config` and on every live `nn.Dropout` layer) for both bases so training steps adapt to the new text instead of compensating for dropout; change `FINETUNE_DROPOUT` if you want to experiment with non-zero dropout.
7.  **Offline after download**: immediately after downloading and SHA-256-verifying the pinned model and tokenizer files, `enable_offline_mode()` sets `HF_HUB_OFFLINE=1`, `TRANSFORMERS_OFFLINE=1`, and `huggingface_hub.constants.HF_HUB_OFFLINE = True` (so `is_offline_mode()` returns `True` in both `huggingface_hub` and `transformers`), alongside `local_files_only=True`, `token=False`, `HF_HUB_DISABLE_TELEMETRY=1`, and `report_to="none"`.
8.  **Checkpoint validation, resume, and run fingerprint**: `run_finetune()` writes a hash-only `oshiruko_run_fingerprint.json` (SHA-256 of `train.jsonl` and `check.jsonl` plus the training settings, never training text) into the base's checkpoint folder and refuses to reuse checkpoints if the data or settings changed (such as switching from a short smoke test to a full run). The export settings (quantization type and output name) are not part of it, and a fingerprint left by a run that stopped before its first checkpoint (for example after a bad upload, or out of GPU memory before you lower the batch size) is simply replaced. When the fingerprint matches, `find_latest_checkpoint()` validates `trainer_state.json`, non-empty weights (`model.safetensors`), and non-empty optimizer state (`optimizer.pt`), skipping half-saved checkpoints to fall back to the next older valid one or starting fresh with a clear message. If resuming fails, delete the newest `checkpoint-*` folder (or delete the base's checkpoint folder to start fresh) and run again.
9.  **Identical settings for Base A and Base B**: both runs use the same `train.jsonl`, `check.jsonl`, `SEED = 42`, `LEARNING_RATE = 2e-5`, `FINETUNE_DROPOUT = 0.0`, cosine LR schedule, warmup, and batch settings.

## Base B notes (loading `zenz-v3.2-small` from GGUF)

`zenz-v3.2-small` is published only as a GGUF file. `tools/ai/colab/pipeline.py`
loads it with `AutoModelForCausalLM.from_pretrained(..., gguf_file=...)`, which
dequantizes all 149 tensors to dense `float32`. Because `transformers==5.25.1`
keeps `is_quantized=True` and `GgufConfig` attached after GGUF dequantization,
`_materialize_dequantized_fp32_model()` verifies every parameter is dense
`float32` and copies the `state_dict` (`strict=True`) into a clean `GPT2LMHeadModel`
before handing it to `Trainer`. Expect a small extra quality loss relative to
clean full-precision weights because Base B is quantized twice (`Q5_K_M` ->
`fp32` -> `Q5_K_M`).

### 1,000-sentence tokenizer parity check

Before training Base B, `resolve_base_b_tokenizer()` compares the tokenizer
rebuilt from `ggml-model-Q5_K_M.gguf` against `zenz-v3.1-small`'s tokenizer on
1,000 deterministic made-up Japanese, symbol, Latin, placeholder, and Zenz-prompt
sentences:

*   If all 1,000 match (verified as `1000/1000` on `transformers==5.25.1` + `gguf==0.19.0`), training proceeds using the GGUF tokenizer.
*   If any sentence differs (or GGUF tokenizer rebuild fails), training **stops loudly by default** (`USE_V31_TOKENIZER_IF_GGUF_DIFFERS = False`), reporting how many of the 1,000 sentences differed, showing made-up examples only (never user text), and naming `USE_V31_TOKENIZER_IF_GGUF_DIFFERS = True`.
*   With `USE_V31_TOKENIZER_IF_GGUF_DIFFERS = True`, the pipeline first checks 1:1 token-ID parity across the entire vocabulary (size 6,000, identical token string at every ID, valid `U+EE00`–`U+EE07` marker encodings, and `</s> == 3`). If any token ID differs, fallback is refused loudly.
*   The summary output always records which tokenizer was used.

If the experimental GGUF model loader itself fails on a future runtime,
`BaseBGgufLoadError` reports the exact error and versions so you can continue
with `BASE = "A"`.

## GGUF export (`F16` -> `Q5_K_M`)

Upstream `llama.cpp` v0.7.0's `conversion/base.py` does not include the BPE
pre-tokenizer hash for `ku-nlp/gpt2-small-japanese-char`.
`tools/ai/colab/convert_zenz_to_gguf.py` verifies that the fine-tuned
checkpoint's `vocab.json` and `merges.txt` match Zenz's pinned SHA-256 digests,
classifies the verified tokenizer as `gpt2-small-japanese-char` in memory
without modifying the pinned `llama.cpp` checkout, sets a clear `--model-name`
(`oshiruko-zenz-v3.1-small-ft-A` or `oshiruko-zenz-v3.2-small-ft-B`), converts
to `F16` GGUF, quantizes to `Q5_K_M` with `llama-quantize`, removes the
temporary `F16` file, and verifies the final GGUF metadata with
`verify_exported_gguf()` (requiring `tokenizer.ggml.pre == "gpt2-small-japanese-char"`
and `tokenizer.ggml.eos_token_id == 3`).

## Running in Google Colab

1.  Open the notebook directly in Google Colab:
    `https://colab.research.google.com/github/S3nc0/oshiruko/blob/main/tools/ai/colab/finetune_zenz.ipynb`
    and choose a GPU runtime.
2.  In section 1, set `BASE = "A"` (first run) or `BASE = "B"` (second run), leaving all other settings identical. Keep `REPO_REF = "main"` once the fine-tuning tools are merged to `main` (set `REPO_REF` to the branch name when testing an unmerged branch).
3.  Make sure Google Drive has about **2–3 GB of free space per base** for saved checkpoints (including optimizer state, with `save_total_limit = 2`).
4.  Upload **only** `train.jsonl` and `check.jsonl` when prompted (or place them under `DRIVE_WORK_ROOT/data/`). Never upload raw typing logs, `corpus/`, or test sets.
5.  Run all cells. Checkpoints are written to Drive during training (and automatically resumed if Colab disconnects, provided the data and settings match the saved run fingerprint; delete `checkpoints-base-A` or `checkpoints-base-B` after a smoke test or before training on new pairs). Only the final `.gguf` file is offered for download.
6.  **Privacy cleanup**: after downloading and verifying the `.gguf` on your Mac, run the notebook's cleanup cell (to delete local `/content` copies of `train.jsonl`/`check.jsonl` and `/content/zenz-work`), delete `train.jsonl`, `check.jsonl`, checkpoints, and the Drive copy of the `.gguf`, empty Google Drive Trash, and choose **Runtime > Disconnect and delete runtime**.
7.  **Using the exported `.gguf`**: score the downloaded `.gguf` locally against stock `zenz-v3.2-small` with `tools/ai/score_japanese.py --model` (see [docs/ai_data_and_scoring.md](ai_data_and_scoring.md)). The exported file is for local scoring only: the Oshiruko app loads `models/zenz-v3.2-small-Q5_K_M.gguf` and the packaging scripts (`src/mac/installer/zenz_runtime/stage_runtime_assets.zsh`) accept only the pinned stock model's SHA-256 (`29c223d4...`). Installing a chosen fine-tuned model into the app will be handled in a later step after the model comparison.

## Module layout and tests

```text
tools/ai/colab/
├── __init__.py
├── config.py                pinned model specs, hashes, licences, FineTuneConfig
├── data.py                  JSONL loader, placeholder mixer, output-only loss encoder
├── verify.py                SHA-256 checks, </s>==3 check, 1,000-sentence & vocab parity, GGUF reader
├── convert_zenz_to_gguf.py  verified Zenz pre-tokenizer wrapper for llama.cpp v0.7.0
├── pipeline.py              Base A / Base B loader, Trainer loop, llama.cpp setup & export CLI
└── finetune_zenz.ipynb      Google Colab notebook (outputs stripped)
```

Run the unit tests (standard library + `venv-ai` only):

```sh
~/ime/build-tools/venv-ai/bin/python -m unittest discover -s tools/ai/tests -v
```
