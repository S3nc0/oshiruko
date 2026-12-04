# Changelog

Changes in the Oshiruko fork, newest first. The format is based on
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/). Mozkey's own release
notes are in [its README](docs/upstream/README.mozkey.md).

## [Unreleased]

### Changed

- 2026-12-04: Run the offline `tools/ai/tests` suite and `test_colab_finetune.py` in `tools/run_regression.sh` using configurable AI virtualenvs (`--ai-venv`, `--ai-train-venv`, `OSHIRUKO_BUILD_TOOLS_DIR`, `OSHIRUKO_AI_VENV`, `OSHIRUKO_AI_TRAIN_VENV`), recording a clear `SKIP` instead of a silent pass when a virtualenv is missing, and include `tools/dictionary/tests/test_oshiruko_ut.py`. Document local `~/ime/...` paths in `docs/dictionaries.md` and `docs/test_oshiruko_macos.md` as defaults rather than hard-coded locations ([#17](https://github.com/S3nc0/oshiruko/pull/17)).
- 2026-12-04: Put the full notices for the English word list into the macOS package (`licenses/english-word-list.txt`): SymSpell's MIT text, the Google Books Ngram CC BY 3.0 attribution and SCOWL's whole `Copyright` file, quoted exactly from the official repository. The package verify step now checks that the file is there, identical to the source and complete. See [the dictionaries guide](docs/dictionaries.md#english-word-list-notices) ([#16](https://github.com/S3nc0/oshiruko/pull/16)).
- 2026-12-04: Add the candidate window look to the Appearance page of the settings: theme, five base colours, corner radius, opacity, switches for the usage panel and the AI label, and a live preview. Settings apply without a restart, and settings you did not touch are kept. The Japanese label for opacity is now 不透明度. See [the appearance guide](docs/oshiruko_appearance.md) ([#10](https://github.com/S3nc0/oshiruko/pull/10)).
- 2026-12-03: Rewrite the Japanese README from the English one ([#6](https://github.com/S3nc0/oshiruko/pull/6)).
- 2026-12-03: Draw the candidate window, usage panel and status indicator in a Material 3 scheme, light and dark, with a green default. The new settings have no settings page yet; see [the appearance guide](docs/oshiruko_appearance.md) ([#5](https://github.com/S3nc0/oshiruko/pull/5)).
- 2026-12-03: Show the product as Oshiruko (お汁粉) with its own icon. Bundle IDs, install paths and the profile folder stay as they were ([#2](https://github.com/S3nc0/oshiruko/pull/2)).

### Fixed

- 2026-12-04: Check header-only and generated-include-only changes in separate steps in `tools/check_incremental_build.sh`, mention in its failure messages that another run may be using the folder, and add self-tests in `tools/tests/test_run_regression.py` covering incremental-check failures and AI virtualenv skips ([#17](https://github.com/S3nc0/oshiruko/pull/17)).
- 2026-12-04: Harden `tools/ai/` scoring and pair scripts: treat malformed JSON from `llama-server` as a fatal server error (exit 3), remove stale `--out`/`--out-json` files before scoring begins, avoid a duplicate `/props` request, include trailing-symbol counts in mock Markdown reports, parse nested `\item[...]` labels, defer raw line-number scans until an overlap is found, and apply mode `0700` to newly created parent output directories ([#11](https://github.com/S3nc0/oshiruko/pull/11)).
- 2026-12-04: Recompile C++ code when only a header or a generated file changed. Incremental builds on macOS kept old objects, so a package could carry an old dictionary. `tools/check_incremental_build.sh` checks this in the regression run and before packaging; see [the build guide](docs/build_oshiruko_macos.md#stale-objects) ([#8](https://github.com/S3nc0/oshiruko/pull/8)).

### Added

- 2026-12-04: The AI label also marks Japanese candidates that Zenz picked: the row with the same text for the same reading, also after Space went back to the normal conversion, and for several segments only where the pick's part, split once along the conversion Zenz was given, is known exactly; moving through the rows or resizing a segment never moves the label to another candidate. The candidates, their order and the committed text do not change. The pick is kept in memory only and forgotten on commit, cancel, reset, focus change, a changed reading, a new forced Zenz run, incognito and when Zenz is turned off. See the [design note](docs/design/english-mode.md#candidates-and-the-ai-label) ([#15](https://github.com/S3nc0/oshiruko/pull/15)).
- 2026-12-04: English next-word suggestions: after a space or punctuation, SmolLM2-135M on your Mac suggests up to 3 words with the AI label, in the background so no key waits, and answers for changed text are dropped. Tab or ↓ enters the list; other keys work as before. The model (Q8_0, 144.8 MB) is built by `tools/english/prepare_next_word_model.sh` from a pinned revision and its hash is checked in the package build. See the [design note](docs/design/english-mode.md#next-word-suggestions-as-built) ([#14](https://github.com/S3nc0/oshiruko/pull/14)).
- 2026-12-04: English tab in the settings, after Appearance: the English suggestions switch, the list of apps that keep direct input (add, remove, restore defaults) and the Learn my words switch. Settings you did not touch are kept as they are. See [the English settings guide](docs/english_settings.md) ([#13](https://github.com/S3nc0/oshiruko/pull/13)).
- 2026-12-04: English mode in the "A" input source: completion and spelling fixes from a pinned word list, with Space always committing exactly what was typed. It replaces direct input unless `english_suggestions` is off; terminals, VS Code and Xcode keep direct input. Learning your own words is off by default (`english_learn_words`). See the [design note](docs/design/english-mode.md). The settings have no settings page yet ([#12](https://github.com/S3nc0/oshiruko/pull/12)).
- 2026-12-04: Colab fine-tuning notebook (`tools/ai/colab/finetune_zenz.ipynb`) and helpers for Zenz Base A (`zenz-v3.1-small` safetensors) and Base B (`zenz-v3.2-small` unpacked from GGUF with a 1,000-sentence tokenizer parity check), exporting verified `Q5_K_M` GGUF files, with a [guide](docs/fine_tune_colab.md). Full training runs are still planned ([#11](https://github.com/S3nc0/oshiruko/pull/11)).
- 2026-12-04: Opt-in typing logger that saves confirmed conversions to a local, owner-only file, with a [guide](docs/typing_logger.md) ([#9](https://github.com/S3nc0/oshiruko/pull/9)).
- 2026-12-03: Optional Wikipedia and NEologd dictionary, with pinned downloads, ranked low so common conversions stay the same, and a guide to the dictionaries and word lists ([#7](https://github.com/S3nc0/oshiruko/pull/7)).
- 2026-12-03: Scripts in `tools/ai/` that build training pairs and score the conversion models on local test sets, with a [guide](docs/ai_data_and_scoring.md) ([#4](https://github.com/S3nc0/oshiruko/pull/4)).
- 2026-12-03: One regression command, `tools/run_regression.sh`, with input-flow tests and a baseline ([#3](https://github.com/S3nc0/oshiruko/pull/3)).
- 2026-12-03: READMEs in English and Japanese, the logo and this changelog. Mozkey's README moved to `docs/upstream/` ([#2](https://github.com/S3nc0/oshiruko/pull/2)).
- 2026-12-03: Build setup for Apple Silicon ([#1](https://github.com/S3nc0/oshiruko/pull/1)).
