# Mozkey bundled dictionary — source and attribution notices

This document accompanies Mozkey distributions that include the locally generated
`daily` dictionary. It describes upstream materials and transformations; it does
not replace the governing licenses or establish that every third-party right has
been independently cleared.

The dictionary is generated during the release build. The source revisions and
input hashes are recorded in `tools/dictionary/locks/daily_sources.json` at the
release source commit. Generated outputs are not tracked in Git by default.

## Mozc base dictionary

- Source: https://github.com/google/mozc
- Input: `src/data/dictionary_oss/` and `id.def` in the Mozkey fork.
- License/attribution: mixed source notices, including IPAdic, ICOT and Okinawa
  dictionary material, in `src/data/dictionary_oss/README.txt` and the bundled
  `credits_en.html`. Mozc source code is under BSD-3-Clause; this does **not**
  mean every dictionary entry is separately BSD-3-Clause.

## merge-ut-dictionaries — dictionary construction

- Source: https://github.com/utuhiro78/merge-ut-dictionaries
- Locked revision: `640844881690e877d0e54dff024edb8ec7b77290`
- The upstream README calls its generated dictionary `Mixed`, while its LICENSE
  file calls it `Combined`. These are upstream descriptions of mixed-source
  material, **not** a single SPDX license applicable to every entry.
- Source scripts: Apache License 2.0 (as reported by upstream).
- Mozkey uses a locally adapted merge process against Mozkey's own Mozc
  dictionary, removes duplicates, calculates word costs, and applies the
  `daily`-profile filters. This is a generated/modified dataset, not an
  unmodified redistribution of a source dictionary.

### Place names / Japan Post postal-code data

- Source: https://github.com/utuhiro78/mozcdic-ut-place-names
- Locked revision: `98cf8e9d7731695a52e5bc72ed633933c71d1913`
- Original data: Japan Post postal-code data,
  https://www.post.japanpost.jp/zipcode/download.html
- Upstream notice: Japan Post does not claim copyright over the postal-code
  data; see https://www.post.japanpost.jp/zipcode/dl/readme.html . Do not
  generalize that statement to unrelated Japan Post publications.

### SudachiDict-derived entries

- Converted dictionary: https://github.com/utuhiro78/mozcdic-ut-sudachidict
- Locked revision: `13129ddebe1cb8eabb63feccbe157adec4e1de01`
- Original source: https://github.com/WorksApplications/SudachiDict
- Upstream references Apache License 2.0 **and** the legal notices for UniDic
  and NEologd-derived resources. The accompanying `SudachiDict-LEGAL.txt`
  preserves these third-party attributions and disclaimers.
- Source of upstream legal notice:
  https://github.com/WorksApplications/SudachiDict/blob/develop/LEGAL
- Apache-2.0 license text is provided in the Zenz runtime license directory in
  the v1.0.0 Zenz-bundled Windows and macOS builds. The SudachiDict notice is
  an upstream dependency notice for Sudachi-derived data, not an assertion that
  the separate `mozcdic-ut-neologd` dictionary is part of `daily`. When
  Oshiruko's optional `prepare_oshiruko_ut.sh` step is run, `mozcdic-ut-neologd`
  is separately documented below.

### Japanese Wikipedia index used for cost calculation

- Source: Japanese Wikipedia dump index, Wikimedia Foundation
- Snapshot: `20261001`
- Locked file:
  `jawiki-20261001-pages-articles-multistream-index.txt.bz2`
- Source URL:
  https://dumps.wikimedia.org/jawiki/20261001/jawiki-20261001-pages-articles-multistream-index.txt.bz2
- Locked SHA-256:
  `8A040564302DC0BA57160172ABEF3D4F69CC7CA36EA67B6439959D441CD037E7`
- Upstream merge-ut labels this index as CC BY-SA material and uses titles to
  calculate costs for existing entries. See the Japanese Wikipedia reuse
  explanation: https://ja.wikipedia.org/wiki/Wikipedia:%E3%82%A6%E3%82%A3%E3%82%AD%E3%83%9A%E3%83%87%E3%82%A3%E3%82%A2%E3%82%92%E4%BA%8C%E6%AC%A1%E5%88%A9%E7%94%A8%E3%81%99%E3%82%8B
  and https://creativecommons.org/licenses/by-sa/4.0/ .
- Attribution: Wikipedia contributors (Japanese Wikipedia), via Wikimedia
  projects. The `daily` profile itself uses only the filtered index during
  dictionary generation; when Oshiruko's optional `prepare_oshiruko_ut.sh` step
  is run, the separate `mozcdic-ut-jawiki` vocabulary dictionary is also
  included and documented below.
- The upstream labels the index `CC BY-SA` without a version. This document
  does not assert that using a title-based cost signal necessarily creates a
  CC BY-SA adaptation of the entire generated Mozkey dictionary. Confirm the
  applicable source license version and any attribution/adaptation obligations
  against the source snapshot before release approval.

## Personal names

- Source: https://github.com/utuhiro78/mozcdic-ut-personal-names
- Locked revision: `b557dd4c1548cc7c2164d5f8b14170c40cbb6f81`
- Upstream license: Apache License 2.0.
- Mozkey filters and cost-adjusts these entries for its daily profile.

## Nico Nico Encyclopedia / pixiv Encyclopedia intersection

- Imported source: https://github.com/Niccori250k/dic-nico-intersection-pixiv
- Locked revision: `4f0e88462bf4e864cd94ced5cab3242d21c503c0`
- Original project: https://github.com/ncaq/dic-nico-intersection-pixiv
- Source data: words common to Nico Nico Encyclopedia and pixiv Encyclopedia,
  with readings from Nico Nico Encyclopedia according to the upstream README.
- Upstream says its **code** is MIT-licensed and its maintainer does not claim
  copyright over the **generated dictionary**. That statement is **not** a
  license grant on behalf of the third-party encyclopedia/data owners.
- Mozkey performs conversion, filtering and cost adjustments.
- Third-party rights and source-data reuse terms require a separate release
  determination; do not treat the upstream maintainer's non-assertion as a
  blanket authorization.

## Mozkey syntax-guard dictionary

- Generated by `tools/dictionary/generate_syntax_guard_dictionary.py` within
  the Mozkey source tree; no additional external source declared for this
  generated component.

## Optional Oshiruko UT dictionaries (owner's own build only, personal use only)

The public release package (`tools/release/build_public_package.sh`) does not
contain these two dictionaries; `tools/release/check_public_dictionary.py`
checks that. When built locally with `tools/dictionary/prepare_oshiruko_ut.sh`
(the owner's own build), the package also includes profiled, deduplicated entries from `mozcdic-ut-jawiki` and
`mozcdic-ut-neologd`, pinned in `tools/dictionary/locks/oshiruko_ut_sources.json`.
Combined builds that include these sources are for **personal use only** and
must not be redistributed.

### Japanese Wikipedia vocabulary (`mozcdic-ut-jawiki`)

- Source: https://github.com/utuhiro78/mozcdic-ut-jawiki
- Locked revision: `cd3c637e2e41042da3d66e6268891d619eb8951f`
- Locked archive SHA-256 (`mozcdic-ut-jawiki.txt.bz2`, 12,248,817 bytes):
  `0A90916BD50F9945EEB2EEF9878FF3B49801E1FCBCC57360FEF99CDBBE5A9A59`
- Upstream license: CC BY-SA (derived from Japanese Wikipedia; upstream
  `LICENSE` and `README.md` do not specify a CC BY-SA version number).
- Attribution: Wikipedia contributors (Japanese Wikipedia), via Wikimedia
  projects.

### NEologd vocabulary (`mozcdic-ut-neologd`)

- Source: https://github.com/utuhiro78/mozcdic-ut-neologd
- Original project: https://github.com/neologd/mecab-ipadic-neologd
- Locked revision: `d8307abf02b830b185c9320822cffa0d0787c54e`
- Locked archive SHA-256 (`mozcdic-ut-neologd.txt.bz2`, 15,715,076 bytes):
  `231B9B5E4AD16BAA3F79680F4E4615F7060511A41DA4AAC2149789EACE3F2411`
- Upstream license: Apache License 2.0 (`mecab-ipadic-NEologd` `COPYING`),
  subject to five third-party data notices listed in `COPYING`:
  1. Hatena Keyword list (Hatena Co., Ltd., copyright retained): **personal,
     hobby and academic use only**; commercial use requires Hatena's approval
     (live Hatena terms page is gone; terms taken from archived page).
  2. Japan Post postal-code data (Japan Post does not claim copyright over the
     postal-code data, as quoted in `COPYING`; Japan Post's page was not
     independently re-verified here).
  3. Nationwide station-name list by スナフキん (copyright retained; free use
     with no liability, as quoted in `COPYING`; original page is 404).
  4. Personal-name (surname/given name) entries by Taku Kudo (工藤拓) (original
     archive URL not independently re-verified here).
  5. Surface/reading pairs crawled from public web documents (filtered to
     combinations of items 1–4).

## English word list (optional)

Present as `Contents/Resources/English/` only if the build included it. In
the owner's own build it is, like the rest of that build, for personal use
only.

- File: `frequency_dictionary_en_82_765.txt` from SymSpell
  (https://github.com/wolfgarbe/SymSpell), MIT License, Copyright (c) 2018 Wolf Garbe.
- According to SymSpell's `README.md` the list is the intersection of Google
  Books Ngram data (CC BY 3.0, https://creativecommons.org/licenses/by/3.0/) and
  SCOWL, Spell Checker Oriented Word Lists, by Kevin Atkinson
  (http://wordlist.aspell.net/), under SCOWL's own copyright notices.
- SymSpell's MIT text, the CC BY 3.0 attribution and SCOWL's own copyright
  file (all of its notices, quoted exactly from `scowl/Copyright` at tag
  `rel-2017.08.24` of https://github.com/en-wl/wordlist) are in
  `Contents/Resources/ZenzRuntime/licenses/english-word-list.txt`. SymSpell does
  not name the SCOWL version it used; see that file.

## Redistribution and other dependencies

This file should be supplied **with the binary package**, not merely linked
from a repository. For v1.0.0, the Windows MSI carries these two dictionary
notices under `documents/`, and the macOS PKG carries them under the app's
`Contents/Resources/` directory.

Additional Zenz model and runtime notices are distributed separately in each
platform's `ZenzRuntime/licenses/` (macOS) or `licenses/` (Windows). The existing
`credits_en.html` covers additional base software and dictionary material.

Before publication, separately verify the terms applying to the final
third-party dictionary data (especially scraped data and Wikipedia use) and
any Qt LGPLv3 distribution obligations. Providing a notice document alone does
not establish compliance with all applicable license conditions.
