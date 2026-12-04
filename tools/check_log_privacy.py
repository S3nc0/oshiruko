#!/usr/bin/env python3
"""Check that no log line in the IME can print typed text.

Scans every log statement under src/ (LOG, DLOG, PLOG, VLOG, VLOG_IF,
MOZC_VLOG, MOZC_DVLOG, the ABSL_ forms, NSLog and os_log; any severity, any
--v level) and fails when the values it prints, with comments and string
literals removed, name something that can hold typed text: keys, values,
candidates, segments, preedit, readings, surrounding text, window titles,
dictionary names, whole commands or DebugString() dumps. Sizes, types, ids,
counts and protobuf enum names are fine.

Not scanned: third-party code, tests, and the directories in SKIPPED_DIRS,
which are not built for macOS. ALLOWED lists, with the reason, the few lines
that print such text but cannot run in a shipped binary: build tools that only
run while the package is built, and developer and test tools that are not in
it. An ALLOWED entry must match exactly one log line (or the number in
ALLOWED_MATCHES); a stale entry makes the check fail, so the list stays
current.

This is a pattern check, not a proof: a new variable with an unusual name can
slip past it. Runtime tests at --v=2 cover the main paths: the input flow test
(VerboseLogsHoldNoTypedText), session_english_test, renderer_server_test and
user_dictionary_importer_test.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "src"
EXTENSIONS = {".cc", ".h", ".mm", ".m"}

# Entries that match more than one statement, with the number they match.
ALLOWED_MATCHES: dict[tuple[str, str], int] = {
    ("src/session/random_keyevents_generator.cc", "MOZC_VLOG(1) << input"): 2,
}

# Not built for the macOS package.
SKIPPED_DIRS = (
    "src/third_party/",
    "src/android/",
    "src/ios/",
    "src/win32/",
    "src/renderer/win32/",
    "src/unix/",
    "src/testing/",
    "src/bazel/",
    "src/base/win32/",
    "src/gui/base/msime_user_dictionary_importer.cc",
)
SKIPPED_FILE = re.compile(
    r"(_test\.(cc|mm|h)|_test_util\.(cc|h)|_test_lib\.(cc|h)|_test_base\.(cc|h)"
    r"|_benchmark\.cc|_mock\.h|test_util\.(cc|h)|test_peer\.h)$"
)

# (path, a piece of the statement text) -> reason. Only lines that cannot run
# in a shipped binary (build tools, developer and test tools) belong here; a
# shipped line prints sizes, ids or enum names instead. Each piece must match
# exactly one flagged statement in that file.
ALLOWED: dict[tuple[str, str], str] = {
    # Build tools that read dictionary and rule files, never typing.
    ("src/dictionary/text_dictionary_loader.cc", "same key-value"): "dictionary build input",
    ("src/dictionary/text_dictionary_loader.cc", "Cannot find the value"): "dictionary build input",
    ("src/rewriter/gen_emoticon_rewriter_data.cc", "Ignore extra columns"): "build tool",
    ("src/rewriter/gen_symbol_rewriter_dictionary_main.cc", "skip line"): "build tool",
    ("src/rewriter/gen_symbol_rewriter_dictionary_main.cc", "already inserted"): "build tool",
    ("src/rewriter/gen_symbol_rewriter_dictionary_main.cc", "is not defined in sorting map"): "build tool",
    ("src/rewriter/gen_usage_rewriter_dictionary_main.cc", '"key:["'): "build tool",
    ("src/rewriter/gen_usage_rewriter_dictionary_main.cc", '"value:["'): "build tool",
    ("src/prediction/gen_suggestion_filter_main.cc", '"Safe word, "'): "build tool",
    # Developer command-line tools: print what the developer typed into them.
    ("src/data_manager/dataset_writer_main.cc", '"Writing " << input.name'): "build tool, data file names",
    ("src/converter/quality_regression_main.cc", "Failed to convert"): "developer tool, fixed test data",
    ("src/session/session_client_main.cc", "LOG(INFO) << command"): "developer tool",
    ("src/session/session_client_main.cc", '"cannot parse: " << line'): "developer tool",
    ("src/session/random_keyevents_generator.cc", "MOZC_VLOG(1) << input"): "random keys for stress tests, two lines",
    ("src/session/session_handler_tool.cc", "String type value should be quoted"): "test script field",
}

# MOZC_CANDIDATE_LOG is not here: it appends to a debug string inside the
# candidate (debug builds only) and writes no log.
MACRO = re.compile(
    r"\b(?:MOZC_VLOG|MOZC_DVLOG|VLOG_IF|DVLOG_IF|VLOG|DVLOG|LOG_IF|DLOG_IF"
    r"|LOG_FIRST_N|LOG_EVERY_N|DLOG|PLOG|DPLOG|LOG"
    r"|ABSL_LOG_IF|ABSL_VLOG|ABSL_DLOG|ABSL_PLOG|ABSL_LOG"
    r"|NSLog|os_log\w*)\s*\("
)
# printf-style calls: the values follow the format string.
PRINTF_STYLE = re.compile(r"\b(?:NSLog|os_log\w*)\s*\(")
# Names that can hold typed text, the text around the cursor or candidates.
RISKY = re.compile(
    r"\b(?:key|keys|value|values|content_key|content_value|candidate|candidates"
    r"|cand|segment|segments|seg|preedit|text|preceding_text|following_text"
    r"|surrounding_text|composition|reading|word|words|surface|input|output"
    r"|command|lattice|line|query|entry|node|compound_node|new_node|history"
    r"|DebugString|Utf8DebugString|ShortDebugString|ToString|conversion_key"
    r"|request_key|prev|cur|composer|event|context|string|str|result"
    r"|committed|commit_text|BytesToHexString|reason|ucs2|dictionary_name"
    r"|window_name|window_owner|window_title)\b"
    # Any name that ends in one of these, such as segments_key or cvalue.
    r"|\b\w*(?:key|value|text|reading|preedit|candidate|word)s?\b"
    # Or starts with one, such as key_code or preedit_str.
    r"|\b(?:key|value|text|reading|preedit|candidate|word)s?_\w+"
    # A name field reached through a pointer, such as a dictionary's name.
    r"|->name\b"
)
# Harmless uses: sizes, types, enums, ids, counts.
SAFE = re.compile(
    r"(?:\b\w+(?:\(\))?(?:\.|->))*\w+(?:\(\))?(?:\.|->)"
    r"(?:size|length|type|empty|id|lid|rid|status|attributes|category|mode"
    r"|special_key|modifier_keys|\w*(?:cost|_id|_size|_count|_index|_type|_method))"
    r"\b(?:\(\))?"
    r"|\bUtil::CharsLen\((?:[^()]|\((?:[^()]|\([^()]*\))*\))*\)"
    # A protobuf enum name, such as KeyEvent::SpecialKey_Name(x).
    r"|\b\w+_Name\([^()]*\)"
    # A plain name for a size, count or id, such as key_size, also as a member such as value_size_.
    r"|\b\w+_(?:size|count|index|id|ids|type|bytes|chars|len|length"
    r"|filename)_?\b"
    r"|\bDescribe\w+ForLog\([^;]*?\)\s*(?=<<|;|$)"
    r"|\bstrerror\([^()]*\)"
    r"|\b\w+\.block_size\(\)"
)
CHAR_LITERAL = re.compile(r"'(?:\\[^']{1,8}|[^'\\\n]{1,4})'")


def strip_comments_and_strings(code: str) -> str:
    out = []
    i, n = 0, len(code)
    while i < n:
        c = code[i]
        if code.startswith("//", i):
            j = code.find("\n", i)
            i = n if j < 0 else j
        elif code.startswith("/*", i):
            j = code.find("*/", i + 2)
            # Keep the newlines, so the line numbers after it stay right.
            out.append(re.sub(r"[^\n]", " ", code[i : (n if j < 0 else j + 2)]))
            i = n if j < 0 else j + 2
        elif c == "'" and CHAR_LITERAL.match(code, i):
            j = CHAR_LITERAL.match(code, i).end()
            out.append("''")
            i = j
        elif c == '"':
            # A raw string R"(...)" is treated as a normal one; none hold ';'.
            q = c
            j = i + 1
            while j < n and code[j] != q:
                j += 2 if code[j] == "\\" else 1
            out.append(q + q)
            i = j + 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


def statements(text: str):
    """Yields (line number, raw statement, statement without literals)."""
    stripped = strip_comments_and_strings(text)
    # Map positions in `stripped` back to lines in `text` by re-walking: the
    # stripping keeps newlines outside literals, which is enough for lines.
    for m in MACRO.finditer(stripped):
        start = m.start()
        # Skip the macro's own definition and other macro-name uses.
        before = stripped[max(0, start - 20) : start]
        if before.rstrip().endswith("#define") or before.endswith("::"):
            continue
        end = stripped.find(";", m.end())
        if end < 0:
            continue
        line = stripped.count("\n", 0, start) + 1
        yield line, stripped[start : end + 1]


def raw_statement(text: str, line: int) -> str:
    lines = text.splitlines()
    out = []
    for i in range(line - 1, min(len(lines), line + 8)):
        out.append(lines[i].strip())
        if lines[i].rstrip().endswith(";"):
            break
    return " ".join(out)


def risky_part(stmt: str) -> str | None:
    if PRINTF_STYLE.match(stmt):
        # Look only at the values after the format string.
        pos = stmt.find(",")
    else:
        # Look only at what is streamed (after the first "<<").
        pos = stmt.find("<<")
    if pos < 0:
        return None
    body = SAFE.sub(" ", stmt[pos:])
    m = RISKY.search(body)
    return m.group(0) if m else None


def scan(root: Path) -> tuple[list[str], set[tuple[str, str]]]:
    problems = []
    used: dict[tuple[str, str], int] = {}
    for path in sorted(root.rglob("*")):
        if path.suffix not in EXTENSIONS or not path.is_file():
            continue
        rel = path.relative_to(root.parent).as_posix()
        if rel.startswith(SKIPPED_DIRS) or SKIPPED_FILE.search(rel):
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for line, stmt in statements(text):
            name = risky_part(stmt)
            if name is None:
                continue
            raw = raw_statement(text, line)
            hits = [k for k in ALLOWED if k[0] == rel and k[1] in raw]
            if hits:
                for hit in hits:
                    used[hit] = used.get(hit, 0) + 1
                continue
            problems.append(f"{rel}:{line}: prints '{name}': {raw[:160]}")
    for (path, piece), count in sorted(used.items()):
        expected = ALLOWED_MATCHES.get((path, piece), 1)
        if count != expected:
            problems.append(
                f"{path}: ALLOWED piece matches {count} log lines, not "
                f"{expected}: {piece}")
    return problems, set(used)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=SRC)
    args = parser.parse_args()
    problems, used = scan(args.root)
    stale = [] if args.root != SRC else sorted(set(ALLOWED) - used)
    for p in problems:
        print(p)
    for path, piece in stale:
        print(f"{path}: ALLOWED entry no longer matches a log line: {piece}")
    if problems or stale:
        print(
            f"FAIL: {len(problems)} log line(s) may print typed text, "
            f"{len(stale)} stale allow-list entr(y/ies). Print sizes, ids or "
            "types instead (see src/session/command_log.h), or add the line "
            "to ALLOWED in tools/check_log_privacy.py with the reason."
        )
        return 1
    print("log privacy: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
