# Training the English next-word model on open papers (Google Colab)

The English next-word suggestions use SmolLM2-135M ([design note](design/english-mode.md#next-word-suggestions-as-built)).
`tools/english/colab/finetune_english.ipynb` continues its training on academic papers
from [peS2o](https://huggingface.co/datasets/allenai/peS2o) v2 (ODC-BY 1.0) on a Colab GPU. The
Mac converts and scores the result; it replaces today's model only if it is better on
**both** paper text and everyday English.

## Pieces

| File | What it does |
| --- | --- |
| `tools/english/colab/finetune_english.ipynb` | The notebook. It only sets the options and calls the module. |
| `tools/english/colab/english_papers.py` | Pins, downloads, cleaning, tokenizing, training, checkpoints, export. Torch and transformers are imported only where needed. |
| `tools/english/colab/everyday_dev.txt` | 121 made-up everyday lines; their loss is measured during training, never trained on. |
| `tools/english/colab/heldout_papers.tsv` | Corpus ids and paragraph hashes of the paper test documents; training drops any match. |
| `tools/english/papers_testsets.py` | Builds the paper test set from the local peS2o v2 validation files and writes the held-out list. |
| `tools/english/next_word_score.py` | Scores GGUF models the way the app asks them (see below). |
| `tools/english/check_papers_model.py` | After the Colab run: checks the download, converts it, scores it against today's model and prints the verdict. |

## Pins

- Model: `HuggingFaceTB/SmolLM2-135M` at `93efa2f097d58c2a74874c7e644dbc9b0cee75a2`, the same files
  and SHA-256 as `tools/english/prepare_next_word_model.sh` (a unit test keeps them equal).
- Data: `allenai/peS2o` at `636a503e44a3ca1b58e01fb61eab0825cd574de0`; the 20 v2 train files with
  their size and SHA-256. Only these can be downloaded; any other path is refused. By default
  one full-text file (`train-00010`, about 7.1 GB) and one abstract file (`train-00000`, about
  1.6 GB), 70 % / 30 % of the tokens.
- Colab package: `transformers==5.25.1` (Colab's own PyTorch). Downloads use plain HTTPS without
  an account or token; Hugging Face libraries run offline.

## Data

Each document is cleaned before it is used: section headings are removed, whole sections such
as references, acknowledgements, funding, conflicts of interest and author contributions are
dropped, and so are paragraphs with LaTeX, number tables, reference entries, lists of initials
and fewer than 8 words. Numeric citations (`[3, 4]`, `(5)`) and stray footnote numbers are taken
out. Documents with fewer than 300 words (full text) or 60 words (abstracts) after cleaning, or
that do not look like English, are dropped.

Documents are sampled evenly through each file (a hash of the line number) and split by
document id: about 1 % go to the paper validation set (at most 1M tokens), the rest to
training, never both. Every document starts with `<|endoftext|>`, as the app's prompts do.
Preparation stops at `TARGET_TOKENS` (200M by default). The tokens (`train.bin`, `val.bin`,
uint16) and `data_manifest.json` are kept on Drive and reused after a disconnect.

**Test documents are never trained on.** The paper test set comes from the peS2o v2
validation split (papers published after 2022-12-01); the notebook reads only train files
(papers before that date). In addition, the notebook drops every training document whose id
or any cleaned paragraph matches `heldout_papers.tsv`, and reports how many it dropped.

## Training

| Setting | Learning rate | Tokens trained |
| --- | --- | --- |
| `low_lr` (default) | 3e-5 | all prepared tokens |
| `few_tokens` | 1e-4 | a quarter of them |

Both limit forgetting of everyday English. Sequences of 512 tokens, 65,536 tokens per step,
AdamW (weight decay 0.01), 2 % warm-up and cosine decay to 10 % of the peak. T4 trains in
fp16 with loss scaling, L4 and A100 in bf16. The loss on held-out papers and on
`everyday_dev.txt` is measured for the base model and every 200 steps. The exported
checkpoint is the one with the lowest paper loss among those whose everyday loss is at most
1 % above the base model's (if none is, the one with the lowest everyday loss, marked in the
manifest).

Checkpoints (model, optimizer, schedule, step, history; about 1.6 GB) are written to Drive
after every evaluation under a temporary name and then renamed, so a disconnect loses at most
one interval; running the notebook again resumes. A checkpoint from other data or settings is
refused.

## Output

`MyDrive/oshiruko-english-papers/export/SmolLM2-135M-papers-<setting>/` holds
`model.safetensors` (bf16), `config.json`, `generation_config.json`, the unchanged tokenizer
files and model card (`README.md`; the converter reads it into the GGUF metadata), `NOTICE.txt` (base model and data credits) and `manifest.json` (revisions, data files
and hashes, token counts, settings, losses, and the SHA-256 of every file). GGUF conversion
happens on the Mac.

## Scoring on the Mac

`next_word_score.py` asks the model the way the app does: the last 128 characters before the
word, cleaned like `english::BuildNextWordPrompt`, with the `<|endoftext|>` prefix, one token
with the 20 most likely tokens, and rows picked like `english::PickNextWords`. It starts the
runtime's `llama-server` with the app's flags on 127.0.0.1 with a random key in a temporary
folder. It reports top-1, top-3 (what the app shows) and top-5, the share of words in the word
list, an estimate of keystrokes saved (a shown word costs two keys, Tab or ↓ then Enter or
its number, instead of its letters), request time and memory. On the 207 lines of
`src/data/english/next_word_test.tsv` it gives the same 48.8 % / 65.7 % as `eval_next_word.py`.

`check_papers_model.py` takes the downloaded folder (or the `.zip` Drive makes), checks the
manifest and every hash, converts with the pinned llama.cpp exactly like
`prepare_next_word_model.sh` (f16, then Q8_0, offline), scores today's model and the new one on
both sets, and prints the verdict: **better on both**, **papers only** or **worse**. A set
counts as better when top-3 is higher and a paired sign test gives p < 0.05. It changes nothing
in the app or the source tree. With `--base-dir` it first converts the unchanged base model the
same way and stops unless the result is byte for byte today's model
(`698cd016…`), which proves the toolchain.

## Tests

```sh
python3 -m unittest discover -s tools/english/tests -p 'test_*.py'
```

Standard library only; part of `tools/run_regression.sh` (full run). A CPU smoke run of the
whole path on a tiny local slice:

```sh
PYTHON -m tools.english.colab.english_papers smoke --pes2o-file VALIDATION.json.gz \
    --base-dir SmolLM2-135M --work-dir /tmp/papers-smoke [--stop-after 2]
```
