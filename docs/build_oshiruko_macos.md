# How to build Oshiruko on macOS (Apple Silicon)

These steps turn a clean checkout into an installable arm64 `.pkg` with the
daily dictionary and the bundled Zenz model. PowerShell is not needed. The
product is shown as Oshiruko, but file names, install paths, bundle and package
IDs and the profile folder keep their original `Mozc` names.

## Requirements

*   Apple Silicon Mac
*   Xcode (the Command Line Tools alone are not enough)
*   Bazelisk, CMake and Python 3.12 or later
*   About 15 GB of free disk space and network access

Last checked with macOS 26.6.2, Xcode 27.2, CMake 4.5.1 and Python 3.14.4.

## Build

Run from the repository root:

```sh
# Needed if Python has no CA certificates (see the note below).
export SSL_CERT_FILE=/etc/ssl/cert.pem

# 1. Daily dictionary. The second line adds the jawiki + neologd UT
#    dictionaries of the owner's own build, which is for personal use only.
#    Omit it to build without them (re-running prepare_daily_dictionary.sh
#    clears any previous output of it). For the public release package see
#    "Public release package" below.
tools/dictionary/prepare_daily_dictionary.sh
tools/dictionary/prepare_oshiruko_ut.sh

# English word list (optional, for English mode)
tools/english/prepare_word_list.sh

# 2. Dependencies and Qt
cd src
python3 build_tools/update_deps.py
python3 build_tools/build_qt.py --release --confirm_license --macos_cpus=arm64
cd ..

# 3. Zenz runtime. The output directory must be new or empty.
src/mac/installer/zenz_runtime/build_universal_runtime.zsh "$HOME/mozkey-zenz-runtime"
src/mac/installer/zenz_runtime/stage_runtime_assets.zsh "$HOME/mozkey-zenz-runtime"
#    English next-word model, needed with the Zenz runtime. LLAMA_CPP_DIR is a
#    llama.cpp v0.7.0 checkout with llama-quantize built; PYTHON has the packages
#    for its convert_hf_to_gguf.py.
LLAMA_CPP_DIR=/path/to/llama.cpp PYTHON=/path/to/python \
  tools/english/prepare_next_word_model.sh "$HOME/oshiruko-next-word"

# 4. Package. The check stops here if Bazel would reuse old objects.
tools/check_incremental_build.sh --config=oss_macos --config=release_build \
  --macos_cpus=arm64 --define=macos_zenz_runtime=1 --define=MOZKEY_INSTALLABLE=1 &&
cd src &&
bazelisk build --config=oss_macos --config=release_build --macos_cpus=arm64 \
  --define=macos_zenz_runtime=1 --define=MOZKEY_INSTALLABLE=1 \
  //mac:package --verbose_failures &&
cd ..
```

The result is `src/bazel-bin/mac/Mozc.pkg`, about 131 MB with the daily
dictionary only and roughly 10 MB more with the optional jawiki + neologd
dictionary, before the English next-word model, which adds 144.8 MB
uncompressed. Do not commit it.

*   **After a dictionary script**: no `bazelisk clean` is needed as long as the
    check in step 4 passes. See [Stale objects](#stale-objects).
*   **Installable gate**: without both `--config=oss_macos` and
    `--define=MOZKEY_INSTALLABLE=1`, the package builds but refuses to install.
    See [the installer tests](../src/mac/MOZKEY_MACOS_INSTALL_TESTING.md).
*   **Zenz model**: without `--define=macos_zenz_runtime=1`, the package has no
    model. A runtime built once can be staged into other checkouts, as long as
    `build_universal_runtime.zsh` has not changed. See
    [the runtime README](../src/mac/installer/zenz_runtime/README.md).
*   **English next-word model**: the script downloads SmolLM2-135M from a pinned
    revision without an account, checks each file and the converted model by
    SHA-256, and stages it next to the Zenz model. With
    `--define=macos_zenz_runtime=1` the package build fails without it or with
    any other file. See
    [the runtime README](../src/mac/installer/zenz_runtime/README.md#english-next-word-model).
*   **`SSL_CERT_FILE`**: Python from python.org may fail in `update_deps.py` with
    `CERTIFICATE_VERIFY_FAILED ... unable to get local issuer certificate`. The
    variable points it at the certificates that come with macOS; verification
    stays on. The dictionary script sets it by itself.
*   **English word list**: the script downloads SymSpell's frequency list from a
    pinned commit and checks its SHA-256. It is not committed. Without it the
    build works. The package always carries its notices
    (`licenses/english-word-list.txt`) and the verify step checks them; see
    [the dictionaries guide](dictionaries.md#english-word-list-notices).
*   **Qt features**: `build_qt.py` switches on `QTextBrowser` and Qt's
    Markdown reader, which the notices window in About uses. A Qt built by an
    older `build_qt.py` lacks them and the About window no longer compiles:
    run the `build_qt.py` line of step 2 again. `tools/run_regression.sh` and
    `tools/check_incremental_build.sh` stop before building and say so when
    `src/third_party/qt/include/QtWidgets/QTextBrowser` is missing.
*   **Dictionary script**: follows `prepare_daily_dictionary.ps1` with the same
    pinned inputs. It does not write the two provenance files
    (`merge-ut-source.json`, `dic-nico-intersection-pixiv-source.json`), which
    the build does not use.

## Stale objects

apple_support 2.4.0 lists all of `~/Library` as a system include directory, and
Bazel 9 keeps its output in `~/Library/Caches`. Bazel therefore ignored every
header of the build: after a change to a header or a generated include file (a
new dictionary, for example) it kept the old objects and reported success.
`src/bazel/apple_support_dotd.patch` fixes this. The first build with the patch
recompiles all C++ code once, so older output folders need no clean. Packages
and test results made incrementally without the patch are not reliable.

`tools/check_incremental_build.sh [bazel flags]` shows whether a checkout is
affected. If it fails, run `bazelisk clean` in `src/` before every package or
test run until the cause is fixed.

## Test

`tools/run_regression.sh` runs the whole test suite after the dictionary and Qt
steps above. See [the test guide](test_oshiruko_macos.md).

## Standalone Qt programs

The package builds its Qt apps (settings, dictionary tool and the other dialogs)
as app bundles with `mozc_macos_qt_application`. The `*_main` programs in
`src/gui/` and `//gui/tool:mozc_tool` are plain binaries for development. They
link with any `-c` mode, and `//gui:qt_binaries_link_test` checks that in the
regression run. They are not set up to start from `src/bazel-bin`: the search
paths Bazel writes into them do not reach the Qt frameworks.

## arm64 only

`Mozc.app` and the converter contain only arm64 code, so this package does not
work on Intel Macs, although its Distribution file still lists both
architectures. The Zenz runtime is always universal.

`verify_release_package.zsh` is written for universal packages. On this build it
checks the Distribution, payload, build contract, model and licences, and the
third-party notices (`Resources/THIRD_PARTY_NOTICES.md` and
`src/build_tools/check_third_party_notices.py --pkg`), and then stops with exit
status 1:

```text
ERROR: Mozc has no x86_64 slice
```

That is expected here, but it also means that its later checks do not run:
dynamic libraries, tokenizer and liveness markers, code signatures and the
native inference test. The signature can be checked by hand:

```sh
pkgutil --expand-full src/bazel-bin/mac/Mozc.pkg /tmp/mozkey-pkg
codesign --verify --deep --strict \
  "/tmp/mozkey-pkg/Mozc.pkg/Payload/Library/Input Methods/Mozc.app"
```

For the full verification, build Qt and the package with
`--macos_cpus=x86_64,arm64`.

## Check the notices

`check_third_party_notices.py --pkg` checks that every file and library in a
package belongs to a component listed in `THIRD_PARTY_NOTICES.md`, that the
notices are in the bundle and equal to the repository copy, and that no build
leftover is shipped:

```sh
python3 src/build_tools/check_third_party_notices.py --pkg src/bazel-bin/mac/Mozc.pkg
```

`verify_release_package.zsh` runs the same check.

## Public release package

```sh
tools/release/build_public_package.sh "$HOME/oshiruko-public"
```

Run it after the preparation steps above (it does step 4 itself). It builds
the package without the jawiki + neologd dictionaries of the owner's own build,
even in a checkout where `prepare_oshiruko_ut.sh` has run: it moves that
script's output aside for the build and back afterwards. The result is
`Oshiruko-<commit>-arm64-public.pkg` in the given folder. The script checks
the notices and that the package has none of the jawiki or NEologd entries
(with the list from `prepare_oshiruko_ut.sh`; pass `--entries FILE` in a
checkout that has none), prints the SHA-256 and reminds you to attach the Qt
source archive to the GitHub Release. Extra Bazel flags go after `--`. The
release checklist is in [release_licences.md](release_licences.md#release-checklist).

## Install

Oshiruko replaces an installed Mozc or Mozkey and cannot sit beside it: all
three use the same bundle ID and `/Library/Input Methods/Mozc.app`. Settings,
history and user dictionaries in `~/Library/Application Support/Mozc` carry over.

```sh
sudo installer -pkg src/bazel-bin/mac/Mozc.pkg -target /
```

Or open the package in Finder. It is unsigned, so macOS blocks it at first:
allow it in System Settings > Privacy & Security.

`installer` does not enable the input source. Log out and in, then add the
Oshiruko input sources, such as "Hiragana (Oshiruko)", in System Settings >
Keyboard > Input Sources.

## Uninstall

```sh
open /Applications/Mozc/UninstallMozc.app
```

Or by hand, which removes the same files:

```sh
sudo rm -rf "/Library/Input Methods/Mozc.app" /Applications/Mozc \
  /Library/LaunchAgents/org.mozc.inputmethod.Japanese.Converter.plist \
  /Library/LaunchAgents/org.mozc.inputmethod.Japanese.Renderer.plist
sudo pkgutil --forget org.mozc.pkg.JapaneseInput  # optional
```

Log out and in afterwards. Settings, history and user dictionaries stay in
`~/Library/Application Support/Mozc`.
