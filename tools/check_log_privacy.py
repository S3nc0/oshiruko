#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Check that no log line in the IME can print typed text.

Scans every log statement under src/ (LOG, DLOG, PLOG, VLOG, VLOG_IF,
MOZC_VLOG, MOZC_DVLOG, the ABSL_ forms, NSLog and os_log; any severity, any
--v level) with comments and string literals removed, in two passes:

1. Names. The statement fails when the values it prints name something that
   can hold typed text: keys, values, candidates, segments, preedit, readings,
   surrounding text, window titles, dictionary names, whole commands or
   DebugString() dumps (RISKY).
2. Types. Every printed value must be shown to be safe: a literal, a constant,
   a size, id, count or enum name (SAFE), or a variable whose declaration in
   the file or its header has a number, bool or reviewed type
   (REVIEWED_TYPES). A value of a string-like type (std::string, string_view,
   char, NSString, QString and similar) fails whatever its name, and so does a
   value whose type the check cannot see (an undeclared name, auto, a class,
   a call or member). The declared type is tested first. File paths, IPC
   names, versions and the bundle id (PATH_NAME) are the one kind of string
   that may be printed, since the program or the OS chooses them, and only
   when the whole name is such a word or ends in "_" and one (`path`,
   `user_profile_dir`, `lock_name`; not `profile` or `email_address`). `*p`
   is the pointed-to type, so `*config` of a `Config*` is not a number, and
   in NSLog and os_log no object pointer (nor `id`) is, because %@ prints its
   description; a string pointer there (`NSString *`, `const char *`) is a
   string, so a path name may be printed. Bytes (`uint8_t`, `UInt8` and the
   like) are text: << prints a byte as a character and a pointer to bytes as
   a C string (a cast to a number does not help: the code is the text).
   Everything else needs an entry in ALLOWED_OPERANDS with the reason.

Not scanned: third-party code, tests, the directories in SKIPPED_DIRS,
which are not built for macOS, and the CHECK family. CHECK, CHECK_EQ (and the
other CHECK_xx forms), CHECK_OK and QCHECK print their operands and streamed
text when they fail, in release builds too (into the crash log); the DCHECK
forms do so in debug builds. Never pass typed text to them.

ALLOWED lists, with the reason, the few lines that print such text but cannot
run in a shipped binary: build tools that only run while the package is built,
and developer and test tools that are not in it. An ALLOWED entry must match
exactly one log line (or the number in ALLOWED_MATCHES); a stale entry makes
the check fail, so the list stays current.

This is a pattern check, not a proof: it reads declarations with regular
expressions, not a compiler, so a string that hides behind a numeric-looking
declaration or a status built from typed text can slip past it. Runtime tests
at --v=2 cover the main paths: the input flow test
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

# (path, printed value as written, spaces collapsed) -> reason. Values that pass
# pass 1 but that pass 2 cannot show to be safe, read one by one. Any number of
# log lines in that file may print the value; an entry that matches none makes
# the check fail.
ALLOWED_OPERANDS: dict[tuple[str, str], str] = {
    # Statuses, OS errors and exception names: fixed text from the program
    # or the OS.
    ("src/base/file_util.cc", "s"): "absl::Status of a file operation",
    ("src/rewriter/user_segment_history_rewriter.cc", "s"): "absl::Status of a file operation",
    ("src/rewriter/typing_log_writer.cc", "remove_error.message()"): "std::error_code text from the OS",
    ("src/session/zenz_client_factory.cc", "e.what()"): "std::exception text from the library",
    ("src/client/client.cc", "client->GetLastIPCError()"): "IPC error enum",
    ("src/ipc/mach_ipc.cc", "GetBootstrapError(kr)"): "fixed text for a Mach error code",
    ("src/ipc/mach_ipc.cc", "launch_data_get_type(job)"): "launchd type enum",
    ("src/ipc/mach_ipc.cc", "launch_data_get_integer(pid_data)"): "process id",
    ("src/mac/mozc_imk_input_controller.mm", "[[exception name] UTF8String]"):
        "NSException name such as NSRangeException, not its reason",
    ("src/mac/mozc_imk_input_controller.mm",
     '[[NSString stringWithFormat:@"", NSStringFromClass([server class]), '
     'NSStringFromClass([delegate class]), NSStringFromClass([inputClient class])] '
     'UTF8String]'): "class names",
    # Names chosen by the program: IPC, ports, events, locks, sections, data.
    ("src/ipc/ipc.cc", "name"): "IPC server name",
    ("src/ipc/mach_ipc.cc", "name"): "Mach port name",
    ("src/ipc/mach_ipc.cc", "name_"): "Mach port name",
    ("src/ipc/named_event.cc", "name"): "named event name",
    ("src/ipc/unix_ipc.cc", "server_address"):
        "socket path the program builds from the IPC key",
    ("src/ipc/ipc_path_manager.cc", "name[i]"): "one character of the IPC key, hex",
    ("src/base/process_mutex.cc", "message"): "lock file text the program writes (IPC key, window info)",
    ("src/client/client.cc", "mode"): "tool name chosen by the program, such as config_dialog",
    ("src/client/client.cc", "arg"): "tool arguments; every caller passes \"\"",
    ("src/client/server_launcher.cc", "flags"): "server flags from a file the program writes",
    ("src/client/client.cc", "Version::GetMozcVersion()"): "version number",
    ("src/renderer/renderer_client.cc", "Version::GetMozcVersion()"): "version number",
    ("src/renderer/renderer_client.cc", "client->GetServerProductVersion()"): "version number",
    ("src/renderer/renderer_client.cc", "client->GetServerProtocolVersion()"): "version number",
    ("src/dictionary/user_pos.cc", "pos"): "part-of-speech name from the built-in table",
    ("src/dictionary/file/codec.cc", "name"): "dictionary file section name",
    ("src/dictionary/file/codec.cc", "absl::CHexEscape(name)"): "dictionary file section name",
    ("src/dictionary/file/codec.cc", "absl::CHexEscape(fp_string)"): "dictionary file fingerprint",
    ("src/dictionary/file/codec.cc", "absl::CHexEscape(fingerprint)"): "dictionary file fingerprint",
    ("src/data_manager/dataset_reader.cc", "absl::CHexEscape(magic)"): "data file magic number",
    ("src/data_manager/dataset_reader.cc",
     "absl::CHexEscape(memblock.substr(0, magic.size()))"): "data file magic number",
    ("src/data_manager/dataset_reader.cc", "e"): "data set entry: name, offset and size",
    ("src/data_manager/dataset_writer.cc", "metadata_"): "data set entries: names, offsets and sizes",
    ("src/engine/data_loader.cc", "request"): "data reload request: file path and priority",
    ("src/engine/data_loader.cc", "request_data"): "data reload request: file path and priority",
    ("src/engine/data_loader.cc", "*request_data"): "data reload request: file path and priority",
    ("src/engine/data_loader.cc", "requests_.back()"): "data reload request: file path and priority",
    ("src/engine/data_loader.cc", "modules"): "absl::StatusOr of the data load",
    ("src/base/multifile.cc", "*iter"): "file name",
    ("src/mac/Uninstaller/Uninstaller.mm", "kRemovePaths[i]"): "fixed path",
    ("src/gui/config_dialog/keymap_editor.cc", "i18n_status"): "keymap state name from the built-in keymap",
    # Numbers, ids and enums the check cannot see through.
    ("src/mac/mozc_imk_input_controller.mm", "sender"):
        "an id streamed with << prints its address, not its description "
        "(DLOG, debug builds only)",
    ("src/engine/engine_converter.cc", "index"): "size_t index",
    ("src/ipc/process_watch_dog.cc", "pid_"): "process id",
    ("src/ipc/process_watch_dog.cc", "tid_"): "thread id",
    ("src/session/session_handler.cc", "remove_ids.back()"): "session id",
    ("src/session/session_handler.cc", "remove_ids[i]"): "session id",
    ("src/client/client.cc", "history_inputs_[i].type()"): "input type enum",
    ("src/composer/composer.cc", "mode_switching.display_mode"): "enum",
    ("src/composer/composer.cc", "mode_switching.input_mode"): "enum",
    ("src/gui/config_dialog/keymap_editor.cc", "key_event.modifier_keys(i)"): "modifier key enum",
    ("src/gui/dictionary_tool/find_dialog.cc", "static_cast<int>(direction)"): "enum",
    ("src/prediction/user_history_predictor.cc", "static_cast<int>(mtype)"): "enum",
    ("src/prediction/user_history_predictor.cc",
     "request.config().history_learning_level()"): "enum",
    ("src/session/session.cc", "session_command.composition_mode()"): "enum",
    ("src/rewriter/user_boundary_history_rewriter.cc", "absl::StrJoin(updated_array, \"\")"):
        "segment lengths, numbers",
    ("src/rewriter/user_boundary_history_rewriter.cc",
     "absl::StrJoin(length_array.ToUint8Array(), \"\")"): "segment lengths, numbers",
    ("src/session/session_watch_dog.cc", "current_process_cpu_load / number_of_processors"):
        "CPU load",
    ("src/storage/existence_filter.cc", "std::distance(buf.begin(), it)"): "byte offset",
    # Debug builds only (#ifndef NDEBUG): the account name, not typed.
    ("src/session/session_watch_dog.cc", "user_name"): "account name, debug builds only",
    # Windows only, never built for macOS.
    ("src/gui/base/win_util.cc", "window.m_hWnd"): "Windows only",
    ("src/gui/base/win_util.cc",
     "win32::WideToUtf8( std::wstring_view(window_title_wide.GetString(), "
     "window_title_wide.GetLength()))"): "Windows only, the IME's own window",
    # Build tools and developer tools, not in the package (see ALLOWED).
    ("src/dictionary/file/dictionary_file_builder.cc", "section_name"): "build tool",
    ("src/dictionary/text_dictionary_loader.cc", "label"): "dictionary build input",
    ("src/converter/converter_main.cc", "fields[1]"): "developer tool",
    ("src/converter/converter_main.cc", "fields[2]"): "developer tool",
    ("src/converter/converter_main.cc", "func"): "developer tool",
    ("src/converter/converter_main.cc", "request.decoder_experiment_params()"): "developer tool",
    ("src/session/session_client_main.cc", "flags_input"): "developer tool, file name",
    ("src/session/session_client_main.cc", "flags_output"): "developer tool, file name",
    ("src/session/session_handler_tool.cc", "name"): "test script field name",
    ("src/session/session_handler_tool.cc", "names[i]"): "test script field name",
    ("src/session/session_handler_tool.cc", "request_->decoder_experiment_params()"):
        "test tool",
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
    r"|location|uid"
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

# Pass 2 (types).
# Types that hold text. A value of one of these is never printed, unless it is
# a path (PATH_NAME) or on ALLOWED_OPERANDS.
STRING_TYPE = re.compile(
    r"\b(?:string|string_view|wstring|u8string|u16string|u32string|Cord"
    r"|StringPiece|char|wchar_t|char8_t|char16_t|char32_t|NSString"
    r"|NSMutableString|NSAttributedString|NSMutableAttributedString|NSData"
    r"|CFStringRef|CFMutableStringRef|CFDataRef|QString|QStringList|QByteArray"
    r"|QChar|QVariant)\b"
    # Bytes: << prints a uint8_t as a character and a uint8_t* (and the
    # like) as C text.
    r"|\b(?:std::)?(?:u?int8_t|UInt8|SInt8|u_char|BYTE|guchar|gchar)\b")
# Types that hold a number or a truth value (and pointers, which << prints as
# an address). Not Objective-C's `id`: NSLog's %@ prints the object's
# description, and so it does for any object pointer (see unsafe_value).
NUMBER_TYPE = re.compile(
    r"(?:std::)?(?:(?:unsigned|signed)\s+)?(?:int|long|long long|short"
    r"|unsigned|size_t|ssize_t|ptrdiff_t|u?int(?:8|16|32|64)(?:_t)?|bool"
    r"|double|float|pid_t|uid_t|gid_t|off_t|mode_t|time_t|clock_t|DWORD|ULONG"
    r"|LONG|UINT|BOOL|HRESULT|LSTATUS|OSStatus|OSErr|kern_return_t"
    r"|mach_port_t|mach_msg_return_t|NSInteger|NSUInteger|CGFloat|NSRange"
    r"|NSPoint|NSRect|NSSize|NSTimeInterval|NSEventType|(?:absl::)?Duration"
    r"|absl::Time|std::atomic<u?int(?:8|16|32|64)_t>)"
    r"|(?:[\w:]+)\*")
# Reviewed types that print no text, with the reason.
REVIEWED_TYPES: dict[str, str] = {
    r"(?:absl::)?Status(?:Or<.*>)?":
        "status codes whose messages are fixed text, file names and OS "
        "errors (every logged one read 2026-12-04); never build a status "
        "from typed text",
    r"(?:\w+::)*(?:CompositionMode|TransliterationType|CommandType"
    r"|SelectionShortcut|SessionKeymap|CharacterForm|FormType|State"
    r"|InternalCommand|RendererErrorType|ServerErrorType|ServerStatus"
    r"|Transliterator|TrimMode|SpecialKey|ModifierKey|Category|Level)":
        "enum values",
    r"(?:\w+::)*(?:SessionID|HResult|ExistenceFilterParams)":
        "ids, OS result codes and numbers only",
}
REVIEWED_TYPE = re.compile("|".join(f"(?:{t})" for t in REVIEWED_TYPES))
# Strings the program or the OS chooses: file and folder paths, IPC port,
# pipe and lock names, version numbers and the app's bundle id. Not typed.
# Whole words only: the name is one of these words or ends in "_" and one of
# them, so `profile`, `zenz_profile` or `email_address` are not path names.
PATH_NAME = re.compile(
    r"(?:\w+(?:\.|->))*(?:(?:\w+_)?(?:file|filename|file_name|path|dir"
    r"|dirname|directory|version|port_name|lock_name|ipc_name)_?"
    r"|clientBundle_)(?:\(\))?")
# Declarations: "type name" followed by = ; , ) [ { or (. Good enough for
# locals, parameters and members, written one per line in Mozc's style.
DECLARATION = re.compile(
    r"(?<![\w.>:])(?:(?:const|static|constexpr|inline|mutable|volatile)\s+)*"
    r"((?:[\w:]+(?:<[^;(){}<>]*(?:<[^;(){}<>]*>)?[^;(){}<>]*>)?))"
    r"\s*(?:const\s*)?([&*]+\s*|\s+)(?:const\s+)?(\w+)\s*(?=[=;,)\[{(]|$)",
    re.M)
NOT_A_TYPE = {
    "return", "else", "case", "new", "delete", "throw", "goto", "using",
    "namespace", "class", "struct", "typedef", "public", "private",
    "protected", "const", "static", "virtual", "explicit", "inline",
    "constexpr", "friend", "operator", "sizeof", "co_return", "if", "while",
}
LITERAL_OPERAND = re.compile(
    r"(?:\"\"\s*)+|@?\"\"|''|[-+]?\d[\w.']*|true|false|nullptr|NULL|YES|NO"
    r"|std::endl|std::flush|std::boolalpha|std::hex|std::dec")
# Compile-time constants (kName, macros) and OS error codes.
CONSTANT_OPERAND = re.compile(
    r"(?:\w+::)*k[A-Z]\w*|[A-Z][A-Z0-9_]+|__FILE__|__LINE__|__func__"
    r"|__FUNCTION__|__PRETTY_FUNCTION__|errno|(?:::)?GetLastError\(\)"
    r"|(?:::)?geteuid\(\)|absl::GetFlag\(FLAGS_\w+\)|self"
    r"|(?:::)?strerror\(errno\)|absl::ErrnoToStatus\(errno, \"\"\)"
    # A protobuf enum name, such as KeyEvent::SpecialKey_Name(x).
    r"|(?:\w+::)*\w+_Name\([^()]*\)")
IDENTIFIER = re.compile(r"(?:this->|\*|&)?(\w+)")
CAST = re.compile(r"static_cast<\s*[\w:]+\s*>\((.*)\)")
UTF8_STRING = re.compile(r"\[\s*(\w+)\s+UTF8String\s*\]")


def declared_types(code: str) -> dict[str, set[str]]:
    """Maps each declared name to its declared types (code without literals)."""
    types: dict[str, set[str]] = {}
    for m in DECLARATION.finditer(code):
        typ, pointer, name = m.group(1), m.group(2).strip(), m.group(3)
        if typ in NOT_A_TYPE or name in NOT_A_TYPE or not re.search(r"\w", typ):
            continue
        types.setdefault(name, set()).add(typ + ("*" if "*" in pointer else ""))
    return types


def split_top_level(text: str, separator: str) -> list[str]:
    """Splits at `separator` outside (), [] and {}."""
    parts, depth, start, i = [], 0, 0, 0
    while i < len(text):
        c = text[i]
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
        elif depth == 0 and text.startswith(separator, i):
            parts.append(text[start:i])
            i += len(separator)
            start = i
            continue
        i += 1
    parts.append(text[start:])
    return parts


def printed_values(stmt: str) -> list[str]:
    """The values a statement prints (literals already blanked)."""
    if PRINTF_STYLE.match(stmt):
        args = stmt[stmt.find("(") + 1 : stmt.rfind(")")]
        return split_top_level(args, ",")[2 if stmt.startswith("os_log") else 1 :]
    pos = stmt.find("<<")
    if pos < 0:
        return []
    return split_top_level(stmt[pos + 2 :].rstrip(";"), "<<")


def unsafe_value(value: str, types: dict[str, set[str]],
                 printf_style: bool = False) -> str | None:
    """Why `value` may print text, or None if it is safe (see the docstring).

    `printf_style` is true for NSLog and os_log values."""
    value = " ".join(value.split())
    while value.startswith("(") and value.endswith(")") and len(
            split_top_level(value[1:-1], ")")) == 1:
        value = value[1:-1].strip()
    if not value or LITERAL_OPERAND.fullmatch(value):
        return None
    if SAFE.fullmatch(value) or CONSTANT_OPERAND.fullmatch(value):
        return None
    branches = split_top_level(value, "?")
    if len(branches) == 2:
        # cond ? a : b prints a or b.
        whys = [unsafe_value(v, types, printf_style)
                for v in split_top_level(branches[1], ":")]
        return next((w for w in whys if w), None)
    if m := CAST.fullmatch(value):
        return unsafe_value(m.group(1), types, printf_style)
    if m := UTF8_STRING.fullmatch(value):
        value = m.group(1)
    # The declared type first, then the path-name exemption.
    m = IDENTIFIER.fullmatch(value)
    declared = types.get(m.group(1), set()) if m else set()
    if m and value.startswith("*"):
        # *p is the pointed-to value: Config* gives Config, which can print
        # text; a type that is not a pointer gives something unknown.
        declared = {t[:-1] if t.endswith("*") else "?" for t in declared}
    if printf_style:
        # %@ prints an object's description, so an object pointer is not a
        # number there. String pointers stay strings (a path may be printed).
        declared = {"?" if t.endswith("*") and not STRING_TYPE.search(t)
                    else t for t in declared}
    is_string = any(STRING_TYPE.search(t) for t in declared)
    if not is_string and declared and all(
            NUMBER_TYPE.fullmatch(t) or REVIEWED_TYPE.fullmatch(t)
            for t in declared):
        return None
    if (is_string or not declared) and PATH_NAME.fullmatch(value):
        # A path name of a string type, or a call or member whose type the
        # check cannot see, such as request.file_path().
        return None
    if is_string:
        return f"string '{value}'"
    return f"a value of unknown type '{value}'"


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


def file_types(path: Path, stripped: str) -> dict[str, set[str]]:
    """Declarations in the file and in its header (members)."""
    types = declared_types(stripped)
    header = path.with_suffix(".h")
    if header != path and header.is_file():
        code = strip_comments_and_strings(
            header.read_text(encoding="utf-8", errors="replace"))
        for name, found in declared_types(code).items():
            types.setdefault(name, set()).update(found)
    return types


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
        types = None
        for line, stmt in statements(text):
            name = risky_part(stmt)
            why = f"prints '{name}'" if name else None
            if why is None:
                if types is None:
                    types = file_types(path, strip_comments_and_strings(text))
                printf_style = bool(PRINTF_STYLE.match(stmt))
                for value in printed_values(stmt):
                    reason = unsafe_value(value, types, printf_style)
                    if reason is None:
                        continue
                    key = (rel, " ".join(value.split()))
                    if key in ALLOWED_OPERANDS:
                        used[key] = used.get(key, 0) + 1
                        continue
                    why = f"prints {reason}"
                    break
            if why is None:
                continue
            raw = raw_statement(text, line)
            hits = [k for k in ALLOWED if k[0] == rel and k[1] in raw]
            if hits:
                for hit in hits:
                    used[hit] = used.get(hit, 0) + 1
                continue
            problems.append(f"{rel}:{line}: {why}: {raw[:160]}")
    for (path, piece), count in sorted(used.items()):
        if (path, piece) in ALLOWED_OPERANDS:
            continue  # Any number of matches.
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
    stale = [] if args.root != SRC else sorted(
        (set(ALLOWED) | set(ALLOWED_OPERANDS)) - used)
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
