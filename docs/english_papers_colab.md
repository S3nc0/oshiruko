# Training the English next-word model on open papers (Google Colab)

The English next-word suggestions use SmolLM2-135M ([design note](design/english-mode.md#next-word-suggestions-as-built)).
`tools/english/colab/finetune_english.ipynb` continues its training on a Colab GPU on
computer science papers from [peS2o](https://huggingface.co/datasets/allenai/peS2o) v2 (ODC-BY
1.0), mixed with general English from
[FineWeb-Edu](https://huggingface.co/datasets/HuggingFaceFW/fineweb-edu) (ODC-BY 1.0) so that
everyday suggestions do not get worse. The Mac converts and scores the result on three test
sets (computer science papers, all papers, everyday English): **better on all** could replace
today's model; **better on CS** (and not worse on everyday text) is worth a setting to switch
between the general and the computer science model, with today's model as the default.

The first run (2026-12-06, all papers, no general English) was better on papers (top-3 46.2 % →
47.3 %) and on computer science papers (44.3 % → 46.1 %) but worse on everyday text (52.8 % →
50.9 %); its everyday loss rose from the first evaluation on. Hence the filter and the mix.

## Pieces

| File | What it does |
| --- | --- |
| `tools/english/colab/finetune_english.ipynb` | The notebook. It only sets the options and calls the module. |
| `tools/english/colab/english_papers.py` | Pins, downloads, cleaning, tokenizing, training, checkpoints, export. Torch and transformers are imported only where needed. |
| `tools/english/colab/everyday_dev.txt` | 121 made-up everyday lines; their loss is measured during training, never trained on. |
| `tools/english/colab/heldout_papers.tsv` | Corpus ids and paragraph hashes of both paper test sets; training drops any match. |
| `tools/english/papers_testsets.py` | Builds the paper test sets (all papers, computer science) from the local peS2o v2 validation files and writes the held-out list. |
| `tools/english/next_word_score.py` | Scores GGUF models the way the app asks them (see below). |
| `tools/english/check_papers_model.py` | After the Colab run: checks the download, converts it, scores it against today's model and prints the verdict. |

## Pins

- Model: `HuggingFaceTB/SmolLM2-135M` at `93efa2f097d58c2a74874c7e644dbc9b0cee75a2`, the same files
  and SHA-256 as `tools/english/prepare_next_word_model.sh` (a unit test keeps them equal).
- Data: `allenai/peS2o` at `636a503e44a3ca1b58e01fb61eab0825cd574de0`; the 20 v2 train files with
  their size and SHA-256. Only these can be downloaded; any other path is refused. By default
  one full-text file (`train-00010`, about 7.1 GB) and two abstract files (`train-00000` and
  `train-00001`, about 1.6 GB each), 70 % / 30 % of the paper tokens.
- General English: `HuggingFaceFW/fineweb-edu` at `87f09149ef4734204d70ed1d046ddc9ca3f2b8f9`
  (ODC-BY 1.0; use is also subject to the Common Crawl terms of use), one file of its random
  10B-token sample, `sample/10BT/000_00000.parquet` (2,152,819,114 bytes, SHA-256 `b1ba7b2c…`,
  about 0.7B tokens). Only pinned files can be downloaded.
- Colab packages: `transformers==5.25.1` (Colab's own PyTorch); the parquet file is read with
  Colab's preinstalled `pyarrow` (text column only, 1,024 rows at a time). Downloads use plain
  HTTPS without an account or token; Hugging Face libraries run offline.

## Data

**Computer science filter.** peS2o has no subject labels, so `cs_score` classifies a paper by its
title and the start of its abstract (the first 2,000 characters): weighted keyword lists, each
distinct strong computing term 4 (machine learning, neural, software, algorithm, compiler,
encryption, IoT, ...), each distinct weak one 1 (network, model, data, simulation, ...), each
distinct term of other fields -1.5 (patients, clinical, cells, alloy, quantum, survey, ...), at
most six per list, and title terms count once more. Terms match at the start of a word, case
ignored (about 0.2 ms per paper). "Computer science" means the paper's main contribution is
computing: algorithms, machine learning and AI (also applied, when the paper is about the
model), software, systems, networks and security, HCI, data systems, vision, language,
robotics, computer architecture, theory.

The lists and the threshold were tuned on 152 hand-labelled papers from the peS2o v2
validation files and then measured once on 240 other hand-labelled ones (half random, half
enriched with papers that mention computing words; half full text, half abstracts):

| Threshold | Use | Precision | Recall |
| --- | --- | ---: | ---: |
| 14 (`CS_THRESHOLD`) | training data | 0.86 (49/57; 95 % CI 0.75–0.93) | 0.80 (49/61; 0.69–0.88) |
| 26 (`CS_TEST_THRESHOLD`) | test set | 1.00 (25/25) | 0.41 |

Weighted back to the natural mix (about 10 % of full-text papers and 8 % of abstracts are
computer science), precision and recall are 0.88 / 0.82 for full text and 0.84 / 0.78 for
abstracts (none of the 95 random papers without computing words was computer science; a few
such papers would lower recall a little). The filter accepts about 11 % of full-text papers and 8 % of abstracts; the sampling
rate allows for that. The labels are kept outside Git.

**Mix.** `GENERAL_SHARE` (default 0.3) of the train tokens are FineWeb-Edu pages, the rest
papers (`FULLTEXT_SHARE` 0.7 of them full text). Each stream gets the next batch when it is
furthest below its share. Web pages get a light cleaning (control characters and `<|` removed,
pages under 50 words dropped) and are only trained on: the validation loss is on papers only.

Each paper is cleaned before it is used: section headings are removed, whole sections such
as references, acknowledgements, funding, conflicts of interest and author contributions are
dropped, and so are paragraphs with LaTeX, number tables, reference entries, lists of initials
and fewer than 8 words. Numeric citations (`[3, 4]`, `(5)`) and stray footnote numbers are taken
out. Documents with fewer than 300 words (full text) or 60 words (abstracts) after cleaning, or
that do not look like English, are dropped.

Documents are sampled evenly through each file (a hash of the line or row number); papers
are split by document id: about 1 % go to the paper validation set (at most 1M tokens), the rest to
training, never both. Every document starts with `<|endoftext|>`, as the app's prompts do.
Preparation stops at `TARGET_TOKENS` (200M by default). The tokens (`train.bin`, `val.bin`,
uint16) and `data_manifest.json` are kept on Drive and reused after a disconnect.

**Test documents are never trained on.** Both paper test sets come from the peS2o v2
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
refused. A computer science run uses `runs/cs-<setting>`, so the first run's `runs/<setting>`
is neither resumed nor overwritten.

## Output

`MyDrive/oshiruko-english-papers/export/SmolLM2-135M-cs-<setting>/` (`-papers-` for a run on
all papers) holds
`model.safetensors` (bf16), `config.json`, `generation_config.json`, the unchanged tokenizer
files and model card (`README.md`; the converter reads it into the GGUF metadata), `NOTICE.txt` (base model and data credits) and `manifest.json` (revisions, data files
and hashes, the filter and the mix, token counts, settings, losses, and the SHA-256 of every
file). GGUF conversion
happens on the Mac.

## Test sets

Kept outside Git in `~/ime/build-tools/datasets/english-next-word-eval/`:

- `cs_test.tsv`: 320 passages (200 full text, 120 abstracts) of computer science papers from
  the peS2o v2 validation files, one per paper, none shared with `papers_test.tsv`: papers
  with a filter score of at least 26, titles checked by hand (21 of 341 candidates judged not
  computer science are listed in `cs_test_rejected.txt` and replaced). 2,560 scored words.
- `papers_test.tsv`: 400 passages of all papers (250 full text, 150 abstracts), 3,200 words.
- `everyday_test.txt`: 314 made-up everyday lines, 2,485 words.

Today's model (`698cd016…`) on them, top-1 / top-3 / top-5 / keystrokes saved: computer
science 29.5 / 44.3 / 50.6 / 15.9 %, papers 31.8 / 46.2 / 51.8 / 16.2 %, everyday 34.2 /
52.8 / 61.0 / 14.2 %.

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
manifest (only pinned peS2o and FineWeb-Edu files) and every hash, converts with the pinned
llama.cpp exactly like `prepare_next_word_model.sh` (f16, then Q8_0, offline), scores today's
model and the new one on the three sets, and prints the verdict:

- **BETTER ON ALL**: better on computer science papers, all papers and everyday text; could
  replace today's model.
- **BETTER ON CS**: better on computer science papers and not worse on everyday text; worth a
  setting (general / computer science model), today's model staying the default.
- **NOT BETTER**: no clear gain on computer science, or worse on everyday text.

A set counts as better when top-3 is higher and a paired sign test gives p < 0.05 (worse: the
same the other way round). It changes nothing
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
    --base-dir SmolLM2-135M --work-dir /tmp/papers-smoke [--cs] \
    [--general-file LOCAL.parquet] [--stop-after 2]
```
