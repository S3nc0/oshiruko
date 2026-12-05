#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Offline tests for tools/ai/testset_builder.py (the test sentence builder).

Run with the AI virtualenv (SudachiPy):
  ~/ime/build-tools/venv-ai/bin/python -m unittest tools.ai.tests.test_testset_builder -v
All sentences below are made up. The tests use temporary folders only and never
touch ~/ime/testset.
"""

from __future__ import annotations

import contextlib
import http.client
import io
import json
import os
from pathlib import Path
import re
import signal
import socket
import stat
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from unittest import mock

from tools.ai import testset_builder as tb
from tools.ai.testset_guard import load_english_testset, load_japanese_testset
from tools.ai.zenz_prompt import normalize_reading_for_zenz


def _sudachi_available() -> bool:
    try:
        import sudachipy  # noqa: F401
        import sudachidict_core  # noqa: F401
        return True
    except ImportError:
        return False


class FakeReader:
    """Stands in for SudachiPy where the reading itself is not under test."""

    personal_entries_loaded = 0

    def reading(self, sentence: str) -> str:
        return "テスト" + str(len(sentence))

    def close(self) -> None:
        pass


# Words that must never appear in log output or errors (made up on purpose).
MARKER_JA = "ゾルバクスの秘密計画"
MARKER_EN = "zorvax secret plan"


def make_app(root: Path, reader: object | None = None) -> tb.BuilderApp:
    return tb.BuilderApp(root / "testset", tb.load_prompts(), reader if reader is not None else FakeReader())


class PromptFileTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.prompts = tb.load_prompts()

    def test_counts(self) -> None:
        self.assertGreaterEqual(len(self.prompts["ja"]), 340)
        self.assertGreaterEqual(len(self.prompts["en"]), 115)

    def test_every_prompt_has_what_the_page_shows(self) -> None:
        for lang, prompts in self.prompts.items():
            for p in prompts:
                self.assertEqual(p.lang, lang)
                self.assertTrue(p.category and p.text)
                if lang == "ja":
                    self.assertTrue(p.hint, p.id)
                    self.assertTrue(re.search(r"[぀-ヿ一-鿿]", p.text), p.id)
                    self.assertTrue(re.match(r"^[A-Za-z]", p.hint), p.id)
                else:
                    self.assertRegex(p.text, r"^[A-Z]")
                self.assertNotIn("\t", p.text)

    def test_ids_are_unique_and_ordered(self) -> None:
        ids = [p.id for lang in self.prompts for p in self.prompts[lang]]
        self.assertEqual(len(ids), len(set(ids)))
        for lang, prefix in (("ja", "J"), ("en", "E")):
            self.assertEqual(
                [p.id for p in self.prompts[lang]],
                [f"{prefix}{i:03d}" for i in range(1, len(self.prompts[lang]) + 1)],
            )

    def test_every_category_is_covered_in_the_first_hundred(self) -> None:
        for lang in ("ja", "en"):
            every = {p.category for p in self.prompts[lang]}
            first = {p.category for p in self.prompts[lang][:100]}
            self.assertEqual(first, every, lang)
        wanted = {
            "homophone", "technical", "name", "casual", "formal", "long", "date-time",
            "number-unit", "address", "loanword", "question", "request", "apology",
            "reply", "symbol",
        }
        self.assertEqual({p.category for p in self.prompts["ja"]}, wanted)

    def test_categories_are_spread_out(self) -> None:
        for lang, prompts in self.prompts.items():
            categories = {p.category for p in prompts}
            # Every window of 40 prompts shows most categories, so the owner
            # never writes one kind of sentence for long.
            for start in range(0, len(prompts) - 40, 20):
                window = {p.category for p in prompts[start:start + 40]}
                self.assertGreaterEqual(len(window), min(len(categories), 8), (lang, start))

    def test_each_category_has_enough_prompts(self) -> None:
        for lang, minimum in (("ja", 14), ("en", 10)):
            counts: dict[str, int] = {}
            for p in self.prompts[lang]:
                counts[p.category] = counts.get(p.category, 0) + 1
            for category, n in counts.items():
                self.assertGreaterEqual(n, minimum, (lang, category))

    def test_follow_ups_follow_their_parent(self) -> None:
        for lang, prompts in self.prompts.items():
            self.assertFalse(prompts[0].follows)
            for i, p in enumerate(prompts):
                if p.follows:
                    self.assertEqual(p.category, prompts[i - 1].category)
        self.assertGreaterEqual(sum(p.follows for p in self.prompts["ja"]), 2)

    def test_no_duplicate_prompts(self) -> None:
        for prompts in self.prompts.values():
            texts = [p.text for p in prompts]
            self.assertEqual(len(texts), len(set(texts)))

    def test_no_real_company_or_tool_names(self) -> None:
        text = Path(tb.DEFAULT_PROMPTS).read_text(encoding="utf-8").lower()
        for name in ("apple", "microsoft", "amazon", "toyota", "twitter", "excel", "slack", "zoom", "iphone"):
            self.assertIsNone(re.search(rf"\b{name}\b", text), name)
        for name in ("トヨタ", "ソニー", "楽天", "ユニクロ"):
            self.assertNotIn(name, text)

    def test_prompt_loader_rejects_bad_files(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            bad = Path(d) / "p.tsv"
            bad.write_text("J001\tja\tformal\tテキスト\thint\t\nJ001\tja\tformal\t別\thint\t\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                tb.load_prompts(bad)
            bad.write_text("J001\tfr\tformal\tx\t\t\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                tb.load_prompts(bad)


class SentenceChecksTest(unittest.TestCase):
    def test_clean_sentence(self) -> None:
        self.assertEqual(tb.clean_sentence("  今日は\t晴れ\nです。  "), "今日は 晴れ です。")
        self.assertEqual(tb.clean_sentence("a\x00b\ufeffc"), "abc")
        with self.assertRaises(tb.BuilderError) as ctx:
            tb.clean_sentence("   ")
        self.assertEqual(ctx.exception.code, "empty")
        with self.assertRaises(tb.BuilderError) as ctx:
            tb.clean_sentence("あ" * (tb.MAX_SENTENCE_CHARS + 1))
        self.assertEqual(ctx.exception.code, "too_long")
        with self.assertRaises(tb.BuilderError):
            tb.clean_sentence(None)

    def test_clean_sentence_never_puts_text_in_the_error(self) -> None:
        with self.assertRaises(tb.BuilderError) as ctx:
            tb.clean_sentence(MARKER_JA * 100)
        self.assertNotIn("ゾルバクス", str(ctx.exception))

    def test_warnings_ja(self) -> None:
        known = {tb.canonical_overlap_key("今日は図書館で本を借りました。")}
        w = lambda s: tb.sentence_warnings("ja", s, known)  # noqa: E731
        self.assertEqual(w("お世話になっております。"), ["set_phrase"])
        self.assertEqual(w("お世話になっております"), ["set_phrase"])
        self.assertIn("set_phrase", w("お疲れ様です！"))
        self.assertEqual(w("今日は図書館で本を借りました。"), ["duplicate"])
        self.assertEqual(w("今日は図書館で本を借りました"), ["duplicate"])
        self.assertIn("short", w("はい。"))
        self.assertIn("short", w("了解です。"))
        self.assertEqual(w("明日の会議は十時からにしましょう。"), [])
        self.assertIn("no_japanese", w("This is English only."))
        # A set phrase inside a longer sentence is fine.
        self.assertEqual(w("いつもお世話になっております、田中です。"), [])

    def test_warnings_en(self) -> None:
        known = {tb.canonical_overlap_key("I will call you tomorrow morning.")}
        w = lambda s: tb.sentence_warnings("en", s, known)  # noqa: E731
        self.assertIn("set_phrase", w("Thank you."))
        self.assertIn("short", w("Okay!"))
        self.assertIn("few_words", w("Okay then."))
        self.assertIn("duplicate", w("i will call you tomorrow morning"))
        self.assertEqual(w("Could you move the meeting to Thursday?"), [])

    def test_warnings_never_block_saving(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            app = make_app(Path(d))
            pid = app.state({"lang": "ja"})["prompt"]["id"]
            try:
                body = {"lang": "ja", "prompt_id": pid, "sentence": "お世話になっております。"}
                self.assertEqual(app.preview(body)["warnings"], ["set_phrase"])
                saved = app.save({**body, "reading": "おせわになっております。"})
                self.assertEqual(saved["progress"]["ja"]["done"], 1)
                # Saved twice: the second time it is also a duplicate.
                pid2 = saved["prompt"]["id"]
                body2 = {"lang": "ja", "prompt_id": pid2, "sentence": "お世話になっております。"}
                self.assertEqual(app.preview(body2)["warnings"], ["set_phrase", "duplicate"])
                self.assertEqual(app.save({**body2, "reading": "x"})["progress"]["ja"]["done"], 2)
            finally:
                app.close()


@unittest.skipUnless(_sudachi_available(), "SudachiPy not installed in this Python")
class ReadingTest(unittest.TestCase):
    SENTENCES = [
        "取引先の田中さんに、資料を送りました。",
        "来週の月曜日の午前十時に打ち合わせをしたいと思います。",
        "Wi-Fiのパスワードを教えてください！",
        "参加費は一人1,500円（税込）です。",
        "機械の異常を見つけたので連絡します。",
        "ＵＳＢメモリを会議室に忘れました。",
        "東京都新宿区の一丁目二番三号です。",
        "ミーティングの前にスケジュールを調整します。",
    ]

    def test_reading_matches_make_japanese_pairs(self) -> None:
        from tools.ai.make_japanese_pairs import SudachiReadingExtractor

        reader = tb.JapaneseReader()
        try:
            with SudachiReadingExtractor() as extractor:
                for sentence in self.SENTENCES:
                    self.assertEqual(
                        reader.reading(sentence),
                        extractor.sentence_to_katakana_reading(sentence),
                        sentence,
                    )
        finally:
            reader.close()

    def test_reading_uses_the_personal_dictionary_like_the_pair_scripts(self) -> None:
        from tools.ai.make_japanese_pairs import SudachiReadingExtractor

        with tempfile.TemporaryDirectory() as d:
            personal = Path(d) / "personal.tsv"
            personal.write_text(
                "おしるこ\tお汁粉\t名詞\tproject name\nみどりはら\t翠原\t姓\tfictional surname\n",
                encoding="utf-8",
            )
            reader = tb.JapaneseReader(personal)
            try:
                text = "翠原さんはお汁粉を作りました。"
                got = reader.reading(text)
                self.assertIn("ミドリハラ", got)
                self.assertIn("オシルコ", got)
                with SudachiReadingExtractor(personal) as extractor:
                    self.assertEqual(got, extractor.sentence_to_katakana_reading(text))
            finally:
                reader.close()

    def test_preview_shows_hiragana_and_save_writes_the_pair_script_reading(self) -> None:
        from tools.ai.make_japanese_pairs import SudachiReadingExtractor

        reader = tb.JapaneseReader()
        with tempfile.TemporaryDirectory() as d:
            app = make_app(Path(d), reader)
            try:
                with SudachiReadingExtractor() as extractor:
                    for sentence in self.SENTENCES:
                        state = app.state({"lang": "ja"})
                        pid = state["prompt"]["id"]
                        shown = app.preview({"lang": "ja", "prompt_id": pid, "sentence": sentence})["reading"]
                        self.assertFalse(re.search(r"[ァ-ヶ]", shown.replace("ー", "")), shown)
                        app.save({"lang": "ja", "prompt_id": pid, "sentence": sentence, "reading": shown})
                    rows = load_japanese_testset(Path(d) / "testset" / "testset.tsv")
                    self.assertEqual([r.expected for r in rows], self.SENTENCES)
                    with SudachiReadingExtractor() as extractor:
                        for row in rows:
                            self.assertEqual(
                                row.reading, extractor.sentence_to_katakana_reading(row.expected), row.expected
                            )
            finally:
                app.close()
                reader.close()


class ReadingNormalisationTest(unittest.TestCase):
    def test_edited_reading_goes_through_the_zenz_normalisation(self) -> None:
        self.assertEqual(tb.normalize_edited_reading("ほんをよみました。"), "ホンヲヨミマシタ。")
        self.assertEqual(tb.normalize_edited_reading("ＵＳＢめもり！"), "USBメモリ!")
        self.assertEqual(tb.normalize_edited_reading("  とりひき\tさき \n"), "トリヒキ サキ")
        self.assertEqual(
            tb.normalize_edited_reading("わいふぁいWi-Fi（１０）"),
            normalize_reading_for_zenz("わいふぁいWi-Fi（１０）"),
        )
        with self.assertRaises(tb.BuilderError):
            tb.normalize_edited_reading("   ")
        with self.assertRaises(tb.BuilderError):
            tb.normalize_edited_reading(None)

    def test_katakana_to_hiragana_round_trips_through_normalisation(self) -> None:
        for kata in ("トリヒキサキノタナカサン、ヴァイオリンヲヒク。", "Wi-Fiノパスワード!", "コーヒー１ハイ"):
            half = normalize_reading_for_zenz(kata)
            shown = tb.katakana_to_hiragana(half)
            self.assertEqual(normalize_reading_for_zenz(shown), half)


class EnglishRowsTest(unittest.TestCase):
    SENTENCE = "Could you send me the quarterly report by Friday afternoon, please?"

    def test_rows_are_derived_as_documented(self) -> None:
        rows = tb.derive_english_rows(self.SENTENCE)
        self.assertEqual(
            rows,
            [
                ("Cou", "Could", "completion"),
                ("rep", "report", "completion"),
                ("ple", "please", "completion"),
                ("Could you", "send", "next-word"),
                ("Could you send me the quarterly", "report", "next-word"),
                ("Could you send me the quarterly report by Friday afternoon,", "please", "next-word"),
            ],
        )

    def test_rows_match_what_score_english_reads(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "english.tsv"
            lines = [tb.SENTENCE_COMMENT_PREFIX + self.SENTENCE]
            lines += ["\t".join(r) for r in tb.derive_english_rows(self.SENTENCE)]
            path.write_text("\n".join(lines) + "\n", encoding="utf-8")
            rows = load_english_testset(path)
            self.assertEqual({r.kind for r in rows}, {"completion", "next-word"})
            self.assertEqual(len(rows), 6)

    def test_no_typo_rows_and_no_made_up_words(self) -> None:
        for sentence in (self.SENTENCE, "I was thinking about taking the earlier train tomorrow."):
            rows = tb.derive_english_rows(sentence)
            words = set(re.findall(r"[A-Za-z']+", sentence))
            self.assertNotIn("typo", {r[2] for r in rows})
            for typed, expected, kind in rows:
                self.assertIn(expected, words)
                if kind == "completion":
                    self.assertTrue(expected.startswith(typed))
                    self.assertLess(len(typed), len(expected))
                    self.assertGreaterEqual(len(expected), 4)
                else:
                    self.assertTrue(sentence.startswith(typed) or sentence[sentence.index(typed):].startswith(typed))
                    self.assertFalse(typed.endswith(" "))
                    self.assertGreaterEqual(len(typed.split()), 2)

    def test_prefix_lengths(self) -> None:
        self.assertEqual(tb._completion_prefix_length(4), 2)
        self.assertEqual(tb._completion_prefix_length(5), 3)
        self.assertEqual(tb._completion_prefix_length(7), 3)
        self.assertEqual(tb._completion_prefix_length(8), 4)

    def test_limits_and_determinism(self) -> None:
        long_sentence = " ".join(["alpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi"] * 2)
        rows = tb.derive_english_rows(long_sentence)
        self.assertEqual(rows, tb.derive_english_rows(long_sentence))
        self.assertLessEqual(sum(r[2] == "completion" for r in rows), tb.MAX_COMPLETION_ROWS)
        self.assertLessEqual(sum(r[2] == "next-word" for r in rows), tb.MAX_NEXT_WORD_ROWS)
        for typed, _expected, kind in rows:
            if kind == "next-word":
                self.assertLessEqual(len(typed.split()), tb.MAX_NEXT_WORD_CONTEXT_WORDS)

    def test_tokens_with_digits_paths_or_hyphens_are_skipped(self) -> None:
        rows = tb.derive_english_rows("Please email info@example.com about the 2kg well-known package today.")
        expected = {r[1] for r in rows}
        for bad in ("info", "example", "com", "kg", "well", "known"):
            self.assertNotIn(bad, expected)

    def test_short_sentences(self) -> None:
        self.assertEqual(tb.derive_english_rows("Okay."), [("Ok", "Okay", "completion")])
        self.assertEqual(tb.derive_english_rows("Thanks a lot"), [("Tha", "Thanks", "completion"), ("Thanks a", "lot", "next-word")])
        self.assertEqual(tb.derive_english_rows("42 !!"), [])
        self.assertEqual(
            tb.derive_english_rows("I will call you"),
            [
                ("wi", "will", "completion"),
                ("ca", "call", "completion"),
                ("I will", "call", "next-word"),
                ("I will call", "you", "next-word"),
            ],
        )

    def test_rows_already_in_the_file_are_not_written_twice(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            app = make_app(Path(d))
            try:
                first = app.state({"lang": "en"})["prompt"]["id"]
                app.save({"lang": "en", "prompt_id": first, "sentence": self.SENTENCE})
                second = app.state({"lang": "en"})["prompt"]["id"]
                other = "Could you send me the quarterly invoice by Friday afternoon, please?"
                preview = app.preview({"lang": "en", "prompt_id": second, "sentence": other})
                saved = {tuple(r) for r in preview["rows"]}
                self.assertNotIn(("ple", "please", "completion"), saved)
                app.save({"lang": "en", "prompt_id": second, "sentence": other})
                rows = load_english_testset(Path(d) / "testset" / "english.tsv")
                keys = [(r.typed, r.expected, r.kind) for r in rows]
                self.assertEqual(len(keys), len(set(keys)))
            finally:
                app.close()


class TsvWritingTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.root = Path(self._tmp.name)
        self.data = self.root / "testset"
        self.addCleanup(self._tmp.cleanup)

    def save_ja(self, app: tb.BuilderApp, sentence: str, reading: str | None = None, **extra: object) -> dict:
        pid = app.state({"lang": "ja"})["prompt"]["id"]
        return app.save(
            {"lang": "ja", "prompt_id": pid, "sentence": sentence, "reading": reading or "テスト", **extra}
        )

    def test_files_are_created_private(self) -> None:
        old = os.umask(0o022)
        try:
            app = make_app(self.root)
        finally:
            os.umask(old)
        try:
            self.save_ja(app, "今日は図書館で本を借りました。")
            pid = app.state({"lang": "en"})["prompt"]["id"]
            app.save({"lang": "en", "prompt_id": pid, "sentence": EnglishRowsTest.SENTENCE})
        finally:
            app.close()
        self.assertEqual(stat.S_IMODE(self.data.stat().st_mode), 0o700)
        for name in ("testset.tsv", "english.tsv", "builder-progress.tsv"):
            self.assertEqual(stat.S_IMODE((self.data / name).stat().st_mode), 0o600, name)
        self.assertEqual(sorted(p.name for p in self.data.iterdir()), ["builder-progress.tsv", "english.tsv", "testset.tsv"])

    def test_umask_zero_still_gives_0600_and_0700(self) -> None:
        old = os.umask(0)
        try:
            app = make_app(self.root)
            self.save_ja(app, "今日は図書館で本を借りました。")
            app.close()
        finally:
            os.umask(old)
        self.assertEqual(stat.S_IMODE(self.data.stat().st_mode), 0o700)
        self.assertEqual(stat.S_IMODE((self.data / "testset.tsv").stat().st_mode), 0o600)

    def test_japanese_row_format(self) -> None:
        app = make_app(self.root)
        try:
            state = app.state({"lang": "ja"})
            category = state["prompt"]["category"]
            self.save_ja(app, "今日は図書館で本を借りました。", "キョウハトショカンデホンヲカリマシタ。")
        finally:
            app.close()
        raw = (self.data / "testset.tsv").read_bytes()
        self.assertTrue(raw.endswith(b"\n"))
        self.assertEqual(
            raw.decode("utf-8"),
            f"キョウハトショカンデホンヲカリマシタ。\t今日は図書館で本を借りました。\t{category}\n",
        )
        rows = load_japanese_testset(self.data / "testset.tsv")
        self.assertEqual((rows[0].reading, rows[0].expected, rows[0].category, rows[0].context), (
            "キョウハトショカンデホンヲカリマシタ。", "今日は図書館で本を借りました。", category, ""))

    def test_english_file_format_and_counts(self) -> None:
        app = make_app(self.root)
        try:
            pid = app.state({"lang": "en"})["prompt"]["id"]
            response = app.save({"lang": "en", "prompt_id": pid, "sentence": EnglishRowsTest.SENTENCE})
            self.assertEqual(response["saved_rows"], 6)
            self.assertEqual(response["progress"]["en"]["done"], 1)
        finally:
            app.close()
        text = (self.data / "english.tsv").read_text(encoding="utf-8")
        self.assertTrue(text.startswith("# sentence: Could you send me"))
        rows = load_english_testset(self.data / "english.tsv")
        self.assertEqual(len(rows), 6)
        # A new run counts the sentence again from the file.
        app = make_app(self.root)
        try:
            self.assertEqual(app.state({"lang": "en"})["progress"]["en"]["done"], 1)
        finally:
            app.close()

    def test_appends_and_never_overwrites_existing_rows(self) -> None:
        self.data.mkdir(mode=0o700)
        existing = "あさ\t朝\tcasual\nよる\t夜\tcasual"  # no trailing newline, written by hand
        (self.data / "testset.tsv").write_text(existing, encoding="utf-8")
        before = (self.data / "testset.tsv").read_bytes()
        app = make_app(self.root)
        try:
            self.assertEqual(app.state({"lang": "ja"})["progress"]["ja"]["done"], 2)
            self.assertEqual((self.data / "testset.tsv").read_bytes(), before)
            self.save_ja(app, "今日は図書館で本を借りました。")
        finally:
            app.close()
        after = (self.data / "testset.tsv").read_bytes()
        self.assertTrue(after.startswith(before))
        self.assertEqual(len(load_japanese_testset(self.data / "testset.tsv")), 3)
        # A second run appends again and keeps everything before it.
        app = make_app(self.root)
        try:
            self.save_ja(app, "明日は朝から会議があります。")
        finally:
            app.close()
        again = (self.data / "testset.tsv").read_bytes()
        self.assertTrue(again.startswith(after))
        self.assertEqual(len(load_japanese_testset(self.data / "testset.tsv")), 4)

    def test_loose_existing_file_is_tightened_not_replaced(self) -> None:
        self.data.mkdir(mode=0o755)
        path = self.data / "testset.tsv"
        path.write_text("あさ\t朝\tcasual\n", encoding="utf-8")
        os.chmod(path, 0o644)
        app = make_app(self.root)
        try:
            self.assertTrue(app.store.loose_folder)
            self.save_ja(app, "今日は図書館で本を借りました。")
        finally:
            app.close()
        self.assertEqual(stat.S_IMODE(path.stat().st_mode), 0o600)
        self.assertTrue(path.read_text(encoding="utf-8").startswith("あさ\t朝\tcasual\n"))

    def test_symlinks_are_refused(self) -> None:
        self.data.mkdir(mode=0o700)
        target = self.root / "elsewhere.tsv"
        target.write_text("keep\n", encoding="utf-8")
        os.symlink(target, self.data / "testset.tsv")
        app = make_app(self.root)
        try:
            with self.assertRaises(OSError):
                self.save_ja(app, "今日は図書館で本を借りました。")
        finally:
            app.close()
        self.assertEqual(target.read_text(encoding="utf-8"), "keep\n")

    def test_only_one_builder_at_a_time(self) -> None:
        app = make_app(self.root)
        try:
            with self.assertRaises(tb.BuilderError) as ctx:
                make_app(self.root)
            self.assertEqual(ctx.exception.code, "already_running")
        finally:
            app.close()
        make_app(self.root).close()

    def test_appends_survive_a_killed_process(self) -> None:
        """Each row is one write(): a killed process never leaves half a row."""
        self.data.mkdir(mode=0o700)
        path = self.data / "testset.tsv"
        child = (
            "import sys\n"
            f"sys.path.insert(0, {str(Path(tb.__file__).resolve().parents[2])!r})\n"
            "from pathlib import Path\n"
            "from tools.ai import testset_builder as tb\n"
            "p = Path(sys.argv[1])\n"
            "i = 0\n"
            "while True:\n"
            "    i += 1\n"
            "    tb.append_text(p, 'リーディング%d\\t' % i + '長い文' * 300 + '\\tcasual\\n')\n"
        )
        for attempt in range(4):
            proc = subprocess.Popen([sys.executable, "-c", child, str(path)])
            try:
                deadline = time.time() + 20
                while time.time() < deadline and (not path.exists() or path.stat().st_size < 200_000 * (attempt + 1)):
                    time.sleep(0.01)
            finally:
                proc.send_signal(signal.SIGKILL)
                proc.wait()
            data = path.read_bytes()
            self.assertTrue(data.endswith(b"\n"), attempt)
            for line in data.decode("utf-8").splitlines():
                self.assertEqual(len(line.split("\t")), 3, attempt)

    def test_append_after_a_torn_last_line_starts_on_a_new_line(self) -> None:
        self.data.mkdir(mode=0o700)
        path = self.data / "testset.tsv"
        path.write_bytes("あさ\t朝\tcasual\nよる\t夜".encode("utf-8"))
        offset, block = tb.append_text(path, "ひる\t昼\tcasual\n")
        self.assertEqual(path.read_text(encoding="utf-8"), "あさ\t朝\tcasual\nよる\t夜\nひる\t昼\tcasual\n")
        self.assertEqual(block[:1], b"\n")
        self.assertEqual(offset, len("あさ\t朝\tcasual\nよる\t夜".encode("utf-8")))

    def test_failed_replace_leaves_the_file_untouched(self) -> None:
        app = make_app(self.root)
        try:
            self.save_ja(app, "今日は図書館で本を借りました。")
            self.save_ja(app, "明日は朝から会議があります。")
            path = self.data / "testset.tsv"
            before = path.read_bytes()
            with mock.patch("tools.ai.testset_builder.os.replace", side_effect=OSError("disk gone")):
                with self.assertRaises(OSError):
                    app.delete({"lang": "ja"})
            self.assertEqual(path.read_bytes(), before)
            self.assertEqual([p.name for p in self.data.iterdir() if ".tmp-" in p.name], [])
            # The entry is still there: deleting works afterwards.
            app.delete({"lang": "ja"})
            self.assertEqual(path.read_bytes().count(b"\n"), 1)
        finally:
            app.close()

    def test_back_replaces_the_last_row_and_delete_removes_it(self) -> None:
        app = make_app(self.root)
        try:
            self.save_ja(app, "今日は図書館で本を借りました。", "A")
            self.save_ja(app, "明日は朝から会議があります。", "B")
            state = app.state({"lang": "ja"})
            self.assertTrue(state["can_back"] and state["can_delete"])
            back = app.back({"lang": "ja"})
            self.assertEqual(back["sentence"], "明日は朝から会議があります。")
            self.assertTrue(back["editing"])
            # While editing, the same prompt is shown and unchanged text keeps the reading.
            preview = app.preview({"lang": "ja", "prompt_id": back["prompt"]["id"], "sentence": back["sentence"]})
            self.assertEqual(preview["reading"], "B")
            self.assertNotIn("duplicate", preview["warnings"])
            app.save({"lang": "ja", "prompt_id": back["prompt"]["id"], "sentence": "明日は朝から会議があります！", "reading": "C"})
            rows = load_japanese_testset(self.data / "testset.tsv")
            self.assertEqual([r.expected for r in rows], ["今日は図書館で本を借りました。", "明日は朝から会議があります！"])
            self.assertEqual(rows[1].reading, "C")
            self.assertFalse(app.state({"lang": "ja"})["editing"])
            # Delete twice: both rows go, the prompt of the last one comes back first.
            second_prompt = app.state({"lang": "ja"})["prompt"]["id"]
            after = app.delete({"lang": "ja"})
            self.assertEqual(after["progress"]["ja"]["done"], 1)
            self.assertNotEqual(after["prompt"]["id"], second_prompt)
            app.delete({"lang": "ja"})
            self.assertEqual((self.data / "testset.tsv").read_bytes(), b"")
            with self.assertRaises(tb.BuilderError):
                app.delete({"lang": "ja"})
        finally:
            app.close()

    # -- Back and Delete after the newline repair of a file without a final newline

    def test_back_after_newline_repair_keeps_the_previous_row_japanese(self) -> None:
        self.data.mkdir(mode=0o700)
        path = self.data / "testset.tsv"
        original = "あさ\t朝\tcasual".encode("utf-8")  # no final newline, written by hand
        path.write_bytes(original)
        app = make_app(self.root)
        try:
            self.save_ja(app, "今日は晴れです。", "A")
            back = app.back({"lang": "ja"})
            app.save({"lang": "ja", "prompt_id": back["prompt"]["id"], "sentence": "今日は快晴です。", "reading": "B"})
            text = path.read_text(encoding="utf-8")
            self.assertTrue(text.startswith("あさ\t朝\tcasual\nB\t今日は快晴です。\t"), text)
            rows = load_japanese_testset(path)
            self.assertEqual([r.expected for r in rows], ["朝", "今日は快晴です。"])
            self.assertEqual(rows[0].category, "casual")
            # Edit again: still no gluing.
            back = app.back({"lang": "ja"})
            app.save({"lang": "ja", "prompt_id": back["prompt"]["id"], "sentence": "今日は曇りです。", "reading": "C"})
            self.assertEqual([r.expected for r in load_japanese_testset(path)], ["朝", "今日は曇りです。"])
            # Delete restores the file exactly as the owner had it.
            app.delete({"lang": "ja"})
            self.assertEqual(path.read_bytes(), original)
        finally:
            app.close()

    def test_back_after_newline_repair_keeps_the_previous_row_english(self) -> None:
        self.data.mkdir(mode=0o700)
        path = self.data / "english.tsv"
        original = b"hel\thello\tcompletion"
        path.write_bytes(original)
        app = make_app(self.root)
        try:
            pid = app.state({"lang": "en"})["prompt"]["id"]
            app.save({"lang": "en", "prompt_id": pid, "sentence": "Could you send me the quarterly report please?"})
            app.back({"lang": "en"})
            app.save({"lang": "en", "prompt_id": pid, "sentence": "Could you send the updated report tomorrow?"})
            text = path.read_text(encoding="utf-8")
            self.assertTrue(text.startswith("hel\thello\tcompletion\n# sentence: Could you send the updated"), text)
            rows = load_english_testset(path)  # raised ValueError before the fix
            self.assertEqual((rows[0].typed, rows[0].expected, rows[0].kind), ("hel", "hello", "completion"))
            self.assertEqual(text.count(tb.SENTENCE_COMMENT_PREFIX), 1)
            app.delete({"lang": "en"})
            self.assertEqual(path.read_bytes(), original)
        finally:
            app.close()

    def test_replace_tail_adds_the_newline_only_when_text_is_written(self) -> None:
        self.data.mkdir(mode=0o700)
        path = self.data / "testset.tsv"
        path.write_bytes(b"a\tb\tc")
        offset, block = tb.append_text(path, "d\te\tf\n")
        new_block = tb.replace_tail(path, offset, block, "g\th\ti\n")
        self.assertEqual(path.read_bytes(), b"a\tb\tc\ng\th\ti\n")
        self.assertEqual(new_block, b"\ng\th\ti\n")
        tb.replace_tail(path, offset, new_block, "")
        self.assertEqual(path.read_bytes(), b"a\tb\tc")

    def test_back_edit_state_survives_a_reload_or_language_switch(self) -> None:
        app = make_app(self.root)
        try:
            self.save_ja(app, "今日は図書館で本を借りました。", "A")
            back = app.back({"lang": "ja"})
            # A reload or a switch to English and back asks for the state again.
            app.state({"lang": "en"})
            again = app.state({"lang": "ja"})
            self.assertTrue(again["editing"])
            self.assertEqual(again["sentence"], "今日は図書館で本を借りました。")
            self.assertEqual(again["use_context"], back["use_context"])
            self.assertEqual(again["prompt"]["id"], back["prompt"]["id"])
            self.assertNotIn("sentence", app.state({"lang": "en"}))
            app.cancel_edit({"lang": "ja"})
            self.assertNotIn("sentence", app.state({"lang": "ja"}))
        finally:
            app.close()

    def test_curly_apostrophes_are_written_as_ascii(self) -> None:
        rows = tb.derive_english_rows("I think they don\u2019t")
        self.assertTrue(any(r[1] == "don't" for r in rows), rows)
        for row in rows:
            self.assertNotIn("\u2019", "".join(row))
        # Same rows as with an ASCII apostrophe.
        self.assertEqual(rows, tb.derive_english_rows("I think they don't"))

    def test_symlinked_data_dir_or_files_are_refused_cleanly(self) -> None:
        link = self.root / "broken"
        os.symlink(self.root / "nowhere", link)
        with self.assertRaises(tb.BuilderError) as ctx:
            tb.BuilderApp(link, tb.load_prompts(), FakeReader())
        self.assertEqual(ctx.exception.code, "bad_data_dir")
        self.data.mkdir(mode=0o700)
        target = self.root / "elsewhere.tsv"
        target.write_text("keep\n", encoding="utf-8")
        os.symlink(target, self.data / "testset.tsv")
        for argv in (["--data-dir", str(link)], ["--data-dir", str(self.data)]):
            err = io.StringIO()
            with mock.patch.object(tb, "JapaneseReader", lambda _p: FakeReader()), \
                    contextlib.redirect_stderr(err), contextlib.redirect_stdout(io.StringIO()):
                code = tb.main([*argv, "--no-browser", "--no-personal-dict"])
            self.assertEqual(code, 2, argv)
            self.assertNotIn("Traceback", err.getvalue())
            self.assertIn("Cannot open", err.getvalue())
        self.assertEqual(target.read_text(encoding="utf-8"), "keep\n")
        # The progress lock was released again.
        (self.data / "testset.tsv").unlink()
        make_app(self.root).close()

    def test_back_cancel_keeps_the_file(self) -> None:
        app = make_app(self.root)
        try:
            self.save_ja(app, "今日は図書館で本を借りました。")
            before = (self.data / "testset.tsv").read_bytes()
            app.back({"lang": "ja"})
            app.cancel_edit({"lang": "ja"})
            self.assertEqual((self.data / "testset.tsv").read_bytes(), before)
            self.assertFalse(app.state({"lang": "ja"})["editing"])
        finally:
            app.close()

    def test_delete_and_back_refuse_rows_the_owner_changed_or_wrote_earlier(self) -> None:
        self.data.mkdir(mode=0o700)
        (self.data / "testset.tsv").write_text("あさ\t朝\tcasual\n", encoding="utf-8")
        app = make_app(self.root)
        try:
            self.assertFalse(app.state({"lang": "ja"})["can_delete"])
            self.save_ja(app, "今日は図書館で本を借りました。")
            with (self.data / "testset.tsv").open("a", encoding="utf-8") as f:
                f.write("よる\t夜\tcasual\n")  # the owner added a row meanwhile
            self.assertFalse(app.state({"lang": "ja"})["can_delete"])
            with self.assertRaises(tb.BuilderError):
                app.delete({"lang": "ja"})
            self.assertEqual((self.data / "testset.tsv").read_text(encoding="utf-8").count("\n"), 3)
        finally:
            app.close()

    def test_english_back_and_delete(self) -> None:
        app = make_app(self.root)
        try:
            pid = app.state({"lang": "en"})["prompt"]["id"]
            app.save({"lang": "en", "prompt_id": pid, "sentence": EnglishRowsTest.SENTENCE})
            back = app.back({"lang": "en"})
            self.assertEqual(back["sentence"], EnglishRowsTest.SENTENCE)
            app.save({"lang": "en", "prompt_id": pid, "sentence": "Could you send me the final invoice tomorrow morning?"})
            text = (self.data / "english.tsv").read_text(encoding="utf-8")
            self.assertEqual(text.count(tb.SENTENCE_COMMENT_PREFIX), 1)
            self.assertNotIn("quarterly", text)
            app.delete({"lang": "en"})
            self.assertEqual((self.data / "english.tsv").read_bytes(), b"")
        finally:
            app.close()

    def test_skip_and_progress_survive_a_restart(self) -> None:
        app = make_app(self.root)
        try:
            first = app.state({"lang": "ja"})["prompt"]["id"]
            second = app.skip({"lang": "ja", "prompt_id": first})["prompt"]["id"]
            self.assertNotEqual(first, second)
            self.save_ja(app, "今日は図書館で本を借りました。")
        finally:
            app.close()
        app = make_app(self.root)
        try:
            third = app.state({"lang": "ja"})["prompt"]["id"]
            self.assertNotIn(third, (first, second))
        finally:
            app.close()
        progress = (self.data / "builder-progress.tsv").read_text(encoding="ascii")
        self.assertEqual(progress, f"ja\t{first}\tskipped\nja\t{second}\tsaved\n")

    def test_context_is_optional_and_only_uses_the_previous_sentence(self) -> None:
        prompts = tb.load_prompts()
        parent_index = next(i for i, p in enumerate(prompts["ja"]) if prompts["ja"][i + 1].follows)
        order = [p.id for p in prompts["ja"]]
        app = make_app(self.root)
        try:
            # Skip until the parent prompt, write it, then the follow-up offers it as context.
            while app.state({"lang": "ja"})["prompt"]["id"] != order[parent_index]:
                app.skip({"lang": "ja", "prompt_id": app.state({"lang": "ja"})["prompt"]["id"]})
            self.assertFalse(app.state({"lang": "ja"})["context"]["available"])
            parent_text = "友達と一緒に今夜の夕食に行きませんか。"
            self.save_ja(app, parent_text, "P")
            follow = app.state({"lang": "ja"})
            self.assertEqual(follow["prompt"]["id"], order[parent_index + 1])
            self.assertTrue(follow["prompt"]["follows"])
            self.assertEqual(follow["context"], {"available": True, "sentence": parent_text, "default_on": True})
            self.save_ja(app, "いいですね、駅の近くのお店がいいです。", "Q", use_context=True)
            # The next prompt does not follow, so context is offered but off by default.
            nxt = app.state({"lang": "ja"})
            self.assertTrue(nxt["context"]["available"])
            self.assertFalse(nxt["context"]["default_on"])
            self.save_ja(app, "来週の月曜日は朝から会議があります。", "R", use_context=False)
            rows = load_japanese_testset(self.data / "testset.tsv")
            self.assertEqual([r.context for r in rows], ["", parent_text, ""])
        finally:
            app.close()

    def test_unknown_or_wrong_language_prompt_is_refused(self) -> None:
        app = make_app(self.root)
        try:
            with self.assertRaises(tb.BuilderError):
                app.save({"lang": "ja", "prompt_id": "E001", "sentence": "今日は晴れです。", "reading": "x"})
            with self.assertRaises(tb.BuilderError):
                app.save({"lang": "ja", "prompt_id": "nope", "sentence": "今日は晴れです。", "reading": "x"})
            with self.assertRaises(tb.BuilderError):
                app.state({"lang": "fr"})
        finally:
            app.close()


class ServerTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.root = Path(self._tmp.name)
        self.app = make_app(self.root)
        self.server = tb.BuilderServer(self.app, 0)
        self.thread = threading.Thread(target=self.server.serve_forever, kwargs={"poll_interval": 0.05}, daemon=True)
        self.thread.start()
        self.addCleanup(self._stop)
        self.port = self.server.port
        self.token = self.server.security.token

    def _stop(self) -> None:
        self.server.shutdown()
        self.server.server_close()
        self.app.close()

    def request(self, method: str, path: str, body: object | None = None, headers: dict | None = None,
                host: str | None = None, token: bool = True) -> tuple[int, dict, bytes]:
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
        h = dict(headers or {})
        if token:
            h.setdefault("X-Builder-Token", self.token)
        data = None
        if body is not None:
            data = body if isinstance(body, bytes) else json.dumps(body).encode("utf-8")
            h["Content-Type"] = "application/json"
        conn.putrequest(method, path, skip_host=True)
        conn.putheader("Host", host or f"127.0.0.1:{self.port}")
        for k, v in h.items():
            conn.putheader(k, v)
        conn.putheader("Content-Length", str(len(data or b"")))
        conn.endheaders(data)
        resp = conn.getresponse()
        payload = resp.read()
        headers_out = {k.lower(): v for k, v in resp.getheaders()}
        conn.close()
        return resp.status, headers_out, payload

    def api(self, path: str, body: dict | None = None, **kw: object) -> dict:
        status, _h, payload = self.request("POST", path, body or {}, **kw)  # type: ignore[arg-type]
        out = json.loads(payload)
        out["_status"] = status
        return out

    # -- binding -------------------------------------------------------------

    def test_listens_on_loopback_only(self) -> None:
        self.assertEqual(self.server.server_address[0], "127.0.0.1")
        self.assertEqual(self.server.socket.getsockname()[0], "127.0.0.1")
        lan = None
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            probe.connect(("192.0.2.1", 9))  # no packet is sent for UDP connect
            lan = probe.getsockname()[0]
        except OSError:
            pass
        finally:
            probe.close()
        if lan and not lan.startswith("127."):
            with self.assertRaises(OSError):
                socket.create_connection((lan, self.port), timeout=3)

    def test_main_has_no_option_to_listen_elsewhere(self) -> None:
        ns = tb.parse_args([])
        self.assertFalse(hasattr(ns, "host"))
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            tb.parse_args(["--host", "0.0.0.0"])

    # -- the page ------------------------------------------------------------

    def test_page_has_a_strict_csp_and_loads_nothing_from_outside(self) -> None:
        status, headers, payload = self.request("GET", "/", token=False)
        self.assertEqual(status, 200)
        csp = headers["content-security-policy"]
        directives = dict(d.strip().split(" ", 1) for d in csp.split(";") if d.strip())
        self.assertEqual(directives["default-src"], "'none'")
        self.assertEqual(directives["connect-src"], "'self'")
        for name in ("img-src", "font-src", "media-src", "object-src", "frame-src", "worker-src", "base-uri", "form-action"):
            self.assertEqual(directives[name], "'none'", name)
        self.assertEqual(directives["frame-ancestors"], "'none'")
        self.assertRegex(directives["script-src"], r"^'nonce-[A-Za-z0-9_-]{16,}'$")
        self.assertRegex(directives["style-src"], r"^'nonce-[A-Za-z0-9_-]{16,}'$")
        for bad in ("unsafe-inline", "unsafe-eval", "http:", "https:", "data:", "*", "blob:"):
            self.assertNotIn(bad, csp)
        self.assertEqual(headers["cache-control"], "no-store")
        self.assertEqual(headers["x-content-type-options"], "nosniff")
        self.assertEqual(headers["referrer-policy"], "no-referrer")
        html = payload.decode("utf-8")
        nonce = directives["script-src"].split("'nonce-")[1].rstrip("'")
        self.assertEqual(html.count(f'nonce="{nonce}"'), 2)  # one style, one script
        # Nothing external: no URLs, no link/img/iframe/form, no inline event handlers or style attributes.
        self.assertNotRegex(html, r"https?://")
        self.assertNotRegex(html, r"//cdn|//fonts|@import|<link|<img|<iframe|<form|<embed|<object|src=|srcset=")
        self.assertNotRegex(html, r"\son[a-z]+=")
        self.assertNotRegex(html, r'\sstyle="')
        for storage in ("localStorage", "sessionStorage", "document.cookie", "indexedDB", "caches."):
            self.assertNotIn(storage, html)
        self.assertEqual(sorted(set(re.findall(r"fetch\(([^,)]+)", html))), ["\"/api/ping\"", "path"])
        self.assertIn("kept out of training automatically by testset_guard", html)

    def test_page_script_has_no_secrets_besides_the_token_and_no_sentences(self) -> None:
        _s, _h, payload = self.request("GET", "/", token=False)
        html = payload.decode("utf-8")
        self.assertIn(self.token, html)
        self.assertNotIn("__TOKEN__", html)
        self.assertNotIn("__NONCE__", html)

    def test_each_run_has_new_secrets(self) -> None:
        other = tb.PageSecurity()
        self.assertNotEqual(other.token, self.token)
        self.assertNotEqual(other.nonce, self.server.security.nonce)

    # -- request checks ------------------------------------------------------

    def test_wrong_host_is_refused(self) -> None:
        for host in ("evil.example", "127.0.0.1", f"127.0.0.1.evil.example:{self.port}", f"example.com:{self.port}"):
            status, _h, _p = self.request("GET", "/", host=host, token=False)
            self.assertEqual(status, 403, host)
            self.assertEqual(self.api("/api/state", {"lang": "ja"}, host=host)["_status"], 403)
        status, _h, _p = self.request("GET", "/", host=f"localhost:{self.port}", token=False)
        self.assertEqual(status, 200)

    def test_api_needs_the_token(self) -> None:
        self.assertEqual(self.api("/api/state", {"lang": "ja"}, token=False)["_status"], 403)
        self.assertEqual(self.api("/api/state", {"lang": "ja"}, headers={"X-Builder-Token": "wrong"}, token=False)["_status"], 403)
        self.assertEqual(self.api("/api/state", {"lang": "ja"})["_status"], 200)
        status, _h, _p = self.request("GET", "/api/state", token=True)
        self.assertEqual(status, 404)

    def test_query_token_is_only_accepted_on_bye(self) -> None:
        for path in ("/api/state", "/api/ping", "/api/save"):
            status, _h, _p = self.request("POST", f"{path}?t={self.token}", {"lang": "ja"}, token=False)
            self.assertEqual(status, 403, path)
        status, _h, _p = self.request("POST", f"/api/bye?t={self.token}", b"", token=False)
        self.assertEqual(status, 200)
        status, _h, _p = self.request("POST", "/api/bye?t=wrong", b"", token=False)
        self.assertEqual(status, 403)
        self.server.bye_at = None

    def test_other_methods_and_bad_requests_get_the_security_headers(self) -> None:
        for method in ("PUT", "DELETE", "OPTIONS", "PATCH", "TRACE"):
            status, headers, payload = self.request(method, "/", b"" if method in ("PUT", "PATCH") else None)
            self.assertIn(status, (405, 501), method)
            self.assertIn("default-src 'none'", headers.get("content-security-policy", ""), method)
            self.assertEqual(headers.get("x-content-type-options"), "nosniff", method)
            self.assertEqual(headers.get("cache-control"), "no-store", method)
            self.assertEqual(json.loads(payload)["ok"], False)
        sock = socket.create_connection(("127.0.0.1", self.port), timeout=5)
        try:
            sock.sendall(b"GET / HTTP/9.9\r\nHost: 127.0.0.1\r\n\r\n")
            raw = b""
            while chunk := sock.recv(4096):
                raw += chunk
        finally:
            sock.close()
        head = raw.split(b"\r\n\r\n")[0].decode("latin-1").lower()
        self.assertIn("content-security-policy: default-src 'none'", head)
        self.assertNotIn(b"<html", raw.lower())

    def test_bye_grace_is_longer_than_the_ping_interval(self) -> None:
        self.assertGreater(tb.BYE_GRACE_SECONDS, tb.PING_INTERVAL_SECONDS)
        _s, _h, payload = self.request("GET", "/", token=False)
        self.assertIn(f"setInterval(ping, {int(tb.PING_INTERVAL_SECONDS * 1000)})", payload.decode("utf-8"))

    def test_cross_origin_requests_are_refused(self) -> None:
        r = self.api("/api/state", {"lang": "ja"}, headers={"Origin": "https://evil.example"})
        self.assertEqual(r["_status"], 403)
        r = self.api("/api/state", {"lang": "ja"}, headers={"Origin": f"http://127.0.0.1:{self.port}"})
        self.assertEqual(r["_status"], 200)

    def test_bad_requests_give_short_codes(self) -> None:
        status, _h, payload = self.request("POST", "/api/save", b"{not json " + MARKER_JA.encode("utf-8"))
        self.assertEqual(status, 400)
        self.assertEqual(json.loads(payload), {"ok": False, "error": "bad_request"})
        self.assertNotIn(MARKER_JA.encode("utf-8"), payload)
        status, _h, payload = self.request("POST", "/api/save", json.dumps(["x"]).encode())
        self.assertEqual(status, 400)
        r = self.api("/api/preview", {"lang": "ja", "prompt_id": "J001", "sentence": ""})
        self.assertEqual((r["_status"], r["error"]), (400, "empty"))
        r = self.api("/api/preview", {"lang": "ja", "prompt_id": "J001", "sentence": MARKER_JA * 200})
        self.assertEqual((r["_status"], r["error"]), (400, "too_long"))
        self.assertNotIn(MARKER_JA, json.dumps(r, ensure_ascii=False))
        r = self.api("/api/nothing")
        self.assertEqual(r["_status"], 404)
        status, _h, _p = self.request("POST", "/api/save", b"x" * (tb.MAX_BODY_BYTES + 10))
        self.assertEqual(status, 413)

    def test_internal_errors_hide_the_text(self) -> None:
        class Boom:
            def reading(self, sentence: str) -> str:
                raise ValueError("cannot read: " + sentence)

            def close(self) -> None:
                pass

        self.app.reader = Boom()
        pid = self.api("/api/state", {"lang": "ja"})["prompt"]["id"]
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            r = self.api("/api/preview", {"lang": "ja", "prompt_id": pid, "sentence": MARKER_JA})
        self.assertEqual((r["_status"], r["error"]), (500, "reading_failed"))
        self.assertNotIn(MARKER_JA, json.dumps(r, ensure_ascii=False) + err.getvalue())
        # An unexpected error: only the class name is printed.
        with mock.patch.object(self.app, "state", side_effect=ValueError(MARKER_JA)):
            with contextlib.redirect_stderr(err):
                r = self.api("/api/state", {"lang": "ja"})
        self.assertEqual((r["_status"], r["error"]), (500, "internal"))
        self.assertIn("ValueError", err.getvalue())
        self.assertNotIn(MARKER_JA, json.dumps(r, ensure_ascii=False) + err.getvalue())

    def test_full_flow_over_http(self) -> None:
        state = self.api("/api/state", {"lang": "ja"})
        self.assertEqual(state["progress"], {"ja": {"done": 0, "target": 300}, "en": {"done": 0, "target": 100}})
        pid = state["prompt"]["id"]
        sentence = "今日は図書館で本を借りました。"
        preview = self.api("/api/preview", {"lang": "ja", "prompt_id": pid, "sentence": sentence})
        self.assertEqual(preview["reading"], "てすと" + str(len(sentence)))
        saved = self.api("/api/save", {"lang": "ja", "prompt_id": pid, "sentence": sentence, "reading": preview["reading"]})
        self.assertEqual(saved["progress"]["ja"]["done"], 1)
        text = (self.root / "testset" / "testset.tsv").read_text(encoding="utf-8")
        self.assertEqual(text, f"テスト{len(sentence)}\t{sentence}\t{state['prompt']['category']}\n")
        self.assertEqual(self.api("/api/ping")["ok"], True)

    # -- stopping ------------------------------------------------------------

    def test_server_stops_after_the_page_says_goodbye(self) -> None:
        self.server.watchdog_started = True
        with mock.patch.object(tb, "BYE_GRACE_SECONDS", 0.3):
            threading.Thread(target=self.server.watchdog, kwargs={"interval": 0.05}, daemon=True).start()
            self.api("/api/ping")
            status, _h, _p = self.request("POST", "/api/bye?t=" + self.token, b"", token=False)
            self.assertEqual(status, 200)
            deadline = time.time() + 5
            while time.time() < deadline and self.server.stop_reason == "":
                time.sleep(0.05)
        self.assertEqual(self.server.stop_reason, "the page was closed")

    def test_a_reload_after_goodbye_keeps_the_server_running(self) -> None:
        with mock.patch.object(tb, "BYE_GRACE_SECONDS", 0.5):
            threading.Thread(target=self.server.watchdog, kwargs={"interval": 0.05}, daemon=True).start()
            self.api("/api/ping")
            self.request("POST", "/api/bye?t=" + self.token, b"", token=False)
            time.sleep(0.15)
            self.api("/api/ping")  # the reloaded page
            time.sleep(0.8)
        self.assertEqual(self.server.stop_reason, "")


class NoSentenceTextInLogsTest(unittest.TestCase):
    def test_in_process_logs_hold_counts_only(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            lines: list[str] = []
            app = tb.BuilderApp(Path(d) / "testset", tb.load_prompts(), FakeReader(), lines.append)
            server = tb.BuilderServer(app, 0)
            threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.05}, daemon=True).start()
            out, err = io.StringIO(), io.StringIO()
            try:
                with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                    conn = http.client.HTTPConnection("127.0.0.1", server.port, timeout=10)
                    headers = {"X-Builder-Token": server.security.token, "Content-Type": "application/json"}

                    def post(path: str, body: object) -> None:
                        conn.request("POST", path, json.dumps(body), headers)
                        conn.getresponse().read()

                    pid = "J001"
                    post("/api/preview", {"lang": "ja", "prompt_id": pid, "sentence": MARKER_JA})
                    post("/api/save", {"lang": "ja", "prompt_id": pid, "sentence": MARKER_JA, "reading": "ゾルバクス"})
                    post("/api/save", {"lang": "ja", "prompt_id": "J001", "sentence": MARKER_JA, "reading": 5})
                    post("/api/preview", {"lang": "en", "prompt_id": "E001", "sentence": MARKER_EN})
                    post("/api/save", {"lang": "en", "prompt_id": "E001", "sentence": MARKER_EN})
                    post("/api/back", {"lang": "ja"})
                    post("/api/delete", {"lang": "ja"})
                    post("/api/save", {"lang": "ja", "prompt_id": "nope", "sentence": MARKER_JA, "reading": "x"})
                    conn.request("POST", "/api/save", MARKER_JA.encode("utf-8") + b"{", headers)
                    conn.getresponse().read()
                    conn.close()
            finally:
                server.shutdown()
                server.server_close()
                app.close()
            everything = "\n".join(lines) + out.getvalue() + err.getvalue()
            self.assertNotIn("ゾルバクス", everything)
            self.assertNotIn("zorvax", everything)
            self.assertTrue(lines, "counts should be logged")
            for line in lines:
                self.assertRegex(line, r"^(saved|deleted one): \d+ Japanese, \d+ English in the files$")

    @unittest.skipUnless(_sudachi_available(), "SudachiPy not installed in this Python")
    def test_real_process_prints_counts_only_and_stops_on_ctrl_c(self) -> None:
        script = Path(tb.__file__)
        with tempfile.TemporaryDirectory() as d:
            data = Path(d) / "testset"
            proc = subprocess.Popen(
                [sys.executable, str(script), "--data-dir", str(data), "--no-browser", "--no-personal-dict"],
                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
            )
            try:
                port = None
                for line in proc.stdout:  # type: ignore[union-attr]
                    m = re.search(r"http://127\.0\.0\.1:(\d+)/", line)
                    if m:
                        port = int(m.group(1))
                        break
                self.assertIsNotNone(port)
                conn = http.client.HTTPConnection("127.0.0.1", port, timeout=20)
                conn.request("GET", "/")
                html = conn.getresponse().read().decode("utf-8")
                token = re.search(r'const TOKEN = "([^"]+)"', html).group(1)
                headers = {"X-Builder-Token": token, "Content-Type": "application/json"}

                def post(path: str, body: object) -> dict:
                    conn.request("POST", path, json.dumps(body), headers)
                    return json.loads(conn.getresponse().read())

                prompt = post("/api/state", {"lang": "ja"})["prompt"]["id"]
                preview = post("/api/preview", {"lang": "ja", "prompt_id": prompt, "sentence": MARKER_JA})
                self.assertTrue(preview["ok"])
                post("/api/save", {"lang": "ja", "prompt_id": prompt, "sentence": MARKER_JA, "reading": preview["reading"]})
                eprompt = post("/api/state", {"lang": "en"})["prompt"]["id"]
                post("/api/save", {"lang": "en", "prompt_id": eprompt, "sentence": MARKER_EN + " for the weekend trip"})
                conn.close()
                proc.send_signal(signal.SIGINT)
                out_rest, err = proc.communicate(timeout=20)
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.communicate()
            combined = out_rest + err
            self.assertNotIn("ゾルバクス", combined)
            self.assertNotIn("zorvax", combined)
            self.assertIn("1 Japanese and 1 English sentences saved this run", out_rest)
            self.assertEqual(proc.returncode, 0)
            self.assertEqual(stat.S_IMODE(data.stat().st_mode), 0o700)
            for name in ("testset.tsv", "english.tsv"):
                self.assertEqual(stat.S_IMODE((data / name).stat().st_mode), 0o600)
            self.assertIn(MARKER_JA, (data / "testset.tsv").read_text(encoding="utf-8"))
            self.assertEqual(
                (data / "builder-progress.tsv").read_text(encoding="ascii").count("saved"), 2
            )
            self.assertFalse(any(MARKER_JA in p.read_text(encoding="utf-8")
                                 for p in data.iterdir() if p.name == "builder-progress.tsv"))


class SourceHygieneTest(unittest.TestCase):
    def test_no_invisible_or_private_use_characters_in_the_source(self) -> None:
        bad = {0x2028, 0x2029, 0xFEFF, 0x200B, 0x200C, 0x200D, 0x2060}
        for path in (Path(tb.__file__), Path(__file__)):
            text = path.read_text(encoding="utf-8")
            found = [hex(ord(c)) for c in text if ord(c) in bad or 0xE000 <= ord(c) <= 0xF8FF]
            self.assertEqual(found, [], path.name)
            self.assertEqual(len(text.split("\n")) - (1 if text.endswith("\n") else 0), len(text.splitlines()), path.name)

    def test_control_character_class_still_removes_them(self) -> None:
        for ch in ("\x00", "\x7f", "\u2028", "\u2029", "\ufeff", "\ue000", "\uf8ff"):
            self.assertEqual(tb.clean_sentence(f"あ{ch}い"), "あい", repr(ch))
        self.assertEqual(tb.clean_sentence("あ\u3000い"), "あ い")


class NoForbiddenAccessTest(unittest.TestCase):
    def test_code_does_not_touch_the_mozc_profile_or_the_network(self) -> None:
        import ast

        tree = ast.parse(Path(tb.__file__).read_text(encoding="utf-8"))
        for node in ast.walk(tree):
            if isinstance(node, (ast.Module, ast.FunctionDef, ast.ClassDef)) and ast.get_docstring(node):
                node.body = node.body[1:] or [ast.Pass()]
        code = ast.unparse(tree)
        for needle in ("Application Support", "Mozc", "urllib", "requests", "create_connection", "smtplib", "ftplib", "http.client"):
            self.assertNotIn(needle, code, needle)
        imports = {
            alias.name.split(".")[0]
            for node in ast.walk(tree) if isinstance(node, ast.Import) for alias in node.names
        }
        self.assertFalse(imports & {"urllib", "requests", "http.client", "smtplib", "ftplib", "ssl"})


if __name__ == "__main__":
    unittest.main()
