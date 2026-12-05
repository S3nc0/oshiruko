<div align="center">

<img src="assets/logo/oshiruko-logo-192.png" width="192" height="192" alt="Oshiruko logo: a pixel-art bowl of red bean soup with toasted mochi">

# Oshiruko

### お汁粉 · A warm, private Japanese + English input method for macOS

Dictionary power from **Mozc + UT**, context from a **local Zenz model**, in a **Material 3** green window.<br>
Everything runs on your Mac. Nothing you type leaves it.

**English** · [日本語](README.ja.md)

![macOS](https://img.shields.io/badge/macOS-Apple%20Silicon-1a1c19?style=flat-square&logo=apple&logoColor=white)
![Status](https://img.shields.io/badge/status-in%20development-78dc77?style=flat-square)
![AI](https://img.shields.io/badge/AI-on--device-006e1c?style=flat-square)
![UI](https://img.shields.io/badge/UI-Material%203-bcebf0?style=flat-square)

</div>

---

## Why Oshiruko

Google Japanese Input converts well but its UI can't be changed. Apple's IME looks good but knows few rare words. Oshiruko takes the best of both and makes it yours. Points marked *planned* are not in the code yet.

- **Knows more words**: Mozc plus the UT dictionaries (SudachiDict, names, places) and net slang. Wikipedia and NEologd words are an optional build step ([details](docs/dictionaries.md)).
- **Understands context**: a small AI model picks 貴社 in a job email and 汽車 in a train story.
- **Learns your writing** *(planned)*: fine-tuned on your own reports and stories, kept only if it scores better.
- **Looks the way you want**: a Material 3 candidate window in light, dark or your own colours, with three sizes, five base colours, corner radius, opacity and a live preview on the Appearance page of the settings ([details](docs/oshiruko_appearance.md)).
- **Types English too**: completion and spelling fixes in the same window, and next-word ideas from a small AI model after each word.

> The name: *oshiruko* is sweet red bean soup with mochi, a cousin of *zenzai* (ぜんざい). Zenzai is the name of the AI conversion system inside, so Oshiruko is the bowl it's served in.

## Features

| | Japanese mode (あ), working | English mode (A), working |
| --- | --- | --- |
| **Engine** | Mozc + UT dictionaries + your user dictionary | SymSpell word list (82,834 words) + your own words |
| **AI** | Zenz v3.2-small picks by context (your fine-tune: planned) | SmolLM2-135M suggests up to 3 next words after a space or punctuation, without slowing typing |
| **You choose** | Number keys, arrows, Tab, Enter | Space types exactly what you wrote; nothing is auto-replaced |
| **Speed** | The normal result shows first, the AI correction follows | Completions under 10 ms |

**English mode** replaces direct input in "A". Letters are underlined until you commit the word; Tab or ↓ enters the list. Terminals, VS Code and Xcode keep direct input by default, and the setting `english_suggestions` turns English mode off everywhere; pressing 英数 twice turns it on or off without opening the settings and shows "Suggestions on" or "Suggestions off" for a moment. It can also put the words you use often first (`english_learn_words`, off by default). All three settings, including the list of apps that keep direct input, are on the English tab of the settings ([details](docs/english_settings.md)). The word list is an optional build step ([details](docs/build_oshiruko_macos.md)).

**Smart rows** come first in the English list, after the word as you typed it: "date" or "today" adds today's date in five forms ("December 4, 2026", "4 December 2026", "2026-12-04", "12/4/2026", "2026/12/04"), "tomorrow" and "yesterday" the same for that day, "time" or "now" the time ("4:45 PM", "16:45"), "day", "month" and "year" today's weekday, month and year, and words such as "arrow", "degree", "euro" or "check" their symbols (→ ° € ✓). Only the whole word counts, in any case. An arithmetic expression ending in "=", such as `12*3=`, offers its result after the "=" in a small list of its own. Choose them like completions: Space still adds exactly what you typed. They are not AI and carry no label, and they are never learned ([details](docs/design/english-mode.md#smart-rows)).

**Next-word ideas** appear after a space or punctuation, marked with the AI label. They never delay a key: the model answers in the background, and an answer for text that has changed since is dropped. Tab or ↓ enters the list, then Enter, a number or a click adds the word; any other key works exactly as if no list were shown. Only words that are a single model token can be suggested. The model is built by an optional script ([details](src/mac/installer/zenz_runtime/README.md#english-next-word-model)).

**Live conversion** (ライブ変換) shows the conversion while you type. Pressing かな twice turns it off or on without opening the settings and shows "Live conversion: Off" or "On" for a moment; text you are typing is kept. With text selected, かな twice still reconverts it; it no longer undoes the last commit (use Ctrl+Backspace) ([details](docs/configurations.md#live-conversion-press-かな-twice-macos)).

**Also working:** a usage panel, a conversion status indicator, adjustable corner radius and opacity for the candidate window, and an opt-in [typing log](docs/typing_logger.md) for training.

**The "AI" label** marks English next-word suggestions and, in Japanese, the candidate Zenz picked. Zenz shows its pick in the text you are typing; when you press Space to see the candidates, the row with the same text carries the label, also after Space went back to the normal conversion. With several segments, the pick is split once along the normal conversion Zenz was given; only the part under the selected segment is marked, and nothing is marked when that part cannot be told exactly (for example after you change a segment's length). Moving through the rows does not move the label. A pick that is not among the candidates gets no row, and the candidates and their order never change. The pick is kept in memory only until you commit, cancel, change the reading, run Zenz again or leave the field, and not at all in incognito. The Appearance switch "Label candidates chosen by AI" hides the label.

## How it works

The full design. Today the あ path, the whole A path including the SmolLM2 next-word suggestions, and the typing log work; only the Colab training runs are still planned.

```mermaid
flowchart LR
    K[Your keystrokes] --> M{Mode}
    M -->|あ| J[Mozc engine<br/>UT + user dictionaries]
    J --> Z[Zenz model<br/>picks by context]
    M -->|A| E[SymSpell<br/>completion + spelling]
    E --> S[SmolLM2<br/>next word, async]
    Z --> W[Candidate window<br/>Material 3 green]
    S --> W
    W --> T[Committed text]
    T -. opt-in, local .-> L[(Typing log)]
    L -. Colab fine-tune .-> Z
```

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

## Getting started

**You need:** an Apple Silicon Mac (built for an M5 MacBook Air), Xcode 16+, Bazelisk, CMake, Python 3.12+ and about 15 GB of free disk space.

1. Clone this repository.
2. Build the package by following [docs/build_oshiruko_macos.md](docs/build_oshiruko_macos.md). It also covers the dictionary and the Zenz model.
3. Install `Mozc.pkg`, then log out and back in.
4. Add **Hiragana (Oshiruko)** and **Alphanumeric (Oshiruko)** in System Settings > Keyboard > Input Sources.

> **Oshiruko replaces Mozc and Mozkey.** It uses the same bundle ID, install path and profile folder, so it cannot be installed beside them. Settings, history and user dictionaries in `~/Library/Application Support/Mozc` carry over.

This README (in both languages), the [changelog](CHANGELOG.md) and the docs are updated as work is merged.

## Project layout

```text
oshiruko/
├── assets/logo/    pixel-art logo (48, 192, 384 px) and the scripts that draw it and the app icons
├── docs/           build guide, plus the docs that came with Mozc and Mozkey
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

## Privacy

- Conversion and AI run on your Mac. No network calls while typing.
- English typing is not logged. In "A", every key goes to the converter process on your Mac and is kept in memory only, except in password fields, during Secure Event Input, in the listed apps and with the setting off. For next-word ideas the model on your Mac reads at most 128 characters before the cursor, after the same filter Zenz uses (URLs, emails, paths and long numbers mean no request), in memory only; nothing is read in incognito or private input. Learning your English words is off until you turn it on. It keeps single words and their counts in an encrypted file on your Mac, and nothing from incognito mode or password fields. Clearing the history deletes it.
- The typing log is off until you turn it on and stays on your Mac. It skips incognito mode, password fields, emails, long numbers and ASCII-only text; [the guide](docs/typing_logger.md) lists the exact rules and limits.
- Only cleaned training pairs (`train.jsonl` and `check.jsonl`) go to Colab, never raw logs or your writing folder; delete them from Drive after downloading the `.gguf`.
- Generated dictionaries, models, logs and your corpus are never pushed to GitHub.

## Credits and licences

Oshiruko stands on these projects; the ones marked *planned* are not used in the code yet. Built IMEs, dictionaries and models are for personal use only.

| Project | Used for | Licence |
| --- | --- | --- |
| [Mozc](https://github.com/google/mozc) | Conversion engine | BSD-3-Clause (code) |
| [Mozkey](https://github.com/koyasi777/mozkey) | Mozc + Zenz on macOS, base of the fork ([its README](docs/upstream/README.mozkey.md)) | See its LICENSE |
| [merge-ut-dictionaries](https://github.com/utuhiro78/merge-ut-dictionaries) | UT dictionaries | Apache 2.0 (code), mixed (data) |
| [Zenz](https://huggingface.co/Miwa-Keita) | Japanese AI models | CC BY-SA 4.0 |
| [SymSpell](https://github.com/wolfgarbe/symspell) | Word list and algorithm for English completion and spelling | MIT |
| [SmolLM2](https://huggingface.co/HuggingFaceTB/SmolLM2-135M) | English next-word model | Apache 2.0 |
| [Codixel](https://github.com/mankidev/codixel) | Pixel-art logo | MIT |
| [material-color-utilities](https://github.com/material-foundation/material-color-utilities) | Generated the M3 colour schemes | Apache 2.0 |

The fork keeps upstream's [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). A licence for Oshiruko's own additions has not been chosen yet.

<div align="center"><sub>お汁粉はあたたかいうちにどうぞ</sub></div>
