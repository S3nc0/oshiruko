# AI training pairs and scoring tools

Scripts in `tools/ai/` prepare Japanese fine-tuning pairs for Zenz v3/v3.2 and
score Japanese (`testset.tsv`, `general.tsv`) and English (`english.tsv`)
models locally on Apple Silicon. Training itself runs on Google Colab using
`tools/ai/colab/finetune_zenz.ipynb` (see [docs/fine_tune_colab.md](fine_tune_colab.md));
the Mac only prepares data and scores GGUF models.

## Zenz v3 / v3.2 prompt format

Verified against `src/session/zenz_prompt_builder.cc`,
`src/session/zenz_adoption_policy.cc`, `src/session/zenz_output_validator.cc`,
`src/session/session.cc`, `src/zenz_scorer/llama_http_client.cc`,
`src/composer/composer.cc`, `src/composer/transliterators.cc`,
`src/data/preedit/fullwidthascii-halfwidthascii.tsv`,
`src/protocol/config.proto`, and the bundled `zenz-v3.2-small-Q5_K_M.gguf`
model.

### Control markers and field order

| Codepoint | UTF-8 bytes | Field | Presence | Max chars |
| --- | --- | --- | --- | --- |
| `U+EE02` | `EE B8 82` | Left context | Always emitted first (even if empty) | 24 (runtime default, field 1007) |
| `U+EE07` | `EE B8 87` | Right context (v3.2) | Enabled by default (`config.proto` 1016/1017); sent on macOS only when the target app reports text after the cursor; omitted if empty | 6 (runtime default, field 1017) |
| `U+EE03` | `EE B8 83` | Profile | Omitted if empty | 64 |
| `U+EE04` | `EE B8 84` | Topic | Omitted if empty | 64 |
| `U+EE05` | `EE B8 85` | Style | Omitted if empty | 64 |
| `U+EE06` | `EE B8 86` | Settings | Omitted if empty | 64 |
| `U+EE00` | `EE B8 80` | Katakana reading | Always emitted | — |
| `U+EE01` | `EE B8 81` | Output begin | Always emitted | — |

Exact concatenation:

```text
\uEE02{left_context}[\uEE07{right_context}][\uEE03{profile}][\uEE04{topic}][\uEE05{style}][\uEE06{settings}]\uEE00{reading_katakana}\uEE01
```

Minimal prompt without context or conditions: `\uEE02\uEE00{reading_katakana}\uEE01`.

### Normalization, symbols, Latin placeholders, tokenizer, and end token

*   **Symbol and ASCII width in readings**: `Composer::GetQueryForConversion`
    (`src/composer/composer.cc:272-276`) passes the entire query through
    `japanese_util::FullWidthAsciiToHalfWidthAscii`, whose authoritative rule
    table is `src/data/preedit/fullwidthascii-halfwidthascii.tsv` (covering
    letters, digits, symbols such as `！ ？ （ ） ： ＄ 〜`, and full-width
    space `　`, while preserving Latin letter case). `tools/ai/zenz_prompt.py`
    loads that TSV directly and every reading path (corpus, typing log, JSONL,
    hard cases, and scoring) normalizes readings through it. Outputs are kept
    as written. After inference the IME repairs some symbols with
    `ZenzOutputValidator::RepairUserControlledSymbols`
    (`src/session/zenz_output_validator.cc`). That step uses its own 13 symbol
    groups, not this TSV, so many symbols that become half-width in the reading
    (`％ ＋ − ／ ＝ ￥` and others) are never restored in the output.
*   **Katakana reading**: `ZenzPromptBuilder::HiraganaToKatakana` converts
    Hiragana `U+3041..U+3096` (`ぁ..ゖ`) to Katakana `U+30A1..U+30F6`
    (`+0x60`). Iteration marks (`ゝゞ`) are left unchanged.
*   **Latin words and protected placeholders at runtime**: under default
    `shift_key_mode_switch = ASCII_INPUT_MODE` (`src/protocol/config.proto:297-298`),
    `HalfAsciiTransliterator` (`src/composer/transliterators.cc:207-213`) and
    `ZenzPromptBuilder` preserve Latin letter case. However, before calling
    `ZenzPromptBuilder`, `Session` runs `ZenzAdoptionPolicy::ProtectPromptKey`
    (`src/session/session.cc:794-847, 7628-7639`;
    `src/session/zenz_adoption_policy.cc:1116-1167`): when Mozc's conversion
    produces an ASCII or mixed-script word and its reading key can be matched
    (including kana readings such as `もずきー` for `Mozkey`), the session
    replaces that key in the prompt with `__MOZC_ZENZ_PROTECTED_0__` (and
    restores it after inference). Plain numbers are not replaced. `make_japanese_pairs.py`
    keeps `personal.tsv` readings and case-preserved half-width Latin tokens
    without injecting placeholders; the Colab fine-tuning pipeline adds roughly
    5% placeholder rows during training setup, and the model comparison verifies
    that fine-tuned models still copy `__MOZC_ZENZ_PROTECTED_0__` verbatim.
*   **Sanitization**: strips `U+EE00..U+EE0F`, maps `\t`, `\n`, and `\r` to
    single ASCII spaces, and drops other ASCII control characters (`< 0x20` or
    `0x7F`).
*   **Tokenizer**: `gpt2-small-japanese-char` (6,000-token byte-level BPE,
    `context_length = 1024`, `add_bos_token = False`). `U+EE00..U+EE0F` are
    not single vocabulary tokens; they tokenize as their 3 raw UTF-8 bytes.
*   **End token**: empirically verified by querying `llama-server` on
    `zenz-v3.2-small-Q5_K_M.gguf` with `return_tokens=true`. Although the GGUF
    header lists `bos_token_id = 1` (`[PAD]`) and `eos_token_id = 2` (`<s>`),
    the model emits **token ID `3` (`</s>`)** at the end of every conversion
    (top-1 logprob `-0.0003` after a completed sentence) and `llama-server`
    stops with `stop_type = "eos"` on token ID `3`. Fine-tuning examples must
    therefore terminate with `</s>` (token ID `3`), not `<s>`.
*   **Runtime decoding**: `llama-server -c 256 -t 4 --cache-ram 0`, greedy
    (`temperature=0.0`, `top_k=1`, `top_p=1.0`, `n_predict=64`), stop strings
    `U+EE00..U+EE0F`, `\n`, `\r`, plus output trimming at `<s>`, `</s>`,
    `<unk>`, `<|endoftext|>`.

`tools/ai/zenz_prompt.py` is the single shared implementation of this format.
`tools/ai/tests/test_zenz_prompt.py` cross-checks its constants and behaviour
against `src/session/zenz_prompt_builder.cc` and
`src/session/zenz_prompt_builder_test.cc` so any drift fails loudly.

## Python environment

Keep SudachiPy in a local virtual environment outside the repository:

```sh
export SSL_CERT_FILE=/etc/ssl/cert.pem
uv venv --python /usr/local/bin/python3.14 ~/ime/build-tools/venv-ai
uv pip install --python ~/ime/build-tools/venv-ai/bin/python sudachipy sudachidict-core
```

Scoring scripts (`score_japanese.py`, `score_english.py`), `log_to_pairs.py`,
and `testset_guard.py` use only the Python standard library and the local
`llama-server` binary built under `~/ime/models/zenz-runtime-llama-v0.7.0`.

## Scripts

Every script in `tools/ai/` runs directly from the repository root without
setting `PYTHONPATH`. Both pair generators require `--testset` (pass
`--no-testset-check` only to explicitly skip overlap checks with a warning),
stop by default on any overlap showing source `file:line` and test-set
`file:line` without printing text (pass `--drop-overlaps` to drop overlapping
rows and print a count instead), refuse to overwrite existing `train.jsonl` /
`check.jsonl` without `--force`, write owner-only files (`0600`, and `0700`
on newly created output directories and newly created parent directories —
pre-existing folders keep their mode), and hash only `(input, output)` for the 5% hold-out split so changing
seeds or context lengths never moves sentences between `train.jsonl` and
`check.jsonl`.

> **Test-set design note:** bare set phrases such as `お世話になっております。`
> do not belong alone in `testset.tsv` or `general.tsv`; they appear widely in
> normal correspondence and will trigger high overlap counts (both as outputs
> and as previous-sentence contexts). Use fuller, specific test sentences.

### 1. `tools/ai/log_to_pairs.py`

Converts `typing-*.jsonl` logs into its own folder (`~/ime/pairs/typing-log`),
ready to feed into `make_japanese_pairs.py` via `--owner-jsonl`:

```sh
python3 tools/ai/log_to_pairs.py \
  --reader src/bazel-bin/rewriter/typing_log_reader \
  --log-dir "$HOME/Library/Application Support/Mozc/typing_log" \
  --out ~/ime/pairs/typing-log \
  --exclude ~/ime/exclude.txt \
  --testset ~/ime/testset/testset.tsv \
  --testset ~/ime/testset/general.tsv
```

*   Reads the encrypted log through `--reader` (the `typing_log_reader` tool,
    `bazelisk build --config oss_macos //rewriter:typing_log_reader` in `src/`),
    run once for all encrypted files and in memory only; macOS may ask, at
    most once per key in a run, to let the reader use the Keychain key. Plain
    logs from before encryption are read with or without it. See
    [the typing log guide](typing_logger.md#encryption).
*   Preserves revert (`{"revert": id}`), katakana/raw exclude matching,
    deduplication, and stable 5% SHA-1 hold-out behaviour.
*   Normalizes readings through `fullwidthascii-halfwidthascii.tsv` +
    `U+3041..U+3096` katakana conversion while leaving outputs untouched.
*   Counts invalid UTF-8 bytes, malformed JSON, and non-scalar revert entries
    as unreadable lines rather than aborting.
*   Rejects outputs with control characters, `U+EE00..U+EE0F`, `U+FFFD`, or
    special-token literals (`<s>`, `</s>`, etc.).
*   Checks untrimmed context against `--testset` before trimming to 24 chars.
*   **English typing logs (deferred)**: the IME does not emit English-mode
    typing logs yet (the typing logger and English mode will define the schema).
    Non-Japanese / English entries are counted and skipped until that format is
    finalized.

### 2. `tools/ai/make_japanese_pairs.py`

Builds the final mixed `train.jsonl` and `check.jsonl` in a separate folder
(`~/ime/pairs/zenz-mix`) from `.txt`/`.tex` corpora, optional `--owner-jsonl`
(pass **both** `typing-log/train.jsonl` and `typing-log/check.jsonl` so log
rows reach both mixed splits cleanly), `--field-dir`, `--general-jsonl`, and
`--hard-cases`:

```sh
~/ime/build-tools/venv-ai/bin/python tools/ai/make_japanese_pairs.py \
  --corpus-dir ~/ime/corpus \
  --owner-jsonl ~/ime/pairs/typing-log/train.jsonl \
  --owner-jsonl ~/ime/pairs/typing-log/check.jsonl \
  --field-dir ~/ime/corpus-field \
  --general-jsonl ~/ime/pairs/general.jsonl \
  --personal-dict ~/ime/user-dicts/personal.tsv \
  --exclude ~/ime/exclude.txt \
  --testset ~/ime/testset/testset.tsv \
  --testset ~/ime/testset/general.tsv \
  --out-dir ~/ime/pairs/zenz-mix \
  --seed 42
```

*   Reads files as `utf-8-sig`; non-UTF-8 files are warned by filename and
    skipped, the skipped-file count is repeated at the end of the summary, and
    any line with `U+FFFD` is dropped.
*   Strips LaTeX comments, preamble, and math (`\ruby{漢字}{かな}` -> `漢字`,
    `\textcolor`, `tabularx`, `CJK` args), keeps `\item` list items and forced
    breaks (`\\`, `\\[4pt]`, `\newline`, `\linebreak`, `\par`) separated while
    joining normal soft-wrapped `.tex` prose lines, and drops sentences damaged by stripped inline math, `\verb`,
    or mid-sentence display math.
*   Splits at `。！？` while preserving paragraph boundaries.
*   Trims left context to 24 characters (`--left-context-max-chars`) and keeps
    20% of rows with empty context (`--empty-context-ratio`). Attaches up to 6
    characters of v3.2 right context (`config.proto` fields 1016/1017) on 30%
    of rows by default (`--right-context-ratio 0.30`, `--right-context-max-chars 6`);
    the 30% share is a training-mix choice because macOS supplies right context
    only when the active app exposes text after the caret.
*   Compiles `personal.tsv` (`reading\tword\tpos\tcomment`) into a temporary
    SudachiPy user dictionary via `sudachipy ubuild`, normalizing column 0
    (NFKC + lower case) so mixed-case or full-width entries like `Mozkey` and
    `GitHub` match reliably.
*   Keeps surfaces for whitespace/symbol morphemes (`空白`, `補助記号`, `記号`)
    so symbols never turn into `キゴウ`, and normalizes the full reading
    through `fullwidthascii-halfwidthascii.tsv`.
*   Uses `--min-chars 5` for corpora and `--owner-jsonl-min-chars 2` for
    `--owner-jsonl` (since typing-log entries are often short), printing
    separate `Source [owner_jsonl]` drop/keep counts.
*   Mixes general/corpus/field sources using `--mix-ratios` (default
    `0.70,0.20,0.10`) without duplicating examples.

### 3. `tools/ai/testset_guard.py`

Standalone overlap verifier (also invoked automatically by
`make_japanese_pairs.py` and `log_to_pairs.py`):

```sh
python3 tools/ai/testset_guard.py \
  --pairs ~/ime/pairs/zenz-mix/train.jsonl \
  --pairs ~/ime/pairs/zenz-mix/check.jsonl \
  --testset ~/ime/testset/testset.tsv \
  --testset ~/ime/testset/general.tsv
```

*   Compares NFKC + casefolded + punctuation/whitespace/zero-width-stripped
    canonical keys across full rows, sentences split from multi-sentence test
    rows, outputs, untrimmed contexts, and bidirectional containment above
    `--min-overlap-chars` (default `8`).
*   Reports exact `source_file:line <-> testset_file:line` locations without
    echoing private text.
*   Optional `--check-clause-overlap` (off by default): also splits test
    sentences at `、` / `，` / `,` and flags matching clauses (length ≥ 4).
*   Refuses empty test sets (exit `2`).

### 4. `tools/ai/score_japanese.py`

Scores a Zenz GGUF model on `testset.tsv` and/or `general.tsv`
(`reading<TAB>expected<TAB>category[<TAB>context[<TAB>right_context]]`):

```sh
python3 tools/ai/score_japanese.py \
  --testset ~/ime/testset/testset.tsv \
  --general ~/ime/testset/general.tsv \
  --model ~/ime/models/zenz-runtime-llama-v0.7.0/models/zenz-v3.2-small-Q5_K_M.gguf \
  --llama-server ~/ime/models/zenz-runtime-llama-v0.7.0/llama-server \
  --out ~/ime/results/2026-12-03-zenz-v3.2-baseline.md
```

*   Normalizes test readings through `fullwidthascii-halfwidthascii.tsv` before
    building prompts.
*   Compares what the IME would show: `tools/ai/zenz_symbol_repair.py` is a port
    of `RepairUserControlledSymbols` and runs on the model output before the
    comparison and the CER.
    *   Symbol style is repaired for 13 groups only: `~～〜 () [] {} ! ? : ; , .`
        and their full-width forms. Rescued rows are counted as
        `symbol_width_rescued`. Every other width difference (`％/%`, `−/-`,
        `￥/\`, full-width space, and so on) is a miss.
    *   `() [] {} : ; , .` are not widened beside an ASCII letter, digit or
        `_-.+#/\`, unless the preedit has the symbol at the same position. So
        `時間:10時` stays wrong for `時間：10時`.
    *   Extra final `! ? . 。 ~ …` (and variants) that the user did not type are
        removed, as in the IME. Rows that needed this are counted separately as
        `trailing_symbol_rescued`. Rows that need both width repair and
        trailing-symbol removal count only under `trailing_symbol_rescued` so
        the two counts stay disjoint (`symbol_width_rescued +
        trailing_symbol_rescued <= correct`). Both counts are part of `correct`
        and appear in stdout (when above 0), Markdown, and JSON.
    *   The C++ also needs the visible preedit and Mozc's own conversion, which
        a test file does not have. The scorer assumes that both use the symbol
        style of the expected text (so if a real preedit had `?` while the test
        expected `？`, the IME would keep `?` whereas the scorer counts it
        correct; this assumption applies identically to every model compared).
        A raw answer equal to the expected text is always correct. Later IME
        steps (validation, adoption) are not modelled.
    *   The unit tests compare the port with the groups in the C++ source and,
        when a C++ compiler is available, with the compiled C++ functions.
*   Sends `right_context` only when the test file has a `right_context` column.
*   Redirects `llama-server` stderr to a temporary file so long runs (600+
    rows) never stall on a 64 KB pipe buffer.
*   Counts per-row HTTP errors and timeouts (`--request-timeout`, default 30 s)
    as misses and reports the error count instead of aborting. A server that
    dies, drops the connection, returns malformed JSON, or gives 5 timeouts or
    HTTP 5xx answers in a row ends the run with exit code 3 and no score or
    report. Any pre-existing file at `--out` or `--out-json` is removed once
    inputs are validated and scoring starts, so a failed run never leaves an
    older report behind.
*   With `--server-url`, reads the model name from `GET /props` or requires
    `--model-label`; auto-detects `"mock": true` in `/health`, `/props` (also
    with `--model-label`), or any completion (or `--mark-mock`),
    printing `n/a (mock)` with zero percentages in stdout/Markdown and `null`
    in JSON.
*   Records host load average and CPU core count, and prints `"measured on a
    busy Mac, not a speed result"` when the Mac is under load.

### 5. `tools/ai/score_english.py`

Scores `english.tsv` (`typed<TAB>expected<TAB>kind`, where `kind` is
`completion`, `typo`, or `next-word`):

```sh
python3 tools/ai/score_english.py \
  --testset ~/ime/testset/english.tsv \
  --freq-dict path/to/frequency_dictionary_en_82_765.txt \
  --personal-dict ~/ime/user-dicts/english-personal.txt \
  --model ~/ime/models/SmolLM2-135M.gguf \
  --llama-server ~/ime/models/zenz-runtime-llama-v0.7.0/llama-server \
  --out ~/ime/results/2026-12-03-english-baseline.md
```

*   Strips trailing spaces from next-word prompts so GPT-2 / SmolLM2 BPE
    tokenizers predict leading-space tokens (`Ġword`) naturally. Extra
    candidates from `completion_probabilities[0]` are single-token
    approximations.
*   Counts per-row HTTP errors and timeouts (`--request-timeout`) as misses
    instead of aborting. A lost server ends the run with exit code 3 and no
    report, as in `score_japanese.py`.
*   Labels `completion` and `typo` timings as Python reference lookups (not
    IME C++ speed) and records host load average.
*   Pass `--mock-next-word` to exercise the HTTP next-word pipeline against a
    local loopback mock server when no SmolLM2 GGUF is present: next-word is
    printed as `n/a (mock)`, excluded from Overall Top-1 / Top-K, and flagged
    `MOCK RESULT — NOT A REAL MODEL SCORE`.

`score_english.py` approximates next-word rows. To score next-word models
exactly the way the app asks them (prompt rules, word list filter, top 3), and
for the English model trained on open papers (computer science papers mixed
with general English), see
[English next-word model on papers](english_papers_colab.md).

## Writing test sentences

`tools/ai/testset_builder.sh` shows one short writing prompt at a time, so you
never have to think of a sentence yourself. You read the situation (for
example 「同僚に、会議を木曜日に移したいと頼む一文」, with a short English line under
it), type one natural sentence with your own input method, and the tool saves
it as a test row.

```sh
tools/ai/testset_builder.sh              # opens http://127.0.0.1:<port>/ in your browser
tools/ai/testset_builder.sh --lang en    # open in English mode
tools/ai/testset_builder.sh --no-browser # only print the address
```

It uses `~/ime/build-tools/venv-ai` (SudachiPy), like the pair scripts. Stop it
with Ctrl+C or by closing the page.

*   **Japanese mode**: type a sentence, press Enter, check the reading, press
    Enter again. The reading box is hiragana and editable; most of the time you
    just press Enter. The reading comes from the same SudachiPy code and
    normalisation as `make_japanese_pairs.py` (`personal.tsv` is used when
    `~/ime/user-dicts/personal.tsv` exists), and what is saved is the reading
    box text after `normalize_reading_for_zenz` (katakana, half-width ASCII), the
    form `score_japanese.py` uses. The category comes from the prompt. For the
    few prompts that continue the one before, the tick box "Use my previous
    sentence as context" is already ticked and fills the context column; you
    can also tick it yourself for any prompt. It is off otherwise.
*   **English mode**: instructions are in English, you type a natural English
    sentence and the page lists the rows it will save. Rows are derived from
    the words you wrote, nothing is made up, and there are no `typo` rows:
    *   `completion`: up to 3 words of 4 or more letters (no apostrophe), spread
        over the sentence. `typed` is the first 2 letters (4-letter word), 3
        letters (5-7) or 4 letters (8 or more), as you wrote them; `expected` is
        the whole word.
    *   `next-word`: up to 3 words that have at least 2 words before them,
        spread over the sentence. `typed` is the text before the word (the last
        12 words at most, punctuation kept, no trailing space); `expected` is
        the word.
    *   Words with digits, `@`, `/`, `.` inside or hyphens are not used, and a
        row that is already in the file is not written twice.
*   **Warnings** (never blocking, Enter saves anyway): the whole sentence is a
    set phrase such as お世話になっております。, it is under 6 characters, or you
    already saved it. These are the same kinds of lines the test-set design
    note above tells you to avoid.
*   **Buttons**: Skip shows the next prompt (skipped prompts do not come back),
    Back opens the last sentence of this run for editing (Esc keeps the old one),
    Delete removes the last sentence of this run (click twice). Back and Delete
    only touch what this run wrote at the end of the file and refuse if you
    changed the file meanwhile.
*   **Progress**: the top line counts what is in the files, for example
    `42 / 300 Japanese, 12 / 100 English`. About 360 Japanese and 120 English
    prompts are in `tools/ai/testset_prompts.tsv` (all made up, no real names of
    people or companies), mixed so that the first 100 already cover every
    category: formal, casual, homophone, technical, name, long, date-time,
    number-unit, address, loanword, question, request, apology, reply and
    symbol. Add your own rows to that file if you like (columns: id, language,
    category, instruction, English line, follows).

Where things go (default `~/ime/testset`, or `--data-dir`; the folder is
created `0700`, the files `0600`, UTF-8):

| File | Content |
| --- | --- |
| `testset.tsv` | `reading<TAB>expected<TAB>category[<TAB>context]`, one row per sentence |
| `english.tsv` | `typed<TAB>expected<TAB>kind` rows, each group after a `# sentence: ...` comment line (the readers skip comment lines; the tool uses it to count sentences and to support Back and Delete) |
| `builder-progress.tsv` | prompt ids and events (`saved`, `skipped`, `deleted`) only, so a later run continues where you stopped; no sentence text |

Files are only appended to, never rewritten or replaced by an empty file. Each
saved block is one `write()` plus `fsync`, so closing the page or killing the
process mid-save cannot leave half a row; Back and Delete swap in a complete new
file with `os.replace`. Only one builder runs at a time per folder.

Nothing leaves the Mac. The server listens on `127.0.0.1` only (requests need
the right `Host` header and a per-run token), the page is one inline file with a
strict Content-Security-Policy (`default-src 'none'`, `connect-src 'self'`: no
fonts, scripts or requests from outside), no browser storage is used, and the
process prints counts only, never sentence text, also not in errors. It never
reads `~/Library/Application Support/Mozc`. Your sentences are kept out of
training automatically by `testset_guard`, which `make_japanese_pairs.py` and
`log_to_pairs.py` run against `testset.tsv`.

## Tests

```sh
~/ime/build-tools/venv-ai/bin/python -m unittest discover -s tools/ai/tests -v
```

`tools/run_regression.sh` runs the same suite in its `ai-tools` check, so the
test sentence builder tests (`test_testset_builder.py`) are included.
