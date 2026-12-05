# English settings

The English tab (英語) of the settings dialog holds the three settings of
English mode. It sits right after the Appearance tab. The design of English mode
itself is in [the design note](design/english-mode.md).

## The controls

| Control | Setting | Default | When it applies |
| --- | --- | --- | --- |
| English suggestions | `english_suggestions` | on | Turning it off: when you return to the app. Turning it on: when you next switch to "A" or change input source. Pressing 英数 twice changes it in the app you are typing in at once (see below) |
| Keep direct input in these apps | `english_direct_input_apps` | Terminal, iTerm2, Ghostty, kitty, WezTerm, Alacritty, Warp, VS Code, Xcode | Adding the app you are typing in: when you return to it. Removing an app: when you next switch to "A" or change input source |
| Learn my words | `english_learn_words` | off | At once: the converter reads it on every key |

The line under each control says the same, so nobody has to look here.

The input method reads the first two settings when it is activated, that is when
you come back to an app after the settings dialog. If "A" is in English mode
and the settings no longer want it (suggestions off, or the app is now in the
list), it switches "A" to direct input right then. The other direction, from
direct input to English mode, happens only when you switch to "A" or change
input source, so turning suggestions on or removing an app waits for that.

- **English suggestions** is the switch for English mode, including the
  [smart rows](design/english-mode.md#smart-rows) (date, time, symbols and the
  calculator's result) and the next-word suggestions. Off gives plain typing in
  "A", exactly as before: no key reaches the converter and no text is read for
  the next-word model. The smart rows have no switch of their own.
- **Keep direct input in these apps** is a list of bundle IDs, one per row, shown
  as they are (for example `com.apple.Terminal`); there are no app icons or name
  lookups. In these apps "A" stays direct input even when English suggestions
  are on.
  - **Add** appends an empty row to type into. Double-click a row, or select it
    and press Return, to edit it. **Remove** deletes the selected rows. Escape
    in the editor of a new row drops that row.
  - An entry is trimmed. An empty or whitespace-only entry, and an entry that is
    already in the list, are refused: the row goes back to what it was (a new row
    goes away) and a short message appears under the list.
  - **Restore defaults** puts back the default list from the settings
    (`english_direct_input_apps` in `config.proto`). It only changes the list,
    not the two switches.
  - An empty list is allowed: then no app keeps direct input.
- **Learn my words** keeps single words and how often you use them, encrypted on
  this Mac. Nothing else is kept: a chosen date, time, symbol or calculator
  result is never learned. The "Clear personalization data" button on the
  Dictionary tab (学習履歴のクリア) deletes the learned words together with the
  Japanese learning. Incognito mode, the history level and password fields still
  apply, as described in the design note.

The list and the learning are greyed out while English suggestions is off. Their
values are kept and saved as they are.

The **Reset** button at the top of the tab puts all three controls back to what a
profile without these settings gives: on, the default list, off.

## Shortcut: press 英数 twice

Pressing the 英数 key twice within 0.4 seconds turns **English suggestions** on
or off, without opening the settings. It changes the same setting as the switch
on this tab, for every app, and it is kept after a restart.

- The first press does what 英数 always does: it selects "A" and commits a word
  you were typing. Only the second press turns the setting on or off.
- For a moment (about 1 second) "Suggestions on" or "Suggestions off" appears
  under the cursor, in Japanese "英語の候補: オン" or "英語の候補: オフ" when
  macOS is set to Japanese. It takes no focus and no clicks, and is drawn in the
  colours, corner radius and opacity of the candidate window.
- Off: "A" becomes direct input at once. A word, a candidate list or a pending
  next-word request is closed right away. On: the next word you type in "A"
  gets its list again, unless the app is on the list below.
- Not a double press: holding the key down (key repeat), a press with Shift,
  Control, Option or Command, any other key or modifier between the two presses,
  or leaving the app between them.
- Inside a Japanese composition the double press keeps its old meaning: the
  first press switches the letters to half-width, the second commits them as
  typed. The setting does not change.
- In password fields and while Secure Event Input is on, the shortcut does
  nothing.
- The tab shows the new value the next time the settings open. The shortcut
  writes only `english_suggestions`: every other field in the stored settings
  stays exactly as it was, and a field you never set stays absent, so a later
  change of its default still reaches you. It writes only if the settings did
  not change in the meantime (otherwise it reads them again once).
- In an app on the direct-input list below, the setting changes (and the
  message says so), but "A" stays direct input in that app.
- If the settings cannot be stored, nothing changes and no message appears.
  This includes a settings file that is there but cannot be read: the
  shortcut never writes over it.
- Pressing かな twice works the same way for live conversion (ライブ変換); see
  [the configurations guide](configurations.md#live-conversion-press-かな-twice-macos).

## What OK and Apply write

The tab follows the same rule as the Appearance page:

- OK or Apply without a change leaves the stored settings as they are. A field
  that was absent stays absent, so a later change of a default still reaches
  this profile.
- A control that was really changed writes only its own field. Changing a
  switch and changing it back is no change.
- The list is compared as a list of identifiers, not as text. A profile whose
  list has blank lines, spaces or a repeat shows it cleaned up but keeps its
  stored text until you change the list.
- The list is stored as one string, one identifier per line. An empty list is
  stored as an empty string, which is different from a missing field (the
  default list).

## Tests and snapshots

The tab is tested with the tests of the Appearance page, on Qt's offscreen
platform with a fake settings server and a temporary profile:

```sh
cd src
bazelisk test --config=oss_macos --macos_cpus=arm64 \
    //gui/config_dialog:config_dialog_appearance_test
```

They cover the stored settings of an empty and of older profiles (compared as
whole messages), one field per control, the list rules, Reset, the greyed-out
controls, both languages and the text at the dialog's minimum size.
`OSHIRUKO_SNAPSHOT_DIR` makes the bundle also write PNG snapshots of the tab in
Japanese and English, light and dark; see the comment in
`src/gui/config_dialog/BUILD.bazel` for how to run it.
