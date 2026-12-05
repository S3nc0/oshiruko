# Licences for a public macOS release

Status on 2026-12-05. This page lists what each part of the macOS package
needs, what the repository does about it, the release checklist, and the
owner's decisions. It is a record of facts from the sources, not legal
advice. Where a point needs a judgement, it says who should be asked: the
author of the source, or a lawyer.

The full notices are in [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md).
The package installs the same file as
`Mozc.app/Contents/Resources/THIRD_PARTY_NOTICES.md`, and the About window
opens it from **Licences** (**ライセンス**).

There are two builds:

- The **public release package**, made by
  `tools/release/build_public_package.sh`. It has the daily dictionaries
  (Mozc's dictionary, mozcdic-ut-place-names, -sudachidict and
  -personal-names, dic-nico-intersection-pixiv, the syntax guard) but not
  mozcdic-ut-jawiki and mozcdic-ut-neologd. The script checks that.
- The **owner's own build**, which also runs
  `tools/dictionary/prepare_oshiruko_ut.sh` to add jawiki and NEologd. It is
  for personal use only and is not published. The `4da88a005` package
  (`Mozc.pkg`, 280,050,536 bytes), against which this page was first
  checked, is one of these.

## Components

| Component | Licence (from the source's own files) | Done | Still needed |
| --- | --- | --- | --- |
| Oshiruko's own code | BSD-3-Clause ([D1](#d1-a-licence-for-oshirukos-own-code)) | `LICENSE-OSHIRUKO`; headers of the files Oshiruko added; entry in the notices | Nothing |
| Mozkey | Mozc's `LICENSE` (BSD-3-Clause text) | `LICENSE` kept; About shows "Portions Copyright 2026 koyasi777 (Mozkey) and 2010-2026 Google LLC"; files that port or copy Mozkey or Mozc code say so in their header ([D1](#d1-a-licence-for-oshirukos-own-code)) | Nothing |
| Mozc | BSD-3-Clause | Full text in the notices; `credits_en.html` in the bundle | Nothing |
| Mozc's data files and Unicode emoji names | as Mozc | Covered by Mozc's entry, as in upstream's `credits_en.html` | Check at each release ([checklist](#release-checklist)) |
| Abseil C++ 20260107.1 | Apache-2.0 (no `NOTICE` file) | Apache-2.0 text in the notices | Nothing |
| Protocol Buffers 34.1, utf8_range | BSD-3-Clause; utf8_range MIT | Both texts and copyright lines in the notices | Nothing |
| Qt 6.9.1 (qtbase) | LGPL-3.0-only | See [Qt](#qt-lgplv3) | Attach the Qt source to each release ([checklist](#release-checklist)) |
| Third-party code inside Qt (FreeType, HarfBuzz, libpng, MD4C, PCRE2, others) | BSD, MIT, zlib, FTL and others, as Qt records them | Every entry of Qt's bill of materials for this build, with Qt's copy of each licence text; FreeType credit line | Nothing |
| llama.cpp / ggml v0.7.0 (`llama-server`) | MIT | MIT text in the notices and in `ZenzRuntime/licenses/` | Nothing |
| Code vendored by llama.cpp (cpp-httplib, nlohmann/json, stb_image, subprocess.h, SHA-256, llamafile sgemm) | MIT, public domain, Unlicense | Each one's notice in the notices | Nothing |
| Zenz v3.2 small GGUF | Card says Apache-2.0; base model card says CC BY-SA 4.0 | Both statements and both credits in the notices; kept ([D3](#d3-zenz-model-licence)) | The author's answer to the drafted question |
| SmolLM2-135M | Apache-2.0 (no `NOTICE` file) | Text and the change (GGUF, Q8_0) in the notices | Nothing |
| Mozc OSS dictionary (IPAdic, ICOT, Okinawa) | IPAdic and ICOT terms; Okinawa public domain | Notices from `src/data/dictionary_oss/README.txt` | Nothing |
| Japanese Usage Dictionary | BSD-2-Clause-style | Text in the notices | Nothing |
| Japan Post postal-code data | No copyright claimed by Japan Post | Quote and link in the notices | Nothing |
| Tamachi Phonetic Kanji Alphabet | MIT | Text in the notices | Nothing |
| merge-ut-dictionaries | Apache-2.0 (scripts); output called "Mixed" | Entry in the notices | Nothing beyond its sources |
| mozcdic-ut-place-names | Public Domain (its `LICENSE`) | Entry and quote in the notices | Nothing |
| mozcdic-ut-sudachidict, SudachiDict | Apache-2.0 plus SudachiDict `LEGAL` | `SudachiDict-LEGAL.txt` in the bundle and quoted in the notices, with the Hatena note | Hatena's answer, if asked ([D6](#d6-neologd-and-the-hatena-keyword-list)) |
| mozcdic-ut-personal-names | Apache-2.0 (one-line `LICENSE`) | Entry in the notices | Where the names come from is not stated ([D7](#d7-other-points)) |
| dic-nico-intersection-pixiv | MIT (code only); no copyright claimed on the output | Quotes, links and the decision in the notices; kept ([D4](#d4-dic-nico-intersection-pixiv)) | Nothing |
| Mozkey syntax guard dictionary | as Mozkey | Entry in the notices | Nothing |
| Japanese Wikipedia index (costs only) | CC BY-SA | Attribution in the notices | A lawyer's view, if wanted ([D2](#d2-cc-by-sa-share-alike)) |
| mozcdic-ut-jawiki | CC BY-SA, no version given | Owner's own build only; attribution in the notices | Nothing for the public package ([D2](#d2-cc-by-sa-share-alike)) |
| mozcdic-ut-neologd | Apache-2.0 plus five data notices | Owner's own build only; link, quotes and the five notices in the notices | Nothing for the public package ([D6](#d6-neologd-and-the-hatena-keyword-list)) |
| SymSpell English word list | MIT; Google Books Ngram CC BY 3.0; SCOWL notices | `english-word-list.txt` in the bundle, quoted in the notices; UKACD notice in the README credits ([D5](#d5-scowl-ukacd-and-the-ngram-credit)) | Nothing |
| Romaji table presets | MIT; BSD-3-Clause | Texts in the notices | Nothing |
| Oshiruko logo, mode icons | Oshiruko, Mozkey, Mozc | Entry in the notices | Nothing |

Two tools in the README credits are not in the package: Codixel (used to draw
the logo; `assets/logo/make-logo.js` loads it from a path you give) and
material-color-utilities (used to work out the colour values, which are written
by hand in `src/renderer/renderer_material_theme.cc`). Neither one's code is
shipped.

## Qt LGPLv3

How Qt is shipped: `QtCore`, `QtGui`, `QtWidgets` and `QtPrintSupport` are
frameworks in `Mozc.app/Contents/Resources/ConfigDialog.app/Contents/Frameworks/`.
The other settings windows load them from there, and each Qt app has its own
`libqcocoa.dylib`. The input method, the converter and the candidate window do
not use Qt. Qt is built from the unmodified 6.9.1 source archive by
`src/build_tools/build_qt.py`. The build turns on Qt's `QTextBrowser` and its
Markdown reader, which the notices window uses; the reader is MD4C 0.5.2
(MIT), which Qt bundles in `QtGui` and which is listed with Qt's other parts.

What the repository does, meant to meet LGPLv3 section 4:

- The apps link Qt dynamically: they use the frameworks at run time and do not
  copy Qt code into their own binaries. This is meant to meet section 4(d)(1).
- Qt's copyright notice, the LGPLv3 text and the GPLv3 text are in
  `THIRD_PARTY_NOTICES.md` (sections 4(a) and (b) ask for these).
- The About window shows the app's copyright notices: "Copyright 2026
  Oshiruko contributors. Portions Copyright 2026 koyasi777 (Mozkey) and
  2010-2026 Google LLC." Under it, a Qt line: "Qt: Copyright (C) The Qt
  Company Ltd. and other contributors, used under the GNU LGPL v3; licence
  texts under Licences." (in Japanese too), where **Licences** opens the
  notices with the LGPLv3 and GPLv3 texts, as the **Licences** link on the
  next line does. This is meant to meet section 4(c), which asks for Qt's
  notice among the copyright notices the work shows while it runs, and a
  reference to the licence texts. Whether this is enough stays a question
  for a lawyer (below).
- Replacing the library: the apps are signed ad hoc, without the hardened
  runtime or library validation. A user can put a rebuilt `Qt*.framework` into
  `ConfigDialog.app/Contents/Frameworks/`, then re-sign `ConfigDialog.app`
  and after it the outer app, whose seal would otherwise no longer verify:
  `codesign --force --deep --sign - "/Library/Input Methods/Mozc.app"`. The
  other Qt apps load the frameworks from `ConfigDialog.app` and need nothing
  else; only an app whose own `libqcocoa.dylib` is replaced needs re-signing
  (and the outer app again). The notices say how.
- What Qt is: the exact archive URL and SHA-256 are in the notices and in
  `src/build_tools/update_deps.py`; the configure options are in
  `src/build_tools/build_qt.py`.
- The Qt source: the [release checklist](#release-checklist) attaches the exact
  archive to each GitHub Release, and `build_public_package.sh` prints that
  reminder with the archive's SHA-256.

Questions for a lawyer:

- Whether the About window's Qt line, with the licence texts one click away
  under **Licences**, meets section 4(c).
- Whether attaching the source archive to each release is what LGPLv3
  section 4(d) needs, or whether a stable link would be enough. (LGPLv3
  refers to the GPLv3 for how the source is conveyed; GPLv3 section 6 asks for
  it to go with the binary or to be offered.)
- Section 4(e) (installation information) applies to "User Products" in
  GPLv3's sense. Whether a Mac counts, and whether the re-sign note is enough.
- If the package is ever signed with a Developer ID and the hardened runtime
  with library validation, a replaced Qt would no longer load. That would need
  another way to let users replace Qt, for example the
  `com.apple.security.cs.disable-library-validation` entitlement on the Qt
  apps.

## Release checklist

For each public release:

1. Build with `tools/release/build_public_package.sh OUT_DIR` (after the
   preparation steps of [the build guide](build_oshiruko_macos.md)). It holds
   the owner's jawiki/NEologd files out of the build, builds the package as
   `OUT_DIR/Oshiruko-<commit>-arm64-public.pkg`, and stops unless both
   checks below pass on it:
   - `check_third_party_notices.py --pkg`: every file and library in the
     package belongs to a listed component, the notices are in the bundle and
     equal to the repository copy, and no build leftover is shipped.
   - `tools/release/check_public_dictionary.py`: none of the jawiki/NEologd
     entries that the public inputs lack is in the package's dictionary. Run
     it once on the owner's own package with `--expect-all` as a positive
     control.
2. Run `src/mac/installer/zenz_runtime/verify_release_package.zsh` on the
   package. It runs the `--pkg` check too.
3. Attach `qtbase-everywhere-src-6.9.1.tar.xz` (SHA-256
   `40caedbf83cc9a1959610830563565889878bc95f115868bbf545d1914acf28e`, kept in
   `src/third_party_cache/` by `update_deps.py`) and the matching
   `src/build_tools/build_qt.py` to the GitHub Release, or link to a stable
   copy of exactly that file. Say in the release notes that the package is
   unsigned and not notarized.
4. When a dependency, model or dictionary changes, update
   `THIRD_PARTY_NOTICES.md` (both copies) and
   `src/data/installer/third_party_components.json`, and run
   `python3 src/build_tools/check_third_party_notices.py --source`.
5. Check the parts that only Mozc's entry covers: Mozc's data files
   (`src/data/emoji`, `single_kanji`, `symbol`, `emoticon`,
   `a11y_description`, `dictionary_manual`) and the Unicode emoji names and
   readings in `src/data/emoji`, which come from Unicode data. Upstream Mozc
   covers them the same way. If a release adds data from somewhere else, give
   it its own entry.
6. Keep the README credits (both languages) in step with the notices,
   including the UKACD notice.

## Checks

- `python3 src/build_tools/check_third_party_notices.py --source` checks that
  the two copies of the notices are the same, that every component in
  `src/data/installer/third_party_components.json` has its heading, licence
  texts and marker quotes, and that every dependency in `src/MODULE.bazel` is
  listed as shipped or not. A marker quote listed under `section_texts` must
  be inside that component's own section, so removing a quote (for example
  the Hatena notice from the NEologd entry) fails the check.
  `tools/run_regression.sh` runs it on every run, with its self-test
  `tools/tests/test_check_third_party_notices.py`.
- `--app-zip`, `--app` and `--pkg` check a built app or package: every file
  must belong to a listed component; every linked library must be a system
  library or a listed one; static libraries are found by symbol names; and
  `THIRD_PARTY_NOTICES.md` must be in the bundle and equal to the repository
  copy. Build leftovers such as `renderer_style.inc` are not accepted. The
  Bazel test `//build_tools:third_party_notices_app_test` runs it on
  `//mac:mozc_macos`, so the full regression run covers the built app.
- `verify_release_package.zsh` checks that
  `Resources/THIRD_PARTY_NOTICES.md` is in the package and runs the `--pkg`
  check. It does this before the universal-binary checks, so it also runs on
  arm64 packages.
- `tools/release/check_public_dictionary.py` checks the public package's
  dictionary (see the checklist).
- `--pkg` on the `4da88a005` package fails as expected: that package has no
  `THIRD_PARTY_NOTICES.md` and still ships `renderer_style.inc`.

## Decisions

The owner decided D1 to D6 on 2026-12-05. Each section keeps the facts it
was decided on.

### D1. A licence for Oshiruko's own code

**Decided (2026-12-05): BSD-3-Clause.** Done: `LICENSE-OSHIRUKO` next to
Mozc's `LICENSE`; the README licence sections and badges; the files Oshiruko
added carry `Copyright 2026 Oshiruko contributors` and
`SPDX-License-Identifier: BSD-3-Clause`. Only files that this fork added (by
git history since it was forked from Mozkey at `ba3987620`) were changed.
Files from Mozc and from Mozkey keep their headers.

- Seven files this fork added in its Material 3 candidate window change
  (2026-12-03) had a "Copyright 2026, Mozkey authors." header taken from
  Mozkey's renderer files: `src/renderer/renderer_material_theme.{cc,h}`,
  `renderer_material_theme_test.cc`, `renderer_style_config_test.cc` and
  `src/renderer/mac/candidate_view_snapshot.mm`,
  `candidate_view_snapshot_main.cc`, `mac_candidate_view_test.mm`. Compared
  with every C++ file at `ba3987620`, none of them shares more than includes,
  namespace lines and closing braces (at most 8 lines in a row), so they are
  Oshiruko's own code and now carry its header. Mozkey's own "Mozkey authors"
  files (`src/renderer/mac/mac_vertical_*`, `mac_writing_direction*`, the
  Windows renderer files) are unchanged.
- Files that port or copy parts of Mozkey or Mozc code keep the Oshiruko
  header and add "Portions derived from Mozkey (koyasi777) and Mozc;
  BSD-3-Clause, see LICENSE": `tools/ai/zenz_symbol_repair.py` (a Python
  port of `ZenzOutputValidator::RepairUserControlledSymbols`),
  `tools/ai/zenz_prompt.py` (follows `zenz_prompt_builder.cc` and
  `llama_http_client.cc`), and `tools/dictionary/profile_oshiruko_ut.py`
  (about 70 lines, among them the reading-suffix list, copied from Mozkey's
  `profile_personal_names.py`; its line names Mozkey only). They were found
  by searching every added code file for words such as "port", "mirrors",
  "derived", "copied" and "byte-for-byte", and by comparing its lines with
  every code file at `ba3987620`. Files that only match the C++ behaviour
  without taking its code (for example `tools/ai/colab/data.py` and
  `make_japanese_pairs.py`) are not marked.

Two added files that other work was changing at the same time,
`src/rewriter/typing_log_rewriter.cc` (Google's header) and
`tools/ai/log_to_pairs.py` (no header), got the new header with the typing log
later-fix work, together with that work's new `typing_log_fix_tracker` files.

Facts:

- Mozc is BSD-3-Clause. Mozkey ships Mozc's `LICENSE` unchanged. The package
  also holds Apache-2.0, MIT, BSD-2/3-Clause and public-domain code, and Qt
  under LGPLv3 as separate dynamic libraries.
- At `4da88a005`, the 120 source files Oshiruko added (`.cc`, `.h`, `.mm`,
  `.py`, `.sh`) carried five kinds of header: 40 had Google's Mozc header,
  although Google did not write them; 8 said "Licensed under the same terms
  as Mozc"; 21 said "Oshiruko contributors" with
  `SPDX-License-Identifier: BSD-3-Clause`; 7 said "Mozkey authors" (this
  fork's own renderer files, see above); 44 had none.

### D2. CC BY-SA share-alike

**Decided (2026-12-05): two builds.** The public package leaves out
`mozcdic-ut-jawiki` (and `mozcdic-ut-neologd`, see D6); the owner's own build
keeps them for personal use. Done: `tools/release/build_public_package.sh`,
`tools/release/check_public_dictionary.py`, and entries in the notices marked
*owner's own build only*.

- `mozcdic-ut-jawiki` is words from the Japanese Wikipedia. Its `LICENSE` is
  the single link "[CC BY-SA]" with no version.
- The Japanese Wikipedia index sets word costs only; no titles become words
  in that step. It stays in both builds.
- The Zenz model's base, `ku-nlp/gpt2-small-japanese-char`, says
  `license: cc-by-sa-4.0` (see D3).
- A build that does not run `tools/dictionary/prepare_oshiruko_ut.sh` has no
  jawiki entries; only that script adds them. The `4da88a005` package was
  built with it.

Open for a lawyer, if wanted: whether word costs computed from page titles
need the share-alike at all.

### D3. Zenz model licence

**Decided (2026-12-05): keep Zenz in the package and credit both
statements.** A short question to the author has been drafted and not sent.

The two sources disagree:

- `Miwa-Keita/zenz-v3.2-small-gguf` at `c67e03e0`: the model card says
  `license: apache-2.0`.
- The GGUF file names its base as "Gpt2 Small Japanese Char" by "Ku Nlp".
  That model card says `license: cc-by-sa-4.0`. It was trained on Wikipedia,
  CC-100 and OSCAR.
- `Miwa-Keita/zenz-v3.2-small` (the non-GGUF card) could not be read without
  logging in (HTTP 401), so its statement is unknown.

The question asks Miwa-Keita which licence applies to the GGUF weights, and
whether the CC BY-SA 4.0 of the base model carries over to them.

### D4. dic-nico-intersection-pixiv

**Decided (2026-12-05): keep it in both builds.** The notices record the
decision and the facts below.

Both READMEs (ncaq's original and the pinned Niccori250k fork) say
「コード部分はMITライセンスです。」 and 「生成物はスクレイピング結果を利用している都合上、著作権は主張しません。」.
So only the generator code has a licence. The word list was scraped from
ニコニコ大百科 and ピクシブ百科事典. Neither site's terms were checked, and the
maintainer's choice not to claim copyright is not a licence from the sites.
Upstream Mozkey ships this list in its daily build.

### D5. SCOWL, UKACD and the Ngram credit

**Decided (2026-12-05): show the UKACD notice in the README credits** (both
languages), in addition to the bundle's licence file and the notices.

- UKACD asks for its notice to be "prominently displayed".
- CC BY 3.0 asks for credit "in the manner specified by the author or
  licensor". SymSpell's README does not specify it for the Ngram data; the
  notices and the README credit Google Books Ngram.

### D6. NEologd and the Hatena keyword list

**Decided (2026-12-05): the public package leaves out
`mozcdic-ut-neologd`**, which is the larger part; the owner's own build keeps
it for personal use. Wherever NEologd-derived data is included, the notices
state the Hatena limit: in the `mozcdic-ut-neologd` entry and in the
SudachiDict entry.

- mecab-ipadic-NEologd's `COPYING` (branch `master`) is Apache-2.0. It says
  「はてなキーワード一覧ファイルの著作権は、株式会社はてなにある。」 and refers to that list's terms of use.
  `COPYING` itself does not say "personal use only".
- The "personal, hobby and academic use only" condition comes from Hatena's
  terms for the keyword list as an archived copy of the page shows them; that
  copy could not be verified, and the live terms page is gone.
- SudachiDict's `LEGAL` says its lexicon contains "a part of NEologd"
  (mecab-unidic-neologd) with the same Hatena notice. `mozcdic-ut-sudachidict`
  is in both builds and in upstream Mozkey's daily build, so the public
  package still has some Hatena-derived words.

Open: Hatena could be asked whether the keyword-list terms allow a public,
free IME dictionary, and a lawyer how the condition reaches SudachiDict,
which WorksApplications distributes under Apache-2.0.

### D7. Other points

- Nothing in the package was found that the sources forbid to redistribute
  outright. The points above were the limits.
- `mozcdic-ut-personal-names`: its `LICENSE` is the single line "Apache
  License, Version 2.0". It does not say where the names come from. Ask
  utuhiro78.
- SudachiDict's own `LICENSE` returned 404 on branch `develop`. Its `LEGAL`
  file is identical to `src/data/installer/SudachiDict-LEGAL.txt`, and
  mozcdic-ut-sudachidict's `LICENSE` points to that `LEGAL`.
- Japan Post's statement is quoted through mozcdic-ut-place-names, which
  links Japan Post's readme. Japan Post's own page was not fetched again.
- Fixed: the `4da88a005` package had `renderer_style.inc`, a file generated
  from Mozc's renderer style, under `bazel-out/` in several app bundles'
  `Resources`. The build no longer copies it, and the package check fails if
  it comes back.
- The Windows MSI carries its own older notices file,
  `src/win32/installer/zenz_runtime/licenses/THIRD_PARTY_NOTICES.md`, which
  covers the Zenz runtime and model only. It does not carry the new
  `THIRD_PARTY_NOTICES.md`. This page covers macOS only.

## Sources read for this page

Read anonymously on 2026-12-05 at these revisions; only short quotes and
links are kept in the repository.

| Repository | Revision | Files | Result |
| --- | --- | --- | --- |
| utuhiro78/mozcdic-ut-place-names | `98cf8e9d` | `LICENSE`, `README.md` | read |
| utuhiro78/mozcdic-ut-sudachidict | `13129dde` | `LICENSE`, `README.md` | read |
| utuhiro78/mozcdic-ut-personal-names | `b557dd4c` | `LICENSE`, `README.md` | read |
| utuhiro78/mozcdic-ut-jawiki | `cd3c637e` | `LICENSE`, `README.md` | read |
| utuhiro78/mozcdic-ut-neologd | `d8307abf` | `LICENSE`, `README.md` | read |
| neologd/mecab-ipadic-neologd | `master` | `COPYING` | read |
| WorksApplications/SudachiDict | `develop` | `LEGAL`, `LICENSE` | `LEGAL` read; `LICENSE` 404 |
| Niccori250k/dic-nico-intersection-pixiv | `4f0e8846` | `LICENSE`, `README.md` | read |
| ncaq/dic-nico-intersection-pixiv | `master` | `LICENSE`, `README.md` | read |
| Miwa-Keita/zenz-v3.2-small-gguf | `c67e03e0` | `README.md` | read |
| Miwa-Keita/zenz-v3.2-small | `main` | `README.md` | 401 |
| ku-nlp/gpt2-small-japanese-char | `main` | `README.md` | read |

Software licences (Qt and its parts, llama.cpp and its vendored code, Abseil,
Protobuf, SmolLM2) were read from the pinned sources already on the build
machine.
