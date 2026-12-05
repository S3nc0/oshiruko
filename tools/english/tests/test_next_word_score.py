#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Tests for tools/english/next_word_score.py (standard library only).

The prompt and pick cases repeat src/english/next_word_test.cc, so the
scorer keeps asking the model the way the app does.
"""

from __future__ import annotations

from pathlib import Path
import re
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO))

from tools.english import next_word_score as s  # noqa: E402

WORDS = {"the", "much", "well", "how", "for", "i'm", "o", "more"}


class PromptTest(unittest.TestCase):
    def test_after_a_space(self):
        self.assertEqual(s.build_prompt("Thank you very "), ("Thank you very", True))

    def test_after_punctuation_behind_a_word(self):
        for text in ("Hello,", "Done.", "Really?", "Wow!", "Note:", "first;"):
            self.assertEqual(s.build_prompt(text), (text, False), text)

    def test_no_prompt_where_no_word_follows(self):
        for text in ("", " ", "word", "two  ", "?? ", "3 ", ",,", "end ,", "a/", "x@", "a-",
                     "こんにちは "):
            self.assertIsNone(s.build_prompt(text), text)

    def test_keeps_only_the_end(self):
        prompt, _ = s.build_prompt("x" * 500 + " and the last words are ")
        self.assertEqual(len(prompt), s.CONTEXT_CHARS - 1)
        self.assertTrue(prompt.endswith(" and the last words are"))

    def test_counts_characters(self):
        prompt, _ = s.build_prompt("日本語のテキスト。" * 20 + " Hello ")
        self.assertTrue(prompt.endswith(" Hello"))
        self.assertEqual(len(prompt), s.CONTEXT_CHARS - 1)

    def test_control_characters_and_model_commands(self):
        self.assertEqual(s.build_prompt("a\x01<|endoftext|>b "), ("a < endoftext|>b", True))

    def test_constants_match_the_app(self):
        header = (REPO / "src/english/next_word.h").read_text()
        self.assertIn(f"kNextWordContextChars = {s.CONTEXT_CHARS};", header)
        self.assertIn(f"kMaxNextWords = {s.APP_ROWS};", header)
        main = (REPO / "src/zenz_scorer/main_posix.cc").read_text()
        self.assertIn(f"kEnglishNextTokens = {s.N_PROBS};", main)
        self.assertIn(f"kDefaultContextSize = {s.CONTEXT_SIZE};", main)
        self.assertIn(f"kDefaultThreads = {s.THREADS};", main)
        self.assertRegex(main, r'kEnglishPromptPrefix\[\] = "' + re.escape(s.PROMPT_PREFIX) + '"')

    def test_request_body(self):
        body = s.request_body("Thank you")
        self.assertEqual(body["prompt"], "<|endoftext|>Thank you")
        self.assertEqual((body["n_predict"], body["n_probs"], body["temperature"], body["top_k"]),
                         (1, 20, 0.0, 1))
        self.assertTrue(body["cache_prompt"])
        self.assertFalse(body["stream"])


class PickTest(unittest.TestCase):
    def test_after_a_space_only_tokens_with_their_own_space(self):
        tokens = [" much", "ly", " well", " unfortun", " the", " more"]
        self.assertEqual(s.pick(tokens, True, WORDS, rows=3), ["much", "well", "the"])
        self.assertEqual(s.pick(tokens, True, WORDS), ["much", "well", "the", "more"])

    def test_after_punctuation(self):
        self.assertEqual(s.pick([" how", "how", " For"], False, WORDS), ["how", "For"])

    def test_only_whole_known_words(self):
        tokens = [" 3", " ...", " o'", " I'm", "  the", " The", " THE", "", " th e", " "]
        self.assertEqual(s.pick(tokens, True, WORDS), ["I'm", "The"])

    def test_possessive_counts_as_known(self):
        self.assertTrue(s.is_known("Dog's", {"dog"}))
        self.assertFalse(s.is_known("Dogs", {"dog"}))


class CasesTest(unittest.TestCase):
    def test_word_targets(self):
        # No request after "3" (not a typed word) or "(now)".
        targets = s.word_targets("Thanks, see you at 3 pm. Bye (now) ok-ish")
        self.assertEqual(targets, [
            ("Thanks, ", "see"),
            ("Thanks, see ", "you"),
            ("Thanks, see you ", "at"),
            ("Thanks, see you at 3 pm. ", "Bye"),
        ])

    def test_paper_cases_spread_and_need_context(self):
        passage = " ".join(["gamma", "alpha"] * 30)
        cases = s.paper_cases([("1", "s2orc/valid", passage)])
        self.assertEqual(len(cases), s.PAPER_TARGETS_PER_PASSAGE)
        self.assertTrue(all(len(c.context) >= s.PAPER_MIN_CONTEXT_CHARS for c in cases))
        self.assertEqual(cases[-1].expected, "alpha")
        self.assertEqual(cases[-1].context, passage[: -len("alpha")])

    def test_spread(self):
        self.assertEqual(s.spread(list(range(10)), 3), [0, 4, 9])
        self.assertEqual(s.spread([1, 2], 5), [1, 2])


class MetricsTest(unittest.TestCase):
    def test_summarize_and_keystrokes(self):
        cases = [s.Case("x", 0, "a ", w) for w in ("there", "is", "something", "here")]
        score = s.summarize(cases, [0, 1, 4, -1], {"there", "is", "something"})
        self.assertEqual((score.top1, score.top3, score.top5), (0.25, 0.5, 0.75))
        self.assertEqual(score.in_word_list, 0.75)
        # "there" saves 5 - 2 keys; "is" saves nothing; rank 4 is not shown.
        self.assertAlmostEqual(score.keystrokes_saved, 3 / (6 + 3 + 10 + 5))

    def test_sign_test(self):
        gained, lost, p = s.sign_test([0] * 20 + [-1] * 2, [-1] * 20 + [0] * 2)
        self.assertEqual((gained, lost), (20, 2))
        self.assertLess(p, 0.001)
        self.assertEqual(s.sign_test([0, -1], [0, -1]), (0, 0, 1.0))

    def _set(self, top3, ranks):
        return s.SetScore(len(ranks), 0, top3, 0, 1, 0, ranks)

    def test_compare_and_verdict(self):
        better = self._set(0.6, [0] * 30 + [-1] * 70)
        old = self._set(0.3, [-1] * 30 + [-1] * 70)
        self.assertEqual(s.compare_set(better, old)[0], "better")
        self.assertEqual(s.compare_set(old, better)[0], "worse")
        noisy_new, noisy_old = self._set(0.51, [0, -1] * 50), self._set(0.5, [-1, 0] * 50)
        self.assertEqual(s.compare_set(noisy_new, noisy_old)[0], "no clear difference")

    def test_verdict(self):
        b, n, w = "better", "no clear difference", "worse"
        self.assertTrue(s.verdict(b, b, b).startswith("BETTER ON ALL"))
        # Better on computer science and not worse on everyday text: a setting.
        for papers in (b, n, w):
            for everyday in (n,) if papers == b else (b, n):
                self.assertTrue(s.verdict(b, papers, everyday).startswith("BETTER ON CS"), (papers, everyday))
        self.assertTrue(s.verdict(b, b, n).startswith("BETTER ON CS"))
        # Worse on everyday text, or no gain on computer science: not better.
        self.assertTrue(s.verdict(b, b, w).startswith("NOT BETTER"))
        self.assertIn("everyday", s.verdict(b, b, w))
        for cs in (n, w):
            self.assertTrue(s.verdict(cs, b, b).startswith("NOT BETTER"))
        # The first run (papers only): better on CS and papers, worse on everyday.
        self.assertTrue(s.verdict(b, b, w).startswith("NOT BETTER"))

    def test_case_sets_name_the_cs_set(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "cs.tsv"
            passage = " ".join(["The proposed network improves the accuracy of the model on every benchmark."] * 4)
            path.write_text(f"# header\n1\ts2orc/valid\t{passage}\n")
            sets = s.build_case_sets(None, path, path)
            self.assertEqual(list(sets), ["cs", "papers"])
            self.assertTrue(all(c.set_name == "cs" for c in sets["cs"]))
            self.assertEqual([c.expected for c in sets["cs"]], [c.expected for c in sets["papers"]])


if __name__ == "__main__":
    unittest.main()
