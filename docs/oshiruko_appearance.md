# Appearance of the candidate window (Material 3)

Oshiruko draws the candidate window, the usage panel and the status indicator
with a Material 3 scheme (default seed `#4CAF50`). This page says where the
colours and sizes live, which settings change them, how the settings page works
and what is not done yet. It covers macOS. The Windows renderer receives the same colours and sizes
through the shared style, but its drawing code was not changed.

## Where everything is

All colours and sizes are in one place:
[`src/renderer/renderer_material_theme.cc`](../src/renderer/renderer_material_theme.cc)
(and the structs in the header next to it).

| What | Where in that file |
| --- | --- |
| Colours of the five seeds, light and dark | `kSchemes`, one row per seed and appearance |
| Surface containers (window, usage panel) | `kLightSurfaces`, `kDarkSurfaces` |
| Sizes: 272 px window, 8 px padding, 44 px rows, 8 px inset, usage panel 248 px | `MaterialMetrics` |
| Font sizes: number 13, candidate 20, AI label 11, footer 12, usage 22/13/14/13 | `MaterialTypeScale` |
| Limits: window 480 px wide, a vertical column of text 360 px, usage panel 480 px high, 8 px between the window and the usage panel | `MaterialMetrics` |

A new seed colour is a new pair of rows in `kSchemes`, a new value in the
`MaterialSeed` enum and in `Config.OshirukoThemeSeed`. No drawing code changes.
A new size is a new number in `MaterialMetrics` or `MaterialTypeScale`.

The colours come from the Oshiruko UI spec (Material 3 Tonal Spot schemes). The
preedit tint is only defined there for green. The other four seeds use a blend
of `secondaryContainer` and `surface` until the designer supplies values (see
the comment in the code). Surface containers are the same for every seed because
the spec has one set.

How the pieces fit:

1. `renderer_style_config.cc` reads the settings on every renderer update, so a
   change applies without restarting the IME. It resolves light or dark (AUTO
   follows macOS), picks the seed, and builds a `RendererStyle`.
2. `ApplyMaterialTheme()` fills that style from the table.
3. `CandidateView.mm`, `InfolistView.mm` and `ConversionStatusWindow.mm` draw it.
4. The CUSTOM theme still uses the 13-colour palette. The extra colours (focused
   text, AI label, divider, accent, preedit tint) are derived from the palette
   by `ApplyMaterialExtrasFromCustomPalette()`.

`src/gui/config_dialog/config_dialog.cc` reads its built-in starting colours from
the same table, so the dialog and the renderer cannot differ.

## The settings page

The Appearance tab (外観) of the settings dialog starts with a section for the
candidate window, in the order of the table below, with a live preview on top:

* Theme: Auto (follows macOS), Light, Dark or Custom.
* Size (サイズ): Small, Medium or Large (小, 中, 大), for the conversion window,
  the suggestion window and the usage panel together. Medium is the default.
* Base colour: green, teal, blue, purple or orange, each with its seed colour
  as a swatch. It is greyed out for the Custom theme, which uses the custom
  colours instead.
* Corner radius (角丸), 4 to 28 px, and opacity (不透明度), 70 to 100 %: a slider
  and a number box each.
* Two switches: "用例を表示" (the usage panel) and "AI が選んだ候補にラベルを付ける"
  (the AI label and the AI note).

Below it, under the heading "Candidate and ruby window appearance"
(候補・ルビウィンドウの外観), are two tabs, one for the candidate window and one
for the ruby window: scale (拡大率, the older size percent that the window size
multiplies), font, font weight, shadow and the custom palette. The theme,
corner radius and opacity of the candidate window moved up into the new section
(the same controls, not a second set). The indicator and conversion-status
settings are unchanged. The "Reset" button above the tabs also returns this
section to the defaults (Auto, green, 16 px, 100 %, both switches on), together
with the tabs. The defaults are those of a profile without the fields: the
shadows are read from the `Config` field defaults (candidate: 8 px, 20 %, 90
degrees, distance 2; ruby: 5 px, 8 %, 45 degrees, distance 3), so Reset and a
fresh profile show the same look.

**One look for the window while typing and after Space.** The window shown while
you type (Japanese suggestions and predictions, and English mode) is drawn with
exactly the look of the conversion window: theme, base colour, corner radius,
opacity, font, size, shadow, row height, padding, width, AI label, usage panel
and footer. There is no suggestion tab any more. The older `suggest_window_*`
fields (theme 138, corner radius 143, opacity 149, size, font, weight, shadow
and palette) stay in the profile as they were: the renderer does not read them
and the settings page does not write or delete them, so going back to an older
version keeps them. Only "Reset to defaults" for the whole dialog, which starts
from the product defaults, drops them. On Linux the settings still show a
suggestion tab; it has no effect any more. On Windows the renderer draws the
one look, but the layout differences between the two windows there (footer,
number column, padding) were not changed or checked. The layout does not jump when Space or an arrow key turns
one window into the other:

* The number column (in vertical writing, the number above each candidate)
  keeps its space when the list has no shortcut numbers (a suggestion, or a
  conversion without numbers); it is left blank.
* The footer is drawn in both states with the same height. Its keys follow the
  state (Tab Select, Enter Commit while typing; Space Next, Enter Commit after
  Space) and the page count is left blank while typing. The words follow the
  macOS language, as the rest of the windows and the settings do, in every input
  mode (English mode too): English, or Japanese (選択, 確定, 次へ) when Japanese
  comes before English in the preferred languages.
* The vertical list uses the conversion padding in both states and keeps the
  space of the page count.

What still differs is what the window shows, not how: the rows, the focused
row, the key hints and the page count. With several segments, the conversion
window moves to the segment you are converting; for the first segment it stays
where the suggestion window was.

**The preview** is drawn by `OshirukoWindowPreview`
(`src/gui/config_dialog/oshiruko_window_preview.cc`) from
`renderer::BuildCandidateWindowLook()`. That is the function the renderer itself
uses to build the style of both windows from the settings, so the
preview takes the colours of the table above for the theme, seed and custom
palette, the size, the font family and weight of the candidate text, and clamps
the radius and opacity like the real window. (The focused row is at least
medium weight, as in the real window; an empty font name keeps the dialog's
font.) It reads the controls as they are now, not the saved settings, and it
draws again when the system switches between light and dark, so Auto follows
macOS while the dialog is open. It shows three rows, the focused row, an AI
label, the footer and (when switched on) the usage panel; the sample text is
fixed. The shadow settings are not previewed: the preview always draws one
fixed soft shadow, which only approximates the real window shadow.

**Settings apply without a restart.** OK and Apply save the settings; the
renderer reads them again on its next update (see "How the pieces fit"), and
AUTO follows macOS.

**Opening the dialog and pressing OK or Apply changes nothing you did not
touch.** This holds for every field the Appearance tab writes: the base colour
and the two switches, the three window themes, the sizes, font names, font
weights, corner radii, opacities and shadows of the candidate and ruby
windows, the ruby padding, gap and placement, the three custom palettes
and the whole conversion status indicator style. A field is written only when
its control shows something other than what the stored value shows. A field
that was absent stays absent (so a later change of a default still reaches
profiles that never set it, and an empty profile stays empty). A value outside
what its control can show is kept: a radius or opacity saved outside the new
limits (older versions allowed 0 to 24 px and 20 to 100 %), a shadow of 99 px, a
window size of 400 %, a font weight of 450 (shown as 500) or a shadow angle of
405 (shown as 45) is shown at the nearest value and keeps its stored value until
you move that control; the renderer clamps it when drawing. When you do change a
control, only its own field is written. One side effect is on purpose: when you
change the candidate font, the older shared font field (`candidate_ruby_font_name`)
follows it, as before, and a ruby window that had no font of its own then gets
its own font name, so that it keeps the font it showed. An older
profile that only has the dark-mode switch still shows Dark; choosing Auto
there writes the theme field. Auto is the field's default, but saving turns
the old switch off, and the switch off without a theme field means Light. In the same way, the
system font chosen for a window whose font came from the shared field is
written as an empty name. The status
indicator's `use_custom_colors` is recalculated only when one of its five
colours was changed in the dialog. The other tabs follow the same rule for
absent fields: a field that was absent and still shows its default is not
written, so OK on an empty profile leaves it empty. A list the dialog fills in
for display (the default character form rules) is not written unless you
change it. Conversion at punctuation and direct commit exclude each other:
with conversion at punctuation on, live conversion and direct commit are
written as off only when they are not off already, and the key lists of both
are left as they are (they are not read while their switch is off). So OK on
a profile with either switch on stores nothing new; any new field would make
the whole profile, as the converter fills it in, be written.

**Tests.** `//gui/config_dialog:config_dialog_appearance_test` opens the real
dialog on Qt's offscreen platform with a fake settings server and a temporary
profile: it checks the limits; that OK leaves an empty profile and an old profile with
values outside every limit exactly as they are (all fields of the page,
compared as serialized messages), and that one changed control writes only its
own field; that Reset gives the `Config` defaults, shadows included; that
changes reach the saved settings; that the preview follows the controls, the
font weight and family and a palette change, and equals the style the renderer
builds from the saved settings (light, dark, every seed, custom palette). To also write PNG snapshots of the page (light and dark,
English and Japanese), run the application bundle behind the test; the command
is in the comment above the target in `src/gui/config_dialog/BUILD.bazel`.

## Settings

Stored in `config1.db` like every other setting.

| Setting | Field | Number | Default | Limits in the renderer |
| --- | --- | --- | --- | --- |
| Theme light, dark, auto, custom | `candidate_window_color_theme` | 136 | auto | |
| Base colour | `oshiruko_theme_seed` | 5100 | green | five seeds |
| Show the AI label | `oshiruko_show_ai_label` | 5101 | on | |
| Show the usage panel | `oshiruko_show_usage_panel` | 5102 | on | |
| Corner radius | `candidate_window_custom_corner_radius` | 142 | 16 | 4 to 28 |
| Opacity | `candidate_window_opacity_percent` | 148 | 100 | 70 to 100 |
| Window size Small, Medium, Large | `oshiruko_window_size` | 5153 | Medium | |
| Scale | `candidate_window_size_percent` | 145 | 100 | 80 to 300 |

The new Oshiruko fields use 5100 to 5199, away from upstream's 1 to 1999. The
ruby window keeps its own limits (radius 0 to 24, opacity 20 to 100). Values
saved earlier outside the new limits are moved into range when drawn; the stored
value is not changed, also not by the settings page.

These settings are used for both the conversion window and the window shown
while typing; the `suggest_window_*` fields are kept but not read.

Large is the size the windows had before the window size setting; Medium is
80 % of it and Small 64 %. Every size of the windows and the usage panel
follows: text, rows, paddings, the corner radius (16 px is drawn as 13 px at
Medium and 10 px at Small), the AI label and the limits above. The window size
multiplies the older size percentage of the candidate window tab, so a profile
with 120 % gets 96 % at Medium. Text sizes are whole points, and not below
9 points unless they were smaller at Large, so text stays sharp with and without
Retina. The row radius is the window radius minus 4 (scaled), but at least half
the window radius and at least 4 px (scaled, and not more than the window
radius), so the focused row never turns square. The
window has a 1 px `outlineVariant` outline. The shadow defaults of the candidate
window were changed to an elevation 2 look (size 8, 20 %,
straight down, distance 2); the ruby window keeps its own (5, 8 %, 45 degrees,
3).

## The AI label

`CandidateWindow.Candidate.ai_chosen` (`candidate_window.proto`, field 100) marks
a candidate the AI chose. The IME core fills it. The renderer draws a pill
labelled "AI" on that row, and an "AI note" box in the usage panel, when
`oshiruko_show_ai_label` is on. English next-word suggestions set it, and so does the Japanese candidate window on the row with the same text as the Zenz pick for the same reading ([design note](design/english-mode.md#candidates-and-the-ai-label)). The switch hides the label in both modes. The preview shows the label on one sample row.

## Status indicator

The conversion status indicator (dictionary, Zenz, pending, reading) is the
macOS mode indicator. By default it is a 22 px rounded square in
`secondaryContainer` with one symbol (`D`, `Z`, `…`, `あ`; `辞` instead of `D`
when the macOS language is Japanese), in the same light or dark scheme as the
candidate window. The full labels are Dictionary / 辞書, Zenz…, Zenz and
Reading / 入力中. The indicator's own colour fields are used only when
`conversion_status_indicator_style.use_custom_colors` is true. The presence of
the five colour fields does not count: older profiles and older versions of the
settings dialog wrote them. The dialog turns `use_custom_colors` on when one of
the five colours was changed to something that differs from the default, and off
when it was changed back; pressing OK without changing a colour keeps the stored
switch. There is no control for the switch itself.

## Usage panel

The panel shows the word (22), the meaning (14) and example lines (13). When the
page has several usage entries, the entry of the focused candidate is an inset
rounded `secondaryContainer` card, as in the candidate list. A single entry
has no card. Vertical writing has the same card, and the AI note box is on the
left of the entry's description. The panel is at most 480 px high (at Large); a
longer panel shows the lines that fit, and the last one is cut with an
ellipsis, also when one entry alone is taller than the panel. It keeps 8 px (at Large) away from the
window, on whichever side it opens.

## The candidate list

No scrollbar and no usage marker are drawn in the horizontal list: the footer
shows the page ("1 / 2"), and the usage panel opens after a short delay on a
candidate that has one. A usage marker may come back as its own change.

Long text is cut with an ellipsis: the horizontal window is at most 480 px
wide, and a vertical column of text at most 360 px long (about 18 characters),
both at Large. The vertical window has the AI label below the description and
the footer of the horizontal window (the page, then the action label or the key
hints when they fit). Half-width katakana, which macOS lays sideways in a
vertical column, is centred on the column and spaced.

The vertical list is the exception: it keeps Mozkey's own 14 x 2 px underline
below a candidate that has usage info (drawn in the accent colour). The
Oshiruko spec does not mention it; it stays so the vertical layout is unchanged.

## Fonts

If Roboto is installed it is used for Latin text, with Noto Sans JP for
Japanese when that is installed too. Otherwise the system font is used (SF Pro
and Hiragino Sans). Japanese text gets the same weight as the Latin text. A font chosen in the
settings always wins.

## Checking the look without installing

```sh
cd src
bazelisk run --config=oss_macos --macos_cpus=arm64 //renderer:candidate_view_snapshot -- /tmp/oshiruko-snapshots
```

An optional second argument, `en` or `ja`, draws the words of the windows (the
footer keys, the AI note) in that language instead of the macOS language.

This draws the candidate window, the usage panel and the vertical layouts to
PNG files (light and dark, five seeds, radius 4 and 28, 150 % size, AI label on
and off). The `size-small`, `size-medium` and `size-large` files show the
suggestion window, the conversion window and the usage panel at each window
size, built from a made-up config as the renderer reads it, on Retina and (the
`-1x` files) without Retina. The `same-text-*` files show the same three rows as a suggestion, a
prediction and a conversion, and the tool fails if their size or the position
of their text differs. It reads and writes no settings. A
fake AI flag is set on some candidates. The real window shadow is a separate
window and is replaced by a soft drop shadow in the images.

## Not done

* The dialog keeps Mozc's tabs (General, Dictionary, Advanced, Appearance,
  Suggest, Privacy, Misc). The navigation of the UI spec (一般, 辞書, AI モデル,
  外観, キー設定) is not built; it would regroup the other pages and add the AI
  model page.

* The usage panel shows the dictionary's title and description. The usage data
  has no reading, so that line is not drawn. Example lines appear only when the
  description has several lines (the first line is the meaning, the rest are
  examples).
* Preedit styling (tint and a 2 px accent underline) is not applied. macOS lets
  the input method pass underline and background attributes with the marked
  text, but the host app decides how to draw them.
