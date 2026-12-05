# Typing logger

Saves every conversion you confirm (reading, result and the text before it) to a
private file on your Mac, so that it can become training data for your own Zenz
model. Every line is encrypted before it reaches the disk, with a key kept in
your login Keychain (see [Encryption](#encryption)).

**It is off until you turn it on.** Nothing is sent anywhere.

| File | What it is |
| --- | --- |
| `src/rewriter/typing_log_rewriter.cc` | The logger, part of the converter: filters, context, undo |
| `src/rewriter/typing_log_writer.cc` | Encrypts and writes the lines on a thread of its own; converts old plain files |
| `src/session/typing_log_fix_tracker.cc` | Notices a logged word deleted or reconverted later, from the keys alone (see [Later fixes](#later-fixes)) |
| `src/rewriter/typing_log_crypto.cc` | The encryption and the record format |
| `src/rewriter/typing_log_keychain.mm`, `typing_log_key_chooser.cc` | The key in the login Keychain, and which key is used |
| `src/rewriter/typing_log_reader_main.cc` | `typing_log_reader`: prints the log as plain lines, for the training script |
| `tools/ai/log_to_pairs.py` | Turns the log into `train.jsonl` / `check.jsonl` training pairs |

## Turn it on or off

The log lives in the profile folder, `~/Library/Application Support/Mozc/`:

```sh
LOG=~/Library/Application\ Support/Mozc/typing_log

mkdir -m 700 -p "$LOG" && touch "$LOG/ENABLED"   # on
rm "$LOG/ENABLED"                                 # off
```

Turning it off stops the logging; the files and the Keychain key stay. To
remove everything, see [Remove the log and the key](#remove-the-log-and-the-key).

The switch is checked on every conversion, and again just before each line is
written, so no restart is needed. It counts only if `ENABLED` is a regular file
(not a folder, link or pipe) that belongs to you and has no second hard link.
`mkdir -m 700` makes the folder private from the start; if it already exists,
the logger fixes its mode at the first write.

The logger sets the folder to 0700 and its files to 0600 each time it writes. It
writes nothing if `typing_log` or the log file is a symbolic link, if the log
file has a second hard link, or if the folder or file belongs to another user.

The logger makes no copies, but a backup of your profile contains the log
(encrypted, see [Encryption](#encryption)). To keep it out of Time Machine:
`tmutil addexclusion "$LOG"`.

## What gets saved

One line per confirmed conversion, in `typing-YYYY-MM.jsonl` (one file a month).
After decryption a line reads:

```json
{"t":"2026-12-03T17:40:01+09:00","id":101,"context":"グリーンリーフ","reading":"せんじつはきしゃの","output":"先日は貴社の","segs":[["せんじつは","先日は"],["きしゃの","貴社の"]]}
```

On disk, each such line, and each `{"revert":101}` line below, is one
encrypted record (see [Encryption](#encryption)).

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

## Later fixes

A conversion can also turn out wrong a little later: you delete it and type it
again, or select it and reconvert it. The logger notices both from the keys the
IME sees, never by reading the app's text, and adds a `{"revert":id}` line for
the old entry, the same line as an undo, encrypted like every line. The
training script then drops that entry; the new choice is saved as usual.

- **Backspace through a logged word.** After a logged conversion, the IME counts
  in memory the characters it sends to the app (each confirmed result, and
  plain characters it passes on) and the Backspaces it passes on. When the
  Backspaces have gone back through the whole of the logged word, also after a
  few characters typed after it were deleted first, and the next thing you do
  is type a new reading (or commit something), the old entry gets a revert line.
  Deleting and then doing something else (a click, an arrow key) keeps it.
- **A partly deleted word keeps its entry**: you may have changed only an
  ending, so the conversion itself may have been right. It is dropped only once
  the whole word is gone, also if its rest is deleted later together with what
  you typed in its place.
- **The first Backspace right after a commit is different.** It is the IME's
  own "take back" command, so it adds a revert line for that conversion at
  once, even if you then delete only one character of it. This is how it
  worked before; see [What gets saved](#what-gets-saved).
- **Reconversion.** When you select text and reconvert it (かな twice, or the
  reconvert key) and the selection is exactly one of the last 5 logged results,
  the old entry gets a revert line when you commit the new choice. Cancelling
  the reconversion, or committing the same text without a new entry, keeps it.
  Reconversion matches on the text alone, so reconverting the same word typed
  somewhere else also drops that entry.

Counting stops, and every entry is kept, on anything that could make the count
wrong: a mouse click, an arrow key or any other key that moves the cursor, Enter,
Tab, Delete or Escape passed on to the app, a key with Command, Control or Option
(also the modifier pressed alone, because shortcuts such as paste or undo often
never reach the IME as keys), switching to another field or app, switching the
input mode, direct input or English mode, Undo, a click in the candidate window,
a password field, Secure Event Input, private input, incognito mode, a history
setting that saves nothing, more than 60 seconds between two keys, the log
turned off, and any key the IME cannot account for. Deleting a correct entry by
mistake is worse than keeping a wrong one.

Nothing new is stored. The count lives in memory only: positions, lengths and
entry ids, no text. For reconversion the logger keeps the ids of its last 5
entries with a fingerprint of their results (not the text) in memory; the
selected text, and the text committed at the end of the reconversion, are
compared with them and not kept. Revert lines carry only the entry
id. With the log off nothing is counted. English typing is never logged.

## Encryption

Every line the logger writes, entries and revert lines alike, is encrypted
before it reaches the disk. Plain text is never written: there are no
temporary plain files and no plain fallback. If there is no key, the line is
not written at all.

**On disk.** One encrypted record per line, so that an append stays a single
write and a damaged line loses only itself:

```json
{"enc":1,"key":"cfb9f3bd560e56d1","seq":2,"data":"oKGio6SlpqeoqaqrrK2ur3ke+v/8…"}
```

`enc` is the format version, `key` names the key (16 hex digits derived from
the key; they say nothing about it), `seq` numbers the lines of that key in
that file (1, 2, 3, ...) and `data` is base64 of the IV, the ciphertext and the
tag. What stays visible: the file names (month and key
id), the number of lines, roughly how long each line is, and when the file
changed.

**How.** AES-256-CBC with a random IV for every line, then HMAC-SHA256 over the
version, the key id, the line number (`seq`), the IV and the ciphertext
(encrypt-then-MAC). The
encryption key and the MAC key are two separate keys derived from the
256-bit log key with HMAC-SHA256. All of it is macOS's own CommonCrypto; no
other crypto code is used. CommonCrypto has no public authenticated mode (its
AES-GCM is private API), so encrypt-then-MAC is the way to get authenticated
encryption from it. The tag is checked before anything is decrypted: a record
that was changed, cut short, given another key id or number, or moved from
another record is refused as a whole.

**What a single line cannot tell.** Each line is checked on its own. Someone
who can change your files (any program running as you) cannot read a line or
change what it says, but could delete, repeat or reorder whole lines, for
example delete a revert line so that a conversion you took back comes back
into the training pairs. The line numbers make most of this visible: the
reader prints a warning such as `WARNING: typing-2026-12.jsonl line 40, key
…: lines 12 to 15 are missing before this line` (also for numbers out of
order), and a line whose number it has already read is left out. A record
with a number the logger never writes (0, a leading zero, more than 20 digits,
above 2^64-1) counts as damaged, in the reader and in `log_to_pairs.py`.
What the numbers cannot show: lines removed from the end of a file, or a whole file
deleted or put back as an older copy. These need write access to your
owner-only files; if you see such a warning and did not edit the log
yourself, treat the log as changed.

**The key.** 256 random bits from `SecRandomCopyBytes`, made the first time a
line is written, and stored as a generic password in your login Keychain:
name (service) **Oshiruko typing log key**, account = the key id, kind
"encryption key". It is not synchronised to iCloud. It is created with
"this device only, when unlocked"; the file-based login keychain does not
keep that flag, but it never leaves this Mac either (it is not part of iCloud
Keychain), and its items can be read only while it is unlocked. The key is
never written to a file, printed or logged. You can see it in Keychain Access
(login keychain, search for "Oshiruko").

**Typing never waits.** The converter only puts the line in a queue; a thread
of its own gets the key, encrypts and writes. The converter never shows a
Keychain window: it asks macOS with windows turned off, so a key that would
need your OK simply counts as not available. Without a key (for example while
the login keychain is locked) the line is dropped and counted; the converter
log then has a line like `typing log: no key available, lines not written: 1`
(a count, never text). It tries again ten seconds later at the earliest.
**Clear user history** and quitting do not wait for the Keychain either: the
Keychain is asked without holding anything that clearing needs, so clearing
waits at most for a file write that is under way. When the converter quits it
waits at most one second for lines still queued; if the writer is then still
busy, waiting for the Keychain or with a long file job such as converting a
very large old file, the lines still queued are wiped from memory and dropped
(never written later), and the writer ends by itself once that job is done.

**After an update.** The package is ad-hoc signed, and macOS ties a Keychain
item to the exact build of the program that made it. After an update the new
converter is another program to macOS: reading the old item would need your
OK. The converter does not ask. It makes a new key, as a new Keychain item,
and writes the rest of the month to a new file,
`typing-YYYY-MM-k<key id>.jsonl`, so that no file mixes keys. The same
happens if you delete the key. Old files and old keys are never overwritten.
So you get one more Keychain item, and one more file for the month, per
update; [the reader](#make-training-pairs) reads them all.

**Logs written before encryption.** The first time the logger writes with a key,
it converts every `typing-*.jsonl` that still has plain lines: the whole file is
written again, encrypted, to `typing-YYYY-MM.jsonl.new` (owner-only, 0600) and
renamed over the old file, so nothing plain is left in the folder. Lines
already encrypted with this key are decrypted and encrypted again with the
rest, and the file is numbered 1, 2, 3, ... from its first line; records of
another key, damaged records and records with a line number out of range (0,
a leading zero, more than 20 digits, above 2^64-1) are kept as they are. A
file whose first record belongs to another key keeps all its records, and its plain lines go, encrypted, to the new key's file of
that month. If the conversion stops half way (the converter quits or crashes,
the disk is full), the next write simply does it again: a file is only ever
replaced as a whole, and lines already moved to the new key's file are
recognised there and not added a second time. The same rules as for writing
apply: nothing happens while the log is off, and linked files, files of another
user or with a second name are not touched. The space the plain file used is freed but not overwritten, and
backups or APFS snapshots made before still have it.

**In memory.** Plain text and keys are overwritten with zeros (with a call
the compiler cannot leave out) as soon as they are not needed: each queued line
once it is written or dropped, the whole queue on **Clear user history** and on
quit, the plain lines read while converting an old file, each line the reader
has printed, the two keys derived for every line, and the log key when the
writer or the reader ends. Not wiped: the log key while the converter runs
(it needs it for every line), the copy that the Security framework hands over
when the key is read, copies that a growing string or the system's own buffers
(for example the reader's standard output) leave behind, and the typed text
itself, which the converter holds in many places for its own work. The Python
script cannot wipe its strings. So this shortens how long extra copies stay in
memory; a program that can read the converter's memory can read what you type
anyway.

**FileVault is something else.** FileVault encrypts the whole disk, so the files
cannot be read without your password while the Mac is off. This encryption
belongs to the log files themselves: a copy of them (a backup, a synced or
shared folder, another program that reads your files) holds only records. Use
both; neither replaces the other.

### The Keychain question

Reading the log back needs the key, and only the reader tool asks for it. When
it reads a key, macOS asks something like *"typing_log_reader wants to use
your confidential information stored in "Oshiruko typing log key" in your
keychain"* and wants your login password. This question is expected; the
converter itself never asks it.

- **How often.** `log_to_pairs.py` starts the reader once for all encrypted
  files, and the reader reads each key at most once per run. So one run asks
  at most once per key, however many months use it. Each update of the
  package makes a new key, so after an update a run asks once more. Running
  the reader by hand on several files at once (`typing_log_reader a.jsonl
  b.jsonl`) is the same; running it once per file asks once per file.
- **Allow** lets this run read the key; the next run asks again.
- **Always Allow** lets this build of the reader read that key without
  asking, in every later run. A rebuilt reader (after a change of its code) is
  another program to macOS and asks again.
- **Deny** skips the lines of that key, with a warning, and the reader exits
  with code 3; lines of other keys are still read. The next run asks again.

### Remove the log and the key

1. Turn the log off: `rm "$LOG/ENABLED"`.
2. Delete the files: **Clear user history** in the settings, or
   `rm "$LOG"/typing-*.jsonl`.
3. Delete the key: in Keychain Access, delete every login item named
   "Oshiruko typing log key", or run
   `security delete-generic-password -s "Oshiruko typing log key"` until it
   says the item was not found.

**Deleting the Keychain item makes every line written with it unreadable, for
good.** There is no copy of the key anywhere else. If you delete it while the
log is on, the logger makes a new key and starts a new file.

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
files named `typing-*.jsonl` (and `typing-*.jsonl.new`, left by a conversion
that stopped half way) in `typing_log`, and drops lines that were waiting to be
written. It leaves `ENABLED`, the Keychain key and any other file in place, and deletes nothing if `typing_log` is a symbolic link or belongs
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
- Later fixes are noticed from the keys alone, so the count can be wrong when
  the app changes the text or the caret in a way the IME never sees: a click
  that the app does not pass to the IME (some web pages and Electron apps pass
  it only while you are typing a reading), a menu chosen with the mouse, text
  inserted by the app itself (autocomplete, a dictation result, a text
  replacement), or an app that does something else with Backspace. In apps
  that do not tell the input method about clicks or shortcuts, a click (or a
  shortcut such as Command+V) followed by Backspace can still drop a correct
  entry. The 60-second limit keeps such a mistake less likely, and a wrong
  guess drops only a training entry; it never changes your text.
- Only the newest conversion can be marked as taken back: after several
  conversions and several Undos, only the last one gets a revert line, and the
  earlier ones stay in the log.
- Text that is committed without the converter is not seen by the logger: a
  visible Zenz live correction, and live conversion text committed before its
  result arrived. A Zenz correction is saved only if it is also learned as Mozc
  history (off by default).
- The log records your final choice, not what the AI suggested first. English
  mode has no logging.
- Lines wait a moment in memory before they are written. If the converter is
  killed in that moment, they are lost. While the keychain is locked or
  without a key, lines are not written at all.
- Each update of the package makes a new key and a new file for the rest of the
  month (see [Encryption](#encryption)), and a run of the reader asks once per
  key.
- Lines removed from the end of a file, or a whole file deleted, are not
  noticed (see [Encryption](#encryption)).

## Make training pairs

Build the reader once (and after each update of the code):

```sh
cd src && bazelisk build --config oss_macos //rewriter:typing_log_reader && cd ..
```

Then:

```sh
python3 tools/ai/log_to_pairs.py \
  --reader src/bazel-bin/rewriter/typing_log_reader \
  --out ~/ime/pairs/typing-log \
  --exclude ~/ime/exclude.txt \
  --testset ~/ime/testset/testset.tsv \
  --testset ~/ime/testset/general.tsv
```

- `--reader`: the reader tool. The script runs it once, on all encrypted files
  together, and reads the plain lines from its output, in memory; no plain copy
  is made on disk. macOS may ask you to let it read the key ([the Keychain
  question](#the-keychain-question)). Lines whose key is missing or was not
  allowed are skipped with a warning. Plain files from before encryption are
  read as they are, with or without `--reader`; an encrypted file without
  `--reader` stops the script.
- To look at the log yourself: `src/bazel-bin/rewriter/typing_log_reader
  "$LOG"/typing-2026-12.jsonl | less` (it prints to the screen only).
- `--exclude`: a text file with one word per line, such as friends' names. Any
  pair that contains one is dropped.
- Readings are converted to katakana, duplicates removed, and 5% kept aside in
  `check.jsonl` to test the fine-tune.

[The AI data guide](ai_data_and_scoring.md) has the details. Read through
`train.jsonl` before training and delete anything you don't want in a model.

## Tests

`//rewriter:typing_log_rewriter_test` (filters, permissions, links, clearing,
nothing plain on disk), the `TypingLogFlowTest` cases of
`//session:session_handler_input_flow_test` (from key presses to the file,
later fixes and every stop rule among them),
`//session:typing_log_fix_tracker_test` (the key counting),
the `TypingLogFixTrackingTest` cases of `//mac:mozc_imk_input_controller_test`
(clicks, modifiers, field changes and direct input reported by the client),
`//rewriter:typing_log_crypto_test` (the format, line numbers, tampering and
cut records, wiping), `//rewriter:typing_log_writer_test` (conversion of plain
files, also after a conversion that stopped half way, line numbers, missing,
deleted and changed keys, links, clearing, the typing path, clearing and
shutdown never waiting for the Keychain), `//rewriter:typing_log_key_chooser_test`,
`//rewriter:typing_log_reader_test` (missing, repeated and moved lines, one
run for many files),
`//rewriter:typing_log_keychain_test` (the real Keychain code against a
temporary keychain file, with HOME set to the test's own folder; it never
touches the login keychain or the keychain search list),
`python3 -m unittest tools.ai.tests.test_typing_log_format` (the script reads
what the logger writes) and `tools.ai.tests.test_typing_log_encrypted` (the
script reads encrypted logs through one run of a reader, checked against a
second, Python implementation of the format). The tests use a fake key store unless
they say otherwise. `tools/check_log_privacy.py` and its self-test
`tools/tests/test_check_log_privacy.py` check the program logs (see Logs). They use temporary profiles and made-up text.
