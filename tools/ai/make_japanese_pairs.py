#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Generate Japanese Zenz v3/v3.2 training pairs from corpus files.

Reads .txt and .tex files from --corpus-dir (plus optional --owner-jsonl from
log_to_pairs.py, --field-dir, --general-jsonl / --general-dir, and
--hard-cases), strips LaTeX commands and math, drops sentences that lost
inline math / \\verb / mid-sentence display math, preserves lists and \\\\
linebreaks while joining normal wrapped .tex prose, splits sentences at 。！？,
keeps the previous sentence as left context (trimmed to 24 chars, with a
deterministic share left empty) and a configurable share (default 30%) of v3.2
right context (up to 6 chars, matching config.proto fields 1016/1017), produces
readings normalized through Mozc's fullwidthascii-halfwidthascii.tsv and
U+3041..U+3096 katakana conversion via SudachiPy + personal.tsv while leaving
outputs as written, enforces a strict overlap check against --testset (unless
--no-testset-check is passed; pass --drop-overlaps to drop overlapping rows
instead of stopping), refuses to overwrite existing outputs without --force,
and writes owner-only files (0600, and 0700 for newly created output dirs).

Output schema per line (compatible with log_to_pairs.py and zenz_prompt.py):
  {"context": "...", "input": "<KATAKANA>", "output": "..."}
  (plus optional "right_context" on the configured share of examples)

Usage:
  ~/ime/build-tools/venv-ai/bin/python tools/ai/make_japanese_pairs.py \\
    --corpus-dir ~/ime/corpus \\
    --owner-jsonl ~/ime/pairs/typing-log/train.jsonl \\
    --owner-jsonl ~/ime/pairs/typing-log/check.jsonl \\
    --personal-dict ~/ime/user-dicts/personal.tsv \\
    --general-jsonl ~/ime/pairs/general_sample.jsonl \\
    --testset ~/ime/testset/testset.tsv \\
    --testset ~/ime/testset/general.tsv \\
    --out-dir ~/ime/pairs/zenz-mix \\
    --seed 42
"""

from __future__ import annotations

import argparse
import csv
from dataclasses import replace as dataclass_replace
import hashlib
import json
import os
from pathlib import Path
import random
import re
import subprocess
import sys
import tempfile
import unicodedata
from typing import Iterable, Sequence

_REPO_ROOT = Path(__file__).resolve().parents[2]
if str(_REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(_REPO_ROOT))

from tools.ai.testset_guard import (
    DEFAULT_MIN_OVERLAP_CHARS,
    TestsetOverlapError,
    assert_no_testset_overlap,
    find_testset_overlaps,
    load_japanese_testset,
    split_paragraphs_and_sentences,
)
from tools.ai.zenz_prompt import (
    DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
    fullwidth_ascii_to_halfwidth_ascii,
    hiragana_to_katakana,
    normalize_reading_for_zenz,
    sanitize_condition_text,
    trim_left_context,
    trim_right_context,
    validate_training_output,
)

# Sentinel inserted where inline math, \verb, or mid-sentence display math was
# stripped so damaged prose sentences are dropped cleanly.
_MATH_SENTINEL = "\ufff0MATH\ufff0"

# Display math environments handled with mid-sentence awareness.
_DISPLAY_MATH_ENVS = (
    "equation",
    "equation*",
    "align",
    "align*",
    "gather",
    "gather*",
    "multline",
    "multline*",
    "eqnarray",
    "eqnarray*",
)

# Non-prose environments (code, figures, tables, bibliography) dropped whole.
_DROP_LATEX_ENVS = (
    "verbatim",
    "lstlisting",
    "minted",
    "tikzpicture",
    "tabular",
    "tabular*",
    "tabularx",
    "array",
    "bibliography",
    "thebibliography",
)

# Commands whose braced argument is non-prose metadata/keys and should be dropped.
_DROP_ARG_COMMANDS = (
    "cite",
    "citep",
    "citet",
    "citeauthor",
    "citeyear",
    "ref",
    "eqref",
    "pageref",
    "autoref",
    "label",
    "includegraphics",
    "usepackage",
    "documentclass",
    "bibliographystyle",
    "bibliography",
    "input",
    "include",
    "url",
    "footnote",
    "hspace",
    "vspace",
    "setlength",
    "addtolength",
    "newcommand",
    "renewcommand",
    "DeclareMathOperator",
    "color",
    "pagecolor",
    "definecolor",
)

# Formatting/structural commands whose inner text should be preserved.
_UNWRAP_COMMANDS = (
    "textbf",
    "textit",
    "emph",
    "texttt",
    "underline",
    "textrm",
    "textsf",
    "textsc",
    "text",
    "mbox",
    "section",
    "subsection",
    "subsubsection",
    "paragraph",
    "subparagraph",
    "chapter",
    "part",
    "title",
    "caption",
)

_SENTENCE_TERMINATORS = frozenset("。！？")
_JP_PUNCT_KEEP_SURFACE = frozenset("。、！？「」『』（）［］【】・〜ー…，．：；")
_SYMBOL_POS1 = frozenset(("空白", "補助記号", "記号"))
_ASCII_DIGITS_RE = re.compile(r"^[0-9０-９.,:+-]+$")
_LATIN_ALNUM_RE = re.compile(r"^[A-Za-z0-9Ａ-Ｚａ-ｚ０-９_.-]+$")
_CODE_SIGNALS_RE = re.compile(
    r"(\{|\}|;|=>|->|::|==|!=|<=|>=|//|/\*|\*/|```|"
    r"\b(?:def|class|import|from|return|const|let|var|function|public|private|static|void)\s|"
    r"#include\b|https?://)"
)

# Mozc POS prefix -> Sudachi 6-column POS tuple.
_MOZC_TO_SUDACHI_POS: dict[str, tuple[str, str, str, str, str, str]] = {
    "名詞": ("名詞", "普通名詞", "一般", "*", "*", "*"),
    "固有名詞": ("名詞", "固有名詞", "一般", "*", "*", "*"),
    "人名": ("名詞", "固有名詞", "人名", "一般", "*", "*"),
    "姓": ("名詞", "固有名詞", "人名", "姓", "*", "*"),
    "名": ("名詞", "固有名詞", "人名", "名", "*", "*"),
    "地名": ("名詞", "固有名詞", "地名", "一般", "*", "*"),
    "組織": ("名詞", "固有名詞", "一般", "*", "*", "*"),
    "短縮よみ": ("名詞", "普通名詞", "一般", "*", "*", "*"),
    "サ変名詞": ("名詞", "普通名詞", "サ変可能", "*", "*", "*"),
    "副詞": ("副詞", "*", "*", "*", "*", "*"),
    "感動詞": ("感動詞", "一般", "*", "*", "*", "*"),
}
_SUDACHI_NOUN_CONN_ID = 4786
_SUDACHI_USER_COST = 3000
DEFAULT_RIGHT_CONTEXT_RATIO = 0.30
DEFAULT_OWNER_JSONL_MIN_CHARS = 2


def _strip_brace_group(text: str, start: int) -> int:
    """Given text[start] == '{', return index after matching '}'."""
    if start >= len(text) or text[start] != "{":
        return start
    depth = 0
    i = start
    while i < len(text):
        ch = text[i]
        if ch == "\\" and i + 1 < len(text):
            i += 2
            continue
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return i + 1
        i += 1
    return len(text)


def _strip_bracket_group(text: str, start: int) -> int:
    """Given text[start] == '[', return index after matching ']'.

    Brace groups inside [...] (such as \\item[{[一]}] or \\item[{a]b}]) are
    skipped atomically so nested brackets inside braces never terminate early.
    """
    if start >= len(text) or text[start] != "[":
        return start
    depth = 0
    i = start
    while i < len(text):
        ch = text[i]
        if ch == "\\" and i + 1 < len(text):
            i += 2
            continue
        if ch == "{":
            i = _strip_brace_group(text, i)
            continue
        if ch == "[":
            depth += 1
        elif ch == "]":
            depth -= 1
            if depth == 0:
                return i + 1
        i += 1
    return len(text)


_ITEM_CMD_RE = re.compile(r"\\item(?![A-Za-z])")


def _replace_item_commands(text: str) -> str:
    """Replace \\item and any balanced optional [...] label with a paragraph break."""
    if "\\item" not in text:
        return text
    pieces: list[str] = []
    pos = 0
    while pos < len(text):
        m = _ITEM_CMD_RE.search(text, pos)
        if not m:
            pieces.append(text[pos:])
            break
        pieces.append(text[pos : m.start()])
        i = m.end()
        while i < len(text) and text[i] in " \t":
            i += 1
        if i < len(text) and text[i] == "[":
            i = _strip_bracket_group(text, i)
        pieces.append("\n\n")
        pos = i
    return "".join(pieces)


def _replace_two_arg_command(text: str, command: str, keep_arg: int) -> str:
    """Replace \\command{arg1}{arg2} keeping arg1 (keep_arg=1) or arg2 (keep_arg=2)."""
    pat = re.compile(rf"\\{re.escape(command)}\*?\s*\{{")
    for _ in range(4):
        if not pat.search(text):
            break
        pieces: list[str] = []
        pos = 0
        while pos < len(text):
            m = pat.search(text, pos)
            if not m:
                pieces.append(text[pos:])
                break
            pieces.append(text[pos : m.start()])
            arg1_start = m.end() - 1
            arg1_end = _strip_brace_group(text, arg1_start)
            arg1 = text[arg1_start + 1 : arg1_end - 1]
            i = arg1_end
            while i < len(text) and text[i] in " \t":
                i += 1
            if i < len(text) and text[i] == "{":
                arg2_end = _strip_brace_group(text, i)
                arg2 = text[i + 1 : arg2_end - 1]
                pieces.append(arg1 if keep_arg == 1 else arg2)
                pos = arg2_end
            else:
                pieces.append(arg1)
                pos = arg1_end
        text = "".join(pieces)
    return text


def _replace_display_math_block(text: str, pattern: re.Pattern[str]) -> str:
    """Replace display math; if mid-sentence, poison both halves with _MATH_SENTINEL.

    A display math block is treated as mid-sentence when the text immediately
    before it (without a blank line) does not end with 。！？. Clean sentences
    before/after a standalone equation are preserved.
    """
    pieces: list[str] = []
    pos = 0
    for m in pattern.finditer(text):
        before = text[pos : m.start()]
        pieces.append(before)

        prefix_full = text[: m.start()]
        # Check if there is a blank line immediately before the block.
        trailing_ws = prefix_full[len(prefix_full.rstrip(" \t\r\n")) :]
        has_blank_before = trailing_ws.count("\n") >= 2
        prev_stripped = prefix_full.rstrip()
        prev_char = prev_stripped[-1] if prev_stripped else ""
        mid_sentence = (
            bool(prev_char)
            and not has_blank_before
            and prev_char not in _SENTENCE_TERMINATORS
        )

        after_full = text[m.end() :]
        leading_ws = after_full[: len(after_full) - len(after_full.lstrip(" \t\r\n"))]
        has_blank_after = leading_ws.count("\n") >= 2

        if mid_sentence:
            # Mark preceding unfinished fragment, and also mark following
            # continuation if it is in the same paragraph (no blank line after).
            pieces.append(_MATH_SENTINEL)
            pieces.append("\n\n")
            if not has_blank_after and after_full.strip():
                pieces.append(_MATH_SENTINEL)
        else:
            pieces.append("\n\n")
        pos = m.end()

    pieces.append(text[pos:])
    return "".join(pieces)


def _join_tex_wrapped_lines(text: str) -> str:
    """Join soft-wrapped Japanese prose lines within each .tex paragraph."""
    raw_paragraphs = re.split(r"\n\s*\n+", text)
    out_paragraphs: list[str] = []
    for raw_para in raw_paragraphs:
        lines = [ln.strip() for ln in raw_para.splitlines() if ln.strip()]
        if not lines:
            continue
        merged: list[str] = [lines[0]]
        for ln in lines[1:]:
            prev = merged[-1]
            if (
                prev[-1] in _SENTENCE_TERMINATORS
                or _CODE_SIGNALS_RE.search(prev)
                or _CODE_SIGNALS_RE.search(ln)
            ):
                merged.append(ln)
            else:
                sep = (
                    " "
                    if (
                        prev[-1].isascii()
                        and prev[-1].isalnum()
                        and ln[0].isascii()
                        and ln[0].isalnum()
                    )
                    else ""
                )
                merged[-1] = prev + sep + ln
        out_paragraphs.append("\n".join(merged))
    return "\n\n".join(out_paragraphs)


# A backslash here starts a command: it follows no backslash or one whole line break (\\).
_NOT_AFTER_BREAK = r"(?:(?<!\\)|(?<=(?<!\\)\\\\))"


def strip_latex(text: str) -> str:
    """Strip LaTeX commands, comments, and math while preserving Japanese prose."""
    # Remove unescaped % comments line-by-line.
    lines: list[str] = []
    for line in text.splitlines():
        out_chars: list[str] = []
        i = 0
        while i < len(line):
            if line[i] == "\\" and i + 1 < len(line):
                out_chars.append(line[i : i + 2])
                i += 2
                continue
            if line[i] == "%":
                break
            out_chars.append(line[i])
            i += 1
        lines.append("".join(out_chars))
    cleaned = "\n".join(lines)

    # Restrict to document body if \begin{document} exists.
    begin_doc = re.search(r"\\begin\{document\}", cleaned)
    if begin_doc:
        cleaned = cleaned[begin_doc.end() :]
    end_doc = re.search(r"\\end\{document\}", cleaned)
    if end_doc:
        cleaned = cleaned[: end_doc.start()]

    # Treat \verb|...| inline code spans like inline math so damaged fragments drop.
    cleaned = re.sub(r"\\verb\*?([^\s])(?:(?!\1).)*\1", _MATH_SENTINEL, cleaned)

    # Remove non-prose environments (tables, code, figures, bibliography).
    for env in _DROP_LATEX_ENVS:
        escaped = re.escape(env)
        cleaned = re.sub(
            rf"\\begin\{{{escaped}\}}(?:\[[^\]]*\])?(?:\{{[^{{}}]*\}})?.*?\\end\{{{escaped}\}}",
            "\n\n",
            cleaned,
            flags=re.DOTALL,
        )

    # Handle display-math environments and $$...$$ / \[...\] with mid-sentence detection.
    for env in _DISPLAY_MATH_ENVS:
        escaped = re.escape(env)
        pat = re.compile(
            rf"\\begin\{{{escaped}\}}.*?\\end\{{{escaped}\}}", flags=re.DOTALL
        )
        cleaned = _replace_display_math_block(cleaned, pat)
    cleaned = _replace_display_math_block(
        cleaned, re.compile(r"\$\$.*?\$\$", flags=re.DOTALL)
    )
    # _NOT_AFTER_BREAK keeps \\[4pt] and \\( from being read as math openers.
    cleaned = _replace_display_math_block(
        cleaned, re.compile(_NOT_AFTER_BREAK + r"\\\[.*?\\\]", flags=re.DOTALL)
    )

    # Strip CJK environment tags along with their {encoding}{font} arguments.
    cleaned = re.sub(
        r"\\begin\{CJK\*?\}(?:\[[^\]]*\])?(?:\{[^{}]*\})*",
        "\n\n",
        cleaned,
    )
    cleaned = re.sub(r"\\end\{CJK\*?\}", "\n\n", cleaned)

    # Replace inline math with sentinel so damaged prose is dropped.
    cleaned = re.sub(
        _NOT_AFTER_BREAK + r"\\\(.*?\\\)", _MATH_SENTINEL, cleaned, flags=re.DOTALL
    )
    cleaned = re.sub(
        r"(?<!\\)\$(?!\$).*?(?<!\\)\$", _MATH_SENTINEL, cleaned, flags=re.DOTALL
    )

    # Turn list items (\item, \item[...]) and forced line breaks (\\, \\*, \\[4pt])
    # into paragraph breaks BEFORE command stripping so _join_tex_wrapped_lines
    # never glues list items or headings after \\ together.
    cleaned = re.sub(
        r"\\itemsep(?![A-Za-z])\s*=?\s*(?:-?[\d.]+\s*[a-z]{2})?", "\n\n", cleaned
    )
    cleaned = _replace_item_commands(cleaned)
    cleaned = re.sub(
        r"\\(?:newline|linebreak|par)(?![A-Za-z])(?:\[\d\])?", "\n\n", cleaned
    )
    cleaned = re.sub(r"\\\\\*?(?:\s*\[[^\]]*\])?", "\n\n", cleaned)

    # Two-argument prose commands: \href{url}{text}, \textcolor{color}{text}, \ruby{漢字}{かな}.
    cleaned = _replace_two_arg_command(cleaned, "href", keep_arg=2)
    cleaned = _replace_two_arg_command(cleaned, "textcolor", keep_arg=2)
    cleaned = _replace_two_arg_command(cleaned, "ruby", keep_arg=1)

    # Remove metadata commands and their optional/required arguments.
    drop_pattern = re.compile(
        r"\\(?:" + "|".join(re.escape(c) for c in _DROP_ARG_COMMANDS) + r")\*?"
    )
    out: list[str] = []
    pos = 0
    while pos < len(cleaned):
        m = drop_pattern.search(cleaned, pos)
        if not m:
            out.append(cleaned[pos:])
            break
        out.append(cleaned[pos : m.start()])
        i = m.end()
        while i < len(cleaned) and cleaned[i] in " \t":
            i += 1
        while i < len(cleaned) and cleaned[i] == "[":
            i = _strip_bracket_group(cleaned, i)
            while i < len(cleaned) and cleaned[i] in " \t":
                i += 1
        if i < len(cleaned) and cleaned[i] == "{":
            i = _strip_brace_group(cleaned, i)
            cmd = m.group(0).lstrip("\\")
            extra_args = 0
            if cmd in ("newcommand", "renewcommand", "setlength", "addtolength"):
                extra_args = 1
            elif cmd == "definecolor":
                extra_args = 2
            for _ in range(extra_args):
                while i < len(cleaned) and cleaned[i] in " \t":
                    i += 1
                if i < len(cleaned) and cleaned[i] == "[":
                    i = _strip_bracket_group(cleaned, i)
                while i < len(cleaned) and cleaned[i] in " \t":
                    i += 1
                if i < len(cleaned) and cleaned[i] == "{":
                    i = _strip_brace_group(cleaned, i)
        pos = i
    cleaned = "".join(out)

    # Remove remaining \begin{...}[...] and \end{...} tags as paragraph breaks.
    cleaned = re.sub(r"\\(?:begin|end)\{[^{}]*\}(?:\[[^\]]*\])?", "\n\n", cleaned)

    # Unwrap formatting/sectioning commands while keeping inner text.
    unwrap_pattern = re.compile(
        r"\\(?:" + "|".join(re.escape(c) for c in _UNWRAP_COMMANDS) + r")\*?(?:\[[^\]]*\])?\s*\{"
    )
    for _ in range(4):
        if not unwrap_pattern.search(cleaned):
            break
        pieces: list[str] = []
        pos = 0
        while pos < len(cleaned):
            m = unwrap_pattern.search(cleaned, pos)
            if not m:
                pieces.append(cleaned[pos:])
                break
            pieces.append(cleaned[pos : m.start()])
            brace_start = m.end() - 1
            brace_end = _strip_brace_group(cleaned, brace_start)
            inner = cleaned[brace_start + 1 : brace_end - 1]
            cmd_name = (
                m.group(0).lstrip("\\").split("*")[0].split("[")[0].split("{")[0].strip()
            )
            if cmd_name in (
                "section",
                "subsection",
                "subsubsection",
                "paragraph",
                "chapter",
                "title",
            ):
                pieces.append(f"\n\n{inner}\n\n")
            else:
                pieces.append(inner)
            pos = brace_end
        cleaned = "".join(pieces)

    # Replace LaTeX escaped symbols and strip leftover bare commands.
    cleaned = re.sub(r"\\([%&_#$])", r"\1", cleaned)
    cleaned = re.sub(r"\\[a-zA-Z@]+\*?(?:\[[^\]]*\])?", "", cleaned)
    cleaned = cleaned.replace("~", " ").replace("{", "").replace("}", "")

    # Normalize horizontal whitespace per line while keeping blank lines, then join
    # soft-wrapped prose lines inside each .tex paragraph.
    norm_lines = [re.sub(r"[ \t]+", " ", ln).strip() for ln in cleaned.splitlines()]
    return _join_tex_wrapped_lines("\n".join(norm_lines))


def is_japanese_char(ch: str) -> bool:
    cp = ord(ch)
    return (
        (0x3040 <= cp <= 0x309F)  # Hiragana
        or (0x30A0 <= cp <= 0x30FF)  # Katakana
        or (0x4E00 <= cp <= 0x9FFF)  # CJK Unified Ideographs
        or (0x3400 <= cp <= 0x4DBF)  # CJK Extension A
    )


def should_drop_sentence(
    sentence: str, *, min_chars: int = 5, max_chars: int = 120
) -> str | None:
    """Return drop reason if sentence should be excluded, else None."""
    s = sentence.strip()
    if _MATH_SENTINEL in s:
        return "lost_math"
    if "\ufffd" in s:
        return "bad_encoding"
    if validate_training_output(s) is not None:
        return "invalid_output"
    if len(s) < min_chars:
        return "too_short"
    if max_chars > 0 and len(s) > max_chars:
        return "too_long"
    if _CODE_SIGNALS_RE.search(s):
        return "code_or_url"

    non_ws = [c for c in s if not c.isspace()]
    if not non_ws:
        return "too_short"

    jp_count = sum(1 for c in non_ws if is_japanese_char(c))
    if jp_count == 0:
        return "mostly_english"

    ascii_alnum = sum(1 for c in non_ws if c.isascii() and (c.isalnum() or c in "_/\\"))
    if ascii_alnum / len(non_ws) >= 0.5:
        return "mostly_english"

    return None


def _parse_personal_tsv(path: Path) -> list[tuple[str, str, str]]:
    """Parse Mozc personal.tsv (reading<TAB>word<TAB>pos[<TAB>comment])."""
    entries: list[tuple[str, str, str]] = []
    with path.open(encoding="utf-8-sig") as f:
        for line_no, raw in enumerate(f, start=1):
            line = raw.rstrip("\r\n")
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) < 2:
                raise ValueError(
                    f"{path}:{line_no}: expected reading<TAB>word[<TAB>pos[<TAB>comment]]"
                )
            reading = parts[0].strip()
            word = parts[1].strip()
            pos = parts[2].strip() if len(parts) >= 3 else "名詞"
            if line_no == 1 and reading.lower() == "reading" and word.lower() == "word":
                continue
            if not reading or not word:
                continue
            entries.append((reading, word, pos))
    return entries


class SudachiReadingExtractor:
    """Wrap SudachiPy with optional personal.tsv compiled as a user dictionary."""

    def __init__(self, personal_dict: Path | None = None) -> None:
        try:
            import sudachipy
        except ImportError as exc:
            raise RuntimeError(
                "SudachiPy is required. Run with ~/ime/build-tools/venv-ai/bin/python "
                "or install sudachipy and sudachidict-core."
            ) from exc

        self._tmpdir: tempfile.TemporaryDirectory[str] | None = None
        self.personal_entries_loaded = 0

        if personal_dict is not None:
            entries = _parse_personal_tsv(personal_dict)
            if entries:
                self._tmpdir = tempfile.TemporaryDirectory(prefix="oshiruko_sudachi_")
                tmp = Path(self._tmpdir.name)
                sys_dic = sudachipy._find_dict_path("core")
                csv_path = tmp / "personal.csv"
                dic_path = tmp / "personal.dic"
                cfg_path = tmp / "sudachi.json"

                with csv_path.open("w", encoding="utf-8", newline="") as f:
                    writer = csv.writer(f)
                    for reading, word, pos in entries:
                        kata = normalize_reading_for_zenz(reading)
                        pos_cols = _MOZC_TO_SUDACHI_POS.get(
                            pos, ("名詞", "普通名詞", "一般", "*", "*", "*")
                        )
                        # Sudachi looks up NFKC+lowercased headwords in column 0;
                        # keep the original casing in the written-form columns.
                        lookup_key = unicodedata.normalize("NFKC", word).lower()
                        writer.writerow(
                            [
                                lookup_key,
                                _SUDACHI_NOUN_CONN_ID,
                                _SUDACHI_NOUN_CONN_ID,
                                _SUDACHI_USER_COST,
                                word,
                                *pos_cols,
                                kata,
                                word,
                                "*",
                                "A",
                                "*",
                                "*",
                                "*",
                            ]
                        )

                sudachipy_cli = Path(sys.executable).parent / "sudachipy"
                cmd = (
                    [str(sudachipy_cli), "ubuild", "-s", str(sys_dic), "-o", str(dic_path), str(csv_path)]
                    if sudachipy_cli.exists()
                    else [sys.executable, "-m", "sudachipy", "ubuild", "-s", str(sys_dic), "-o", str(dic_path), str(csv_path)]
                )
                proc = subprocess.run(cmd, capture_output=True, text=True)
                if proc.returncode != 0:
                    raise RuntimeError(
                        f"sudachipy ubuild failed (exit {proc.returncode}) while compiling {len(entries)} personal.tsv entries"
                    )

                cfg_path.write_text(
                    json.dumps(
                        {"systemDict": str(sys_dic), "userDict": [str(dic_path)]},
                        ensure_ascii=False,
                    ),
                    encoding="utf-8",
                )
                self._dictionary = sudachipy.Dictionary(config_path=str(cfg_path))
                self.personal_entries_loaded = len(entries)
            else:
                self._dictionary = sudachipy.Dictionary()
        else:
            self._dictionary = sudachipy.Dictionary()

        self._tokenizer = self._dictionary.tokenizer(sudachipy.SplitMode.C)

    def close(self) -> None:
        if self._tmpdir is not None:
            self._tmpdir.cleanup()
            self._tmpdir = None

    def __enter__(self) -> "SudachiReadingExtractor":
        return self

    def __exit__(self, *args: object) -> None:
        self.close()

    def sentence_to_katakana_reading(self, sentence: str) -> str:
        """Convert a Japanese sentence into its IME reading matching Mozkey runtime.

        Rules aligned with Mozc/Mozkey C++ source:
          - User-dictionary entries from personal.tsv (dictionary_id() > 0)
            always use their registered katakana reading.
          - Whitespace, punctuation, and symbols (POS 空白/補助記号/記号, or
            reading_form() == "キゴウ" when surface != "記号") keep their
            surface so symbols never become the literal word キゴウ.
          - Non-user-dict ASCII/full-width Latin & digit tokens preserve exact
            letter case via surface retention.
          - Finally, the entire reading is passed through
            normalize_reading_for_zenz() (Mozc's fullwidthascii-halfwidthascii.tsv
            + strict U+3041..U+3096 hiragana_to_katakana), matching
            Composer::GetQueryForConversion + ZenzPromptBuilder::Build.
        """
        parts: list[str] = []
        for morpheme in self._tokenizer.tokenize(sentence):
            surface = morpheme.surface()
            if not surface:
                continue

            if morpheme.dictionary_id() > 0:
                reading = morpheme.reading_form()
                parts.append(reading if reading and reading != "*" else surface)
                continue

            pos = morpheme.part_of_speech()
            pos0 = pos[0] if pos else ""
            reading = morpheme.reading_form()

            if pos0 in _SYMBOL_POS1 or (reading == "キゴウ" and surface != "記号"):
                parts.append(surface)
                continue

            if _ASCII_DIGITS_RE.match(surface) or _LATIN_ALNUM_RE.match(surface):
                parts.append(fullwidth_ascii_to_halfwidth_ascii(surface))
                continue

            if all(c in _JP_PUNCT_KEEP_SURFACE for c in surface):
                parts.append(surface)
                continue

            if not reading or reading == "*":
                parts.append(surface)
            else:
                parts.append(reading)
        return normalize_reading_for_zenz("".join(parts))


def _iter_corpus_files(directory: Path) -> list[Path]:
    files = [
        p
        for p in directory.rglob("*")
        if p.is_file() and p.suffix.lower() in (".txt", ".tex")
    ]
    return sorted(files, key=lambda p: p.relative_to(directory).as_posix())


def _find_line_number(raw_lines: Sequence[str], sentence: str, start_idx: int) -> int:
    """Locate 1-based line number of sentence in raw_lines without printing text."""
    probe = sentence[:12]
    for i in range(start_idx, len(raw_lines)):
        if probe in raw_lines[i]:
            return i + 1
    for i, ln in enumerate(raw_lines):
        if probe in ln:
            return i + 1
    return max(1, start_idx + 1)


def _resolve_overlap_locations(
    matches: Sequence,
    pairs: Sequence[dict[str, str]],
) -> list:
    """Resolve lazy file paths to exact file:line only for overlapping pairs."""
    file_cache: dict[str, list[str]] = {}
    resolved = []
    for m in matches:
        loc = m.source_location
        if loc and not re.search(r":\d+$", loc):
            p = Path(loc)
            if p.is_file():
                lines = file_cache.get(loc)
                if lines is None:
                    try:
                        lines = p.read_text(encoding="utf-8-sig").splitlines()
                    except OSError:
                        lines = []
                    file_cache[loc] = lines
                sentence = (
                    pairs[m.pair_index].get("output", "")
                    if 0 <= m.pair_index < len(pairs)
                    else ""
                )
                line_no = _find_line_number(lines, sentence, 0) if lines else 1
                m = dataclass_replace(m, source_location=f"{loc}:{line_no}")
        resolved.append(m)
    return resolved


def _hash_fraction(tag: str, key: tuple[str, ...], seed: int) -> float:
    digest = hashlib.sha1(
        f"{seed}:{tag}:{json.dumps(key, ensure_ascii=False)}".encode("utf-8")
    ).hexdigest()
    return int(digest[:8], 16) / 0x100000000


def _matches_exclude(
    texts: Sequence[str],
    exclude_raw: Sequence[str],
    exclude_kata: Sequence[str],
) -> bool:
    if not exclude_raw:
        return False
    for text in texts:
        if not text:
            continue
        text_kata = hiragana_to_katakana(text)
        for w_raw, w_kata in zip(exclude_raw, exclude_kata):
            if w_raw in text or w_kata in text_kata:
                return True
    return False


def _ensure_out_dir(out_dir: Path) -> None:
    """Create out_dir and any missing parent dirs with mode 0700; never chmod existing dirs."""
    missing: list[Path] = []
    cur = out_dir
    while not cur.exists():
        missing.append(cur)
        parent = cur.parent
        if parent == cur:
            break
        cur = parent
    for d in reversed(missing):
        d.mkdir(mode=0o700, exist_ok=True)
        os.chmod(d, 0o700)


def _write_owner_only_jsonl(
    out_dir: Path, filename: str, rows: Sequence[dict[str, str]]
) -> None:
    path = out_dir / filename
    fd = os.open(str(path), os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    try:
        os.chmod(path, 0o600)
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            for row in rows:
                f.write(json.dumps(row, ensure_ascii=False) + "\n")
    except Exception:
        try:
            os.close(fd)
        except OSError:
            pass
        raise


def extract_pairs_from_dir(
    directory: Path,
    extractor: SudachiReadingExtractor,
    *,
    min_chars: int = 5,
    max_chars: int = 120,
    left_context_max_chars: int | None = DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    right_context_max_chars: int | None = DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
    right_context_ratio: float = DEFAULT_RIGHT_CONTEXT_RATIO,
    empty_context_ratio: float = 0.2,
    exclude: Sequence[str] = (),
    seed: int = 42,
) -> tuple[list[dict[str, str]], dict[str, int]]:
    """Extract cleaned training pairs from all .txt/.tex files in directory."""
    exclude_raw = [w for w in exclude if w]
    exclude_kata = [hiragana_to_katakana(w) for w in exclude_raw]

    pairs: list[dict[str, str]] = []
    stats = {
        "files": 0,
        "encoding_errors": 0,
        "sentences_seen": 0,
        "too_short": 0,
        "too_long": 0,
        "lost_math": 0,
        "bad_encoding": 0,
        "invalid_output": 0,
        "code_or_url": 0,
        "mostly_english": 0,
        "excluded": 0,
        "empty_reading": 0,
        "kept": 0,
        "empty_context_kept": 0,
        "right_context_kept": 0,
    }

    for path in _iter_corpus_files(directory):
        stats["files"] += 1
        try:
            raw = path.read_text(encoding="utf-8-sig")
        except UnicodeDecodeError as exc:
            stats["encoding_errors"] += 1
            print(
                f"WARNING: skipping non-UTF-8 file {path} ({exc.reason})",
                file=sys.stderr,
            )
            continue

        text = strip_latex(raw) if path.suffix.lower() == ".tex" else raw
        for sentences in split_paragraphs_and_sentences(text):
            prev_clean = ""
            for idx, sentence in enumerate(sentences):
                stats["sentences_seen"] += 1
                reason = should_drop_sentence(
                    sentence, min_chars=min_chars, max_chars=max_chars
                )
                if reason is not None:
                    stats[reason] += 1
                    prev_clean = ""
                    continue

                if _matches_exclude((sentence,), exclude_raw, exclude_kata):
                    stats["excluded"] += 1
                    prev_clean = ""
                    continue

                reading = extractor.sentence_to_katakana_reading(sentence).strip()
                if not reading:
                    stats["empty_reading"] += 1
                    prev_clean = ""
                    continue

                if _matches_exclude((reading,), exclude_raw, exclude_kata):
                    stats["excluded"] += 1
                    prev_clean = ""
                    continue

                prev_sent = prev_clean
                next_sent = ""
                if right_context_ratio > 0.0 and idx + 1 < len(sentences):
                    cand_next = sentences[idx + 1]
                    if (
                        should_drop_sentence(cand_next, min_chars=min_chars, max_chars=max_chars)
                        is None
                        and not _matches_exclude((cand_next,), exclude_raw, exclude_kata)
                    ):
                        next_sent = cand_next

                context = trim_left_context(
                    sanitize_condition_text(prev_sent, 0), left_context_max_chars
                )
                raw_ctx = prev_sent

                right_context = ""
                if next_sent and _hash_fraction(
                    "right_ctx", (reading, sentence), seed
                ) < right_context_ratio:
                    right_context = trim_right_context(
                        sanitize_condition_text(next_sent, 0), right_context_max_chars
                    )

                if (context or right_context) and _hash_fraction(
                    "empty_ctx", (context, reading, sentence), seed
                ) < empty_context_ratio:
                    context = ""
                    right_context = ""
                    raw_ctx = ""

                pair: dict[str, str] = {
                    "context": context,
                    "input": reading,
                    "output": sentence,
                    "_raw_context": raw_ctx,
                    "_source_loc": str(path),
                }
                if right_context:
                    pair["right_context"] = right_context
                    stats["right_context_kept"] += 1
                pairs.append(pair)
                stats["kept"] += 1
                if not context:
                    stats["empty_context_kept"] += 1
                prev_clean = sentence

    return pairs, stats


def load_jsonl_pairs_with_stats(
    path: Path,
    *,
    min_chars: int = 5,
    max_chars: int = 120,
    left_context_max_chars: int | None = DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    right_context_max_chars: int | None = DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
    empty_context_ratio: float = 0.0,
    exclude: Sequence[str] = (),
    seed: int = 42,
) -> tuple[list[dict[str, str]], dict[str, int]]:
    """Load and normalize existing JSONL pairs and return per-file drop stats."""
    exclude_raw = [w for w in exclude if w]
    exclude_kata = [hiragana_to_katakana(w) for w in exclude_raw]

    stats = {
        "files": 1,
        "read": 0,
        "kept": 0,
        "empty": 0,
        "too_short": 0,
        "too_long": 0,
        "lost_math": 0,
        "bad_encoding": 0,
        "invalid_output": 0,
        "code_or_url": 0,
        "mostly_english": 0,
        "excluded": 0,
    }
    pairs: list[dict[str, str]] = []
    with path.open(encoding="utf-8-sig") as f:
        for line_no, line in enumerate(f, start=1):
            line = line.strip()
            if not line:
                continue
            stats["read"] += 1
            obj = json.loads(line)
            output = str(obj.get("output", "")).strip()
            reading = normalize_reading_for_zenz(str(obj.get("input", ""))).strip()
            if not output or not reading:
                stats["empty"] += 1
                continue
            reason = should_drop_sentence(output, min_chars=min_chars, max_chars=max_chars)
            if reason is not None:
                stats[reason] += 1
                continue
            raw_ctx = str(obj.get("context", "") or "")
            raw_right = str(obj.get("right_context", "") or "")
            if "\ufffd" in reading or "\ufffd" in raw_ctx or "\ufffd" in raw_right:
                stats["bad_encoding"] += 1
                continue
            if _matches_exclude((output, raw_ctx, raw_right, reading), exclude_raw, exclude_kata):
                stats["excluded"] += 1
                continue
            context = trim_left_context(
                sanitize_condition_text(raw_ctx, 0), left_context_max_chars
            )
            right_context = trim_right_context(
                sanitize_condition_text(raw_right, 0), right_context_max_chars
            )
            effective_raw_ctx = raw_ctx
            if (context or right_context) and _hash_fraction(
                "empty_ctx", (context, reading, output), seed
            ) < empty_context_ratio:
                context = ""
                right_context = ""
                effective_raw_ctx = ""
            pair: dict[str, str] = {
                "context": context,
                "input": reading,
                "output": output,
                "_raw_context": effective_raw_ctx,
                "_source_loc": f"{path}:{line_no}",
            }
            if right_context:
                pair["right_context"] = right_context
            for field in ("profile", "topic", "style", "settings"):
                val = str(obj.get(field, "") or "").strip()
                if val:
                    pair[field] = val
            pairs.append(pair)
            stats["kept"] += 1
    return pairs, stats


def load_jsonl_pairs(
    path: Path,
    *,
    min_chars: int = 5,
    max_chars: int = 120,
    left_context_max_chars: int | None = DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    right_context_max_chars: int | None = DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
    empty_context_ratio: float = 0.0,
    exclude: Sequence[str] = (),
    seed: int = 42,
) -> list[dict[str, str]]:
    """Load and normalize existing JSONL pairs (general sample or owner log pairs)."""
    pairs, _ = load_jsonl_pairs_with_stats(
        path,
        min_chars=min_chars,
        max_chars=max_chars,
        left_context_max_chars=left_context_max_chars,
        right_context_max_chars=right_context_max_chars,
        empty_context_ratio=empty_context_ratio,
        exclude=exclude,
        seed=seed,
    )
    return pairs


def load_hard_cases(
    path: Path,
    *,
    left_context_max_chars: int | None = DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    right_context_max_chars: int | None = DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
    exclude: Sequence[str] = (),
) -> list[dict[str, str]]:
    """Load hand-written hard cases from TSV or JSONL."""
    exclude_raw = [w for w in exclude if w]
    exclude_kata = [hiragana_to_katakana(w) for w in exclude_raw]

    if path.suffix.lower() == ".jsonl":
        return load_jsonl_pairs(
            path,
            min_chars=1,
            max_chars=0,
            left_context_max_chars=left_context_max_chars,
            right_context_max_chars=right_context_max_chars,
            exclude=exclude_raw,
        )
    pairs: list[dict[str, str]] = []
    for row in load_japanese_testset(path):
        reading = normalize_reading_for_zenz(row.reading)
        if validate_training_output(row.expected) is not None:
            continue
        if _matches_exclude(
            (row.expected, row.context, row.right_context, reading),
            exclude_raw,
            exclude_kata,
        ):
            continue
        pair: dict[str, str] = {
            "context": trim_left_context(
                sanitize_condition_text(row.context, 0), left_context_max_chars
            ),
            "input": reading,
            "output": row.expected,
            "_raw_context": row.context,
            "_source_loc": f"{path}:{row.line_no}",
        }
        if row.right_context:
            pair["right_context"] = trim_right_context(
                sanitize_condition_text(row.right_context, 0), right_context_max_chars
            )
        pairs.append(pair)
    return pairs


def mix_sources(
    buckets: dict[str, list[dict[str, str]]],
    weights: dict[str, float],
    *,
    seed: int = 42,
    max_total: int | None = None,
) -> tuple[list[dict[str, str]], dict[str, int]]:
    """Deterministically mix non-empty buckets according to target weights."""
    active = {k: list(v) for k, v in buckets.items() if v and weights.get(k, 0.0) > 0}
    if not active:
        return [], {}
    if len(active) == 1:
        name, items = next(iter(active.items()))
        rng = random.Random(seed)
        rng.shuffle(items)
        if max_total is not None:
            items = items[:max_total]
        return items, {name: len(items)}

    weight_sum = sum(weights[k] for k in active)
    norm_w = {k: weights[k] / weight_sum for k in active}

    max_feasible = min(len(items) / norm_w[k] for k, items in active.items())
    total = int(max_feasible)
    if max_total is not None:
        total = min(total, max_total)

    rng = random.Random(seed)
    mixed: list[dict[str, str]] = []
    counts: dict[str, int] = {}
    for name in sorted(active):
        items = active[name]
        rng.shuffle(items)
        take = (
            min(len(items), max(1, round(total * norm_w[name])))
            if total > 0
            else len(items)
        )
        chosen = items[:take]
        mixed.extend(chosen)
        counts[name] = len(chosen)

    rng.shuffle(mixed)
    return mixed, counts


def dedupe_and_split(
    pairs: Iterable[dict[str, str]], *, check_percent: int = 5
) -> tuple[
    list[dict[str, str]],
    list[dict[str, str]],
    list[str],
    list[str],
    list[str],
    list[str],
    int,
]:
    """Deduplicate pairs and split stably on (input, output) only.

    Returns (train, check, train_raw_ctx, check_raw_ctx, train_locs, check_locs, dupes).
    Internal "_*" metadata keys are stripped from output dicts.
    """
    seen: set[tuple[str, ...]] = set()
    train: list[dict[str, str]] = []
    check: list[dict[str, str]] = []
    train_raw_ctx: list[str] = []
    check_raw_ctx: list[str] = []
    train_locs: list[str] = []
    check_locs: list[str] = []
    dupes = 0

    for raw_pair in pairs:
        raw_ctx = raw_pair.get("_raw_context", "")
        src_loc = raw_pair.get("_source_loc", "")
        pair = {k: v for k, v in raw_pair.items() if not k.startswith("_")}
        key = tuple(
            pair.get(k, "")
            for k in (
                "context",
                "right_context",
                "profile",
                "topic",
                "style",
                "settings",
                "input",
                "output",
            )
        )
        if key in seen:
            dupes += 1
            continue
        seen.add(key)

        bucket = (
            int(
                hashlib.sha1(
                    json.dumps(
                        (pair["input"], pair["output"]),
                        ensure_ascii=False,
                    ).encode("utf-8")
                ).hexdigest(),
                16,
            )
            % 100
        )
        if bucket < check_percent:
            check.append(pair)
            check_raw_ctx.append(raw_ctx)
            check_locs.append(src_loc)
        else:
            train.append(pair)
            train_raw_ctx.append(raw_ctx)
            train_locs.append(src_loc)

    return train, check, train_raw_ctx, check_raw_ctx, train_locs, check_locs, dupes


def _parse_mix_ratios(raw: str) -> dict[str, float]:
    parts = [float(x.strip()) for x in raw.split(",")]
    if len(parts) != 3 or any(x < 0 for x in parts) or sum(parts) <= 0:
        raise ValueError(
            "--mix-ratios must be 3 non-negative comma-separated numbers: general,corpus,field"
        )
    return {"general": parts[0], "corpus": parts[1], "field": parts[2]}


def _merge_stats(target: dict[str, int], delta: dict[str, int]) -> None:
    for k, v in delta.items():
        target[k] = target.get(k, 0) + v


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--corpus-dir", type=Path, help="Owner writing (.txt, .tex)")
    ap.add_argument(
        "--owner-jsonl",
        type=Path,
        action="append",
        default=[],
        help="Owner JSONL pairs (e.g. log_to_pairs.py train.jsonl and check.jsonl) to feed into the owner corpus bucket (repeatable)",
    )
    ap.add_argument(
        "--owner-jsonl-min-chars",
        type=int,
        default=DEFAULT_OWNER_JSONL_MIN_CHARS,
        help=f"Min output length for --owner-jsonl rows (default {DEFAULT_OWNER_JSONL_MIN_CHARS})",
    )
    ap.add_argument("--field-dir", type=Path, help="Field-specific text (.txt, .tex)")
    ap.add_argument("--general-dir", type=Path, help="General Japanese text (.txt, .tex)")
    ap.add_argument("--general-jsonl", type=Path, help="Pre-paired general Japanese JSONL")
    ap.add_argument("--hard-cases", type=Path, help="Hand-written hard cases (TSV or JSONL)")
    ap.add_argument("--personal-dict", type=Path, help="Mozc personal.tsv user dictionary")
    ap.add_argument("--exclude", type=Path, help="Excluded words file (one word per line)")
    ap.add_argument(
        "--testset",
        type=Path,
        action="append",
        default=[],
        help="Evaluation TSV (testset.tsv / general.tsv) for strict overlap check (repeatable, required unless --no-testset-check)",
    )
    ap.add_argument(
        "--no-testset-check",
        action="store_true",
        help="Explicitly skip train/test overlap checking (prints a warning)",
    )
    ap.add_argument(
        "--drop-overlaps",
        action="store_true",
        help="Drop rows that overlap --testset and print how many were dropped (off by default; default stops the run)",
    )
    ap.add_argument(
        "--min-overlap-chars",
        type=int,
        default=DEFAULT_MIN_OVERLAP_CHARS,
        help=f"Min canonical length for bidirectional overlap containment (default {DEFAULT_MIN_OVERLAP_CHARS})",
    )
    ap.add_argument(
        "--check-clause-overlap",
        action="store_true",
        help="Also check clauses split at 、/，/, against test sets (off by default)",
    )
    ap.add_argument(
        "--force",
        action="store_true",
        help="Allow overwriting existing train.jsonl / check.jsonl in --out-dir",
    )
    ap.add_argument("--out-dir", type=Path, required=True)
    ap.add_argument(
        "--mix-ratios",
        default="0.70,0.20,0.10",
        help="Target mix weights for general,corpus,field (default 0.70,0.20,0.10)",
    )
    ap.add_argument("--max-total", type=int, default=None, help="Optional cap on mixed pairs")
    ap.add_argument("--min-chars", type=int, default=5)
    ap.add_argument("--max-chars", type=int, default=120)
    ap.add_argument(
        "--left-context-max-chars",
        type=int,
        default=DEFAULT_LEFT_CONTEXT_MAX_CHARS,
        help=f"Max left-context chars (default {DEFAULT_LEFT_CONTEXT_MAX_CHARS}; <0 for unlimited)",
    )
    ap.add_argument(
        "--right-context-max-chars",
        type=int,
        default=DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
        help=f"Max right-context chars (default {DEFAULT_RIGHT_CONTEXT_MAX_CHARS}; <0 for unlimited)",
    )
    ap.add_argument(
        "--right-context-ratio",
        type=float,
        default=DEFAULT_RIGHT_CONTEXT_RATIO,
        help=f"Share of examples carrying up to --right-context-max-chars of v3.2 right context (default {DEFAULT_RIGHT_CONTEXT_RATIO}; 0 to disable)",
    )
    ap.add_argument(
        "--empty-context-ratio",
        type=float,
        default=0.20,
        help="Share of examples kept with empty context (default 0.20)",
    )
    ap.add_argument("--check-percent", type=int, default=5)
    ap.add_argument("--seed", type=int, default=42)
    args = ap.parse_args(argv)

    if not args.testset and not args.no_testset_check:
        print(
            "ERROR: --testset is required to guard against test-set leakage "
            "(pass --no-testset-check only when intentionally skipping).",
            file=sys.stderr,
        )
        return 2

    if args.no_testset_check and not args.testset:
        print(
            "WARNING: --no-testset-check set; skipping train/test overlap verification.",
            file=sys.stderr,
        )

    if not any([
        args.corpus_dir,
        args.owner_jsonl,
        args.field_dir,
        args.general_dir,
        args.general_jsonl,
        args.hard_cases,
    ]):
        ap.error(
            "Provide at least one input source (--corpus-dir, --owner-jsonl, "
            "--field-dir, --general-dir, --general-jsonl, or --hard-cases)"
        )

    if not args.force:
        for fname in ("train.jsonl", "check.jsonl"):
            existing = args.out_dir / fname
            if existing.exists():
                print(
                    f"ERROR: refusing to overwrite existing file {existing} (pass --force or use a separate --out-dir).",
                    file=sys.stderr,
                )
                return 1

    weights = _parse_mix_ratios(args.mix_ratios)
    exclude: list[str] = []
    if args.exclude:
        exclude = [
            w.strip()
            for w in args.exclude.read_text(encoding="utf-8-sig").splitlines()
            if w.strip() and not w.lstrip().startswith("#")
        ]

    left_limit = None if args.left_context_max_chars < 0 else args.left_context_max_chars
    right_limit = None if args.right_context_max_chars < 0 else args.right_context_max_chars

    buckets: dict[str, list[dict[str, str]]] = {"general": [], "corpus": [], "field": []}
    source_stats: dict[str, dict[str, int]] = {}
    owner_jsonl_stats: dict[str, int] = {}
    general_jsonl_stats: dict[str, int] = {}
    hard_pairs: list[dict[str, str]] = []

    needs_sudachi = any([args.corpus_dir, args.field_dir, args.general_dir])
    personal_loaded = 0
    if needs_sudachi:
        with SudachiReadingExtractor(args.personal_dict) as extractor:
            personal_loaded = extractor.personal_entries_loaded
            for name, dir_path in (
                ("corpus", args.corpus_dir),
                ("field", args.field_dir),
                ("general", args.general_dir),
            ):
                if dir_path is None:
                    continue
                if not dir_path.is_dir():
                    print(f"ERROR: directory not found: {dir_path}", file=sys.stderr)
                    return 1
                extracted, st = extract_pairs_from_dir(
                    dir_path,
                    extractor,
                    min_chars=args.min_chars,
                    max_chars=args.max_chars,
                    left_context_max_chars=left_limit,
                    right_context_max_chars=right_limit,
                    right_context_ratio=args.right_context_ratio,
                    empty_context_ratio=args.empty_context_ratio,
                    exclude=exclude,
                    seed=args.seed,
                )
                buckets[name].extend(extracted)
                source_stats[name] = st

    for owner_path in args.owner_jsonl:
        loaded, st = load_jsonl_pairs_with_stats(
            owner_path,
            min_chars=args.owner_jsonl_min_chars,
            max_chars=args.max_chars,
            left_context_max_chars=left_limit,
            right_context_max_chars=right_limit,
            empty_context_ratio=args.empty_context_ratio,
            exclude=exclude,
            seed=args.seed,
        )
        buckets["corpus"].extend(loaded)
        _merge_stats(owner_jsonl_stats, st)

    if args.general_jsonl:
        loaded, st = load_jsonl_pairs_with_stats(
            args.general_jsonl,
            min_chars=args.min_chars,
            max_chars=args.max_chars,
            left_context_max_chars=left_limit,
            right_context_max_chars=right_limit,
            empty_context_ratio=args.empty_context_ratio,
            exclude=exclude,
            seed=args.seed,
        )
        buckets["general"].extend(loaded)
        _merge_stats(general_jsonl_stats, st)

    if args.hard_cases:
        hard_pairs = load_hard_cases(
            args.hard_cases,
            left_context_max_chars=left_limit,
            right_context_max_chars=right_limit,
            exclude=exclude,
        )

    mixed, mix_counts = mix_sources(
        buckets, weights, seed=args.seed, max_total=args.max_total
    )
    combined = mixed + hard_pairs
    (
        train,
        check,
        train_raw_ctx,
        check_raw_ctx,
        train_locs,
        check_locs,
        dupes,
    ) = dedupe_and_split(combined, check_percent=args.check_percent)

    overlaps_dropped = 0
    if args.testset:
        try:
            combined_pairs = train + check
            combined_ctx = train_raw_ctx + check_raw_ctx
            combined_locs = train_locs + check_locs
            if args.drop_overlaps:
                matches = find_testset_overlaps(
                    combined_pairs,
                    args.testset,
                    min_overlap_chars=args.min_overlap_chars,
                    check_clauses=args.check_clause_overlap,
                    raw_contexts=combined_ctx,
                    source_locations=combined_locs,
                )
                bad_indices = {m.pair_index for m in matches}
                overlaps_dropped = len(bad_indices)
                n_train = len(train)
                train = [p for i, p in enumerate(train) if i not in bad_indices]
                check = [
                    p for j, p in enumerate(check) if (n_train + j) not in bad_indices
                ]
                train_raw_ctx = [
                    c for i, c in enumerate(train_raw_ctx) if i not in bad_indices
                ]
                check_raw_ctx = [
                    c for j, c in enumerate(check_raw_ctx) if (n_train + j) not in bad_indices
                ]
                train_locs = [
                    loc for i, loc in enumerate(train_locs) if i not in bad_indices
                ]
                check_locs = [
                    loc for j, loc in enumerate(check_locs) if (n_train + j) not in bad_indices
                ]
                assert_no_testset_overlap(
                    train + check,
                    args.testset,
                    min_overlap_chars=args.min_overlap_chars,
                    check_clauses=args.check_clause_overlap,
                    raw_contexts=train_raw_ctx + check_raw_ctx,
                    source_locations=train_locs + check_locs,
                )
            else:
                matches = find_testset_overlaps(
                    combined_pairs,
                    args.testset,
                    min_overlap_chars=args.min_overlap_chars,
                    check_clauses=args.check_clause_overlap,
                    raw_contexts=combined_ctx,
                    source_locations=combined_locs,
                )
                if matches:
                    raise TestsetOverlapError(
                        _resolve_overlap_locations(matches, combined_pairs)
                    )
        except (TestsetOverlapError, ValueError) as exc:
            print(f"ERROR: {exc}", file=sys.stderr)
            return 2

    _ensure_out_dir(args.out_dir)
    _write_owner_only_jsonl(args.out_dir, "train.jsonl", train)
    _write_owner_only_jsonl(args.out_dir, "check.jsonl", check)

    total_written = len(train) + len(check)
    empty_ctx_total = sum(1 for r in (train + check) if not r.get("context"))
    right_ctx_total = sum(1 for r in (train + check) if r.get("right_context"))
    total_enc_errors = sum(st["encoding_errors"] for st in source_stats.values())

    print(f"Personal dictionary entries loaded: {personal_loaded}")
    for name, st in source_stats.items():
        print(
            f"Source [{name}]: files={st['files']} enc_err={st['encoding_errors']} "
            f"sentences={st['sentences_seen']} kept={st['kept']} "
            f"dropped(short={st['too_short']}, long={st['too_long']}, "
            f"math={st['lost_math']}, bad_enc={st['bad_encoding']}, "
            f"invalid={st['invalid_output']}, code={st['code_or_url']}, "
            f"en={st['mostly_english']}, excl={st['excluded']})"
        )
    if owner_jsonl_stats:
        st = owner_jsonl_stats
        print(
            f"Source [owner_jsonl]: files={st['files']} read={st['read']} kept={st['kept']} "
            f"dropped(short={st['too_short']}, long={st['too_long']}, "
            f"bad_enc={st['bad_encoding']}, invalid={st['invalid_output']}, "
            f"code={st['code_or_url']}, en={st['mostly_english']}, excl={st['excluded']})"
        )
    if general_jsonl_stats:
        st = general_jsonl_stats
        print(
            f"Source [general_jsonl]: files={st['files']} read={st['read']} kept={st['kept']} "
            f"dropped(short={st['too_short']}, long={st['too_long']}, "
            f"bad_enc={st['bad_encoding']}, invalid={st['invalid_output']}, "
            f"code={st['code_or_url']}, en={st['mostly_english']}, excl={st['excluded']})"
        )
    print(
        f"Mixed counts: {mix_counts}, hard_cases={len(hard_pairs)}, "
        f"duplicates_dropped={dupes}, overlaps_dropped={overlaps_dropped}"
    )
    if args.drop_overlaps and args.testset:
        print(f"Dropped {overlaps_dropped} overlapping pair(s) via --drop-overlaps")
    print(
        f"Empty-context rows: {empty_ctx_total}/{total_written} "
        f"| Right-context rows: {right_ctx_total}/{total_written} "
        f"| Testsets checked: {len(args.testset)}"
        + (" (0 overlaps remaining)" if args.testset else " (SKIPPED via --no-testset-check)")
    )
    if total_enc_errors > 0:
        print(
            f"WARNING: skipped {total_enc_errors} non-UTF-8 file(s) due to encoding errors (see warnings above)"
        )
    print(
        f"Wrote {len(train)} to {args.out_dir / 'train.jsonl'}, "
        f"{len(check)} to {args.out_dir / 'check.jsonl'}"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
