#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Unit tests for make_japanese_pairs.py, log_to_pairs.py, and testset_guard.py."""

from __future__ import annotations

import json
from pathlib import Path
import tempfile
import unittest

from tools.ai import log_to_pairs, make_japanese_pairs
from tools.ai.testset_guard import TestsetOverlapError, assert_no_testset_overlap


def _sudachi_available() -> bool:
    try:
        import sudachipy  # noqa: F401
        import sudachidict_core  # noqa: F401
        return True
    except ImportError:
        return False


class LatexAndFilteringTest(unittest.TestCase):
    def test_strip_latex_removes_math_comments_and_commands(self) -> None:
        tex = r"""
\documentclass{article}
\usepackage{amsmath}
\begin{document}
% comment line should disappear
\section{はじめに}
本論文では\textbf{日本語変換}の精度を評価する\cite{foo2026}。
数式 $E = mc^2$ や以下の式を省略する。
\begin{equation}
  x = y + 1
\end{equation}
詳細は\href{https://example.com}{付録}を参照してください。
\end{document}
"""
        stripped = make_japanese_pairs.strip_latex(tex)
        self.assertIn("はじめに", stripped)
        self.assertIn("本論文では日本語変換の精度を評価する。", stripped)
        self.assertIn("詳細は付録を参照してください。", stripped)
        self.assertNotIn("comment line", stripped)
        self.assertNotIn("mc^2", stripped)
        self.assertNotIn("x = y + 1", stripped)
        self.assertNotIn("foo2026", stripped)
        self.assertNotIn("https://example.com", stripped)

    def test_split_paragraphs_and_sentences(self) -> None:
        text = "第一文です。第二文ですか？\n第三文！\n\n別段落の文です。「引用です。」次です。"
        paras = make_japanese_pairs.split_paragraphs_and_sentences(text)
        self.assertEqual(
            paras,
            [
                ["第一文です。", "第二文ですか？", "第三文！"],
                ["別段落の文です。", "「引用です。」", "次です。"],
            ],
        )

    def test_non_japanese_lines_do_not_glue_to_next_japanese_line(self) -> None:
        text = "English line without period\ndef foo(): return 1\nこれは日本語の文です。"
        paras = make_japanese_pairs.split_paragraphs_and_sentences(text)
        self.assertEqual(
            paras,
            [["English line without period", "def foo(): return 1", "これは日本語の文です。"]],
        )

    def test_should_drop_sentence(self) -> None:
        self.assertEqual(make_japanese_pairs.should_drop_sentence("短い。"), "too_short")
        self.assertEqual(
            make_japanese_pairs.should_drop_sentence("This is mostly English text."),
            "mostly_english",
        )
        self.assertEqual(
            make_japanese_pairs.should_drop_sentence("def foo(x): return x + 1 # 日本語"),
            "code_or_url",
        )
        self.assertIsNone(
            make_japanese_pairs.should_drop_sentence("今日は公園で散歩をしました。")
        )


@unittest.skipUnless(_sudachi_available(), "SudachiPy not installed in this Python")
class MakeJapanesePairsEndToEndTest(unittest.TestCase):
    def test_personal_dict_determinism_and_overlap_guard(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            corpus = root / "corpus"
            corpus.mkdir()
            (corpus / "note.txt").write_text(
                "昨日は雨がよく降りました。翠原さんはお汁粉を作りました。とても温かい味でした。\n\n"
                "短い。\n"
                "Mostly English sentence with little Japanese です。\n"
                "秘密の単語を含む文は除外されます。\n",
                encoding="utf-8",
            )
            (corpus / "paper.tex").write_text(
                "\\documentclass{article}\n\\begin{document}\n"
                "\\section{実験設定}\n"
                "本実験では\\textbf{翠原モデル}を評価した\\cite{a1}。処理時間は $O(n)$ である。\n"
                "\\end{document}\n",
                encoding="utf-8",
            )

            personal = root / "personal.tsv"
            personal.write_text(
                "おしるこ\tお汁粉\t名詞\tproject name\n"
                "みどりはら\t翠原\t姓\tfictional surname\n",
                encoding="utf-8",
            )

            general_jsonl = root / "general.jsonl"
            general_rows = [
                {"context": "", "input": "アシタハハレルヨテイデス。", "output": "明日は晴れる予定です。"},
                {"context": "朝早く起きました。", "input": "デンシャデカイシャニイキマシタ。", "output": "電車で会社に行きました。"},
                {"context": "", "input": "トショカンデホンヲカリマシタ。", "output": "図書館で本を借りました。"},
                {"context": "", "input": "ユウガタカラカゼガツヨクナリマシタ。", "output": "夕方から風が強くなりました。"},
            ]
            general_jsonl.write_text(
                "\n".join(json.dumps(r, ensure_ascii=False) for r in general_rows) + "\n",
                encoding="utf-8",
            )

            exclude = root / "exclude.txt"
            exclude.write_text("秘密の単語\n", encoding="utf-8")

            clean_testset = root / "clean_testset.tsv"
            clean_testset.write_text(
                "reading\texpected\tcategory\n"
                "やまのうえからうみをみた\t山の上から海を見た\tcasual\n",
                encoding="utf-8",
            )

            out1 = root / "out1"
            out2 = root / "out2"
            common_args = [
                "--corpus-dir", str(corpus),
                "--personal-dict", str(personal),
                "--general-jsonl", str(general_jsonl),
                "--exclude", str(exclude),
                "--testset", str(clean_testset),
                "--seed", "42",
                "--empty-context-ratio", "0.25",
            ]
            rc1 = make_japanese_pairs.main(common_args + ["--out-dir", str(out1)])
            rc2 = make_japanese_pairs.main(common_args + ["--out-dir", str(out2)])
            self.assertEqual(rc1, 0)
            self.assertEqual(rc2, 0)

            # Determinism: byte-for-byte identical outputs.
            self.assertEqual(
                (out1 / "train.jsonl").read_text(encoding="utf-8"),
                (out2 / "train.jsonl").read_text(encoding="utf-8"),
            )
            self.assertEqual(
                (out1 / "check.jsonl").read_text(encoding="utf-8"),
                (out2 / "check.jsonl").read_text(encoding="utf-8"),
            )

            all_rows = [
                json.loads(line)
                for p in (out1 / "train.jsonl", out1 / "check.jsonl")
                for line in p.read_text(encoding="utf-8").splitlines()
                if line.strip()
            ]
            self.assertGreater(len(all_rows), 0)

            # Excluded sentence must not appear.
            for row in all_rows:
                self.assertNotIn("秘密の単語", row["output"])
                self.assertLessEqual(len(row["context"]), 24)
                self.assertNotIn("prompt", row)

            # Verify personal.tsv readings unconditionally via SudachiReadingExtractor.
            with make_japanese_pairs.SudachiReadingExtractor(personal) as ext:
                reading = ext.sentence_to_katakana_reading("翠原さんはお汁粉を作りました。")
                self.assertIn("ミドリハラ", reading)
                self.assertIn("オシルコ", reading)

            # Now test loud failure on test-set overlap (even without trailing 。).
            overlapping_testset = root / "overlap_testset.tsv"
            overlapping_testset.write_text(
                "reading\texpected\tcategory\n"
                "みどりはらさんはおしるこをつくりました\t翠原さんはお汁粉を作りました\tname\n",
                encoding="utf-8",
            )
            out_fail = root / "out_fail"
            rc_fail = make_japanese_pairs.main(
                [
                    "--corpus-dir", str(corpus),
                    "--personal-dict", str(personal),
                    "--testset", str(overlapping_testset),
                    "--out-dir", str(out_fail),
                ]
            )
            self.assertEqual(rc_fail, 2)
            self.assertFalse((out_fail / "train.jsonl").exists())
            self.assertFalse((out_fail / "check.jsonl").exists())


class LogToPairsTest(unittest.TestCase):
    def test_revert_exclude_katakana_parity_and_overlap_guard(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            log_dir = root / "typing_log"
            log_dir.mkdir()
            long_ctx = "あ" * 40
            entries = [
                {"id": 1, "context": long_ctx, "reading": "せんじつはきしゃの", "output": "先日は貴社の"},
                {"id": 2, "context": "", "reading": "まちがい", "output": "間違い変換"},
                {"revert": 2},
                {"id": 3, "context": "", "reading": "あゝすてき", "output": "あゝ素敵"},
                {"id": 4, "context": "極秘案件", "reading": "ほうこく", "output": "報告します"},
                {"id": 5, "mode": "en", "typed": "hel", "output": "hello"},
                {"id": 6, "context": long_ctx, "reading": "せんじつはきしゃの", "output": "先日は貴社の"},
            ]
            (log_dir / "typing-2026-12.jsonl").write_text(
                "\n".join(json.dumps(e, ensure_ascii=False) for e in entries) + "\n",
                encoding="utf-8",
            )
            exclude = root / "exclude.txt"
            exclude.write_text("極秘案件\n", encoding="utf-8")

            clean_ts = root / "testset.tsv"
            clean_ts.write_text("reading\texpected\tcategory\nてすと\t別の文です\tcasual\n", encoding="utf-8")

            out = root / "out"
            rc = log_to_pairs.main(
                [
                    "--log-dir", str(log_dir),
                    "--out", str(out),
                    "--exclude", str(exclude),
                    "--testset", str(clean_ts),
                ]
            )
            self.assertEqual(rc, 0)
            rows = [
                json.loads(line)
                for p in (out / "train.jsonl", out / "check.jsonl")
                for line in p.read_text(encoding="utf-8").splitlines()
                if line.strip()
            ]
            self.assertEqual(len(rows), 2)
            by_out = {r["output"]: r for r in rows}
            # Left context trimmed to 24 chars.
            self.assertEqual(len(by_out["先日は貴社の"]["context"]), 24)
            self.assertEqual(by_out["先日は貴社の"]["input"], "センジツハキシャノ")
            # Iteration mark ゝ preserved (matches C++ ZenzPromptBuilder).
            self.assertEqual(by_out["あゝ素敵"]["input"], "アゝステキ")

            # Overlap check must fail loudly and write nothing.
            overlap_ts = root / "overlap.tsv"
            overlap_ts.write_text(
                "reading\texpected\tcategory\nせんじつはきしゃの\t先日は貴社の\tformal\n",
                encoding="utf-8",
            )
            out_fail = root / "out_fail"
            rc_fail = log_to_pairs.main(
                [
                    "--log-dir", str(log_dir),
                    "--out", str(out_fail),
                    "--exclude", str(exclude),
                    "--testset", str(overlap_ts),
                ]
            )
            self.assertEqual(rc_fail, 2)
            self.assertFalse((out_fail / "train.jsonl").exists())

    def test_overlap_guard_direct(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            ts = Path(td) / "testset.tsv"
            ts.write_text("きょうははれ\t今日は晴れです\tcasual\n", encoding="utf-8")
            with self.assertRaises(TestsetOverlapError):
                assert_no_testset_overlap(
                    [{"context": "", "input": "キョウハハレ", "output": "今日は晴れです。"}],
                    [ts],
                )


if __name__ == "__main__":
    unittest.main()
