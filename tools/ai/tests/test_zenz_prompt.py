#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Parity tests between tools/ai/zenz_prompt.py and Mozkey's C++ ZenzPromptBuilder."""

from __future__ import annotations

from pathlib import Path
import re
import unittest

from tools.ai.zenz_prompt import (
    DEFAULT_LEFT_CONTEXT_MAX_CHARS,
    DEFAULT_RIGHT_CONTEXT_MAX_CHARS,
    MAX_CONDITION_CHARS,
    ZENZ_CONTEXT_BEGIN,
    ZENZ_END_TOKEN,
    ZENZ_END_TOKEN_ID,
    ZENZ_OUTPUT_BEGIN,
    ZENZ_PROFILE_BEGIN,
    ZENZ_READING_BEGIN,
    ZENZ_RIGHT_CONTEXT_BEGIN,
    ZENZ_SETTINGS_BEGIN,
    ZENZ_STYLE_BEGIN,
    ZENZ_TOPIC_BEGIN,
    build_prompt,
    build_prompt_from_pair,
    build_training_example,
    hiragana_to_katakana,
    trim_left_context,
    trim_right_context,
    trim_zenz_output,
)

REPO_ROOT = Path(__file__).resolve().parents[3]
CPP_BUILDER = REPO_ROOT / "src/session/zenz_prompt_builder.cc"
CPP_BUILDER_TEST = REPO_ROOT / "src/session/zenz_prompt_builder_test.cc"


class ZenzPromptParityTest(unittest.TestCase):
    """Exact replicas of every characterization test in zenz_prompt_builder_test.cc."""

    def test_preserves_current_condition_field_ordering(self) -> None:
        self.assertEqual(
            ZENZ_CONTEXT_BEGIN
            + "left"
            + ZENZ_RIGHT_CONTEXT_BEGIN
            + "right"
            + ZENZ_PROFILE_BEGIN
            + "profile"
            + ZENZ_TOPIC_BEGIN
            + "topic"
            + ZENZ_STYLE_BEGIN
            + "style"
            + ZENZ_SETTINGS_BEGIN
            + "settings"
            + ZENZ_READING_BEGIN
            + "reading"
            + ZENZ_OUTPUT_BEGIN,
            build_prompt(
                "reading",
                left_context="left",
                right_context="right",
                profile="profile",
                topic="topic",
                style="style",
                settings="settings",
            ),
        )

    def test_current_crlf_normalization_produces_two_spaces(self) -> None:
        self.assertEqual(
            ZENZ_CONTEXT_BEGIN
            + "left  right"
            + ZENZ_READING_BEGIN
            + "reading"
            + ZENZ_OUTPUT_BEGIN,
            build_prompt("reading", left_context="left\r\nright"),
        )

    def test_removes_injected_zenz_control_codepoints_from_conditions(self) -> None:
        self.assertEqual(
            ZENZ_CONTEXT_BEGIN
            + "ab"
            + ZENZ_RIGHT_CONTEXT_BEGIN
            + "cd"
            + ZENZ_PROFILE_BEGIN
            + "ef"
            + ZENZ_READING_BEGIN
            + "reading"
            + ZENZ_OUTPUT_BEGIN,
            build_prompt(
                "reading",
                left_context="a" + ZENZ_READING_BEGIN + "b",
                right_context="c" + ZENZ_OUTPUT_BEGIN + "d",
                profile="e" + ZENZ_RIGHT_CONTEXT_BEGIN + "f",
            ),
        )

    def test_current_unsafe_control_handling_preserves_whitespace_as_spaces(self) -> None:
        self.assertEqual(
            ZENZ_CONTEXT_BEGIN
            + "a b c def"
            + ZENZ_READING_BEGIN
            + "reading"
            + ZENZ_OUTPUT_BEGIN,
            build_prompt(
                "reading",
                left_context="a\tb\nc\rd\x01e\x7ff",
            ),
        )

    def test_condition_hints_are_limited_to_sixty_four_characters(self) -> None:
        self.assertEqual(
            ZENZ_CONTEXT_BEGIN
            + ZENZ_PROFILE_BEGIN
            + ("p" * 64)
            + ZENZ_TOPIC_BEGIN
            + ("t" * 64)
            + ZENZ_READING_BEGIN
            + "reading"
            + ZENZ_OUTPUT_BEGIN,
            build_prompt(
                "reading",
                profile="p" * 65,
                topic="t" * 64,
            ),
        )

    def test_left_and_right_context_are_not_length_limited_by_prompt_builder(self) -> None:
        self.assertEqual(
            ZENZ_CONTEXT_BEGIN
            + ("l" * 80)
            + ZENZ_RIGHT_CONTEXT_BEGIN
            + ("r" * 80)
            + ZENZ_READING_BEGIN
            + "reading"
            + ZENZ_OUTPUT_BEGIN,
            build_prompt(
                "reading",
                left_context="l" * 80,
                right_context="r" * 80,
            ),
        )

    def test_empty_right_context_omits_right_context_control_token(self) -> None:
        self.assertEqual(
            ZENZ_CONTEXT_BEGIN
            + "left"
            + ZENZ_READING_BEGIN
            + "reading"
            + ZENZ_OUTPUT_BEGIN,
            build_prompt("reading", left_context="left", right_context=""),
        )

    def test_cpp_source_constants_and_characterization_tests_have_not_drifted(self) -> None:
        """Fail loudly if C++ markers, caps, or characterization tests change."""
        src = CPP_BUILDER.read_text(encoding="utf-8")
        expected_markers = {
            "kZenzReadingBegin": ZENZ_READING_BEGIN,
            "kZenzOutputBegin": ZENZ_OUTPUT_BEGIN,
            "kZenzContextBegin": ZENZ_CONTEXT_BEGIN,
            "kZenzProfileBegin": ZENZ_PROFILE_BEGIN,
            "kZenzTopicBegin": ZENZ_TOPIC_BEGIN,
            "kZenzStyleBegin": ZENZ_STYLE_BEGIN,
            "kZenzSettingsBegin": ZENZ_SETTINGS_BEGIN,
            "kZenzRightContextBegin": ZENZ_RIGHT_CONTEXT_BEGIN,
        }
        for name, py_char in expected_markers.items():
            raw = py_char.encode("utf-8")
            c_literal = "".join(f"\\x{b:02X}" for b in raw)
            self.assertIn(
                f'{name}[] = "{c_literal}"',
                src,
                f"C++ marker {name} drifted from tools/ai/zenz_prompt.py",
            )
        self.assertIn(
            f"kMaxZenzConditionChars = {MAX_CONDITION_CHARS};",
            src,
            "C++ kMaxZenzConditionChars drifted from tools/ai/zenz_prompt.py",
        )
        self.assertIn(
            "0x3041 <= cp && cp <= 0x3096",
            src,
            "C++ HiraganaToKatakana range drifted from tools/ai/zenz_prompt.py",
        )

        # Ensure every characterization test in zenz_prompt_builder_test.cc is accounted for.
        cpp_test = CPP_BUILDER_TEST.read_text(encoding="utf-8")
        found_tests = set(
            re.findall(
                r"TEST\(\s*ZenzPromptBuilderCharacterizationTest\s*,\s*(\w+)\s*\)",
                cpp_test,
            )
        )
        covered_tests = {
            "PreservesCurrentConditionFieldOrdering",
            "CurrentCrLfNormalizationProducesTwoSpaces",
            "RemovesInjectedZenzControlCodepointsFromConditions",
            "CurrentUnsafeControlHandlingPreservesWhitespaceAsSpaces",
            "ConditionHintsAreLimitedToSixtyFourCharacters",
            "LeftAndRightContextAreNotLengthLimitedByPromptBuilder",
            "EmptyRightContextOmitsRightContextControlToken",
        }
        self.assertEqual(
            found_tests,
            covered_tests,
            "C++ ZenzPromptBuilderCharacterizationTest changed; update Python parity tests",
        )

    def test_hiragana_to_katakana_matches_cpp_range_strictly(self) -> None:
        self.assertEqual(hiragana_to_katakana("ぁあいうえおんゔゕゖ"), "ァアイウエオンヴヵヶ")
        # Iteration marks U+309D..U+309E must NOT be converted (C++ leaves them as-is).
        self.assertEqual(hiragana_to_katakana("あゝいゞ"), "アゝイゞ")
        self.assertEqual(hiragana_to_katakana("きょうはいいてんきです"), "キョウハイイテンキデス")

    def test_context_trimming_and_training_example(self) -> None:
        self.assertEqual(DEFAULT_LEFT_CONTEXT_MAX_CHARS, 24)
        self.assertEqual(DEFAULT_RIGHT_CONTEXT_MAX_CHARS, 6)
        self.assertEqual(trim_left_context("0123456789" * 3, 24), ("0123456789" * 3)[-24:])
        self.assertEqual(trim_right_context("abcdefghij", 6), "abcdef")

        pair = {"context": "これは前の文です。", "input": "キョウハイイテンキデス", "output": "今日はいい天気です"}
        prompt = build_prompt_from_pair(pair, left_context_max_chars=24)
        self.assertEqual(prompt, "\uee02これは前の文です。\uee00キョウハイイテンキデス\uee01")

        p2, full = build_training_example(pair)
        self.assertEqual(p2, prompt)
        self.assertEqual(ZENZ_END_TOKEN, "</s>")
        self.assertEqual(ZENZ_END_TOKEN_ID, 3)
        self.assertEqual(full, prompt + "今日はいい天気です</s>")

    def test_trim_zenz_output(self) -> None:
        self.assertEqual(trim_zenz_output("  テスト\uee08別候補  "), "テスト")
        self.assertEqual(trim_zenz_output("今日は晴れ</s>追加"), "今日は晴れ")
        self.assertEqual(trim_zenz_output("一行目\n二行目"), "一行目")


if __name__ == "__main__":
    unittest.main()
