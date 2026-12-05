# English mode: design note

Status: **approved on 2026-12-03.** It covers completion and spelling, and the
parts of the AI next-word step that they must leave room for. Line numbers are
from commit a8d02ec49. The text below is the approved proposal. Next-word
suggestions were built on 2026-12-04; see
[Next-word suggestions (as built)](#next-word-suggestions-as-built). The AI label on
Japanese (Zenz) rows was built on 2026-12-04; see
[Candidates and the AI label](#candidates-and-the-ai-label). Smart rows (date, time,
symbols, calculator) were built on 2026-12-04; see [Smart rows](#smart-rows).

## Decided (2026-12-03)

| # | Decision |
| --- | --- |
| 1 | **A**: English mode replaces direct input. Turning the setting "English suggestions" off brings back today's direct input exactly |
| 2 | **A**: number keys choose only after Tab or ↓ has entered the list |
| 3, 4, 5, 7 | As recommended below |
| 6 | As recommended: learning your words is **off** until you turn it on, and keeps single words and counts only |
| 8 | Decided 2026-12-04, for the later next-word suggestions: they may read the text before the cursor, through the same filter Zenz already uses, in memory only, never saved, logged or sent off the Mac, and not in password fields, Secure Event Input, incognito or private input. English mode itself reads only one character, to check whether the cursor is directly behind a letter, and keeps nothing of it |
| Logging | English typing is not logged |
| Spelling code | Our own |

## Choices considered

### 1. Does English mode replace direct input, or sit beside it?

Today "A" is direct input: keys go straight to the app and Oshiruko does nothing.

- **A. Replace it (recommended).** "A" becomes English mode. The setting
  "English suggestions" turns it off and brings back today's direct input exactly.
  Cost: letters are underlined until the word is committed, so apps that react
  to each single letter behave differently. Decision 5 covers the worst cases.
- **B. Beside it.** A sixth input mode, with its own icon and shortcut. Direct
  input stays untouched. Cost: two "A"-like modes to tell apart, more work on
  switching, and the 英数 key can reach only one of them.

### 2. What do the number keys do?

In Japanese mode a number only moves the highlight; Enter then commits. In English
you also type digits: "mp3", "I have 3 cats".

- **A. Commit, but only after Tab or ↓ has entered the list (recommended).**
  Before that, digits are ordinary text. Numbers are drawn only while they work.
  Cost: one extra key press, and it differs a little from Japanese mode.
- **B. Commit whenever the window is open.** Fastest to choose, but you cannot
  type "mp3" or "3 cats" without closing the window first.
- **C. Only move the highlight**, as in Japanese mode. Same rule in both modes,
  but choosing takes three presses: Tab, number, Enter.

### 3–8. Points the spec leaves open

| # | Question | Recommended | Other choice | Cost of the recommendation |
| --- | --- | --- | --- | --- |
| 3 | Enter, when nothing is highlighted | Commit the word **and** pass Enter to the app, so "hello⏎" sends with one press, as today | Commit only, as in Japanese mode (two presses to send) | A new "commit, then let the key through" step in the Mac code. Some apps may ignore the second half; not yet tested in real apps |
| 4 | Space, when a row is highlighted | Always commit what you typed, as the spec says. The underlined text stays your own letters while you move in the list | Commit the highlighted row | You must use Enter or a number to take a suggestion |
| 5 | Apps where each letter is a command (vim, shells, code editors) | A list of apps that keep direct input. Starts with Terminal, iTerm2, Ghostty, kitty, WezTerm, Alacritty, Warp, VS Code, Xcode; you can edit it | No list; switch suggestions off by hand | No suggestions in those apps. A settings field is needed |
| 6 | Learning your words | Off until you turn it on. Keeps single words and counts, never sentences; a word outside the dictionary is kept only after 3 uses | On from the start, like Japanese history | Completions do not adapt until you switch it on |
| 7 | Space after a chosen suggestion | Never added for you | Add one, and remove it before "." or "," | You press Space yourself. Removing text later does not work in every app |
| 8 | What the next-word AI may read | The text before the cursor, through the same filter Zenz already uses, in memory only | Only words typed since you entered the field | None on disk. It is app text, so it needs your yes |

Two more needed a plain yes or no:

- **Log English typing for training?** The current logger rule skips all
  ASCII-only text. Under "the same rules", English mode would therefore log
  **nothing**. Logging English needs a new rule (see "Recording"). Recommended:
  no logging in the first version.
- **Write our own spelling code instead of using a port?** Recommended: yes
  (see "SymSpell").

Not changed by this note: letters appear as an underlined preedit, the typed word
is the first row, fixes appear only for unknown words, nothing is ever replaced
without a choice, Esc closes the window.

## Where the mode lives

```text
key -> mozc_imk_input_controller.mm -> converter process -> Session
                                             |
              Japanese: composer -> engine/converter        (unchanged)
              English:  EnglishHandler -> EnglishEngine     (new, src/english/)
```

- **Not in the composer or converter.** Those turn kana into kanji. English needs
  a string, a word list and a candidate list. A separate path means no Japanese
  ranking, history or rewriter code runs for English text, and the reverse.
- **`EnglishEngine`** (`src/english/`): read-only lookups, one per converter
  process, shared by all sessions. No session or protobuf types, easy to test.
- **`EnglishHandler`** (`src/english/`): one per session, created on first use.
  Holds the typed letters, the rows and the highlight. Turns a key into an `Output`.
- **`Session`**: to the Japanese state machine, English mode *is* `ImeContext::DIRECT`
  plus a flag. In `DIRECT` the session already leaves keys alone, so Japanese code
  needs no new state. Hooks: the `DIRECT` branches of `SendKey` and `TestSendKey`,
  `SendCommand` (submit, choose or highlight a row, revert, reset), and `OutputMode`.
  Keys bound for direct input in the keymap still win, after the typed word is committed.
- **Protocol**: a new `CompositionMode` value `ENGLISH` (number far from upstream's).
  `HALF_ASCII` cannot be reused: Japanese mode uses it for Latin letters inside a
  Japanese composition. A restarted converter replays the last mode
  (`Client::ResetHistory`, `client.cc:304`), so `IMEOn` must accept `ENGLISH` too.

### Changes in the Mac controller

1. Three places turn "half-width ASCII with nothing typed" into `DIRECT` (lines 501,
   766, 1407). They will share one helper that answers `ENGLISH` or `DIRECT` from the
   setting and the app list. `GetModeId` maps `ENGLISH` to the same "A" source, so
   `Info.plist` and the icons stay as they are.
2. Line 1430 returns early in `DIRECT`. That stays, so with suggestions off no
   key reaches the converter, as today.
3. `ShouldSuppressCandidateWindowForLiveConversion` (line 218) hides a window with
   no highlighted row whenever live conversion is on. It would hide every English
   suggestion list. It must skip `ENGLISH`.
4. A new `Output` field means "insert the result, then let the app have this key".
   Today a key is either consumed, or its output is ignored (line 720).

With English mode on, plain English typing depends on the converter process. If a
call to it fails, the key still goes to the app (existing behaviour).

**As built** (`src/session/session_english.cc`, `src/mac/mozc_imk_input_controller.mm`):

- `Session::english_` exists only while English mode is on; the hooks run before any
  Japanese key handling. Entering from Japanese mode commits the composition the same
  way as turning the IME off. Late live-conversion timers are answered with `consumed=false`.
- The setting is checked on both sides. If the client still asks for English mode, the
  session answers `DIRECT` and gives the key back.
- Settings: `english_suggestions` (5150, on) and `english_direct_input_apps` (5151, bundle
  ids one per line). A change applies at the next activation or input source change.
  The settings dialog has an English tab for all three: [English settings](../english_settings.md).
- For the cursor check the controller reads the one character before the cursor and
  sends only yes or no (`Context.cursor_behind_letter`). Japanese characters do not count
  as letters, because Japanese has no spaces. No other app text is read in English mode.
- With Secure Event Input the controller inserts the open word itself, clears the session
  and sends no key.
- Caps Lock letters come from the event, because the key map drops Caps Lock.
- The conversion status badge is hidden in English mode: there is no reading to report.
- The client's crash dump (`query_of_death.log`) is skipped while its replay history
  contains English keys.

### Turning suggestions on and off with 英数 (as built, 2026-12-04)

Owner's decision: pressing 英数 twice turns `english_suggestions` on or off. In
`handleEvent:` of `mozc_imk_input_controller.mm`, with the pure part in
`mac/english_toggle.{h,cc}` and the message window in
`mac/english_toggle_indicator.{h,mm}`:

- A plain 英数 press (no Shift, Control, Option or Command, not a key repeat,
  no Secure Event Input) that leaves "A" selected (`DIRECT` or `ENGLISH`) arms
  `EnglishToggleDoublePress` with the event's timestamp. The next plain 英数
  press within `kEnglishToggleDoublePressSeconds` (0.4 s, measured between the
  two key-down events) toggles. Every other key-down, every modifier change
  (`NSEventTypeFlagsChanged`), a key repeat, activation and deactivation cancel
  it. The toggle press does not arm again, so a third quick press is a new first
  press. 0.4 s: a relaxed double press is about 150-300 ms apart, and a window a
  little shorter than Mozc's 0.5 s double taps makes two separate presses
  ("A", then once more to be sure) less likely to change a setting that is kept.
- The first press is unchanged: it selects "A" and commits an English word. A
  first press inside a Japanese composition switches the letters to half-width
  (`HALF_ASCII`) and does not arm, so the second press still sends
  `COMMIT_RAW_TEXT`, as before. A press that sent `COMMIT_RAW_TEXT` does not
  arm either, so a third quick press there starts over instead of toggling.
  An event without a timestamp (0) is timed by the clock instead.
- The toggle reads the config (`GET_CONFIG`) and sends only
  `english_suggestions` (flipped) with `COMPARE_AND_UPDATE_STORED_CONFIG`
  (`Client::CompareAndUpdateStoredConfig`). The converter checks, under the
  same lock as `COMPARE_AND_SET_CONFIG`, that the config in use is still the
  one read (`ConfigHandler::CompareAndUpdateStoredFields`), reads the stored
  `config1.db` as it is (not normalized), checks that it still gives the config
  in use, sets that one field, writes the file back and reloads it. Nothing
  else in the file changes: fields never set stay absent (so product defaults,
  the keymap and the recommended `english_input_exceptions` are not written
  out), and the stored metadata is kept. Only singular fields can be sent this
  way. With no `config1.db` yet, the file gets just that field; a
  `config1.db` that is there but cannot be opened or parsed is never written
  over (the converter then runs on defaults, and the file still holds the
  person's settings), so the toggle fails. After a conflict the controller reads once more and retries. Sessions
  get the new value at once (`UpdateSessions`). On failure nothing changes and
  no message appears. (A first version stored the converter's whole
  normalized config with `COMPARE_AND_SET_CONFIG`, which turned a three-field
  `config1.db` into about 2,050 lines.)
- Then the controller applies the stored config and switches to
  `directOrEnglishMode`: off sends `OFF`, which commits nothing new (the first
  press already did), drops a next-word list, its poll and the pending request
  (`OffAndSettingOffCancelThePendingRequest`); on starts English mode, so the
  next word gets its list. The input source stays "A". In an app on the
  direct-input list the setting changes but "A" stays direct input there.
- The message ("Suggestions on/off", or 英語の候補: オン/オフ when the first
  preferred macOS language is Japanese) is a borderless, non-activating
  `NSPanel` at the candidate window's level, ignoring the mouse, under the
  cursor line (`attributesForCharacterIndex:0`), above it at the bottom of the
  screen, at the mouse if the app reports no cursor. The screen is the one
  holding most of the cursor rectangle, else the one with the mouse, else the
  main screen; it is not checked on more than one display. It uses the focused-row
  colours (secondaryContainer), the corner radius (at most a pill) and the
  opacity of `BuildCandidateWindowLook`, and hides after
  `kEnglishToggleMessageSeconds` (1 s). There is no mode indicator on macOS to
  reuse, and the conversion status badge belongs to a composition, so the
  message is drawn by the input method process itself; the renderer is unchanged.
- Other apps see the new value when they are activated (off) or when "A" is
  next selected (on), as with the settings dialog.
- Tests: `mozc_imk_input_controller_test.mm` (`EnglishToggle*`: double press,
  time window, key repeat, a key or modifier in between, the field sent,
  list and poll clearing, password and Secure Event Input, store failure and
  conflict, a triple press after a raw commit, timestamp 0;
  `EnglishToggleStoredFileTest` runs the real config code over a sparse raw
  `config1.db` and compares the file field by field), `english_toggle_test.cc`,
  `ConfigHandlerTest.CompareAndUpdateStoredFields*`, and
  `SessionHandlerTest.EnglishSuggestionsToggleStoresOnlyItsField` (from a
  sparse raw file: the file afterwards differs only in `english_suggestions`,
  read again as after a restart, the session follows). `//mac:english_toggle_hand_check`
  shows the real window for a check by hand with a temporary HOME.

Pressing かな twice turns live conversion (`use_live_conversion`) on or off with
the same code: a second `EnglishToggleDoublePress`, armed by a plain かな press
that leaves Japanese mode selected, the same message window and the same
one-field write. With text selected (nothing typed) the old double tap still
reconverts; the old Undo fallback is gone. See
[the configurations guide](../configurations.md#live-conversion-press-かな-twice-macos).

## Keys

| Key | While typing a word | List entered (Tab or ↓) | Next-word list (AI) |
| --- | --- | --- | --- |
| Letter, apostrophe, hyphen inside a word | Add to preedit | Add to preedit, leave the list | Start a word |
| Digit | Add to preedit | Choose that row (decision 2) | Typed text; chooses a row once the list is entered |
| Tab | Enter the list at its top row, the typed word | Next row | Enter the list at its top row |
| ↓ / ↑ | ↓ enters the list at its top row, the typed word | Move one row | ↓ enters the list at its top row; ↑ goes to the app |
| Space | Commit typed word plus a space | Same (decision 4) | Close, pass Space |
| Enter | Commit typed word, pass Enter (decision 3) | Commit the row, no newline | Goes to the app until the list is entered |
| Punctuation | Commit typed word plus the mark | Same | Close, pass the key |
| Backspace | Delete one letter | Same, leave the list | Close, pass the key |
| Esc | Close the window, keep the preedit; a second Esc commits and passes | Leave the list | Close and pass; once the list is entered, close only |
| ←, →, shortcuts, 英数/かな, focus change | Commit typed word first, then act (英数 twice: also turn suggestions off, see above) | Same | Close |

- **Nothing typed and no list open**: only a letter starts a preedit. Every other key
  goes to the app, as today.
- **Commit, then pass the key** (item 4 above) is needed only for Enter, Esc, arrows and
  shortcuts. Space and punctuation go in with the word, so normal typing does not rely on it.
- **Preedit**: one underlined segment, always the typed letters, cursor at the end.
  macOS can commit the marked text by itself on a click elsewhere
  (`commitComposition:`), so the preedit must never hold a word you did not type.
- **Capitals**: "Th" offers "The", "TH" offers "THE". Personal words keep their own
  spelling ("iPhone").
- **No rows** when the word contains a digit or directly follows `.`, `@`, `/`, `_` or
  `\` (addresses, paths, code). No preedit when the cursor is directly behind a letter (editing inside a word), if
  the app reports the text before the cursor.

**As built** (`src/english/english_handler.cc`), where the table was silent:

- With no suggestions there is no window, and Tab and ↓ commit the word and go to the app.
- Tab and ↓ both highlight the top row of the window first (the typed word, number 1),
  so Tab then Enter commits the word as typed and the first completion is one more Tab
  or ↓ away. Changed 2026-12-04: both used to start at number 2, so the first press
  seemed to skip a row (owner's decision).
- With nothing highlighted, Shift+Tab and ↑ do not enter the list: they commit the typed
  word and go to the app, like the other shortcuts and arrows.
- In the list, a digit without a row is ignored. Tab, ↓ and ↑ go round at the ends;
  Shift+Tab goes back.
- After Esc closed the window, the next letter opens it again.
- Digits typed just before a word ("3rd") also mean no rows. Whether a word follows
  `.`, `@`, `/`, `_`, `\` or a digit is known only from the keys typed, never from app text.
- `\` commits the word and goes to the app, which knows whether it is a yen sign.

## Candidates and the AI label

- `EnglishHandler` fills the same `commands::CandidateWindow` as Japanese mode.
  Up to 9 rows, one page: the typed word, up to 5 completions, up to 3 fixes.
  Unused places go to the other kind. [Smart rows](#smart-rows) come right after the
  typed word and take places from the end.
- List not entered: category `SUGGESTION`, no `focused_index`, no numbers. List
  entered: `PREDICTION`, `focused_index`, numbers in `annotation.shortcut`. The
  footer then shows "Tab Select, Enter Commit" in the English macOS UI and "Tab 選択,
  Enter 確定" in the Japanese one: the footer words follow the macOS language (see
  [the appearance notes](../oshiruko_appearance.md)).
- **English**: the next-word AI sets `ai_chosen` on its rows. Completions and fixes come
  from a word list and never get it.
- **Japanese (Zenz)**, built 2026-12-04, fixed after review the same day. A Zenz
  pick is drawn as preedit text (`Session::OutputZenzLiveCorrection`); it is not a
  row. Where the pick is adopted (the feedback fast path and the model's answer),
  `RememberZenzPickForLabel` keeps its reading and text and lays it **once** over the
  Mozc baseline segments Zenz was given (`ZenzAdoptionInput::baseline_segments`,
  `PendingZenzLiveCorrection::baseline_segments`) with
  `ProjectZenzValueToMozcSegments`, storing the parts as byte ranges of the reading
  (`ZenzAiLabelPick`, `session/zenz_ai_label.h`). As the last step of `SendKey` and
  `SendCommand`, after the candidate window is filled, `MarkZenzPickInCandidateWindow`
  sets `ai_chosen` on the rows with the same text for the same reading, also after
  Space went back to the normal conversion:
  - Same reading: the keys of the preedit segments sent with the window must make up
    the pick's reading (full-width punctuation in the preedit is matched as in
    `ReconcileZenzBaselineKeysForRequest`). The preedit's values are never used: they
    show whichever row is highlighted, and projecting against them labelled wrong
    rows (亜 for あ after a resize, 東 for とうきょう) and made labels flicker.
  - Suggestion and prediction rows stand for the whole reading and are compared with
    the whole pick (a pending roman tail split off as a second highlighted segment
    does not matter here). Conversion rows stand for the one focused segment: they are
    compared with the stored parts that exactly cover that segment's reading. When a
    part crosses the segment's edge (a resized segment), has unknown inner boundaries
    (Zenz changed neighbouring segments that have no anchor), or the projection
    failed, nothing is marked. Other windows (transliteration, usage) are never marked.
  - Text that Mozc does not offer has no row, so no label. Only `ai_chosen` changes:
    no row is added, removed or moved, and the conversion and the committed text are
    the same with and without the label (session tests compare them byte for byte).
  - The pick is the owner's typing: in memory only and never logged. It is forgotten
    on commit, on Revert, ResetContext and a field-type switch, when the composition
    is gone (this covers a focus change, which commits), as soon as
    `GetQueryForConversion()` differs from its reading (Backspace, a new key,
    `UpdateComposition`; Space, moving through rows, segment focus and size,
    prediction, transliteration and ConvertCancel keep the reading), at the start of
    every forced Zenz run (so a run that agrees with Mozc or fails leaves no old label),
    when the owner blocks the pick, in English mode, in incognito (config or request;
    it is then not kept at all) and when the config turns Zenz live correction off.
  - The Appearance switch `oshiruko_show_ai_label` hides the label in the renderer for
    Japanese rows exactly as for English ones (`ShowsAiLabel` in `CandidateView.mm`).

## Data structures, loading and memory

| Data | Structure | Measured or expected |
| --- | --- | --- |
| Words | Sorted array of word + frequency | 82,834 entries, 6.6 MB with `std::string` |
| Completion | Binary search for the prefix, scan the range, keep the best 8 | No extra memory |
| Spelling | SymSpell deletes, prefix length 7, distance 2, as one sorted array of (32-bit hash, word number) plus a bucket index | 2,030,430 pairs, 19.5 MB |
| Personal words | Same code, small second instance | Under 1 MB |
| Learned words (decision 6) | Encrypted file like Mozc's history (see "As built" below) | Under 1 MB |

About 26 MB of data in total. In the trial the process grew by 45–47 MB right after the
build, probably temporary memory not yet returned; the first version measures the settled number.
Spelling results are sorted by distance, then frequency.

**As built** (`src/english/word_index.cc`): the words are one string with offsets, and a
delete entry is 4 bytes (word number and 15 bits of the hash) in 2^20 buckets. All
tables together take 14.0 MB instead of 26 MB. Details the table left open:

- Fixes allow 1 edit for words of 2 and 3 letters and 2 edits from 4 letters on.
  One letter gets none. A known word with 's counts as known.
- A contraction is offered first when only its apostrophe is missing ("dont", "its").
- At most 3 of the 5 completion places go to own words, so common words stay visible.

- **Word list**: a prepare script downloads the pinned file (commit and SHA-256 in
  `docs/dictionaries.md` on the dictionary branch) into a git-ignored folder. Bazel
  copies it to the app's `Resources`. Without the file the build still works and
  English mode shows no rows. The loader must strip the UTF-8 BOM, or "the" is lost.
  The file has a few faults ("you'v"; "don't" has a flat count of 300,000), so
  contractions need a small ranking fix. The notices for the list (SymSpell MIT,
  Google Books Ngram CC BY 3.0, SCOWL `Copyright`) are in the package's
  `licenses/english-word-list.txt` and checked by the package verify step; see
  `docs/dictionaries.md`.
- **Personal words**: the app cannot depend on a development folder. It reads
  `english-personal.txt` in the profile folder (`~/Library/Application Support/Mozc/`),
  again when the file's date changes, checked when English mode starts.
- **When**: on first entry to English mode, on a background thread (0.3–0.6 s in the
  trial below). Until it is ready you can type; only the rows are missing. If
  English mode is never used, nothing is loaded.

## Threads and cancelling AI calls

- **Completion and spelling**: lookups run in the key handler; they take microseconds. The converter
  handles one request at a time. The loader builds the engine alone and publishes
  a finished, read-only pointer. No locks on the key path.
- **Next-word AI** copies the Zenz pattern (`ZenzLiveCorrector`), with one background thread for the
  whole process instead of one per session:
  1. After Space or punctuation the handler puts a request in a one-slot queue and
     returns at once. A newer request replaces the waiting one and cancels the running one.
  2. `Output.callback` makes the Mac side ask again every 24 ms, as Zenz does, for at most 1 s.
  3. Each request carries a session id and a number. Every key, commit, mode change,
     reset or focus change raises the number. A result with an old number is dropped,
     and a late question gets `consumed=false`, which the Mac side ignores.
- **Model process**: one scorer loads one model, and the file name is compiled in
  (`zenz_scorer/main_posix.cc:30`). It starts a second scorer and llama-server with their
  own socket, only when English AI is on. Today's scorer returns one text with
  temperature 0; three words need token probabilities, so a new request kind.
- **Next-word risk**: next-word rows have no preedit to hang on. Some apps may report a
  wrong position, and a mouse click sends us nothing, so the window also closes
  after 5 s. Not yet tested in real apps; that comes before the AI step is called done.

## Next-word suggestions (as built)

**What you see.** After a word and a space, or after a mark (`, . ! ? ; :`) typed
straight after a word, up to 3 next words appear in the candidate window with the AI
label (`ai_chosen`). The list is not entered: no numbers, footer "Tabキーで選択".

- Tab or ↓ enters the list; then Enter, a number or a click commits the word. Tab,
  Shift+Tab, ↓ and ↑ move round; Esc leaves the list.
- Before the list is entered, every other key closes it and does exactly what it does
  without a list: a letter starts a word, Space, Enter and Esc go to the app. A shown
  list never makes one of these keys commit a suggestion.
- The word goes in as it is, with no space after it. After a mark the space comes with
  the word (", how").
- An unused list closes after 5 s; an entered list stays until you act.
- Switching to Japanese or direct input, leaving the app, a click elsewhere
  (`commitComposition:`) and Secure Event Input close the list and stop its poll at
  once, and tell the converter to drop it (`REVERT`); coming back never shows an
  old list.
- No request after two spaces, a space alone, a mark after a non-letter, a word with a
  digit, or a word that joins a digit or `.`, `@`, `/`, `_`, `\`.

**Flow.**

1. The Mac controller sends Space or the mark as a test key first. Only when the session
   answers with a context length (128) does it read the text before the word, or before
   the cursor, in the same way as Zenz (`zenz_preceding_text`), and send the key with it.
   No other key reads app text.
2. The session checks the text with the Zenz context filter
   (`ZenzTextPrivacyAnalyzer`, `kContext`), once on the app text and once on the app
   text with the typed word, so a word that is sensitive alone ("password") or only
   together with the text before it ("example." + "com") is caught too: a URL, email
   address, path, token, secret or long number means no request. `english/next_word.cc` keeps the last 128 characters,
   turns control characters into spaces, breaks up `<|`, and adds the typed word and
   space.
3. `EnglishNextWordService` (one worker thread for the process, `ZenzLiveCorrector`)
   takes the request and returns at once. A newer request replaces the waiting one and
   cancels the running one. Every key, command, focus change and mode change drops the
   pending request; a result for an old generation is never handed out.
4. The Mac side asks again every 24 ms (`APPLY_ENGLISH_NEXT_WORD`, 5150) for at most
   1 s. An answer that comes later is dropped.
5. `mozc_zenz_scorer --english-next-word` serves `next_word.sock` next to the Zenz
   socket. It runs its own `llama-server` with `smollm2-135m-Q8_0.gguf` and asks for one
   token with the 20 most likely tokens. It starts on the first request and only when
   the model file is in the app; without it there are no suggestions and nothing else
   changes.
6. A token is shown only if it is a whole word from the English word list. After a
   space it must start with its own space. Duplicates are removed, case-insensitively.

**Limit.** One token is asked for, so only words that are a single token can be
suggested. In the test set 205 of 207 expected words are single tokens; "can't" and
"o'clock" are not.

**Privacy.** Nothing is read or sent to the model when English suggestions are off, in
apps on the direct-input list, in password fields, during Secure Event Input, in
incognito or private input. The text stays in memory: the request and the model's
answer are dropped when done, never saved or logged, and English input is never written
to crash dumps (`Client::DumpHistorySnapshot`). The client's replay history keeps the
key but not the app text sent with it. A field that became a password field by
`SWITCH_INPUT_FIELD_TYPE` counts as one, and shortcuts (Ctrl+Space, Cmd+,) never ask.
Only the installed converter connects to the English scorer or starts it; tests and
other builds get a client that is never available. The model runs on the Mac on
`127.0.0.1` with a random key.

**Model choice.** SmolLM2-135M and -360M from pinned revisions, converted and
quantized with the bundled llama.cpp v0.7.0, on 207 made-up lines
(`src/data/english/next_word_test.tsv`, scored by `tools/english/eval_next_word.py`):

| Model | File | Top-1 | Top-3 | Median request | p95 |
| --- | --- | --- | --- | --- | --- |
| **135M Q8_0 (chosen)** | 145 MB | 48.8 % | 65.7 % | 6.5 ms | 7.3 ms |
| 135M Q4_K_M | 105 MB | 46.9 % | 61.8 % | | |
| 360M Q8_0 | 386 MB | 53.1 % | 66.7 % | 6.2 ms | 11.0 ms |
| 360M Q4_K_M | 271 MB | 51.2 % | 68.1 % | 5.6 ms | 6.4 ms |

Apple M5, idle, 4 threads; the Q4_K_M 135M row is accuracy only. The 360M models are
1 to 5 lines better on top-3 out of 207, at 2 to 2.7 times the size, so 135M Q8_0 was
chosen. Starting the prompt with `<|endoftext|>` raised 135M top-3 from 60.4 % to
65.7 %. The package grows by 144.8 MB.

**Model build.** `tools/english/prepare_next_word_model.sh` downloads the pinned
revision without an account, checks every file by SHA-256, converts and quantizes it
offline and checks the result
(`698cd0168a9b28c2b899215a9184d1d4d993e90a4157ae488ac3cc514d3df5f9`). The package build
checks the hash again, and the model is never committed
([runtime README](../../src/mac/installer/zenz_runtime/README.md#english-next-word-model)).

## Smart rows

Built on 2026-12-04 (owner: "Yes add it and find other things other than date"). Like
Japanese mode's date, time, calculator and symbol conversions, but for English.

**Triggers.** The whole typed word, in any case ("Date", "TODAY"); "dated", "update"
and "arrows" have none. Dates and times come from the Mac's clock and time zone when
the list is built (`Clock::GetAbslTime`, `Clock::GetTimeZone`).

| Typed | Rows, in this order |
| --- | --- |
| date, today | December 4, 2026 · 4 December 2026 · 2026-12-04 · 12/4/2026 · 2026/12/04 |
| tomorrow, yesterday | The same five forms for that day |
| time, now | 4:45 PM · 16:45 |
| day, weekday | Friday |
| month | December |
| year | 2026 |
| arrow | → ← ↑ ↓ |
| degree, copyright, trademark or tm, registered | ° © ™ ® |
| euro, yen, pound | € ¥ £ |
| plusminus, times, divide, check | ± × ÷ ✓ |
| dash | — – |
| ellipsis, section, bullet | … § • |

The US short form has no leading zeros (1/5/2027); the two year-first forms have them
(2027-01-05, 2027/01/05). The 24-hour time has a leading zero (09:07), the 12-hour
time none (9:07 AM; 12:05 AM after midnight). Month and day names are written by our
code, not by the process locale.

**Where they go.** `english/smart_suggestions.cc` makes the rows (no session or
protobuf types); `EnglishHandler::UpdateRows` puts them right after the typed word,
before the completions and fixes of the same word, which fill the places left (9 rows
in all, so "date" keeps 3 completions). A completion with the same text as a smart row
is left out. Smart rows are `Suggestion::kSmart`. Everything else is as for completions:
the list is not entered at first (no highlight, no numbers, no AI label), Space commits
exactly what was typed, Tab or ↓ enters the list at the typed word and the next press
reaches the first smart row, Enter, a
number or a click commits a row, Esc leaves the list and then closes it. They need no
word list, so they also appear while it loads. Words joined to an address, a path or
code, or with a digit, get none, like completions.

**Calculator.** In English mode a digit never starts a preedit (only letters do), so an
expression is never a typed word: "12*3=" has gone to the app key by key. The handler
therefore remembers the expression characters that went to the app since the last other
key (digits, `. + - * / % ^ ( )`, the space and the numpad keys; Backspace takes one
back; any other key, a word or a commit starts again; at most 64). When "=" follows a
complete expression with an operator between two operands, "=" still goes to the app,
and a list without a typed word opens with the result, as the Japanese calculator
(`rewriter/calculator`) writes it ("36", "1.25"). Both modes print an exact integer in
full below 2^53 ("123456789*10=" gives 1234567890, "10^15+1=" gives 1000000000000001)
and other results with up to 15 significant digits, without the floating-point noise
the steps add ("0.1+0.2=" gives 0.3, "7472.4-7465.6=" gives 6.8) and never with fewer
than 8; only results of 10^15 or more, or under 10^-6, use an exponent ("2^64=" gives
1.84467440737096e+19). When the error estimate itself overflows
("exp(10^20-10^20+709)="), the result gets 8 digits. Before, every result was rounded
to 8 digits (`%.8g`). It is the next-word list without the AI label (`NextWord::ai`
false, generation `EnglishHandler::kCalculationGeneration` = 0, which the next-word
service never hands out): Tab or ↓ enters it, Enter, a number or a
click inserts the result after the "=", every other key closes it and works as without
it, and an unused list closes after 5 s. The Mac side treats it like a next-word list:
a click elsewhere, leaving the app, a mode change and Secure Event Input close it.
The expression is built from keys only, so it goes stale when the caret moves without a
key. The Mac side therefore sends `RESET_CONTEXT`, which forgets it (and the other key
history, such as the key before a word), when the caret may have moved: a mouse click in
the app (the input method now receives mouse-down events and always passes them on),
`commitComposition` with nothing typed (a click or a focus change), and switching
fields or apps (`activateServer`, `deactivateServer`). It is sent once, only after
English keys went to the converter, so most clicks send nothing. A mouse move without a
click does not move the caret. Still not seen: a caret that the app itself moves
(for example a spreadsheet moving to the next cell on its own), and Backspace over the
"=" (the expression is gone, so "2+3=", Backspace, "*4=" gives nothing).
"12=", "12*", "(2+3", "-3", "1/0" and anything with letters give no list.

Making digits start a preedit would have put the expression in the typed word's list,
but every number typed in English mode would then be underlined and wait for Space;
this way plain typing does not change at all.

**Privacy.** Smart rows follow the English suggestions switch, password fields (also a
field that became one by `SWITCH_INPUT_FIELD_TYPE`), Secure Event Input and the
direct-input app list exactly like completions, and like completions they appear in
incognito and private input. They read no app text. A chosen smart row or result is
never learned (`TakeCommittedWord` is empty), and nothing is logged; the remembered
expression is typed text in memory only and is dropped with the word state. There is no
separate setting.

**Speed.** Only a typed word of at most 10 letters is lowered and compared with the
trigger list; the clock is read only for a trigger. The calculator runs only for "=".
Measured with `SessionEnglishBenchmark.SmartRowsAndCalculation` and the other English
benchmarks, before and after: see the table under [Tests and the 10 ms rule](#tests-and-the-10-ms-rule).

## Passwords, incognito, recording

- **Password field or Secure Event Input**: the controller commits any preedit and
  passes every key to the app. It does not send the key to the converter. The
  session also refuses to start a word if the field type is `PASSWORD`.
- **Incognito or private input**: completion and spelling work. No learning, no
  logging, no reading of learned words, no AI request.
- **History level** "read only": learned words are used, not changed. "No history":
  neither. "Clear user history" also deletes learned words.
- **Debug logs** never contain typed text, only lengths, at any `--v` level. The
  command logs of the converter process, the client and the candidate window, and
  the session's error lines, show command types and which parts are present, never
  keys, text, preedit, candidates or results (`src/session/command_log.h`). The
  converter, prediction and rewriter lines print sizes and ids. This holds for both
  modes; see [the typing log guide](../typing_logger.md#logs) for the checks.

**As built** (`src/english/learned_words.cc`, setting `english_learn_words`, 5152, off):

- Storage is an encrypted file, `.english_words.db` in the profile, written the same way as
  the Japanese history. `LruStorage` keeps only hashes of its keys and the time of each use,
  so it could neither complete a word nor avoid storing times.
- The file has one line per word: the word and its count. At most 5,000 words; when it is
  full all counts are halved, and words that reach 0 go.
- Learned is what was committed, typed or chosen, if it has 2 letters or more and no digit.
  Parts of addresses, paths and code (next to `@`, `/`, `_`, `\`, or after `.` or a digit)
  are not learned. A listed word is counted in the spelling of its list.
- A word outside the lists is counted in memory and written from the third use on. The
  count starts again when the converter restarts.
- If Secure Event Input starts inside a word, that word is not learned.
- Turning the setting off stops reading and counting but keeps the file; "Clear user
  history" deletes it.

### Recording, if it is wanted later

English mode bypasses the converter, so `TypingLogRewriter` never sees it, and
English mode writes no log. If logging is wanted, as its own task:

- Own switch `typing_log/ENABLED_ENGLISH` and own files `english-YYYY-MM.jsonl`, so
  `log_to_pairs.py` (which reads `typing-*.jsonl`) never mixes them.
- One line per sentence: time, id, the text before it from the log's own entries
  only, typed text, final text, and for each word how it was chosen (typed,
  completion, fix, AI).
- All rules of `docs/typing_logger.md` (typing logger branch) stay: folder and file modes,
  no links, `@`, long numbers, incognito, history level, password fields, revert
  lines, clearing. The file and filter code is shared, not copied.
- The ASCII-only rule is replaced by a stricter one: keep a sentence only if **every**
  word is in the dictionary or personal list and it has no digits, URLs or paths.
  This can still keep a password made of plain words typed in a normal field.

## Keeping Japanese mode safe, and merge cost

Japanese mode changes only if a hook has a bug. With the setting off, the controller
never selects `ENGLISH` and the handler is never created. Since the stale-expression fix
(2026-12-04) the controller also receives mouse-down events in every mode; it always
passes them on, and outside English mode, or with a word typed, it does nothing with
them.

| Upstream file | Change as built (lines added/removed) | Upstream commits since 2026-09-01 |
| --- | --- | --- |
| `session/session.cc`, `session.h` | +11/-1 and +14: early returns into English mode, `OutputMode`, the handler member | 74 (`session.cc`) |
| `session/session_handler.cc` | +5: learned words are saved, and cleared with the user history | not counted |
| `mac/mozc_imk_input_controller.mm`, `.h` | +196/-20 and +10 | 7 (`.mm`) |
| `client/client.cc` | +12/-1: no crash dump with English keys, no typed text in its log | not counted |
| `renderer/conversion_status_indicator.h` | +4: no status badge in English mode | not counted |
| `protocol/commands.proto`, `config.proto` | +16, +27; numbers 5150–5152 (the Appearance work has 5100–5149) | not counted |
| `rewriter/calculator/BUILD.bazel` | +4/-1: English mode may use the calculator (smart rows) | not counted |
| BUILD files | new targets in `session`, deps in `client` and `mac`, visibility in `ipc/BUILD.bazel` and `storage/BUILD.bazel` | not counted |

Everything else is new files in `src/english/`. `session.cc` (11,919 lines) is the
busiest file, so its hooks are single calls. The commit count is for upstream at ba3987620.

The Japanese AI label adds +77 lines to `session.cc` (single-line hooks plus the four
small methods that remember, forget and apply the pick) and +23 to `session.h`; the
matching itself is in the new `session/zenz_ai_label.cc`.

## SymSpell: port or own code

Checked on 2026-12-03 in full clones. Lines exclude tests, samples and bundled libraries.

| Project | Licence | Last commit on default branch | Size and activity | Verdict |
| --- | --- | --- | --- | --- |
| [trvon/yams-symspell](https://github.com/trvon/yams-symspell) | MIT | 2026-07-20 | about 600 lines, header only (SQLite part optional); 13 commits, 1 star | Usable, but young and memory-heavy: 106–109 MB |
| [viig99/SymSpellCppPy](https://github.com/viig99/SymSpellCppPy) | Apache 2.0 | 2026-11-26 | about 2,750 lines plus cereal and utf8proc; 135 commits, 42 stars | Best maintained, but a Python module; brings two libraries we do not need |
| [AtheS21/SymspellCPP](https://github.com/AtheS21/SymspellCPP) | **None stated** | 2022-11-15 | about 2,360 lines; 17 commits, 32 stars | Cannot be used without a licence |
| [erhanbaris/SymSpellPlusPlus](https://github.com/erhanbaris/SymSpellPlusPlus) | LGPL 3.0 | 2018-11-12 | about 1,860 lines; 32 commits, 30 stars | Unmaintained, awkward licence |
| [sumanpokhrel-11/symspell-c99](https://github.com/sumanpokhrel-11/symspell-c99) (C, not C++) | MIT | 2026-07-24 | about 2,270 lines with its copy of xxh3; 12 commits, 30 stars | Young, C style, own hash and file code |
| **Own code** | Ours; credit SymSpell (MIT) for the algorithm | n/a | about 300 lines plus tests | **Recommended** |

Why our own: the algorithm is small, our list is fixed and read-only, and one sorted
array needs about a quarter of the memory. We add no dependency and nothing to update.
Cost: we own the bugs, so its tests compare every result with a plain full scan.

### Trial numbers (throwaway code, not in the repository)

Apple M5, `-O2`, real word list, 5,000 made-up typos (1–2 random edits of the
20,000 most frequent words, 4+ letters). **Other builds were running (load 7–9), so
these are only a guide, not the acceptance numbers.** Ranges cover the repeated runs.

| | Build | Typical lookup | 99 % under | Slowest |
| --- | --- | --- | --- | --- |
| Completion, every prefix of common words | none | 1–2 µs | 37–65 µs | 0.31 ms |
| Own SymSpell table | 0.27–0.56 s | 12–24 µs | 63–141 µs | 0.87 ms |
| yams-symspell | 0.31–0.99 s | 20–51 µs | 118–523 µs | 1.7 ms |
| Plain scan of all words, no index | none | 2.3–2.9 ms | 4.5–7.1 ms | 36 ms |

The right word was in the top 3 for 84.7 % of the typos with our table and 70.1 % with
yams-symspell (both returning all matches). The reason was not investigated, so
treat it as a hint. The plain scan is too close to 10 ms, so the index is worth its 19.5 MB.

## Tests and the 10 ms rule

- **Engine**: BOM, empty or missing file, prefixes, capitals, contractions, and
  SymSpell against a full scan on fixed typos.
- **Handler**: every cell of the key table; the typed word is always row 1; no key
  sequence commits a word that was neither typed nor chosen.
- **Session and input flow**: switching あ/A with text open, 英数 inside a Japanese
  composition, converter restart, password, incognito, history levels. The existing
  Japanese flow and scenario tests must pass **unchanged**.
- **Controller** (`mozc_imk_input_controller_test.mm`): suggestions off means no key is
  sent; app list; live conversion on still shows the list; commit-and-pass key.
- **Next-word AI**: a fake model that answers late, never, or after a key; the result is
  dropped and the key returns without waiting. As built in
  `session_english_next_word_test.cc`: every key in the table, stale and replaced
  answers, the 1 s limit, the 5 s close, and that nothing reaches the model for a
  password field, private input, incognito, a sensitive context, the setting off or a
  letter key. The app list and Secure Event Input are covered in
  `mozc_imk_input_controller_test.mm`, where no key reaches the converter.
- **Speed**: a benchmark next to `session_handler_benchmark_test.cc`, `-c opt`, on an idle
  Mac. It times a whole `SendKey` in English mode (lookup plus filling the `Output`)
  for every prefix of the 20,000 most frequent words and for fixed typos. Report
  typical, 99 % and slowest. **Pass: 99 % under 10 ms**, and any slower key is explained.
  It also reports load time and memory. It stays outside the pass/fail regression run,
  because a busy Mac would make it fail at random. Process-to-process time is reported separately.

  Measured on 2026-12-04 (Apple M5, `-c opt`, real list, no other build running, load
  about 3.4, 3 runs, worst of each; built after `bazelisk clean`):

  | | Count | Typical | 99 % under | Slowest |
  | --- | --- | --- | --- | --- |
  | Whole `SendKey`: 20,000 words letter by letter, then 5,000 typos | 203,656 | 9 µs | 43 µs | 0.13 ms |
  | Lookup only, every prefix of the 20,000 words | 49,566 | 6 µs | 42 µs | 0.08 ms |
  | Lookup only, made-up typos | 5,000 | 9 µs | 44 µs | 0.08 ms |
  | Message round trip between two threads, without the work | 5,000 | 21 µs | 31 µs | 0.10 ms |
  | Whole `SendKey` while next-word requests are pending (model answers in 30 ms), 5,000 words | 37,984 | 26 µs | 209 µs | 4.6 ms |
  | Poll, Tab and Enter of a shown next-word list | 399 | 6 µs | 54 µs | 0.09 ms |

  The next-word rows were measured on the same day with one run, load about 3.7.

  Smart rows, 2026-12-04: the same benchmark three times with them and three times on the
  same tree without them, alternating, `-c opt`, real list and real clock. Other builds were
  running (load 4.7–7.5), so these compare the two trees and are not acceptance numbers.
  Median of the three runs (typical / 99 % under), slowest of all runs:

  | | Without | With |
  | --- | --- | --- |
  | Whole `SendKey`, the 203,656 keys above | 16 µs / 109 µs, 80 ms | 10 µs / 46 µs, 2.4 ms |
  | Trigger words and expressions (`SmartRowsAndCalculation`), 41,600 keys | 3 µs / 43 µs, 1.8 ms | 2 µs / 36 µs, 0.74 ms |
  | Last letter of a trigger word (builds the smart rows), 5,400 | 2 µs / 15 µs, 0.10 ms | 2 µs / 12 µs, 0.06 ms |
  | "=" after an expression, 600 | 0 / 1 µs, 1 µs | 1 µs / 3 µs, 8 µs |
  | Whole `SendKey` with next-word requests pending, 37,984 | 19 µs / 113 µs, 1.3 ms | 15 µs / 78 µs, 4.8 ms |

  The slowest single keys come and go with the load on both trees. Only "=" after a
  complete expression does more work than before: it runs the calculator, about 2 µs.

  Loading takes 0.13 s on the background thread; the tables use 14.0 MB. The right word is
  among the first 3 fixes for 86.4 % of the typos. The round trip is between threads, so
  the time between the real processes, and drawing, are not measured.
- **By hand** (not yet tested in real apps): Notes, Mail, Safari, Chrome, Slack or Discord, Word, VS Code,
  Terminal. Type, choose, Enter to send, click away, undo, password field.

## Build order after approval

1. `src/english/` engine, tests, benchmark, word list script.
2. Handler and its tests.
3. Session, protocol and controller hooks; settings `english_suggestions` and the app list.
4. Learned words (if decision 6 is yes), docs, both READMEs, changelog.

The next-word AI and the Japanese AI label were separate tasks; both are built.
