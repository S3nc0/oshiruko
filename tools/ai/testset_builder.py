#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Local page that gives you one writing prompt at a time and saves your sentences as test rows.

You read a short situation ("Ask a coworker to move a meeting to Thursday."),
type one natural sentence with your own input method, check the reading the
tool computed for it (Japanese) or the rows it derived from it (English), and
press Enter. Rows are appended to testset.tsv and english.tsv in the format
score_japanese.py and score_english.py read.

Usage (from the repository root; the shell wrapper picks the right Python):
  tools/ai/testset_builder.sh [--lang ja|en] [--port N] [--no-browser]
  ~/ime/build-tools/venv-ai/bin/python tools/ai/testset_builder.py --data-dir ~/ime/testset

Files (only these hold your sentences; created 0600 in a 0700 folder):
  <data-dir>/testset.tsv          reading<TAB>expected<TAB>category[<TAB>context]
  <data-dir>/english.tsv          typed<TAB>expected<TAB>kind, one "# sentence: ..."
                                  comment line (ignored by the readers) before the
                                  rows that came from that sentence
  <data-dir>/builder-progress.tsv prompt ids and events only, never a sentence

Privacy: the server listens on 127.0.0.1 only, the page loads nothing from the
internet and sends nothing out (strict Content-Security-Policy), no browser
storage is used, and the process logs counts only. It never reads the Mozc
profile folder. Ctrl+C or closing the page stops it.
"""

from __future__ import annotations

import argparse
import dataclasses
import fcntl
import http.server
import json
import os
from pathlib import Path
import re
import secrets
import signal
import stat
import sys
import threading
import time
from typing import Callable, Sequence
import webbrowser

_REPO_ROOT = Path(__file__).resolve().parents[2]
if str(_REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(_REPO_ROOT))

from tools.ai.testset_guard import canonical_overlap_key
from tools.ai.zenz_prompt import normalize_reading_for_zenz

DEFAULT_PROMPTS = Path(__file__).resolve().parent / "testset_prompts.tsv"
TARGETS = {"ja": 300, "en": 100}
LANG_LABELS = {"ja": "Japanese", "en": "English"}

MAX_SENTENCE_CHARS = 500
MAX_BODY_BYTES = 64 * 1024
SHORT_SENTENCE_CHARS = 6
ENGLISH_MIN_WORDS = 3

# English row derivation (see derive_english_rows).
MAX_COMPLETION_ROWS = 3
MAX_NEXT_WORD_ROWS = 3
MIN_WORDS_BEFORE_NEXT_WORD = 2
MAX_NEXT_WORD_CONTEXT_WORDS = 12
MIN_COMPLETION_WORD_LETTERS = 4

SENTENCE_COMMENT_PREFIX = "# sentence: "

# The page stops the server when it is closed (a goodbye beacon), or when it
# has not pinged for this long, or when no page ever connected.
PING_INTERVAL_SECONDS = 5.0
BYE_GRACE_SECONDS = 7.0  # longer than one ping, so a second open tab keeps the server alive
PING_TIMEOUT_SECONDS = 180.0
NO_PAGE_TIMEOUT_SECONDS = 600.0

JAPANESE_SET_PHRASES = frozenset(
    canonical_overlap_key(p)
    for p in (
        "お世話になっております",
        "お世話になります",
        "いつもお世話になっております",
        "お疲れ様です",
        "お疲れさまです",
        "お疲れ様でした",
        "よろしくお願いします",
        "よろしくお願いいたします",
        "どうぞよろしくお願いいたします",
        "ありがとうございます",
        "ありがとうございました",
        "ありがとう",
        "すみません",
        "申し訳ありません",
        "申し訳ございません",
        "失礼します",
        "失礼いたします",
        "お先に失礼します",
        "承知しました",
        "承知いたしました",
        "かしこまりました",
        "了解です",
        "了解しました",
        "了解",
        "おはようございます",
        "こんにちは",
        "こんばんは",
        "おやすみなさい",
        "お願いします",
        "お願いいたします",
        "ごめんなさい",
        "ごめん",
        "いただきます",
        "ごちそうさまでした",
        "ただいま",
        "おかえりなさい",
        "お大事に",
        "おめでとうございます",
        "お久しぶりです",
        "はじめまして",
    )
)

ENGLISH_SET_PHRASES = frozenset(
    canonical_overlap_key(p)
    for p in (
        "thank you",
        "thank you very much",
        "thanks",
        "thanks a lot",
        "best regards",
        "kind regards",
        "yours sincerely",
        "see you",
        "see you soon",
        "see you later",
        "talk to you later",
        "good morning",
        "good afternoon",
        "good evening",
        "good night",
        "no problem",
        "you're welcome",
        "sounds good",
        "have a nice day",
        "have a great day",
        "how are you",
        "nice to meet you",
        "take care",
        "hello",
        "hi there",
        "i'm sorry",
        "sorry",
    )
)


class BuilderError(Exception):
    """An error with a short machine code. Never carries sentence text."""

    def __init__(self, code: str, status: int = 400) -> None:
        super().__init__(code)
        self.code = code
        self.status = status


# --------------------------------------------------------------------------
# Prompts
# --------------------------------------------------------------------------


@dataclasses.dataclass(frozen=True)
class Prompt:
    id: str
    lang: str
    category: str
    text: str
    hint: str
    follows: bool

    def as_json(self) -> dict[str, object]:
        return {
            "id": self.id,
            "lang": self.lang,
            "category": self.category,
            "text": self.text,
            "hint": self.hint,
            "follows": self.follows,
        }


def load_prompts(path: Path = DEFAULT_PROMPTS) -> dict[str, list[Prompt]]:
    """Read the prompt file: id, lang, category, text, hint, follows (tab-separated)."""
    prompts: dict[str, list[Prompt]] = {"ja": [], "en": []}
    seen: set[str] = set()
    with path.open(encoding="utf-8") as f:
        for line_no, raw in enumerate(f, start=1):
            line = raw.rstrip("\r\n")
            if not line.strip() or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) < 4:
                raise ValueError(f"{path}:{line_no}: expected at least 4 columns")
            parts += [""] * (6 - len(parts))
            pid, lang, category, text, hint, follows = parts[:6]
            if lang not in prompts:
                raise ValueError(f"{path}:{line_no}: unknown language {lang!r}")
            if pid in seen:
                raise ValueError(f"{path}:{line_no}: duplicate prompt id {pid!r}")
            if not (pid and category and text):
                raise ValueError(f"{path}:{line_no}: id, category and text are required")
            seen.add(pid)
            prompts[lang].append(
                Prompt(pid, lang, category, text, hint, follows.strip() == "1")
            )
    return prompts


# --------------------------------------------------------------------------
# Sentences, warnings, readings
# --------------------------------------------------------------------------

_CONTROL_RE = re.compile(r"[\x00-\x1f\x7f\u2028\u2029\ufeff\ue000-\uf8ff]")
_WS_RE = re.compile(r"\s+")
_JAPANESE_CHAR_RE = re.compile(r"[ぁ-ゖァ-ヺ㐀-鿿豈-﫿]")


def clean_sentence(raw: object) -> str:
    """Make one line: tabs and line breaks become spaces, control characters go."""
    if not isinstance(raw, str):
        raise BuilderError("bad_request")
    text = raw.replace("\t", " ").replace("\r", " ").replace("\n", " ")
    text = _CONTROL_RE.sub("", text)
    text = _WS_RE.sub(" ", text).strip()
    if not text:
        raise BuilderError("empty")
    if len(text) > MAX_SENTENCE_CHARS:
        raise BuilderError("too_long")
    return text


def sentence_warnings(lang: str, sentence: str, known_keys: set[str]) -> list[str]:
    """Return warning codes (never blocking): set_phrase, short, duplicate, ..."""
    warnings: list[str] = []
    key = canonical_overlap_key(sentence)
    if lang == "ja":
        if key in JAPANESE_SET_PHRASES:
            warnings.append("set_phrase")
        if not _JAPANESE_CHAR_RE.search(sentence):
            warnings.append("no_japanese")
        if len(sentence) < SHORT_SENTENCE_CHARS:
            warnings.append("short")
    else:
        if key in ENGLISH_SET_PHRASES:
            warnings.append("set_phrase")
        if len(sentence) < SHORT_SENTENCE_CHARS:
            warnings.append("short")
        if len(sentence.split()) < ENGLISH_MIN_WORDS:
            warnings.append("few_words")
    if key and key in known_keys:
        warnings.append("duplicate")
    return warnings


def katakana_to_hiragana(text: str) -> str:
    """Katakana U+30A1..U+30F6 to hiragana (the inverse of the Zenz conversion)."""
    return "".join(
        chr(ord(ch) - 0x60) if 0x30A1 <= ord(ch) <= 0x30F6 else ch for ch in text
    )


class JapaneseReader:
    """Readings from SudachiPy, the same way make_japanese_pairs.py makes them."""

    def __init__(self, personal_dict: Path | None = None) -> None:
        from tools.ai.make_japanese_pairs import SudachiReadingExtractor

        self._extractor = SudachiReadingExtractor(personal_dict)
        self.personal_entries_loaded = self._extractor.personal_entries_loaded

    def reading(self, sentence: str) -> str:
        """Katakana reading, normalised for Zenz (half-width ASCII, kana to katakana)."""
        return self._extractor.sentence_to_katakana_reading(sentence)

    def close(self) -> None:
        self._extractor.close()


def normalize_edited_reading(raw: object) -> str:
    """What is saved: the reading box text through the Zenz normalisation."""
    if not isinstance(raw, str):
        raise BuilderError("bad_request")
    text = _CONTROL_RE.sub("", raw.replace("\t", " ").replace("\n", " ").replace("\r", " "))
    text = _WS_RE.sub(" ", text).strip()
    if not text:
        raise BuilderError("reading_empty")
    return normalize_reading_for_zenz(text)


# --------------------------------------------------------------------------
# English rows
# --------------------------------------------------------------------------

_ENGLISH_WORD_RE = re.compile(
    r"(?<![\w@/.\-])[A-Za-z]+(?:['’][A-Za-z]+)*(?![\w@/\-]|\.\w)"
)


def _pick_evenly(items: Sequence, count: int) -> list:
    """Up to `count` items spread over the list, always the same choice."""
    if len(items) <= count:
        return list(items)
    if count == 1:
        return [items[len(items) // 2]]
    indexes = sorted({round(j * (len(items) - 1) / (count - 1)) for j in range(count)})
    return [items[i] for i in indexes]


def _completion_prefix_length(word_length: int) -> int:
    if word_length <= 4:
        return 2
    if word_length <= 7:
        return 3
    return 4


def derive_english_rows(sentence: str) -> list[tuple[str, str, str]]:
    """Derive english.tsv rows (typed, expected, kind) from one sentence.

    Words are runs of letters (an inner apostrophe is allowed); tokens with
    digits, e-mail or path characters, or hyphens are not used.

    completion: up to 3 words of 4 or more letters (no apostrophe), spread
      evenly over the sentence. typed is the first 2 letters (4-letter word),
      3 letters (5-7) or 4 letters (8 or more), as written; expected is the
      whole word as written.
    next-word: up to 3 words that have at least 2 words before them, spread
      evenly. typed is the text before the word (at most the last 12 words,
      punctuation kept, trailing space removed); expected is the word.
    typo: never. No typos are made up.
    """
    # A curly apostrophe (smart quotes, pasted text) is written as ASCII ': the
    # scorer only matches the ASCII one, and the string keeps its length.
    sentence = sentence.replace("\u2019", "'")
    tokens = [(m.start(), m.end(), m.group()) for m in _ENGLISH_WORD_RE.finditer(sentence)]
    rows: list[tuple[str, str, str]] = []

    completion_candidates = [
        t for t in tokens if "'" not in t[2]
        and len(t[2]) >= MIN_COMPLETION_WORD_LETTERS
    ]
    for _start, _end, word in _pick_evenly(completion_candidates, MAX_COMPLETION_ROWS):
        rows.append((word[: _completion_prefix_length(len(word))], word, "completion"))

    next_candidates = [
        (i, t) for i, t in enumerate(tokens) if i >= MIN_WORDS_BEFORE_NEXT_WORD
    ]
    for i, (start, _end, word) in _pick_evenly(next_candidates, MAX_NEXT_WORD_ROWS):
        first = max(0, i - MAX_NEXT_WORD_CONTEXT_WORDS)
        typed = sentence[tokens[first][0] : start].rstrip()
        rows.append((typed, word, "next-word"))

    unique: list[tuple[str, str, str]] = []
    for row in rows:
        if row not in unique and all("\t" not in c and "\n" not in c for c in row):
            unique.append(row)
    return unique


# --------------------------------------------------------------------------
# Safe files
# --------------------------------------------------------------------------

_O_NOFOLLOW = getattr(os, "O_NOFOLLOW", 0)
_O_CLOEXEC = getattr(os, "O_CLOEXEC", 0)


def ensure_private_dir(path: Path) -> bool:
    """Create the folder 0700 if missing. Returns True when it is looser than 0700."""
    if path.is_symlink():
        raise BuilderError("bad_data_dir")
    created = False
    if not path.exists():
        path.mkdir(mode=0o700, parents=True)
        created = True
    if not path.is_dir():
        raise BuilderError("bad_data_dir")
    if created:
        os.chmod(path, 0o700)
        return False
    return bool(path.stat().st_mode & 0o077)


def _write_all(fd: int, data: bytes) -> None:
    view = memoryview(data)
    while view:
        written = os.write(fd, view)
        view = view[written:]


def _open_regular(path: Path, flags: int) -> int:
    fd = os.open(path, flags | _O_NOFOLLOW | _O_CLOEXEC, 0o600)
    try:
        info = os.fstat(fd)
        if not stat.S_ISREG(info.st_mode):
            raise BuilderError("not_a_file")
        if info.st_mode & 0o077:
            os.fchmod(fd, 0o600)
    except BaseException:
        os.close(fd)
        raise
    return fd


def append_text(path: Path, text: str) -> tuple[int, bytes]:
    """Append `text` as one write. Returns (offset where the block starts, block bytes).

    The block is written with a single write() on an O_APPEND descriptor and
    fsync'ed, so closing the page or killing the process never leaves half a
    row behind. If the file does not end with a newline (edited by hand), the
    block starts on a fresh line. Existing bytes are never changed.
    """
    data = text.encode("utf-8")
    fd = _open_regular(path, os.O_RDWR | os.O_APPEND | os.O_CREAT)
    try:
        size = os.fstat(fd).st_size
        block = data
        if size > 0 and os.pread(fd, 1, size - 1) != b"\n":
            block = b"\n" + data
        _write_all(fd, block)
        os.fsync(fd)
    finally:
        os.close(fd)
    return size, block


def replace_tail(path: Path, offset: int, old_block: bytes, new_text: str) -> bytes:
    """Replace the last block of the file (checked byte for byte) with new text.

    Used by Back (edit) and Delete. The new file is written next to the old
    one and swapped in with os.replace, so a crash leaves either the old or
    the new file, never a mix. Returns the new block bytes.
    """
    fd = _open_regular(path, os.O_RDONLY)
    try:
        with os.fdopen(fd, "rb", closefd=False) as f:
            data = f.read()
    finally:
        os.close(fd)
    if len(data) != offset + len(old_block) or data[offset:] != old_block:
        raise BuilderError("file_changed", 409)
    new_block = new_text.encode("utf-8")
    if new_block and offset > 0 and data[offset - 1:offset] != b"\n":
        # append_text() had started the old block on a fresh line because the file
        # did not end with a newline; the new block needs the same line break.
        # Delete (empty text) leaves the bytes as they were before the append.
        new_block = b"\n" + new_block
    tmp = path.with_name(f".{path.name}.tmp-{os.getpid()}")
    tmp_fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL | _O_NOFOLLOW | _O_CLOEXEC, 0o600)
    try:
        try:
            _write_all(tmp_fd, data[:offset] + new_block)
            os.fsync(tmp_fd)
        finally:
            os.close(tmp_fd)
        os.replace(tmp, path)
    except BaseException:
        try:
            os.unlink(tmp)
        except OSError:
            pass
        raise
    dir_fd = os.open(path.parent, os.O_RDONLY)
    try:
        os.fsync(dir_fd)
    finally:
        os.close(dir_fd)
    return new_block


def read_text_if_exists(path: Path) -> str:
    try:
        fd = _open_regular(path, os.O_RDONLY)
    except FileNotFoundError:
        return ""
    try:
        with os.fdopen(fd, "rb", closefd=False) as f:
            return f.read().decode("utf-8", errors="replace")
    finally:
        os.close(fd)


# --------------------------------------------------------------------------
# Store
# --------------------------------------------------------------------------


@dataclasses.dataclass
class Entry:
    prompt_id: str
    offset: int
    block: bytes


class Store:
    """The two test files plus the prompt progress, with Back and Delete for this run."""

    def __init__(self, data_dir: Path, prompts: dict[str, list[Prompt]]) -> None:
        self.data_dir = data_dir
        self.prompts = prompts
        self.files = {"ja": data_dir / "testset.tsv", "en": data_dir / "english.tsv"}
        self.progress_path = data_dir / "builder-progress.tsv"
        self.loose_folder = ensure_private_dir(data_dir)
        self._by_id = {p.id: p for lang in prompts for p in prompts[lang]}
        self.entries: dict[str, list[Entry]] = {"ja": [], "en": []}
        self.saved_this_run = {"ja": 0, "en": 0}
        self._lock = threading.RLock()
        # One builder at a time: the lock lives as long as this descriptor.
        self._progress_fd = _open_regular(self.progress_path, os.O_RDWR | os.O_APPEND | os.O_CREAT)
        try:
            fcntl.flock(self._progress_fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            os.close(self._progress_fd)
            raise BuilderError("already_running", 409) from None
        # A copy left by a run that was killed while it replaced a file holds sentences.
        for stale in data_dir.glob(".*.tmp-*"):
            if stale.name.startswith((".testset.tsv.tmp-", ".english.tsv.tmp-")):
                try:
                    stale.unlink()
                except OSError:
                    pass
        self._status: dict[str, str] = {}
        for line in read_text_if_exists(self.progress_path).splitlines():
            parts = line.split("\t")
            if len(parts) == 3 and parts[0] in prompts:
                self._status[parts[1]] = parts[2]

    def close(self) -> None:
        with self._lock:
            if self._progress_fd >= 0:
                os.close(self._progress_fd)
                self._progress_fd = -1

    # -- reading the files -------------------------------------------------

    def japanese_rows(self) -> list[list[str]]:
        rows = []
        for line in read_text_if_exists(self.files["ja"]).splitlines():
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            parts = line.split("\t")
            if len(rows) == 0 and parts[0].strip().lower() == "reading" and len(parts) > 1 and parts[1].strip().lower() == "expected":
                continue
            rows.append(parts)
        return rows

    def english_sentences(self) -> list[str]:
        return [
            line[len(SENTENCE_COMMENT_PREFIX):]
            for line in read_text_if_exists(self.files["en"]).splitlines()
            if line.startswith(SENTENCE_COMMENT_PREFIX)
        ]

    def english_rows(self) -> set[tuple[str, str, str]]:
        rows = set()
        for line in read_text_if_exists(self.files["en"]).splitlines():
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) >= 3:
                rows.add((parts[0], parts[1], parts[2].strip().lower()))
        return rows

    def counts(self) -> dict[str, int]:
        with self._lock:
            return {"ja": len(self.japanese_rows()), "en": len(self.english_sentences())}

    def known_keys(self, lang: str) -> set[str]:
        with self._lock:
            if lang == "ja":
                return {canonical_overlap_key(r[1]) for r in self.japanese_rows() if len(r) > 1}
            return {canonical_overlap_key(s) for s in self.english_sentences()}

    # -- prompts -----------------------------------------------------------

    def prompt(self, lang: str, prompt_id: object) -> Prompt:
        prompt = self._by_id.get(prompt_id) if isinstance(prompt_id, str) else None
        if prompt is None or prompt.lang != lang:
            raise BuilderError("unknown_prompt")
        return prompt

    def next_prompt(self, lang: str) -> Prompt | None:
        with self._lock:
            for prompt in self.prompts[lang]:
                if self._status.get(prompt.id) not in ("saved", "skipped"):
                    return prompt
        return None

    def remaining(self, lang: str) -> int:
        with self._lock:
            return sum(
                1 for p in self.prompts[lang] if self._status.get(p.id) not in ("saved", "skipped")
            )

    def _event(self, lang: str, prompt_id: str, event: str) -> None:
        append_fd_line = f"{lang}\t{prompt_id}\t{event}\n".encode("ascii")
        _write_all(self._progress_fd, append_fd_line)
        os.fsync(self._progress_fd)
        self._status[prompt_id] = event

    def skip(self, lang: str, prompt_id: object) -> None:
        with self._lock:
            prompt = self.prompt(lang, prompt_id)
            self._event(lang, prompt.id, "skipped")

    # -- entries -----------------------------------------------------------

    def tail(self, lang: str) -> Entry | None:
        """The last row block written in this run, if the file still ends with it."""
        with self._lock:
            if not self.entries[lang]:
                return None
            entry = self.entries[lang][-1]
            data = read_text_if_exists_bytes(self.files[lang])
            if len(data) != entry.offset + len(entry.block) or data[entry.offset:] != entry.block:
                return None
            return entry

    def entry_text(self, lang: str, entry: Entry) -> dict[str, str]:
        """Parse a block this run wrote: sentence, reading, context."""
        lines = [l for l in entry.block.decode("utf-8").split("\n") if l.strip()]
        if lang == "ja":
            parts = lines[-1].split("\t")
            return {
                "reading": parts[0],
                "sentence": parts[1] if len(parts) > 1 else "",
                "context": parts[3] if len(parts) > 3 else "",
            }
        sentence = ""
        for line in lines:
            if line.startswith(SENTENCE_COMMENT_PREFIX):
                sentence = line[len(SENTENCE_COMMENT_PREFIX):]
        return {"reading": "", "sentence": sentence, "context": ""}

    def context_candidate(self, lang: str, replacing: bool) -> tuple[str, str] | None:
        """(prompt id, sentence) written just before the one being written, in this run."""
        with self._lock:
            entries = self.entries[lang]
            index = -2 if replacing else -1
            if len(entries) < (2 if replacing else 1):
                return None
            if not replacing and self.tail(lang) is None:
                return None
            entry = entries[index]
            return entry.prompt_id, self.entry_text(lang, entry)["sentence"]

    def build_block(
        self,
        lang: str,
        prompt: Prompt,
        sentence: str,
        reading: str | None,
        context: str,
        skip_rows_in: set[tuple[str, str, str]],
    ) -> tuple[str, int]:
        """The text to write and the number of data rows in it."""
        if lang == "ja":
            assert reading is not None
            fields = [reading, sentence, prompt.category]
            if context:
                fields.append(context)
            return "\t".join(fields) + "\n", 1
        rows = [r for r in derive_english_rows(sentence) if r not in skip_rows_in]
        lines = [SENTENCE_COMMENT_PREFIX + sentence] + ["\t".join(r) for r in rows]
        return "\n".join(lines) + "\n", len(rows)

    def save(
        self,
        lang: str,
        prompt: Prompt,
        sentence: str,
        reading: str | None,
        context: str,
        replace: bool,
    ) -> int:
        """Write the rows for one sentence. Returns the number of data rows written."""
        with self._lock:
            path = self.files[lang]
            if replace:
                entry = self.tail(lang)
                if entry is None:
                    raise BuilderError("file_changed", 409)
                existing = self.english_rows() - self._rows_of_block(lang, entry)
                text, n_rows = self.build_block(lang, prompt, sentence, reading, context, existing)
                new_block = replace_tail(path, entry.offset, entry.block, text)
                self.entries[lang][-1] = Entry(prompt.id, entry.offset, new_block)
            else:
                text, n_rows = self.build_block(
                    lang, prompt, sentence, reading, context, self.english_rows() if lang == "en" else set()
                )
                offset, block = append_text(path, text)
                self.entries[lang].append(Entry(prompt.id, offset, block))
                self.saved_this_run[lang] += 1
            self._event(lang, prompt.id, "saved")
            return n_rows

    def _rows_of_block(self, lang: str, entry: Entry) -> set[tuple[str, str, str]]:
        rows = set()
        if lang != "en":
            return rows
        for line in entry.block.decode("utf-8").split("\n"):
            parts = line.split("\t")
            if line and not line.startswith("#") and len(parts) >= 3:
                rows.add((parts[0], parts[1], parts[2].strip().lower()))
        return rows

    def delete_last(self, lang: str) -> str:
        """Remove the last block written in this run. Returns its prompt id."""
        with self._lock:
            entry = self.tail(lang)
            if entry is None:
                raise BuilderError("nothing_to_delete", 409)
            replace_tail(self.files[lang], entry.offset, entry.block, "")
            self.entries[lang].pop()
            self.saved_this_run[lang] = max(0, self.saved_this_run[lang] - 1)
            self._event(lang, entry.prompt_id, "deleted")
            return entry.prompt_id


def read_text_if_exists_bytes(path: Path) -> bytes:
    try:
        fd = _open_regular(path, os.O_RDONLY)
    except FileNotFoundError:
        return b""
    try:
        with os.fdopen(fd, "rb", closefd=False) as f:
            return f.read()
    finally:
        os.close(fd)


# --------------------------------------------------------------------------
# The application (no HTTP in here)
# --------------------------------------------------------------------------


class BuilderApp:
    def __init__(
        self,
        data_dir: Path,
        prompts: dict[str, list[Prompt]],
        reader: object | None,
        log: Callable[[str], None] | None = None,
    ) -> None:
        self.store = Store(data_dir, prompts)
        self.reader = reader
        self._log = log or (lambda message: None)
        self._lock = threading.RLock()
        # In the middle of editing the last saved sentence (Back), per language.
        self._editing: dict[str, dict] = {}

    def close(self) -> None:
        self.store.close()

    # -- helpers -----------------------------------------------------------

    @staticmethod
    def _lang(value: object) -> str:
        if value not in ("ja", "en"):
            raise BuilderError("bad_request")
        return str(value)

    def _progress(self) -> dict[str, dict[str, int]]:
        counts = self.store.counts()
        return {
            lang: {"done": counts[lang], "target": TARGETS[lang]} for lang in ("ja", "en")
        }

    def _context_info(self, lang: str, prompt: Prompt | None, editing: bool) -> dict[str, object]:
        candidate = self.store.context_candidate(lang, editing) if lang == "ja" else None
        if candidate is None:
            return {"available": False, "sentence": "", "default_on": False}
        prompt_id, sentence = candidate
        default_on = bool(
            prompt and prompt.follows and self._previous_prompt_id(prompt) == prompt_id
        )
        return {"available": True, "sentence": sentence, "default_on": default_on}

    def _previous_prompt_id(self, prompt: Prompt) -> str | None:
        ordered = self.store.prompts[prompt.lang]
        for i, p in enumerate(ordered):
            if p.id == prompt.id:
                return ordered[i - 1].id if i > 0 else None
        return None

    # -- actions -----------------------------------------------------------

    def state(self, body: dict) -> dict[str, object]:
        with self._lock:
            lang = self._lang(body.get("lang"))
            editing = self._editing.get(lang)
            prompt = self.store.prompt(lang, editing["prompt_id"]) if editing else self.store.next_prompt(lang)
            response: dict[str, object] = {
                "ok": True,
                "lang": lang,
                "progress": self._progress(),
                "prompt": prompt.as_json() if prompt else None,
                "remaining": self.store.remaining(lang),
                "can_back": self.store.tail(lang) is not None and not editing,
                "can_delete": self.store.tail(lang) is not None,
                "editing": bool(editing),
                "context": self._context_info(lang, prompt, bool(editing)),
            }
            if editing:
                # So a reload or a switch of language shows the sentence being edited again.
                response["sentence"] = editing["sentence"]
                response["use_context"] = editing["use_context"]
            return response

    def _prepare(self, body: dict) -> tuple[str, Prompt, str]:
        lang = self._lang(body.get("lang"))
        prompt = self.store.prompt(lang, body.get("prompt_id"))
        sentence = clean_sentence(body.get("sentence"))
        return lang, prompt, sentence

    def preview(self, body: dict) -> dict[str, object]:
        with self._lock:
            lang, prompt, sentence = self._prepare(body)
            editing = self._editing.get(lang)
            known = self.store.known_keys(lang)
            if editing:
                known.discard(canonical_overlap_key(editing["sentence"]))
            result: dict[str, object] = {
                "ok": True,
                "lang": lang,
                "sentence": sentence,
                "warnings": sentence_warnings(lang, sentence, known),
            }
            if lang == "ja":
                if editing and editing["sentence"] == sentence and editing["reading"]:
                    reading = editing["reading"]
                else:
                    if self.reader is None:
                        raise BuilderError("no_reader", 500)
                    try:
                        reading = self.reader.reading(sentence)  # type: ignore[attr-defined]
                    except Exception:
                        raise BuilderError("reading_failed", 500) from None
                result["reading"] = katakana_to_hiragana(reading)
            else:
                existing = self.store.english_rows()
                if editing:
                    existing = existing - self.store._rows_of_block("en", self.store.entries["en"][-1])
                rows = [r for r in derive_english_rows(sentence) if r not in existing]
                result["rows"] = [list(r) for r in rows]
            return result

    def save(self, body: dict) -> dict[str, object]:
        with self._lock:
            lang, prompt, sentence = self._prepare(body)
            editing = self._editing.get(lang)
            reading = None
            context = ""
            if lang == "ja":
                reading = normalize_edited_reading(body.get("reading"))
                if body.get("use_context") is True:
                    candidate = self.store.context_candidate(lang, bool(editing))
                    if candidate is not None:
                        context = candidate[1]
            n_rows = self.store.save(lang, prompt, sentence, reading, context, bool(editing))
            self._editing.pop(lang, None)
            counts = self.store.counts()
            self._log(f"saved: {counts['ja']} Japanese, {counts['en']} English in the files")
            response = self.state({"lang": lang})
            response["saved_rows"] = n_rows
            return response

    def skip(self, body: dict) -> dict[str, object]:
        with self._lock:
            lang = self._lang(body.get("lang"))
            if lang in self._editing:
                self._editing.pop(lang)
            else:
                self.store.skip(lang, body.get("prompt_id"))
            return self.state({"lang": lang})

    def back(self, body: dict) -> dict[str, object]:
        with self._lock:
            lang = self._lang(body.get("lang"))
            entry = self.store.tail(lang)
            if entry is None or lang in self._editing:
                raise BuilderError("nothing_to_edit", 409)
            text = self.store.entry_text(lang, entry)
            self._editing[lang] = {
                "prompt_id": entry.prompt_id,
                "sentence": text["sentence"],
                "reading": text["reading"],
                "use_context": bool(text["context"]),
            }
            return self.state({"lang": lang})

    def cancel_edit(self, body: dict) -> dict[str, object]:
        with self._lock:
            lang = self._lang(body.get("lang"))
            self._editing.pop(lang, None)
            return self.state({"lang": lang})

    def delete(self, body: dict) -> dict[str, object]:
        with self._lock:
            lang = self._lang(body.get("lang"))
            self._editing.pop(lang, None)
            self.store.delete_last(lang)
            counts = self.store.counts()
            self._log(f"deleted one: {counts['ja']} Japanese, {counts['en']} English in the files")
            return self.state({"lang": lang})


# --------------------------------------------------------------------------
# HTTP
# --------------------------------------------------------------------------


class PageSecurity:
    """Per-run secrets and the headers every response carries."""

    def __init__(self) -> None:
        self.token = secrets.token_urlsafe(24)
        self.nonce = secrets.token_urlsafe(16)

    @property
    def csp(self) -> str:
        return (
            "default-src 'none'; "
            f"script-src 'nonce-{self.nonce}'; "
            f"style-src 'nonce-{self.nonce}'; "
            "connect-src 'self'; "
            "img-src 'none'; font-src 'none'; media-src 'none'; object-src 'none'; "
            "frame-src 'none'; worker-src 'none'; manifest-src 'none'; "
            "base-uri 'none'; form-action 'none'; frame-ancestors 'none'"
        )


class BuilderServer(http.server.ThreadingHTTPServer):
    # Handler threads are joined on close, so a save that is running finishes.
    daemon_threads = False
    allow_reuse_address = False

    def __init__(self, app: BuilderApp, port: int = 0) -> None:
        super().__init__(("127.0.0.1", port), BuilderHandler)
        self.app = app
        self.security = PageSecurity()
        self.last_ping: float | None = None
        self.bye_at: float | None = None
        self.started = time.monotonic()
        self.stop_reason = ""
        self._stop_lock = threading.Lock()
        self._stopping = False

    @property
    def port(self) -> int:
        return int(self.server_address[1])

    def allowed_hosts(self) -> set[str]:
        return {f"127.0.0.1:{self.port}", f"localhost:{self.port}"}

    def allowed_origins(self) -> set[str]:
        return {f"http://127.0.0.1:{self.port}", f"http://localhost:{self.port}"}

    def request_stop(self, reason: str) -> None:
        with self._stop_lock:
            if self._stopping:
                return
            self._stopping = True
            self.stop_reason = reason
        threading.Thread(target=self.shutdown, daemon=True).start()

    def watchdog(self, interval: float = 0.5) -> None:
        """Stop when the page was closed or never came."""
        while not self._stopping:
            time.sleep(interval)
            now = time.monotonic()
            if self.bye_at is not None and now - self.bye_at > BYE_GRACE_SECONDS:
                if self.last_ping is None or self.last_ping < self.bye_at:
                    self.request_stop("the page was closed")
                    return
            if self.last_ping is not None and now - self.last_ping > PING_TIMEOUT_SECONDS:
                self.request_stop("the page stopped answering")
                return
            if self.last_ping is None and now - self.started > NO_PAGE_TIMEOUT_SECONDS:
                self.request_stop("no page connected")
                return

    def handle_error(self, request: object, client_address: object) -> None:
        # The default prints a traceback, which could quote request text.
        exc = sys.exc_info()[1]
        print(f"[builder] connection error: {type(exc).__name__}", file=sys.stderr)


class BuilderHandler(http.server.BaseHTTPRequestHandler):
    server: BuilderServer  # type: ignore[assignment]
    server_version = "testset-builder"
    sys_version = ""
    protocol_version = "HTTP/1.0"
    timeout = 15  # a connection that sends nothing cannot keep the server open

    def log_message(self, format: str, *args: object) -> None:  # noqa: A002
        return

    def log_error(self, format: str, *args: object) -> None:  # noqa: A002
        return

    def send_error(self, code: int, message: str | None = None, explain: str | None = None) -> None:
        # Unsupported methods and malformed requests: the same headers as every
        # other answer, no HTML error page.
        try:
            # A request that could not be parsed counts as HTTP/0.9, which has no headers.
            self.request_version = "HTTP/1.0"
            self._send(code, json.dumps({"ok": False, "error": "http_error"}).encode("ascii"), "application/json; charset=utf-8")
        except Exception:  # noqa: BLE001
            pass

    # -- plumbing ----------------------------------------------------------

    def _send(self, status: int, body: bytes, content_type: str) -> None:
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Content-Security-Policy", self.server.security.csp)
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("X-Frame-Options", "DENY")
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        self.end_headers()
        self.wfile.write(body)

    def _json(self, status: int, payload: dict) -> None:
        self._send(status, json.dumps(payload, ensure_ascii=False).encode("utf-8"), "application/json; charset=utf-8")

    def _fail(self, status: int, code: str) -> None:
        self._json(status, {"ok": False, "error": code})

    def _host_ok(self) -> bool:
        host = self.headers.get("Host", "")
        if host not in self.server.allowed_hosts():
            return False
        origin = self.headers.get("Origin")
        return origin is None or origin in self.server.allowed_origins()

    def _token_ok(self) -> bool:
        token = self.headers.get("X-Builder-Token", "")
        if not token and "?" in self.path and self.path.split("?", 1)[0] == "/api/bye":
            query = self.path.split("?", 1)[1]
            for item in query.split("&"):
                if item.startswith("t="):
                    token = item[2:]
        return secrets.compare_digest(token.encode("utf-8"), self.server.security.token.encode("utf-8"))

    # -- routes ------------------------------------------------------------

    def do_GET(self) -> None:  # noqa: N802
        try:
            if not self._host_ok():
                return self._fail(403, "forbidden")
            path = self.path.split("?", 1)[0]
            if path == "/":
                return self._send(200, render_page(self.server.security).encode("utf-8"), "text/html; charset=utf-8")
            if path == "/favicon.ico":
                self.send_response(204)
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            self._fail(404, "not_found")
        except Exception as exc:  # noqa: BLE001
            self._internal_error(exc)

    def do_POST(self) -> None:  # noqa: N802
        try:
            if not self._host_ok() or not self._token_ok():
                return self._fail(403, "forbidden")
            path = self.path.split("?", 1)[0]
            if path == "/api/ping":
                self.server.last_ping = time.monotonic()
                self.server.bye_at = None
                return self._json(200, {"ok": True})
            if path == "/api/bye":
                self.server.bye_at = time.monotonic()
                return self._json(200, {"ok": True})
            handlers = {
                "/api/state": self.server.app.state,
                "/api/preview": self.server.app.preview,
                "/api/save": self.server.app.save,
                "/api/skip": self.server.app.skip,
                "/api/back": self.server.app.back,
                "/api/cancel": self.server.app.cancel_edit,
                "/api/delete": self.server.app.delete,
            }
            handler = handlers.get(path)
            if handler is None:
                return self._fail(404, "not_found")
            length = int(self.headers.get("Content-Length", "0") or 0)
            if length < 0 or length > MAX_BODY_BYTES:
                return self._fail(413, "too_large")
            raw = self.rfile.read(length) if length else b"{}"
            try:
                body = json.loads(raw.decode("utf-8"))
            except (ValueError, UnicodeDecodeError):
                return self._fail(400, "bad_request")
            if not isinstance(body, dict):
                return self._fail(400, "bad_request")
            self._json(200, handler(body))
        except BuilderError as exc:
            self._fail(exc.status, exc.code)
        except Exception as exc:  # noqa: BLE001
            self._internal_error(exc)

    def _internal_error(self, exc: BaseException) -> None:
        # Class name only: the message of an exception could contain a sentence.
        print(f"[builder] internal error: {type(exc).__name__}", file=sys.stderr)
        try:
            self._fail(500, "internal")
        except Exception:  # noqa: BLE001
            pass


# --------------------------------------------------------------------------
# The page
# --------------------------------------------------------------------------

PAGE_TEMPLATE = r"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="referrer" content="no-referrer">
<title>Test sentence builder</title>
<style nonce="__NONCE__">
:root {
  color-scheme: light dark;
  --bg: #f3f4ee; --card: #ffffff; --text: #1a1c19; --muted: #5b6358; --line: #c9d0c4;
  --accent: #006e1c; --accent-text: #ffffff; --chip: #d5e8cf; --chip-text: #111f0f;
  --warn-bg: #fff3d6; --warn-text: #5c3d00; --err-bg: #fde4e1; --err-text: #7a1b12;
  --focus: #1e88e5;
}
@media (prefers-color-scheme: dark) {
  :root {
    --bg: #151714; --card: #1e201d; --text: #e2e3dd; --muted: #a8b0a3; --line: #3a4038;
    --accent: #78dc77; --accent-text: #0b2a0b; --chip: #3b4b38; --chip-text: #d5e8cf;
    --warn-bg: #3d3010; --warn-text: #ffdc8a; --err-bg: #4a1f1a; --err-text: #ffb4a9;
    --focus: #64b5f6;
  }
}
* { box-sizing: border-box; }
body {
  margin: 0; background: var(--bg); color: var(--text);
  font-family: -apple-system, BlinkMacSystemFont, "Hiragino Sans", "Hiragino Kaku Gothic ProN", "Yu Gothic", system-ui, sans-serif;
  line-height: 1.5;
}
main { max-width: 760px; margin: 0 auto; padding: 24px 16px 48px; }
header { display: flex; flex-wrap: wrap; align-items: center; gap: 12px 24px; justify-content: space-between; }
h1 { font-size: 1.1rem; margin: 0; font-weight: 600; }
.modes { display: inline-flex; border: 1px solid var(--line); border-radius: 10px; overflow: hidden; }
.modes button { border: 0; background: transparent; color: var(--text); padding: 6px 16px; font: inherit; cursor: pointer; }
.modes button[aria-pressed="true"] { background: var(--accent); color: var(--accent-text); }
#progress { color: var(--muted); font-size: 0.95rem; margin: 8px 0 16px; }
.card { background: var(--card); border: 1px solid var(--line); border-radius: 16px; padding: 20px 20px 16px; }
.chip { display: inline-block; background: var(--chip); color: var(--chip-text); border-radius: 999px; padding: 2px 12px; font-size: 0.8rem; }
#instruction { font-size: 1.45rem; font-weight: 600; margin: 12px 0 14px; line-height: 1.45; }
#hint { color: var(--muted); margin: -10px 0 16px; }
.banner { background: var(--chip); color: var(--chip-text); border-radius: 10px; padding: 6px 12px; margin: 0 0 12px; font-size: 0.9rem; }
textarea, input[type="text"] {
  width: 100%; font: inherit; font-size: 1.2rem; padding: 10px 12px; border-radius: 10px;
  border: 1px solid var(--line); background: var(--bg); color: var(--text);
}
textarea { resize: vertical; min-height: 4.2em; }
textarea:focus, input[type="text"]:focus, button:focus-visible { outline: 3px solid var(--focus); outline-offset: 1px; }
label.ctx { display: flex; gap: 8px; align-items: flex-start; margin: 10px 0 0; font-size: 0.9rem; color: var(--muted); }
label.field { display: block; font-size: 0.85rem; color: var(--muted); margin: 0 0 4px; }
.sentence-shown { font-size: 1.15rem; margin: 0 0 12px; }
.rows { width: 100%; border-collapse: collapse; font-size: 0.9rem; margin: 4px 0 8px; }
.rows th, .rows td { text-align: left; padding: 4px 8px; border-bottom: 1px solid var(--line); }
.warnings { list-style: none; padding: 0; margin: 10px 0 0; }
.warnings li { background: var(--warn-bg); color: var(--warn-text); border-radius: 8px; padding: 6px 12px; margin: 6px 0 0; font-size: 0.9rem; }
.error { background: var(--err-bg); color: var(--err-text); border-radius: 8px; padding: 6px 12px; margin: 10px 0 0; font-size: 0.9rem; }
.actions { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; margin-top: 16px; }
.actions .spacer { flex: 1; }
button.btn { font: inherit; border: 1px solid var(--line); background: transparent; color: var(--text); border-radius: 10px; padding: 6px 16px; cursor: pointer; }
button.btn.primary { background: var(--accent); color: var(--accent-text); border-color: var(--accent); }
button.btn:disabled { opacity: 0.4; cursor: default; }
.keys { color: var(--muted); font-size: 0.85rem; margin: 10px 0 0; }
footer { color: var(--muted); font-size: 0.85rem; margin-top: 16px; }
.hidden { display: none !important; }
</style>
</head>
<body>
<main>
  <header>
    <h1>Test sentence builder</h1>
    <div class="modes" role="group" aria-label="Language">
      <button id="mode-ja" type="button" aria-pressed="true">Japanese</button>
      <button id="mode-en" type="button" aria-pressed="false">English</button>
    </div>
  </header>
  <p id="progress" aria-live="polite"></p>

  <section class="card" id="card">
    <div id="done" class="hidden">
      <p><strong>All prompts in this mode are used.</strong></p>
      <p>Switch the language above, or press Ctrl+C in the terminal to stop.</p>
    </div>
    <div id="work">
      <span class="chip" id="category"></span>
      <p id="instruction"></p>
      <p id="hint"></p>
      <div id="banner" class="banner hidden"></div>

      <div id="write">
        <textarea id="sentence" rows="2" autocomplete="off" autocapitalize="off" spellcheck="false" aria-label="Your sentence"></textarea>
        <label class="ctx hidden" id="ctx-label"><input type="checkbox" id="ctx"> <span id="ctx-text"></span></label>
        <p class="keys">Type one natural sentence, then press Enter.</p>
      </div>

      <div id="check" class="hidden">
        <p class="sentence-shown" id="sentence-shown"></p>
        <div id="reading-box">
          <label class="field" for="reading">Reading (fix it if it is wrong)</label>
          <input type="text" id="reading" autocomplete="off" spellcheck="false">
        </div>
        <div id="rows-box" class="hidden">
          <label class="field">Rows that will be saved</label>
          <table class="rows"><thead><tr><th>typed</th><th>expected</th><th>kind</th></tr></thead><tbody id="rows"></tbody></table>
        </div>
        <ul class="warnings" id="warnings"></ul>
        <p class="keys">Enter saves. Esc goes back to the sentence.</p>
      </div>

      <div id="error" class="error hidden" role="alert"></div>
    </div>
    <div class="actions">
      <button type="button" class="btn" id="skip">Skip</button>
      <button type="button" class="btn" id="back">Back</button>
      <button type="button" class="btn" id="delete">Delete</button>
      <span class="spacer"></span>
      <button type="button" class="btn primary" id="go">Enter</button>
    </div>
  </section>
  <footer>Your sentences stay on this Mac, only in testset.tsv and english.tsv. They are kept out of training automatically by testset_guard.</footer>
</main>
<script nonce="__NONCE__">
"use strict";
const TOKEN = "__TOKEN__";
const MESSAGES = {
  set_phrase: "This is only a set phrase. A fuller sentence makes a better test. Enter saves it anyway.",
  short: "Under 6 characters. Enter saves it anyway.",
  duplicate: "You already saved this sentence.",
  no_japanese: "No Japanese characters in this sentence.",
  few_words: "Fewer than 3 words: few rows can be made from it.",
  empty: "Type a sentence first.",
  too_long: "That sentence is too long.",
  reading_empty: "The reading is empty.",
  reading_failed: "The reading could not be computed.",
  no_reader: "The reading tool is not available.",
  nothing_to_edit: "Nothing to edit here.",
  nothing_to_delete: "Nothing to delete here.",
  file_changed: "The file was changed outside this page. Edit it by hand.",
  forbidden: "The page lost its connection. Reload it.",
  internal: "Something went wrong. Nothing was saved."
};
const el = id => document.getElementById(id);
let lang = location.hash === "#en" ? "en" : "ja";
let state = null;
let view = "write";
let pending = null;
let busy = false;
let composing = false;
let compEnd = 0;
let deleteArmed = null;

async function api(path, body) {
  const res = await fetch(path, {
    method: "POST", cache: "no-store",
    headers: { "Content-Type": "application/json", "X-Builder-Token": TOKEN },
    body: JSON.stringify(body || {})
  });
  let data = null;
  try { data = await res.json(); } catch (e) { data = null; }
  if (!data || !data.ok) { throw new Error((data && data.error) || "internal"); }
  return data;
}

function showError(code) {
  const box = el("error");
  if (!code) { box.classList.add("hidden"); box.textContent = ""; return; }
  box.textContent = MESSAGES[code] || MESSAGES.internal;
  box.classList.remove("hidden");
}

function setView(next) {
  view = next;
  el("write").classList.toggle("hidden", next !== "write");
  el("check").classList.toggle("hidden", next !== "check");
  el("go").textContent = next === "write" ? "Next (Enter)" : "Save (Enter)";
  focusInput();
}

function focusInput() {
  const target = view === "write" ? el("sentence") : (lang === "ja" ? el("reading") : el("go"));
  target.focus();
}

function render(data) {
  state = data;
  const p = data.progress;
  el("progress").textContent = p.ja.done + " / " + p.ja.target + " Japanese, " + p.en.done + " / " + p.en.target + " English";
  el("mode-ja").setAttribute("aria-pressed", String(lang === "ja"));
  el("mode-en").setAttribute("aria-pressed", String(lang === "en"));
  const sentence = el("sentence");
  sentence.lang = lang === "ja" ? "ja" : "en";
  const hasPrompt = !!data.prompt;
  el("work").classList.toggle("hidden", !hasPrompt);
  el("done").classList.toggle("hidden", hasPrompt);
  el("go").classList.toggle("hidden", !hasPrompt);
  el("skip").classList.toggle("hidden", !hasPrompt);
  el("back").disabled = !data.can_back;
  el("delete").disabled = !data.can_delete;
  disarmDelete();
  if (hasPrompt) {
    el("category").textContent = data.prompt.category;
    el("instruction").textContent = data.prompt.text;
    el("hint").textContent = data.prompt.hint;
    el("hint").classList.toggle("hidden", !data.prompt.hint);
    const banner = el("banner");
    banner.classList.toggle("hidden", !data.editing);
    banner.textContent = data.editing ? "Editing the last saved sentence. Enter saves your change, Esc keeps the old one." : "";
    const ctx = data.context;
    el("ctx-label").classList.toggle("hidden", !ctx.available);
    el("ctx").checked = !!ctx.default_on;
    el("ctx-text").textContent = ctx.available ? "Use my previous sentence as context: " + ctx.sentence : "";
  }
  pending = null;
  setView("write");
  sentenceBox().value = data.editing ? data.sentence : "";
  if (data.editing && hasPrompt) { el("ctx").checked = !!data.use_context; }
}

async function load(prefill) {
  showError(null);
  try {
    const data = await api("/api/state", { lang });
    render(data);
    if (prefill) { sentenceBox().value = prefill; }
    focusInput();
  } catch (e) { showError(e.message); }
}

function sentenceBox() { return el("sentence"); }

async function toCheck() {
  if (busy || !state || !state.prompt) { return; }
  const text = sentenceBox().value;
  if (!text.trim()) { showError("empty"); return; }
  busy = true; showError(null);
  try {
    const data = await api("/api/preview", {
      lang, prompt_id: state.prompt.id, sentence: text, use_context: el("ctx").checked
    });
    pending = data;
    el("sentence-shown").textContent = data.sentence;
    el("reading-box").classList.toggle("hidden", lang !== "ja");
    el("rows-box").classList.toggle("hidden", lang !== "en");
    if (lang === "ja") { el("reading").value = data.reading; }
    const rows = el("rows"); rows.textContent = "";
    if (lang === "en") {
      for (const r of data.rows) {
        const tr = document.createElement("tr");
        for (const cell of r) { const td = document.createElement("td"); td.textContent = cell; tr.appendChild(td); }
        rows.appendChild(tr);
      }
      if (!data.rows.length) {
        const tr = document.createElement("tr"); const td = document.createElement("td");
        td.colSpan = 3; td.textContent = "(no new rows for this sentence)"; tr.appendChild(td); rows.appendChild(tr);
      }
    }
    const list = el("warnings"); list.textContent = "";
    for (const code of data.warnings) {
      const li = document.createElement("li"); li.textContent = MESSAGES[code] || code; list.appendChild(li);
    }
    setView("check");
    if (lang === "ja") { el("reading").select(); }
  } catch (e) { showError(e.message); }
  busy = false;
}

async function save() {
  if (busy || !pending) { return; }
  busy = true; showError(null);
  try {
    const data = await api("/api/save", {
      lang, prompt_id: state.prompt.id, sentence: pending.sentence,
      reading: lang === "ja" ? el("reading").value : "", use_context: el("ctx").checked
    });
    render(data);
    sentenceBox().value = "";
    focusInput();
  } catch (e) { showError(e.message); }
  busy = false;
}

async function advance() { if (view === "write") { await toCheck(); } else { await save(); } }

async function skip() {
  if (busy || !state || !state.prompt) { return; }
  busy = true; showError(null);
  try {
    const data = await api("/api/skip", { lang, prompt_id: state.prompt.id });
    render(data); sentenceBox().value = ""; focusInput();
  } catch (e) { showError(e.message); }
  busy = false;
}

async function back() {
  if (busy || !state || !state.can_back) { return; }
  busy = true; showError(null);
  try {
    const data = await api("/api/back", { lang });
    render(data); sentenceBox().value = data.sentence; el("ctx").checked = !!data.use_context; focusInput();
  } catch (e) { showError(e.message); }
  busy = false;
}

function disarmDelete() {
  if (deleteArmed) { clearTimeout(deleteArmed); deleteArmed = null; }
  el("delete").textContent = "Delete";
}

async function del() {
  if (busy || !state || !state.can_delete) { return; }
  if (!deleteArmed) {
    el("delete").textContent = "Delete last saved? Click again";
    deleteArmed = setTimeout(disarmDelete, 4000);
    return;
  }
  disarmDelete();
  busy = true; showError(null);
  try {
    const data = await api("/api/delete", { lang });
    render(data); sentenceBox().value = ""; focusInput();
  } catch (e) { showError(e.message); }
  busy = false;
}

async function cancelStep() {
  if (view === "check") { setView("write"); return; }
  if (state && state.editing) {
    try { render(await api("/api/cancel", { lang })); sentenceBox().value = ""; focusInput(); } catch (e) { showError(e.message); }
  }
}

function isPlainEnter(e) {
  return e.key === "Enter" && !e.shiftKey && !e.isComposing && e.keyCode !== 229
    && !composing && (performance.now() - compEnd) > 40;
}

for (const id of ["sentence", "reading"]) {
  const box = el(id);
  box.addEventListener("compositionstart", () => { composing = true; });
  box.addEventListener("compositionend", () => { composing = false; compEnd = performance.now(); });
}
document.addEventListener("keydown", e => {
  const target = e.target;
  const inField = target === el("sentence") || target === el("reading");
  if (e.key === "Enter") {
    if (!inField && target !== document.body && target !== el("go")) { return; }
    if (!isPlainEnter(e)) { if (!e.isComposing && !composing) { e.preventDefault(); } return; }
    e.preventDefault(); advance();
  } else if (e.key === "Escape") {
    if (e.isComposing || composing) { return; }
    e.preventDefault(); cancelStep();
  }
});
el("go").addEventListener("click", advance);
el("skip").addEventListener("click", skip);
el("back").addEventListener("click", back);
el("delete").addEventListener("click", del);
for (const mode of ["ja", "en"]) {
  el("mode-" + mode).addEventListener("click", () => {
    if (lang === mode) { return; }
    lang = mode; location.hash = mode === "en" ? "#en" : "#ja"; load("");
  });
}

function ping() { fetch("/api/ping", { method: "POST", headers: { "X-Builder-Token": TOKEN }, cache: "no-store" }).catch(() => {}); }
ping();
setInterval(ping, __PING_MS__);
window.addEventListener("pagehide", () => { try { navigator.sendBeacon("/api/bye?t=" + encodeURIComponent(TOKEN)); } catch (e) {} });
load("");
</script>
</body>
</html>
"""


def render_page(security: PageSecurity) -> str:
    return (
        PAGE_TEMPLATE.replace("__NONCE__", security.nonce)
        .replace("__TOKEN__", security.token)
        .replace("__PING_MS__", str(int(PING_INTERVAL_SECONDS * 1000)))
    )


# --------------------------------------------------------------------------
# Command line
# --------------------------------------------------------------------------


def default_data_dir() -> Path:
    return Path(os.path.expanduser("~")) / "ime" / "testset"


def default_personal_dict() -> Path:
    return Path(os.path.expanduser("~")) / "ime" / "user-dicts" / "personal.tsv"


def parse_args(argv: Sequence[str] | None = None) -> argparse.Namespace:
    ap = argparse.ArgumentParser(
        description="Local page that gives you writing prompts and saves your sentences as test rows."
    )
    ap.add_argument("--data-dir", type=Path, default=None, help="folder for testset.tsv and english.tsv (default ~/ime/testset)")
    ap.add_argument("--prompts", type=Path, default=DEFAULT_PROMPTS, help="prompt file (default tools/ai/testset_prompts.tsv)")
    ap.add_argument("--personal-dict", type=Path, default=None, help="personal.tsv for readings (default ~/ime/user-dicts/personal.tsv if it exists)")
    ap.add_argument("--no-personal-dict", action="store_true", help="do not load personal.tsv")
    ap.add_argument("--port", type=int, default=0, help="port on 127.0.0.1 (default: any free port)")
    ap.add_argument("--lang", choices=("ja", "en"), default="ja", help="mode the page opens in")
    ap.add_argument("--no-browser", action="store_true", help="print the address only")
    return ap.parse_args(argv)


def main(argv: Sequence[str] | None = None) -> int:
    args = parse_args(argv)
    data_dir = args.data_dir or default_data_dir()
    prompts = load_prompts(args.prompts)

    personal: Path | None = None
    if not args.no_personal_dict:
        personal = args.personal_dict or default_personal_dict()
        if not personal.is_file():
            personal = None
    try:
        reader = JapaneseReader(personal)
    except Exception as exc:  # noqa: BLE001
        print(
            f"Cannot start the reading tool ({type(exc).__name__}). Run tools/ai/testset_builder.sh, "
            "which uses ~/ime/build-tools/venv-ai (SudachiPy).",
            file=sys.stderr,
        )
        return 2

    def log(message: str) -> None:
        print(f"[builder] {message}", flush=True)

    app: BuilderApp | None = None
    problem = ""
    try:
        app = BuilderApp(data_dir, prompts, reader, log)
        counts = app.store.counts()
    except BuilderError as exc:
        problem = exc.code
    except OSError as exc:
        problem = type(exc).__name__
    if problem:
        if app is not None:
            app.close()
        reader.close()
        print(f"Cannot open {data_dir}: {problem}", file=sys.stderr)
        return 2

    server = BuilderServer(app, args.port)
    url = f"http://127.0.0.1:{server.port}/" + ("#en" if args.lang == "en" else "")
    print("Test sentence builder")
    print(f"  Page:   {url}")
    print(f"  Files:  {app.store.files['ja']}")
    print(f"          {app.store.files['en']}")
    print(f"  Saved so far: {counts['ja']} Japanese, {counts['en']} English")
    if reader.personal_entries_loaded:
        print(f"  Readings also use {reader.personal_entries_loaded} words from {personal}")
    if app.store.loose_folder:
        print("  Note: the folder is readable by others; the files are 0600.")
    print("  Nothing leaves this Mac. Ctrl+C or closing the page stops it.", flush=True)

    def on_signal(signum: int, _frame: object) -> None:
        server.request_stop("signal")

    signal.signal(signal.SIGTERM, on_signal)
    signal.signal(signal.SIGINT, on_signal)
    threading.Thread(target=server.watchdog, daemon=True).start()
    if not args.no_browser:
        try:
            webbrowser.open(url)
        except Exception:  # noqa: BLE001
            print("Could not open a browser; open the address above.")
    try:
        server.serve_forever(poll_interval=0.2)
    finally:
        server.server_close()
        counts = app.store.counts()
        saved = app.store.saved_this_run
        print(
            f"Stopped: {saved['ja']} Japanese and {saved['en']} English sentences saved this run; "
            f"{counts['ja']} Japanese, {counts['en']} English in the files.",
            flush=True,
        )
        app.close()
        reader.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
