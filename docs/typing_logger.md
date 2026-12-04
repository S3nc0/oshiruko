# Typing logger

Saves every conversion you confirm (reading, result and the text before it) to a
private file on your Mac, so that it can become training data for your own Zenz
model.

**It is off until you turn it on.** Nothing is sent anywhere.

| File | What it is |
| --- | --- |
| `src/rewriter/typing_log_rewriter.cc` | The logger, part of the converter |
| `tools/ai/log_to_pairs.py` | Turns the log into `train.jsonl` / `check.jsonl` training pairs |

## Turn it on or off

The log lives in the profile folder, `~/Library/Application Support/Mozc/`:

```sh
LOG=~/Library/Application\ Support/Mozc/typing_log

mkdir -m 700 -p "$LOG" && touch "$LOG/ENABLED"   # on
rm "$LOG/ENABLED"                                 # off
```

The switch is checked on every conversion, and again just before each line is
written, so no restart is needed. It counts only if `ENABLED` is a regular file
(not a folder, link or pipe) that belongs to you and has no second hard link.
`mkdir -m 700` makes the folder private from the start; if it already exists,
the logger fixes its mode at the first write.

The logger sets the folder to 0700 and its files to 0600 each time it writes. It
writes nothing if `typing_log` or the log file is a symbolic link, if the log
file has a second hard link, or if the folder or file belongs to another user.

The logger makes no copies, but a backup of your profile contains the log. To
keep it out of Time Machine: `tmutil addexclusion "$LOG"`.

## What gets saved

One line per confirmed conversion, in `typing-YYYY-MM.jsonl` (one file a month):

```json
{"t":"2026-12-03T17:40:01+09:00","id":101,"context":"グリーンリーフ","reading":"せんじつはきしゃの","output":"先日は貴社の","segs":[["せんじつは","先日は"],["きしゃの","貴社の"]]}
```

`context` is only text from the logger's own previous entries, committed just
before (at most 40 characters). The text that the app reports around the cursor
is never saved, because it may be pasted, typed in incognito mode or written by
someone else. If you take a conversion back, with Undo or with Backspace right
after it, a `{"revert":101}` line is added and the script drops that entry. This
also happens when the setting that keeps learning after an undo is on: the IME
keeps what it learned, but the log still drops the text. The line holds only the
id, and it is written only for an entry that is in the log, so an undo with the
logger off, in incognito mode, in a password field or in private input adds
nothing. One-character conversions such as 。 get no line, but can be part of
the next context.

The context is left empty after an undo, and when the IME rebuilt the text
before the cursor from the app (after you move the cursor or switch fields),
even if that text matches what was logged.

## What is never saved

- Anything while **incognito mode** (シークレットモード) is on, or when history
  learning is set to "no history" or "read only".
- Anything typed in a password field or while macOS Secure Event Input is on.
- Conversions whose reading or result contains `@` (email addresses).
- Conversions with a number (phone, card and account numbers): 6 or more digits
  in a row, 9 or more digits joined only by separators, or 9 or more digits that
  make up half the text. These checks run on the whole reading and result and
  on each segment, so a number in one segment of a long sentence is caught.
  - Digits are 0-9, full-width ０-９, the kanji 〇零一二三四五六七八九 (one
    character each) and the circled numbers ⓪ and ①-⑳ (each counts as one
    digit). So 一二三四五六 counts as six digits; 十, 百 and 千 are not digits.
  - Separators are `- / . , ( ) : _`, the dashes and long vowel marks
    － ー ｰ − ‐ ‑ – — ―, the middle dots ・ and ･, spaces (half- and
    full-width), tabs and line breaks.
  - Dates such as 2026年12月31日, 二〇二六年一二月三一日 and 2026-12-31 have 8
    digits and are kept inside Japanese text.
- Conversions whose reading or result is only ASCII (passwords, URLs, codes).
  This check runs on the whole text only, so `Pythonで` is kept.
- Conversions the IME already marks as "don't learn".

Full-width letters, digits and symbols (U+FF01 to U+FF5E) and the full-width
space count like their half-width forms in all of these checks. The context is
left empty if it looks like an email address, a number or ASCII-only text, or if
any part of it was kept out of the log.

**Clear user history** in the settings also deletes every log file: the regular
files named `typing-*.jsonl` in `typing_log`. It leaves `ENABLED` and any other
file in place, and deletes nothing if `typing_log` is a symbolic link or belongs
to another user. The other clear buttons (input history, Zenz learning) do not
touch the log.

## Logs

No program log carries typed text, at any level: not the normal error and
warning lines, and not the verbose lines you get with `--v=1` or `--v=2`. This
holds whether the typing log is on or off, in both Japanese and English mode,
and with history learning on.

- The converter process, the client and the candidate window log a short
  summary of each command instead of the whole command: its type, which parts
  are present (preedit, candidates, result), the mode and the error code
  (`src/session/command_log.h`).
- Converter, prediction, learning and rewriter lines print sizes, counts and
  ids, never readings, candidates or segments.
- Importing a user dictionary logs line sizes, never its words, readings, parts
  of speech or comments, and dictionary names are not logged either. Keymap and
  romaji table lines, window titles and the reason text of app errors are not
  logged.
- `tools/check_log_privacy.py` scans every log line in `src/` (LOG, VLOG,
  `MOZC_VLOG`, the `ABSL_` forms, `NSLog`, `os_log` and the others) in two
  passes. First by name: it fails when a line prints a key, value, candidate,
  segment, preedit, surrounding text, a window title, a dictionary name or a
  whole command. Then by type: every printed value must be a literal, a
  constant, a size, id, count or enum name, or a variable declared in the file
  or its header with a number, bool or reviewed type. A value of a string type
  (`std::string`, `string_view`, `char`, `NSString`, `QString`, `uint8_t` or a
  pointer to it, and others) fails whatever it is called, and
  so does a value whose type the check cannot see (an undeclared name, `auto`,
  a class, a call or a member). `*p` counts as
  the type `p` points to, and in `NSLog` and `os_log` an object pointer or
  `id` is never a number, because `%@` prints its description (a string
  pointer there is a string, held to the path rule below). File paths, IPC
  names, version numbers and the app's bundle id may be printed, checked after
  the type and only by whole words: `path`, `user_profile_dir` and `lock_name`
  pass, `profile`, `zenz_profile` and `email_address` do not. Any other value
  needs an entry with its reason in `ALLOWED_OPERANDS`, which lists each value
  read and found to hold no typed text. The check reads declarations with
  patterns, not a compiler, so it is strict but not a proof. Its statement
  allow-list (`ALLOWED`) holds only lines that cannot run in the app: build
  tools that run while the package is built, and developer and test tools that
  are not in it. It runs in `tools/run_regression.sh`, also with `--quick`.
- `CHECK`, `CHECK_EQ` and the other `CHECK_xx` forms, `CHECK_OK` and `QCHECK`
  are not scanned. When they fail they print their operands and any streamed
  text into the crash log, in release builds too (`DCHECK` forms only in debug
  builds), so typed text must never be an operand or be streamed into them.
- Qt messages of the settings and dictionary windows are logged as their kind,
  size and source location only, since Qt can quote text from a window. A
  failed IPC send logs the bytes left, not the message.
- Tests at `--v=2` look for the typed text in everything that was logged:
  `VerboseLogsHoldNoTypedText` in `//session:session_handler_input_flow_test`
  (Japanese typing, conversion, prediction, undo and history learning),
  `//session:session_english_test` (English typing, completion and learned
  words), `//renderer:renderer_server_test` (the candidate window client and
  server) and `//dictionary:user_dictionary_importer_test`.

Tests, Windows and Linux-only code are not covered by these checks; none of it
is in the macOS package.

## Limits

- An ASCII word inside a longer Japanese conversion is saved, such as a password
  typed and converted together with Japanese text. A long number typed in several
  short conversions is saved in pieces. Numbers written with 十, 百 or 千, or
  spelled out in kana, are not recognised as numbers.
- If you turn the logger off between a conversion and its undo, the entry stays.
- Only the newest conversion can be marked as taken back: after several
  conversions and several Undos, only the last one gets a revert line, and the
  earlier ones stay in the log.
- Text that is committed without the converter is not seen by the logger: a
  visible Zenz live correction, and live conversion text committed before its
  result arrived. A Zenz correction is saved only if it is also learned as Mozc
  history (off by default).
- The log records your final choice, not what the AI suggested first. English
  mode has no logging.

## Make training pairs

```sh
python3 tools/ai/log_to_pairs.py \
  --out ~/ime/pairs/typing-log \
  --exclude ~/ime/exclude.txt \
  --testset ~/ime/testset/testset.tsv \
  --testset ~/ime/testset/general.tsv
```

- `--exclude`: a text file with one word per line, such as friends' names. Any
  pair that contains one is dropped.
- Readings are converted to katakana, duplicates removed, and 5% kept aside in
  `check.jsonl` to test the fine-tune.

[The AI data guide](ai_data_and_scoring.md) has the details. Read through
`train.jsonl` before training and delete anything you don't want in a model.

## Tests

`//rewriter:typing_log_rewriter_test` (filters, permissions, links, clearing),
the `TypingLogFlowTest` cases of `//session:session_handler_input_flow_test`
(from key presses to the file), and
`python3 -m unittest tools.ai.tests.test_typing_log_format` (the script reads
what the logger writes). `tools/check_log_privacy.py` and its self-test
`tools/tests/test_check_log_privacy.py` check the program logs (see Logs). They use temporary profiles and made-up text.
