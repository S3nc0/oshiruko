# How to run the regression suite on macOS (Apple Silicon)

One command builds and runs every test that applies to macOS and prints the
pass and fail counts and the run time:

```sh
tools/run_regression.sh            # everything
tools/run_regression.sh --quick    # session, engine, composer, converter only
tools/run_regression.sh --fresh    # ignore Bazel's cached passing results
```

It exits 0 only if nothing failed. Logs of each step go to a folder under
`$TMPDIR` (set `REGRESSION_RESULTS_DIR` to choose another).

## What it runs

1. **Preflight**: Apple Silicon, `bazelisk`, `python3`, the generated daily
   dictionary and Qt. If one is missing it says which setup step to run; the
   steps are in [the build guide](build_oshiruko_macos.md) (dictionary script,
   `update_deps.py`, `build_qt.py`). The Zenz runtime and the package are not
   needed for the tests.
2. **Bazel tests**: every `*_test` target under `src/` with
   `--config=oss_macos --macos_cpus=arm64 -c opt --jobs=4`. Targets that exist
   only for Linux or Windows show as `SKIPPED` and are counted separately.
3. **Python checks**: offline audit, release preflight and postflight, release
   tools and dictionary tools.

`tools/regression_known_failures.txt` lists tests that already fail on the
unchanged fork. They still run; the suite fails if one of them starts passing,
so the list stays honest. It is empty on the baseline.

## Input-flow tests

`src/session/session_handler_input_flow_test.cc` drives the session layer with
key sequences, the same layer the macOS input method calls, on the real OSS
dictionary (not the small mock one). A key sequence goes in; the test checks the
preedit, the candidates and the committed text. The scenario files are in
`src/data/test/session/input_flow/`, one flow per file:

| File | Checks |
| --- | --- |
| `japanese_conversion.txt` | romaji to kana, Space conversion, homophone candidates, sentences, small kana, long vowel, `n` rules |
| `mode_switching.txt` | hiragana, half and full-width alphanumeric, katakana, switching mid-word, IME off and on |
| `enter.txt` | Enter commits typed or converted text, or the focused candidate |
| `escape.txt` | Esc cancels composition, goes back from conversion, closes the candidate window |
| `space.txt` | Space converts, steps through candidates; in alphanumeric mode it adds a space and commits the text unchanged |
| `undo.txt` | Ctrl+Backspace after a commit brings the converted text back |
| `empty_input.txt` | Enter, Backspace, Delete, Esc, arrows and Tab with nothing typed |
| `long_input.txt` | 200 and 240 characters: preedit, conversion, Esc and commit |

Number keys are checked in C++ (`NumberKeyFocusesTheMatchingCandidateRow`,
`NumberKeyWithoutCandidateWindowTypesADigit`) against the candidate list the
server sends, so they do not depend on the dictionary's candidate order. A
number key moves the focus to that row; Enter commits it.

### Adding a flow

1. Add `name.txt` to `src/data/test/session/input_flow/`. Each line is a tab
   separated command (`SEND_KEYS`, `SEND_KEY`, `SWITCH_COMPOSITION_MODE`,
   `EXPECT_PREEDIT`, `EXPECT_RESULT`, ...); the commands are in
   `src/session/session_handler_tool.cc`.
2. Add it to `kFlowFiles` in the test source.
3. Run `cd src && bazelisk test --config=oss_macos --macos_cpus=arm64 --jobs=4
   -c opt --test_output=errors //session:session_handler_input_flow_test`.

A failing line prints the line and the last server reply (preedit, result,
candidates). Release builds hide protobuf text, so the reply is described in
plain text by the test.

Notes for writing flows: after a word that ends in `n` the last `n` stays
pending (type `nn`); in hiragana mode letters that are not kana come out
full-width (`あｂｃ`); the learning level is set to "no history" so earlier
lines do not change later candidates.

## Not covered yet

English mode (completion, spelling, next word), the typing logger and its
privacy filters, and the speed benchmark need the code of B1, A2 and C1. The
tests for them are added with those tasks. Anything that needs real typing in
an app (secure fields, sleep and wake, appearance) is for the owner.
