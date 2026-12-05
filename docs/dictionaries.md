# Oshiruko Dictionaries and Word Lists

This document describes the built-in UT dictionaries, Japanese user dictionaries, the English word lists of English mode, and their licences. All generated dictionary files stay out of Git.

## 1. Built-in UT dictionaries

Mozkey's daily dictionary pipeline (`tools/dictionary/prepare_daily_dictionary.sh`) builds and includes:

*   `mozcdic-ut-place-names` + `mozcdic-ut-sudachidict` (`mozcdic-ut-daily.txt`)
*   `mozcdic-ut-personal-names` (`mozcdic-ut-personal-names-daily.txt`)
*   `dic-nico-intersection-pixiv` (`dic-nico-pixiv-delta.txt`)
*   `koyasi-syntax-guard.txt`

To optionally add `mozcdic-ut-jawiki` and `mozcdic-ut-neologd` without duplicating `sudachidict`, `place-names`, or `personal-names`, run `tools/dictionary/prepare_oshiruko_ut.sh` after `prepare_daily_dictionary.sh`:

```sh
tools/dictionary/prepare_daily_dictionary.sh
tools/dictionary/prepare_oshiruko_ut.sh
```

To build with only the daily dictionary, omit `prepare_oshiruko_ut.sh`. Re-running `prepare_daily_dictionary.sh` removes any stale file under `src/data/dictionary_koyasi/generated/oshiruko/`.

`prepare_oshiruko_ut.sh`:

1.  Clears any previous output under `src/data/dictionary_koyasi/generated/oshiruko/` and checks that all four daily files under `src/data/dictionary_koyasi/generated/profiled/` exist.
2.  Fetches `merge-ut-dictionaries`, `mozcdic-ut-jawiki`, `mozcdic-ut-neologd`, and the dated Japanese Wikipedia index pinned in `tools/dictionary/locks/oshiruko_ut_sources.json` via `tools/dictionary/oshiruko_ut_inputs.py`, verifying commit revisions, `merge_dictionaries.py` blob hash, and `.txt.bz2` byte sizes and SHA-256 hashes.
3.  Applies `tools/dictionary/patches/merge_ut_mozkey_local.patch` so POS IDs match this fork's `src/data/dictionary_oss/id.def` and entries already in `dictionary0*.txt` are removed, with only `jawiki` and `neologd` enabled.
4.  Runs `tools/dictionary/profile_merge_ut.py --profile daily` followed by `tools/dictionary/profile_oshiruko_ut.py`, which deduplicates against `dictionary0*.txt` and all four daily files, drops redundant same-hiragana entries, kana-only entries whose reading already exists in base/daily, and leading-digit entries on existing readings, and assigns weaker costs (similar to `tools/dictionary/profile_personal_names.py`) so new candidates do not displace established spellings.
5.  Writes `src/data/dictionary_koyasi/generated/oshiruko/mozcdic-ut-jawiki-neologd.txt`, which Bazel includes via `//data/dictionary_koyasi:oshiruko_ut_extra_local` without editing `dictionary00.txt`.

`//data/dictionary_oss:evaluation_diff_test` checks conversions with and without the optional file. Rows that improve with the file are listed in `src/data/dictionary_oss/evaluation_oshiruko_overlay.tsv`; check that file when you update the lock.

Regenerate both scripts after any upstream Mozc merge that updates `id.def`.

## 2. Japanese user dictionaries

Keep Japanese user dictionaries in a local folder outside the repository (for example, `~/ime/user-dicts/`) and import them through the dictionary tool rather than compiling them into the system dictionary.

### UniDic-to-Mozc (~267k words)

1.  Obtain or generate the converted Mozc user-dictionary text file from [UniDic-to-Mozc](https://github.com/jassdack/UniDic-to-Mozc) (do not import raw UniDic `lex.csv`).
2.  Save it in your local user-dictionaries folder (for example, `~/ime/user-dicts/`).
3.  Open the dictionary tool (Dictionary Tool, `辞書ツール`).
4.  Choose **管理** (Manage) -> **新規辞書にインポート...** (Import to new dictionary...), select the file (UTF-8), and name the dictionary (for example, `UniDic`).

### Personal words (`personal.tsv`)

A `personal.tsv` file (for example, `~/ime/user-dicts/personal.tsv`) holds your custom Japanese entries in Mozc's tab-separated user-dictionary format:

```text
reading<TAB>word<TAB>part_of_speech<TAB>comment
```

Lines starting with `#` are comments. Example:

```text
おしるこ	お汁粉	名詞	Oshiruko IME
```

To import or update it:

1.  Open **辞書ツール** -> **管理** -> **選択した辞書にインポート...** (or **新規辞書にインポート...** on first import).
2.  Select your `personal.tsv` file (UTF-8).

## 3. English word lists

English mode ([design note](design/english-mode.md)) uses two lists:

*   The frequency list, copied into the app. `tools/english/prepare_word_list.sh` downloads the pinned file below to `src/data/english/generated/`, which Git ignores. Without it the app builds, and English mode shows no completions or fixes.
*   `english-personal.txt` in the profile folder (`~/Library/Application Support/Mozc/`). Put a copy of your personal list there; it is read again when its date changes and English mode starts.

File details (if you keep local source copies outside the repository, a folder such as `~/ime/user-dicts/` is a convenient default):

*   `frequency_dictionary_en_82_765.txt` — SymSpell's English frequency list (`word<SPACE>count`, lowercase terms), downloaded to `src/data/english/generated/frequency_dictionary_en_82_765.txt` by `tools/english/prepare_word_list.sh`.
    *   Pinned source: `https://raw.githubusercontent.com/wolfgarbe/SymSpell/6b8efd7d5053b68013e0193357a79011aa648ce2/SymSpell/frequency_dictionary_en_82_765.txt`
    *   Verified size and hash: `1,332,881` bytes, `82,834` lines (not `82,765`), SHA-256 `c604e1121e398ae7c7fbf777f11e0a0f2fa66eda932cb9fba1321466cf3acd7b`.
    *   Loader note: the file starts with a UTF-8 BOM (`0xEF 0xBB 0xBF`). Any loader must strip the BOM (for example, open with `utf-8-sig` or strip `\uFEFF`) or the first word (`the`) will not match.
*   `english-personal.txt` — your personal English terms, one word per line (UTF-8; blank lines and `#` comments ignored); copy it to `~/Library/Application Support/Mozc/english-personal.txt`.

## 4. Licences

There are two macOS builds (owner's decisions of 2026-12-05 in [release_licences.md](release_licences.md#decisions)):

*   The **public release package**, built by `tools/release/build_public_package.sh`, has the daily dictionaries (the Mozc OSS dictionary, `mozcdic-ut-place-names`, `-sudachidict` and `-personal-names`, `dic-nico-intersection-pixiv` and the syntax guard) and leaves out `mozcdic-ut-jawiki` and `mozcdic-ut-neologd`. The script holds the files of `prepare_oshiruko_ut.sh` out of the build, and `tools/release/check_public_dictionary.py` checks that the built package has none of their entries.
*   The **owner's own build** also runs `tools/dictionary/prepare_oshiruko_ut.sh`. It is for **personal use only**; do not publish its `.pkg` or its generated dictionaries.

The notices for everything in the package are in [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md).

| Source | Upstream | Verified licence / terms | Notes |
| --- | --- | --- | --- |
| Mozc OSS dictionary | [google/mozc](https://github.com/google/mozc) | BSD-3-Clause (code, `id.def`); mixed dictionary notices in `src/data/dictionary_oss/README.txt` (IPAdic, ICOT, Okinawa) | Included in source |
| `merge-ut-dictionaries` | [utuhiro78/merge-ut-dictionaries](https://github.com/utuhiro78/merge-ut-dictionaries) | Apache-2.0 (scripts); upstream calls generated output `Mixed` (`README.md`) / `Combined` (`LICENSE`) | Merges UT sources |
| `mozcdic-ut-place-names` | [utuhiro78/mozcdic-ut-place-names](https://github.com/utuhiro78/mozcdic-ut-place-names) | Japan Post postal-code data: upstream `LICENSE` at `98cf8e9d` says "Public Domain" and quotes Japan Post as claiming no copyright | In Mozkey daily |
| `mozcdic-ut-sudachidict` | [utuhiro78/mozcdic-ut-sudachidict](https://github.com/utuhiro78/mozcdic-ut-sudachidict) | Apache-2.0 + SudachiDict `LEGAL` (`src/data/installer/SudachiDict-LEGAL.txt`, UniDic and NEologd notices). `LEGAL` says the lexicon holds part of mecab-unidic-NEologd, with the same Hatena Keyword notice as below. SudachiDict's own `LICENSE` returned 404 on `develop` (2026-12-05) | In Mozkey daily |
| `mozcdic-ut-personal-names` | [utuhiro78/mozcdic-ut-personal-names](https://github.com/utuhiro78/mozcdic-ut-personal-names) | Apache-2.0 (`LICENSE` at `b557dd4c` is the one line "Apache License, Version 2.0") | In Mozkey daily |
| `dic-nico-intersection-pixiv` | [Niccori250k/dic-nico-intersection-pixiv](https://github.com/Niccori250k/dic-nico-intersection-pixiv) | MIT (code); maintainer claims no copyright on generated data; derived from Nico Nico / pixiv encyclopedias | In Mozkey daily |
| `mozcdic-ut-jawiki` | [utuhiro78/mozcdic-ut-jawiki](https://github.com/utuhiro78/mozcdic-ut-jawiki) | CC BY-SA (Japanese Wikipedia; upstream `LICENSE`/`README.md` give no version number) | Owner's own build only (not in the public package) |
| `mozcdic-ut-neologd` | [utuhiro78/mozcdic-ut-neologd](https://github.com/utuhiro78/mozcdic-ut-neologd) | **Apache-2.0** (`mecab-ipadic-NEologd` `COPYING`), plus five upstream data notices: (1) Hatena Keyword list — `COPYING` says Hatena holds its copyright and refers to the list's terms of use; those archived terms allow **personal, hobby and academic use only** (commercial use needs Hatena's approval; the live page is gone); (2) Japan Post postal-code data (no copyright claimed, as quoted in `COPYING`); (3) nationwide station-name list by スナフキん (copyright retained, free to use, no liability, as quoted in `COPYING`); (4) personal-name entries by Taku Kudo (工藤拓); (5) surface/reading pairs crawled from public web pages | Owner's own build only (not in the public package) |
| `UniDic-to-Mozc` | [jassdack/UniDic-to-Mozc](https://github.com/jassdack/UniDic-to-Mozc) | MIT (scripts); upstream `README.md` selects **BSD-3-Clause** (`UNIDIC_LICENSE.txt`) for the generated data from UniDic Consortium's triple licence (GPLv2 / LGPLv2.1 / BSD-3-Clause) | Japanese user dictionary |
| SymSpell (`frequency_dictionary_en_82_765.txt`) | [wolfgarbe/SymSpell](https://github.com/wolfgarbe/SymSpell) | **MIT** (SymSpell code, Copyright (c) 2018 Wolf Garbe, `LICENSE` at the pinned revision); per SymSpell's `README.md`, the word list is the intersection of **Google Books Ngram data** (**CC BY 3.0**, frequencies) and **SCOWL** (Spell Checker Oriented Word Lists, by Kevin Atkinson, which decides which words are real). SCOWL's `Copyright` file (permission notice, plus the notices of the word lists it collects: UKACD, Princeton WordNet, Ispell/VarCon and public-domain lists) is quoted in full in the package notice, see [English word list notices](#english-word-list-notices) | English mode, optional build step |

### Unverified upstream items

The following details could not be independently verified from primary sources (last checked 2026-12-05):

*   `mozcdic-ut-jawiki`: the exact CC BY-SA version (upstream `LICENSE` and `README.md` omit a version number).
*   `mozcdic-ut-personal-names`: underlying source data provenance (upstream states only Apache-2.0).
*   `mozcdic-ut-neologd`: Hatena Keyword's live terms page is gone (personal, hobby and academic use only is from the archived terms noted during review); スナフキん's original station-name page is 404 (only `COPYING`'s quote remains); Taku Kudo's original personal-name archive URL and Japan Post's own postal-code page were not re-fetched.
*   `UniDic-to-Mozc`: NINJAL's upstream GPLv2 / LGPLv2.1 texts were not separately verified (only `UniDic-to-Mozc`'s `README.md` and `UNIDIC_LICENSE.txt`).
*   SCOWL: SymSpell does not say which SCOWL version or levels the list came from. The notice quotes the whole `Copyright` file of the last release before the list was added to SymSpell (`rel-2017.08.24`), so no sub-list notice is left out. The older note about `scowl_v1-readme` could not be reproduced from any pinned source and is replaced by this.

### English word list notices

Sources, all read at pinned revisions:

*   SymSpell `6b8efd7d5053b68013e0193357a79011aa648ce2`: `LICENSE` (MIT), `README.md` section "Frequency dictionary" and `SymSpell.FrequencyDictionary/README.md`. The pinned repository holds no SCOWL text and does not name a SCOWL version. The "hunspell" sentence in `SymSpell.FrequencyDictionary/README.md` is about SymSpell's other lists (`en-80k.txt`, `de-100k.txt` and so on), not about `frequency_dictionary_en_82_765.txt`.
*   SCOWL: [en-wl/wordlist](https://github.com/en-wl/wordlist), file `scowl/Copyright` at tag `rel-2017.08.24` (commit `2614b88a5b04058e483dc52da4525e2fc1dce0c3`, 248 lines, SHA-256 `0431713bc793bcaee462a3bf3f1d878cfde1651808863fc6a85dda2a9ea6f189`). Chosen because `frequency_dictionary_en_82_765.txt` first appears in SymSpell's history on 2018-02-26 and the next SCOWL release (`rel-2018.04.16`) came later. The text on wordlist.aspell.net was not compared.
*   Google Books Ngram: [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/), cited by SymSpell's `README.md`. The attribution in the notice names the dataset page and the licence and says the data was adapted.

Where the notices live: `src/mac/installer/zenz_runtime/licenses/english-word-list.txt` (SymSpell MIT text, Ngram attribution, SCOWL `Copyright` quoted exactly). The macOS package puts it in `Contents/Resources/ZenzRuntime/licenses/`, and `verify_release_package.zsh` checks that it is there, identical to the source and still holds each notice (SymSpell MIT, the CC BY 3.0 attribution, and the SCOWL, UKACD, Ispell and WordNet texts). `THIRD_PARTY_NOTICES.md` and `src/data/installer/DICTIONARY_NOTICES.md` point to it.

Redistribution of this word list: every term found in the pinned sources (SymSpell MIT, SCOWL's permission notice, the UKACD, Ispell and WordNet terms, CC BY 3.0) allows copying and redistribution when the notices travel with the copies, and the package carries them. UKACD asks for its copyright notice to be "prominently displayed": besides the licence file in the app bundle and the notices, the README credits show it (owner's decision D5). CC BY 3.0 asks for credit to the author "in the manner specified by the licensor", which the SymSpell `README.md` does not spell out for the Ngram data; the notices and the README credit Google Books Ngram. The list is in both builds; in the owner's own build it is, like the rest of that build, for personal use only. The Windows MSI does not carry English mode or this list.
