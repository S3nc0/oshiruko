# How to run the regression suite on macOS (Apple Silicon)

One command builds and runs every test that applies to macOS and prints the
pass and fail counts and the run time:

```sh
tools/run_regression.sh            # everything
tools/run_regression.sh --quick    # session, engine, composer, converter only
tools/run_regression.sh --fresh    # ignore Bazel's cached passing results
```

It exits 0 only if nothing failed. Logs of each step go to a timestamped folder
under `$TMPDIR` (set `REGRESSION_RESULTS_DIR` to choose another). Other options:
`--jobs N` (or `--jobs=N`; Bazel parallelism, default 4 for a 16 GB Mac),
`--list` (prints the test targets the run would use, for `--quick` too; it
builds nothing and leaves no files), `--ai-venv DIR` (env `OSHIRUKO_AI_VENV`,
default `${OSHIRUKO_BUILD_TOOLS_DIR:-$HOME/ime/build-tools}/venv-ai`), and
`--ai-train-venv DIR` (env `OSHIRUKO_AI_TRAIN_VENV`, default
`${OSHIRUKO_BUILD_TOOLS_DIR:-$HOME/ime/build-tools}/venv-ai-train`).

## What it runs

1. **Preflight**: Apple Silicon, `bazelisk`, `python3`, the generated daily
   dictionary and Qt. If one is missing it says which setup step to run; the
   steps are in [the build guide](build_oshiruko_macos.md) (dictionary script,
   `update_deps.py`, `build_qt.py`). The Zenz runtime and the package are not
   needed for the tests.
2. **Incremental build check**: `tools/check_incremental_build.sh` builds a tiny
   program in three separate steps (baseline, header-only change, and
   generated-include-only change). If Bazel does not recompile after either
   change — or fails to build because another run is using the folder — the run
   stops before Bazel tests and fails, because tests could pass on old objects.
   It takes a few seconds.
3. **Bazel tests**: every `*_test` target under `src/` with
   `--config=oss_macos --macos_cpus=arm64 -c opt --jobs=4`. Targets that exist
   only for Linux or Windows are skipped by Bazel and counted separately.
   This includes the offscreen Qt GUI tests
   (`//gui/config_dialog:config_dialog_appearance_test`,
   `//gui/dictionary_tool:dictionary_tool_test`,
   `//gui/dictionary_cost_inspector:dictionary_cost_dialog_test`,
   `//gui/about_dialog:about_dialog_test`,
   `//gui/word_register_dialog:word_register_dialog_test` and
   `//gui/base:gui_util_test`), which open the
   dialogs on Qt's offscreen platform (no window appears) with fake clients and
   temporary profiles. `gui_util_test` checks the colours every Oshiruko window
   gets from `GuiUtil::InitQt` when it is not the active window: given the
   palette of Qt's macOS theme in Light and Dark Mode, text keeps the active
   colours (a closed drop-down box stays readable), and active windows are
   unchanged. The settings test binary also runs
   `editor_delegates_test.cc`, which drives the keymap editor and the
   Fullwidth/Halfwidth table with Qt-level mouse and key events (never native
   key events): the drop-down, key and command-sequence delegates, and Apply
   after an edit of the table. With `OSHIRUKO_SNAPSHOT_DIR` set it also draws
   those windows to PNG files. `//renderer:mac_renderer_windows_test` creates
   the real candidate window and usage panel for a moment (crash cases, the
   usage panel timer, placement below the menu bar) with a temporary profile.
   That test needs a logged-in session with a screen, as the regression run on
   the Mac has; it never takes the keyboard focus or sends key events.
4. **Python checks**: offline audit, release preflight and postflight, release
   tools, dictionary tools (including `test_oshiruko_ut.py`), Zenz runtime lock,
   offline AI tool tests (`tools/ai/tests` with `venv-ai` and
   `tools/ai/tests/test_colab_finetune.py` with `venv-ai-train`, run with
   Hugging Face offline flags so nothing is downloaded, and recorded as `SKIP`
   — never a silent `PASS` — when a virtualenv or required package is missing),
   and the self-test of the script itself (`tools/tests/test_run_regression.py`).

### How the Bazel run is judged

`tools/regression_report.py` reads Bazel's build event JSON
(`--build_event_json_file`) and each target's `test.xml`; it never reads the
console log. The run fails on:

- a Bazel exit status other than 0 (pass) or 3 (tests failed), a build or
  loading error, or a target with no result;
- any failing test case, a crash, a timeout, or a failed target with no
  failing case;
- every target skipped, a passed target that ran 0 cases, more skipped targets
  than `MAX_SKIPPED_FULL`;
- fewer targets or cases than `MIN_TARGETS_FULL` and `MIN_CASES_FULL`
  (`MIN_TARGETS_QUICK` and `MIN_CASES_QUICK` for `--quick`);
- `//session:session_handler_input_flow_test` not passing with at least
  `REQUIRED_FLOW_CASES` cases and none skipped.

The numbers are variables at the top of `tools/run_regression.sh`, set to the
baseline of the unchanged fork. Raise them in the same commit that adds tests.
Lower them only in a commit that removes tests on purpose (an upstream merge,
for example) and say why in its message.

### Known failures

`tools/regression_known_failures.txt` can excuse single test cases that fail on
the unchanged fork. One line each: `//pkg:target  Suite.Case  reason`. It
matches that exact target and case. It never hides a build error, a crash, a
timeout or another failing case in the same target, and a line whose case does
not fail any more (or whose target is gone) is itself an error. The list is
empty on the baseline.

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

The `TypingLogFlowTest` cases check the [typing logger](typing_logger.md) from
key presses to the file: off by default, commit, undo, clear history, incognito,
"no history" and password fields.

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

English mode (including next-word suggestions) has unit, session and controller
tests in the run. Its two speed tests are run by hand, because a busy Mac would
make them fail: `//english:english_engine_benchmark_test` and
`//session:session_english_benchmark_test` (`-c opt --test_output=all`).
Anything that needs real typing in an app (secure fields, sleep and wake,
appearance) is checked by hand.
