# Oshiruko features in detail

**English** | [日本語](features.ja.md)

The [README](../README.md) gives the short version. This page keeps the details:
what each mode does, the smart rows, the next-word ideas, live conversion and the
"AI" label. Points marked *planned* are not in the code yet.

## Why Oshiruko

Google Japanese Input converts well but its UI can't be changed. Apple's IME looks
good but knows few rare words. Oshiruko takes the best of both and makes it yours.

- **Knows more words**: Mozc plus the UT dictionaries (SudachiDict, names, places) and net slang. Wikipedia and NEologd words are an optional build step ([details](dictionaries.md)).
- **Understands context**: a small AI model picks 貴社 in a job email and 汽車 in a train story.
- **Learns your writing** *(planned)*: fine-tuned on your own reports and stories, kept only if it scores better.
- **Looks the way you want**: a Material 3 candidate window in light, dark or your own colours, with three sizes, five base colours, corner radius, opacity and a live preview on the Appearance page of the settings ([details](oshiruko_appearance.md)).
- **Types English too**: completion and spelling fixes in the same window, and next-word ideas from a small AI model after each word.

## The two modes

| | Japanese mode (あ), working | English mode (A), working |
| --- | --- | --- |
| **Engine** | Mozc + UT dictionaries + your user dictionary | SymSpell word list (82,834 words) + your own words |
| **AI** | Zenz v3.2-small picks by context (your fine-tune: planned) | SmolLM2-135M suggests up to 3 next words after a space or punctuation, without slowing typing |
| **You choose** | Number keys, arrows, Tab, Enter | Space types exactly what you wrote; nothing is auto-replaced |
| **Speed** | The normal result shows first, the AI correction follows | Completions under 10 ms |

**English mode** replaces direct input in "A". Letters are underlined until you commit the word; Tab or ↓ enters the list. Terminals, VS Code and Xcode keep direct input by default, and the setting `english_suggestions` turns English mode off everywhere; pressing 英数 twice turns it on or off without opening the settings and shows "Suggestions on" or "Suggestions off" for a moment. It can also put the words you use often first (`english_learn_words`, off by default). All three settings, including the list of apps that keep direct input, are on the English tab of the settings ([details](english_settings.md)). The word list is an optional build step ([details](build_oshiruko_macos.md)).

**Smart rows** come first in the English list, after the word as you typed it: "date" or "today" adds today's date in five forms ("December 4, 2026", "4 December 2026", "2026-12-04", "12/4/2026", "2026/12/04"), "tomorrow" and "yesterday" the same for that day, "time" or "now" the time ("4:45 PM", "16:45"), "day", "month" and "year" today's weekday, month and year, and words such as "arrow", "degree", "euro" or "check" their symbols (→ ° € ✓). Only the whole word counts, in any case. An arithmetic expression ending in "=", such as `12*3=`, offers its result after the "=" in a small list of its own. Choose them like completions: Space still adds exactly what you typed. They are not AI and carry no label, and they are never learned ([details](design/english-mode.md#smart-rows)).

**Next-word ideas** appear after a space or punctuation, marked with the AI label. They never delay a key: the model answers in the background, and an answer for text that has changed since is dropped. Tab or ↓ enters the list, then Enter, a number or a click adds the word; any other key works exactly as if no list were shown. Only words that are a single model token can be suggested. The model is built by an optional script ([details](../src/mac/installer/zenz_runtime/README.md#english-next-word-model)).

**Live conversion** (ライブ変換) shows the conversion while you type. Pressing かな twice turns it off or on without opening the settings and shows "Live conversion: Off" or "On" for a moment; text you are typing is kept. With text selected, かな twice still reconverts it; it no longer undoes the last commit (use Ctrl+Backspace) ([details](configurations.md#live-conversion-press-かな-twice-macos)).

**Also working:** a usage panel, a conversion status indicator, adjustable corner radius and opacity for the candidate window, and an opt-in [typing log](typing_logger.md) for training.

**The "AI" label** marks English next-word suggestions and, in Japanese, the candidate Zenz picked. Zenz shows its pick in the text you are typing; when you press Space to see the candidates, the row with the same text carries the label, also after Space went back to the normal conversion. With several segments, the pick is split once along the normal conversion Zenz was given; only the part under the selected segment is marked, and nothing is marked when that part cannot be told exactly (for example after you change a segment's length). Moving through the rows does not move the label. A pick that is not among the candidates gets no row, and the candidates and their order never change. The pick is kept in memory only until you commit, cancel, change the reading, run Zenz again or leave the field, and not at all in incognito. The Appearance switch "Label candidates chosen by AI" hides the label.

## How it works

The full design. Today the あ path, the whole A path including the SmolLM2 next-word suggestions, and the typing log work; only the Colab training runs are still planned.

```mermaid
flowchart LR
    K[Your keystrokes] --> M{Mode}
    M -->|あ| J[Mozc engine<br/>UT + user dictionaries]
    J --> Z[Zenz model<br/>picks by context]
    M -->|A| E[SymSpell<br/>completion + spelling]
    E --> S[SmolLM2<br/>next word, async]
    Z --> W[Candidate window<br/>Material 3 green]
    S --> W
    W --> T[Committed text]
    T -. opt-in, local .-> L[(Typing log)]
    L -. Colab fine-tune .-> Z
```
