# Appearance of the candidate window (Material 3)

Oshiruko draws the candidate window, the usage panel and the status indicator
with a Material 3 scheme (default seed `#4CAF50`). This page says where the
colours and sizes live, which settings change them, and what is not done yet.
It covers macOS. The Windows renderer receives the same colours and sizes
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

## Settings

Stored in `config1.db` like every other setting.

| Setting | Field | Number | Default | Limits in the renderer |
| --- | --- | --- | --- | --- |
| Theme light, dark, auto, custom | `candidate_window_color_theme` | 136 | auto | |
| Base colour | `oshiruko_theme_seed` | 5100 | green | five seeds |
| Show the AI label | `oshiruko_show_ai_label` | 5101 | on | |
| Show the usage panel | `oshiruko_show_usage_panel` | 5102 | on | |
| Corner radius (candidate, suggestion) | `candidate_window_custom_corner_radius`, `suggest_window_custom_corner_radius` | 142, 143 | 16 | 4 to 28 |
| Opacity (candidate, suggestion) | `candidate_window_opacity_percent`, `suggest_window_opacity_percent` | 148, 149 | 100 | 70 to 100 |
| Size | `candidate_window_size_percent` | 145 | 100 | 80 to 300 |

The new Oshiruko fields use 5100 to 5149, away from upstream's 1 to 1999. The
ruby window keeps its own limits (radius 0 to 24, opacity 20 to 100). Values
saved earlier outside the new limits are moved into range when drawn; the stored
value is not changed. The settings page for these fields is not part of this
change.

The row radius is the window radius minus 4, at every size percentage. The
window has a 1 px `outlineVariant` outline. The shadow defaults were changed to
an elevation 2 look (size 8, 20 %, straight down, distance 2).

## The AI label

`CandidateWindow.Candidate.ai_chosen` (`candidate_window.proto`, field 100) marks
a candidate the AI chose. The IME core fills it. The renderer draws a pill
labelled "AI" on that row, and an "AI note" box in the usage panel, when
`oshiruko_show_ai_label` is on. Nothing sets the flag yet.

## Status indicator

The conversion status indicator (Mozc, Zenz, pending, reading) is the macOS
mode indicator. By default it is a 22 px rounded square in `secondaryContainer`
with one symbol (`M`, `Z`, `…`, `あ`), in the same light or dark scheme as the
candidate window. The indicator's own colour fields are used only when
`conversion_status_indicator_style.use_custom_colors` is true. The presence of
the five colour fields does not count: older profiles and every save of the
settings dialog write them. The dialog turns `use_custom_colors` on when one of
the five colours differs from the default. The settings page for this switch is
not part of this change.

## Usage panel

The panel shows the word (22), the meaning (14) and example lines (13). When the
page has several usage entries, the entry of the focused candidate is an inset
rounded `secondaryContainer` card, as in the candidate list. A single entry
has no card. In vertical writing the focused entry keeps the older full fill,
with `onSecondaryContainer` text.

## The candidate list

No scrollbar and no usage marker are drawn in the horizontal list: the footer
shows the page ("1 / 2"), and the usage panel opens after a short delay on a
candidate that has one. A usage marker may come back as its own change.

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

This draws the candidate window, the usage panel and the vertical layouts to
PNG files (light and dark, five seeds, radius 4 and 28, 150 % size, AI label on
and off). It builds its styles directly, so it reads and writes no settings. A
fake AI flag is set on some candidates. The real window shadow is a separate
window and is replaced by a soft drop shadow in the images.

## Not done

* The AI label and the AI note are not drawn in vertical writing.
* The usage panel shows the dictionary's title and description. The usage data
  has no reading, so that line is not drawn. Example lines appear only when the
  description has several lines (the first line is the meaning, the rest are
  examples).
* Preedit styling (tint and a 2 px accent underline) is not applied. macOS lets
  the input method pass underline and background attributes with the marked
  text, but the host app decides how to draw them.
