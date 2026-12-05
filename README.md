**English** | [日本語](README.ja.md)

<p align="center">
  <img src="docs/images/readme/banner.svg" alt="Banner: a green bowl of oshiruko, red bean soup with two toasted mochi, steaming beside the name Oshiruko (お汁粉) and four keyboard keys: あ, A, 英数 and かな" width="100%">
</p>

<p align="center">
  <img src="assets/logo/oshiruko-logo-192.png" alt="Oshiruko pixel-art logo" width="64"><br>
  <b>A warm, private Japanese + English input method for macOS: big dictionaries for the words, a small on-device AI for the context, in a Material 3 green window.</b>
</p>

<p align="center">
  <a href="#licence"><img src="docs/images/readme/badges/licence.svg" alt="Licence: BSD-3-Clause"></a>
  <a href="#quick-start"><img src="docs/images/readme/badges/macos.svg" alt="macOS 12 or later, Apple Silicon"></a>
  <a href="docs/build_oshiruko_macos.md"><img src="docs/images/readme/badges/bazel.svg" alt="Build: Bazel"></a>
  <a href="docs/build_oshiruko_macos.md"><img src="docs/images/readme/badges/qt.svg" alt="Settings: Qt 6.9"></a>
  <a href="#privacy"><img src="docs/images/readme/badges/offline.svg" alt="AI: on-device, offline"></a>
</p>

> [!NOTE]
> **Everything runs on your Mac. Nothing you type leaves it.** Conversion, both AI models and the opt-in typing log stay on this machine, and Oshiruko makes no network calls while you type.

Oshiruko is a fork of [Mozkey](https://github.com/koyasi777/mozkey) (Mozc with the Zenz model on macOS), still in development: Japanese mode (あ) and English mode (A) both work; fine-tuning Zenz on your own writing is planned. The name: *oshiruko* is sweet red bean soup with mochi, a cousin of *zenzai* (ぜんざい). Zenzai is the AI conversion system inside, so Oshiruko is the bowl it's served in.

## A look inside

Screenshots of a local build at the default Medium size, with made-up text. The window follows macOS light and dark.

<table>
  <tr>
    <td align="center"><img src="docs/images/readme/candidates-light.en.webp" alt="Conversion window in light mode: きしゃ converted, 貴社 first and focused with the AI label, then 記者, 汽車 and more, with the page count and Space Next, Enter Commit in the footer" width="200"></td>
    <td align="center"><img src="docs/images/readme/candidates-dark.en.webp" alt="The same conversion window in dark mode" width="200"></td>
    <td align="center"><img src="docs/images/readme/usage-light.en.webp" alt="Conversion window with the usage panel beside it: meanings and examples for 貴社, 記者 and 汽車, and the note Chosen by AI from the context" width="340"></td>
  </tr>
  <tr>
    <td align="center"><b>Japanese, light</b></td>
    <td align="center"><b>Japanese, dark</b></td>
    <td align="center"><b>Usage panel</b></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/readme/english-list-light.en.webp" alt="English mode for the typed word wond: wonderful, wonder, wondering, wonders and wondered, then the fixes word, wood and wind; wonderful is focused" width="200"></td>
    <td align="center"><img src="docs/images/readme/smart-date-dark.en.webp" alt="English mode for date: the word, then December 5, 2026 and four more date forms, then dates, dated and dateline" width="200"></td>
    <td align="center"><img src="docs/images/readme/next-word-dark.en.webp" alt="Next-word ideas in dark mode: your, the and all, each with the AI label" width="200"></td>
  </tr>
  <tr>
    <td align="center"><b>English suggestions</b></td>
    <td align="center"><b>Smart rows: the date</b></td>
    <td align="center"><b>Next-word ideas</b></td>
  </tr>
</table>

<p align="center"><img src="docs/images/readme/settings-light.en.webp" alt="Settings, Appearance tab: live preview of the candidate window, theme, size, base color, corner radius, opacity and two switches" width="440"><br><sub><b>Settings: Appearance</b></sub></p>

<p align="center"><img src="docs/images/readme/sizes-light.en.webp" alt="The conversion window in its three sizes side by side: Small, Medium and Large" width="640"><br><sub>Three sizes on the Appearance page: Small, Medium (the default) and Large.</sub></p>

<details>
<summary>More: the calculator, dark settings, the English tab and the dictionary tool</summary>

<table>
  <tr>
    <td align="center"><img src="docs/images/readme/calculator-light.en.webp" alt="The calculator list: 36, offered after typing 12*3=" width="200"><br><b>Calculator: 12*3=</b></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/readme/settings-dark.en.webp" alt="Settings, Appearance tab, in dark mode" width="440"><br><b>Settings in dark mode</b></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/readme/settings-english-light.en.webp" alt="Settings, English tab: English suggestions on, the apps that keep direct input, and Learn my words off" width="440"><br><b>Settings: English</b></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/readme/dictionary-tool-light.en.webp" alt="Dictionary tool with a made-up user dictionary, My words: おしるこ お汁粉, もちもち モチモチ, こしあん こし餡, しらたま 白玉, あずきいろ 小豆色" width="520"><br><b>Dictionary tool</b></td>
  </tr>
</table>

</details>

## What you can do

<table>
  <tr>
    <td valign="top" width="33%"><img src="docs/images/readme/icons/zenz.svg" alt="" width="32"> <b>Japanese with on-device AI</b><br>Mozc finds the words; the Zenz model picks by context: 貴社 in a cover letter, 汽車 in a train story.</td>
    <td valign="top" width="33%"><img src="docs/images/readme/icons/english.svg" alt="" width="32"> <b>English mode</b><br>Completions and typo fixes as you type, next-word ideas after a space. Nothing is replaced unless you choose it.</td>
    <td valign="top" width="33%"><img src="docs/images/readme/icons/calendar.svg" alt="" width="32"> <b>Smart rows</b><br>"date", "time", "arrow" or <code>12*3=</code> offer today's date, the time, → or 36.</td>
  </tr>
  <tr>
    <td valign="top"><img src="docs/images/readme/icons/toggle.svg" alt="" width="32"> <b>Press twice to toggle</b><br>英数 twice: English suggestions on or off. かな twice: live conversion off or on.</td>
    <td valign="top"><img src="docs/images/readme/icons/book.svg" alt="" width="32"> <b>Your own words</b><br>User dictionaries and the dictionary tool, for your names and terms or a whole imported list.</td>
    <td valign="top"><img src="docs/images/readme/icons/appearance.svg" alt="" width="32"> <b>Material 3 look</b><br>Light, dark or auto; three sizes, five base colours, corner radius and opacity, with a live preview.</td>
  </tr>
  <tr>
    <td valign="top"><img src="docs/images/readme/icons/usage.svg" alt="" width="32"> <b>Usage panel and AI label</b><br>Meanings and examples beside the list. The AI label marks the word the model chose.</td>
    <td valign="top"><img src="docs/images/readme/icons/privacy.svg" alt="" width="32"> <b>Private by design</b><br>No network while typing. Learning your English words and the typing log are opt-in, and both are stored encrypted.</td>
    <td valign="top"><img src="docs/images/readme/icons/layers.svg" alt="" width="32"> <b>Big built-in dictionaries</b><br>UT dictionaries (SudachiDict, names, places) and net words from nico/pixiv; Wikipedia and NEologd optional.</td>
  </tr>
</table>

Every feature in detail, with the design behind it: **[docs/features.md](docs/features.md)**.

## Quick start

### Install a package

You need macOS 12 or later on an Apple Silicon Mac (built and tested on macOS 26). The package is about 280 MB with both AI models. No package is published yet, so build one first ([below](#build-from-source)).

1. **Open** the `.pkg` in Finder. It is unsigned, so macOS blocks it the first time.
2. **Allow it** in System Settings > Privacy & Security (Open Anyway), then run the installer.
3. **Log out and back in.**
4. **Add the input sources**: **Hiragana (Oshiruko)** and **Alphanumeric (Oshiruko)** in System Settings > Keyboard > Input Sources.

> [!IMPORTANT]
> **Oshiruko replaces Mozc and Mozkey.** It uses the same bundle ID, install path and profile folder, so it cannot be installed beside them. Settings, history and user dictionaries in `~/Library/Application Support/Mozc` carry over.

### Build from source

You need Xcode 16 or later (the Command Line Tools alone are not enough), Bazelisk, CMake, Python 3.12 or later and about 15 GB of free disk space.

```sh
git clone https://github.com/S3nc0/oshiruko.git
cd oshiruko
```

Then follow **[docs/build_oshiruko_macos.md](docs/build_oshiruko_macos.md)**: it prepares the dictionary, Qt, the Zenz runtime and the English model, builds `src/bazel-bin/mac/Mozc.pkg` and covers install and uninstall.

## Keys

The same keys in both modes; what they do depends on the mode.

| Key | English (A) | 日本語 (あ) |
| --- | --- | --- |
| 英数 twice | Turns English suggestions on or off | Selects A, then turns English suggestions on or off. While you are typing Japanese it only switches to half-width and commits; the setting does not change |
| かな twice | Selects あ, then turns live conversion off or on | Turns live conversion off or on; with text selected, reconverts it |
| Tab / ↓ | Enters the list at its top row (the word as typed) | Opens the predictions (↓ while suggestions show) |
| 1–9 | Chooses a row, once Tab or ↓ has entered the list | Chooses a candidate in the list |
| Space | Commits exactly what you typed, plus a space | Converts; again for the next candidate |
| Enter | Commits the highlighted row; with none, commits the word and passes Enter on | Commits |
| Ctrl+Backspace | Commits a word you are typing first, then goes to the app as usual | Takes back the last commit (Undo) |

Details: [English mode keys](docs/design/english-mode.md#keys), [英数 twice](docs/english_settings.md#shortcut-press-英数-twice), [かな twice](docs/configurations.md#live-conversion-press-かな-twice-macos).

## Privacy

- Conversion and AI run on your Mac. No network calls while typing.
- English typing is not logged. In "A", every key goes to the converter process on your Mac and is kept in memory only, except in password fields, during Secure Event Input, in the listed apps and with the setting off. For next-word ideas the model on your Mac reads at most 128 characters before the cursor, after the same filter Zenz uses (URLs, emails, paths and long numbers mean no request), in memory only; nothing is read in incognito or private input. Learning your English words is off until you turn it on. It keeps single words and their counts in an encrypted file on your Mac, and nothing from incognito mode or password fields. Clearing the history deletes it ([details](docs/design/english-mode.md#passwords-incognito-recording)).
- The typing log is off until you turn it on and stays on your Mac. It skips incognito mode, password fields, emails, long numbers and ASCII-only text; [the guide](docs/typing_logger.md) lists the exact rules and limits.
- The typing log notices a logged word that you delete and type again, or reconvert, from the keys alone; it never reads the text in the app and stores nothing new. See [the guide](docs/typing_logger.md#later-fixes).
- Every line of the typing log is encrypted before it is written (AES-256 with an HMAC-SHA256 check), with a random key kept in your login Keychain on this Mac, not in iCloud; each update of the package starts a new key. Reading it back for training goes through a small reader that macOS asks you to allow, once per key in a run; deleting the Keychain key makes the log unreadable for good. FileVault is separate and still worth having. See [the guide](docs/typing_logger.md#encryption).
- Only cleaned training pairs (`train.jsonl` and `check.jsonl`) go to Colab, never raw logs or your writing folder; delete them from Drive after downloading the `.gguf`.
- Generated dictionaries, models, logs and your corpus are never pushed to GitHub.

## Models

| Model | Size | Role |
| --- | --- | --- |
| zenz-v3.2-small | 95M | Daily Japanese model (working) |
| zenz-v3.1-small (fine-tune A) | 90M | Your writing, from clean weights (planned) |
| zenz-v3.2-small (fine-tune B) | 95M | Your writing, unpacked from GGUF (planned) |
| SmolLM2-135M | 135M | English next-word suggestions (working; 360M tested, not better enough for its size) |

Training runs on Google Colab with [tools/ai/colab/finetune_zenz.ipynb](tools/ai/colab/finetune_zenz.ipynb) ([guide](docs/fine_tune_colab.md)); your Mac only runs the models. Full training runs and a three-way test on your own sentences are still planned.

## Status and roadmap

- [x] Plan, data sources and licences
- [x] Material 3 green design (candidate window, settings, tokens)
- [x] Opt-in typing logger
- [x] **A** · Fork Mozkey, build, rename to Oshiruko, test baseline
- [x] **B** · English engine, M3 renderer, UT dictionaries, training-data tools
- [ ] **C** · AI next-word, settings page, Colab fine-tunes
- [ ] **D** · Model comparison, reviews, first release on your Mac

## Tech stack

| Part | What we use |
| --- | --- |
| Engine | Mozc (C++), with Mozkey's Zenz integration |
| macOS side | Objective-C++, Input Method Kit, AppKit for the candidate window and usage panel |
| Settings and dictionary tool | Qt 6.9 |
| On-device AI | llama.cpp runtime bundled in the app, Zenz v3.2-small (GGUF Q5_K_M), SmolLM2-135M (GGUF Q8_0) |
| English mode | Own SymSpell-style completion and spelling code, smart rows, Mozc's calculator |
| Build and tests | Bazel (through Bazelisk), CMake for Qt, Python tools, GoogleTest |
| Data and training | merge-ut-dictionaries, Python scripts, a Google Colab notebook |

## Project layout

```text
oshiruko/
├── assets/logo/    pixel-art logo (48, 192, 384 px) and the scripts that draw it and the app icons
├── docs/           build guide, feature details, plus the docs that came with Mozc and Mozkey
│   ├── images/     README banner, badges, icons and screenshots
│   └── upstream/   Mozkey's own README
├── src/            the input method (Mozc + Mozkey code, Bazel workspace)
│   ├── english/    English mode: completion, spelling and key handling
│   ├── gui/        settings, dictionary tool and other dialogs
│   ├── mac/        macOS app, installer, uninstaller and Zenz runtime
│   └── renderer/   candidate window
├── tools/          dictionary preparation, training pairs, Colab fine-tuning and scoring, release and runtime checks
└── CHANGELOG.md    what changed in the fork
```

Inside `src/`, files, bundle IDs and install paths keep their Mozc names, so that upstream updates stay easy to merge.

**For maintainers:** [Changelog](CHANGELOG.md) · [Features in detail](docs/features.md) · [Build guide](docs/build_oshiruko_macos.md) · [Tests](docs/test_oshiruko_macos.md) · [Appearance](docs/oshiruko_appearance.md) · [English settings](docs/english_settings.md) · [Dictionaries](docs/dictionaries.md) · [Typing log](docs/typing_logger.md) · [Colab fine-tuning](docs/fine_tune_colab.md)

This README (in both languages), the changelog and the docs are updated as work is merged.

## Credits

Oshiruko stands on these projects; the ones marked *planned* are not used in the code yet. The full list of what the macOS package contains, with every copyright notice and licence text, is [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md); the app shows it under **About → Licences**. The licence decisions and the release checklist are in [docs/release_licences.md](docs/release_licences.md). Public release packages leave out the mozcdic-ut-jawiki and mozcdic-ut-neologd dictionaries; a build that adds them with `tools/dictionary/prepare_oshiruko_ut.sh` is for personal use only.

| Project | Used for | Licence |
| --- | --- | --- |
| [Mozc](https://github.com/google/mozc) | Conversion engine | BSD-3-Clause (code) |
| [Mozkey](https://github.com/koyasi777/mozkey) | Mozc + Zenz on macOS, base of the fork ([its README](docs/upstream/README.mozkey.md)) | Mozc's LICENSE (BSD-3-Clause) |
| [Qt](https://www.qt.io/) 6.9.1 (qtbase) | Settings, About and dictionary windows (shipped as shared frameworks) | LGPL-3.0 |
| [llama.cpp](https://github.com/ggml-org/llama.cpp) | Runs the models (`llama-server`) | MIT |
| [Abseil](https://github.com/abseil/abseil-cpp), [Protocol Buffers](https://github.com/protocolbuffers/protobuf) | Libraries linked into the IME | Apache 2.0; BSD-3-Clause |
| [merge-ut-dictionaries](https://github.com/utuhiro78/merge-ut-dictionaries) | UT dictionaries | Apache 2.0 (code), mixed (data); each source is listed in the notices |
| [Zenz](https://huggingface.co/Miwa-Keita/zenz-v3.2-small-gguf) | Japanese AI model | Model card: Apache 2.0; its base model [gpt2-small-japanese-char](https://huggingface.co/ku-nlp/gpt2-small-japanese-char): CC BY-SA 4.0 (unresolved; a question to the author has been drafted) |
| [SymSpell](https://github.com/wolfgarbe/symspell) | Word list and algorithm for English completion and spelling | MIT; word list also CC BY 3.0 and SCOWL notices |
| [SmolLM2](https://huggingface.co/HuggingFaceTB/SmolLM2-135M) | English next-word model | Apache 2.0 |
| [Codixel](https://github.com/mankidev/codixel) | Tool used to draw the pixel-art logo (not shipped) | MIT |
| [material-color-utilities](https://github.com/material-foundation/material-color-utilities) | Tool used to work out the M3 colour schemes (not shipped) | Apache 2.0 |

The English word list contains words from the UK Advanced Cryptics Dictionary (UKACD), through SCOWL. UKACD's notice: **Copyright (c) J Ross Beresford 1993-1999. All Rights Reserved.** Its terms are quoted in full in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md#symspell-english-word-list-google-books-ngram-scowl) and in the app's licence files.

Every bundled dictionary and its terms: [docs/dictionaries.md](docs/dictionaries.md). Third-party notices: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Licence

Oshiruko's own code is under the BSD 3-Clause License: see [LICENSE-OSHIRUKO](LICENSE-OSHIRUKO). The files Oshiruko added say so in their header (`Copyright 2026 Oshiruko contributors`, `SPDX-License-Identifier: BSD-3-Clause`). The code from Mozc and Mozkey keeps upstream's [LICENSE](LICENSE) (Mozc's BSD-3-Clause text plus dictionary terms), and the third-party parts keep their own terms, listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

<p align="center"><sub>お汁粉はあたたかいうちにどうぞ</sub></p>
