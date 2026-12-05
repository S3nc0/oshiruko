#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Regression tests for B4 review items (BLOCKING 1-8 and required NON-BLOCKING)."""

from __future__ import annotations

from contextlib import redirect_stderr, redirect_stdout
from http.server import BaseHTTPRequestHandler, HTTPServer
import io
import json
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
import threading
import unittest

from tools.ai import log_to_pairs, make_japanese_pairs, score_english, score_japanese, testset_guard
from tools.ai.llama_server_client import LlamaServerClient, pick_free_loopback_port
from tools.ai.testset_guard import TestsetOverlapError, assert_no_testset_overlap

REPO_ROOT = Path(__file__).resolve().parents[3]


def _sudachi_available() -> bool:
    try:
        import sudachipy  # noqa: F401
        import sudachidict_core  # noqa: F401
        return True
    except ImportError:
        return False


class Blocking1StderrPipeDeadlockTest(unittest.TestCase):
    """BLOCKING 1: LlamaServerClient must not hang when server writes >64 KB to stderr."""

    def test_server_writing_over_128kb_stderr_does_not_deadlock(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            fake_server = root / "fake_llama_server"
            fake_model = root / "fake.gguf"
            fake_model.write_bytes(b"GGUF")
            # Executable Python script mimicking llama-server CLI flags and writing ~1 KB/request to stderr.
            fake_server.write_text(
                f"#!{sys.executable}\n"
                "import argparse, json, sys\n"
                "from http.server import BaseHTTPRequestHandler, HTTPServer\n"
                "ap = argparse.ArgumentParser()\n"
                "ap.add_argument('-m'); ap.add_argument('-c'); ap.add_argument('-t')\n"
                "ap.add_argument('--host', default='127.0.0.1'); ap.add_argument('--port', type=int, required=True)\n"
                "ap.add_argument('--cache-ram', default='0')\n"
                "args = ap.parse_args()\n"
                "class H(BaseHTTPRequestHandler):\n"
                "    def log_message(self, fmt, *a): pass\n"
                "    def do_GET(self):\n"
                "        self.send_response(200); self.end_headers(); self.wfile.write(b'{\"status\":\"ok\"}')\n"
                "    def do_POST(self):\n"
                "        n = int(self.headers.get('Content-Length', '0'))\n"
                "        _ = self.rfile.read(n)\n"
                "        sys.stderr.write('L' * 1024 + '\\n')\n"
                "        sys.stderr.flush()\n"
                "        body = json.dumps({'content': 'OK'}).encode('utf-8')\n"
                "        self.send_response(200)\n"
                "        self.send_header('Content-Type', 'application/json')\n"
                "        self.send_header('Content-Length', str(len(body)))\n"
                "        self.end_headers()\n"
                "        self.wfile.write(body)\n"
                "HTTPServer((args.host, args.port), H).serve_forever()\n",
                encoding="utf-8",
            )
            fake_server.chmod(0o755)

            with LlamaServerClient(
                llama_server=fake_server,
                model_path=fake_model,
                startup_timeout_s=5.0,
                request_timeout_s=3.0,
            ) as client:
                # 160 requests * 1 KB = 160 KB > 64 KB macOS pipe buffer.
                for i in range(160):
                    resp = client.complete(f"p{i}")
                    self.assertEqual(resp["content"], "OK")


@unittest.skipUnless(_sudachi_available(), "SudachiPy not installed")
class Blocking2SymbolsAndMathTest(unittest.TestCase):
    """BLOCKING 2: Symbols must not become キゴウ; sentences losing inline math must be dropped."""

    def test_symbols_and_spaces_do_not_become_kigou(self) -> None:
        with make_japanese_pairs.SudachiReadingExtractor() as ext:
            for sent in (
                "価格は(税込)です。",
                "東京→大阪の移動です。",
                "全角　スペース入りです。",
                "選択肢はA/Bです。",
                "※注意書きがあります。",
                "●箇条書きの先頭です。",
                "“引用”の文です。",
                "A&Bと$100の合計です。",
            ):
                reading = ext.sentence_to_katakana_reading(sent)
                self.assertNotIn("キゴウ", reading, f"unexpected キゴウ in {sent!r} -> {reading!r}")
            # Literal word 記号 should still read as キゴウ.
            self.assertIn("キゴウ", ext.sentence_to_katakana_reading("記号を確認する。"))

    def test_latex_sentence_with_stripped_inline_math_is_dropped(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            corpus = root / "corpus"
            corpus.mkdir()
            (corpus / "math.tex").write_text(
                "\\documentclass{article}\n\\begin{document}\n"
                "処理時間は $O(n)$ である。測定結果は再現可能である。\n"
                "\\end{document}\n",
                encoding="utf-8",
            )
            with make_japanese_pairs.SudachiReadingExtractor() as ext:
                pairs, stats = make_japanese_pairs.extract_pairs_from_dir(corpus, ext)
            outputs = [p["output"] for p in pairs]
            self.assertEqual(outputs, ["測定結果は再現可能である。"])
            self.assertGreaterEqual(stats.get("lost_math", 0), 1)


class Blocking3OverlapTableTest(unittest.TestCase):
    """BLOCKING 3: One test per Yes/Partly row in the review's overlap table."""

    def _check_overlap(
        self,
        testset_lines: str,
        pairs: list[dict[str, str]],
        *,
        check_clauses: bool = False,
    ) -> None:
        with tempfile.TemporaryDirectory() as td:
            ts = Path(td) / "testset.tsv"
            ts.write_text("reading\texpected\tcategory\n" + testset_lines, encoding="utf-8")
            assert_no_testset_overlap(pairs, [ts], check_clauses=check_clauses)

    def test_row_extra_space_and_comma_variants(self) -> None:
        ts = "きょうは、はれです\t今日は、晴れです\tcasual\n"
        for variant in ("今日は、 晴れです", "今日は晴れです", "今日は，晴れです"):
            with self.assertRaises(TestsetOverlapError, msg=variant):
                self._check_overlap(ts, [{"context": "", "input": "キョウハハレデス", "output": variant}])

    def test_row_fullwidth_halfwidth_and_case(self) -> None:
        ts = "ぱいそん3をつかう\tPython3を使う\ttechnical\n"
        for variant in ("Ｐｙｔｈｏｎ３を使う", "python3を使う", "PYTHON3を使う"):
            with self.assertRaises(TestsetOverlapError, msg=variant):
                self._check_overlap(ts, [{"context": "", "input": "パイソン3ヲツカウ", "output": variant}])
        ts_kana = "らーめんをたべる\tラーメンを食べる\tcasual\n"
        with self.assertRaises(TestsetOverlapError):
            self._check_overlap(ts_kana, [{"context": "", "input": "ラーメンヲタベル", "output": "ﾗｰﾒﾝを食べる"}])

    def test_row_quotes_ellipsis_and_zero_width_space(self) -> None:
        ts = "きょうはいい天気ですね\t今日はいい天気ですね\tcasual\n"
        for variant in ("「今日はいい天気ですね」", "今日はいい天気ですね…", "今日は\u200bいい天気ですね"):
            with self.assertRaises(TestsetOverlapError, msg=variant):
                self._check_overlap(ts, [{"context": "", "input": "キョウハイイテンキデスネ", "output": variant}])

    def test_row_containment_in_both_directions(self) -> None:
        ts = "あしたはこうえんをさんぽする\t明日は公園を散歩する\tcasual\n"
        # Test sentence inside a longer training sentence.
        with self.assertRaises(TestsetOverlapError):
            self._check_overlap(
                ts,
                [{"context": "", "input": "ハレタラアシタハコウエンヲサンポスルヨテイデス", "output": "晴れたら明日は公園を散歩する予定です。"}],
            )
        # Shorter training fragment (>= 8 chars) inside a longer test sentence.
        ts_long = "あさから雨がふっていたのでかさをもってえきまであるきました\t朝から雨が降っていたので傘を持って駅まで歩きました\tlong\n"
        with self.assertRaises(TestsetOverlapError):
            self._check_overlap(
                ts_long,
                [{"context": "", "input": "カサヲモッテエキマデアルキマシタ", "output": "傘を持って駅まで歩きました"}],
            )

    def test_row_multi_sentence_test_row_split(self) -> None:
        ts = "きのうはあめだった。きょうははれた。\t昨日は雨だった。今日は晴れた。\tlong\n"
        with self.assertRaises(TestsetOverlapError):
            self._check_overlap(
                ts,
                [{"context": "", "input": "キノウハアメダッタ。", "output": "昨日は雨だった。"}],
            )

    def test_row_context_longer_than_24_chars_checked_before_trimming(self) -> None:
        # 26-char test sentence placed in raw context; after 24-char trim its head is lost.
        long_test = "あいうえおかきくけこさしすせそたちつてとなにぬねのは"
        self.assertEqual(len(long_test), 26)
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            log_dir = root / "logs"
            log_dir.mkdir()
            (log_dir / "typing-2026-12.jsonl").write_text(
                json.dumps(
                    {"id": 1, "context": long_test, "reading": "べつのぶんしょうです", "output": "別の文章です"},
                    ensure_ascii=False,
                ) + "\n",
                encoding="utf-8",
            )
            ts = root / "testset.tsv"
            ts.write_text(f"reading\texpected\tcategory\nてすと\t{long_test}\tlong\n", encoding="utf-8")
            rc = log_to_pairs.main(
                ["--log-dir", str(log_dir), "--out", str(root / "out"), "--testset", str(ts)]
            )
            self.assertEqual(rc, 2)
            self.assertFalse((root / "out/train.jsonl").exists())

    def test_row_split_at_touten_optional_clause_check(self) -> None:
        ts = "あさから雨がふっていたので、かさをもってえきまであるきました\t朝から雨が降っていたので、傘を持って駅まで歩きました\tlong\n"
        # Short clause (<8) vs long clause: test a 10-char piece split at 、
        # Default (check_clauses=False): containment already checks >=8, so test a 6-char clause with min_overlap_chars=8 vs clause mode,
        # OR verify that check_clauses=False does NOT split at 、 for a 6-char piece while check_clauses=True does!
        ts_clause = "きのうのよる、あめがふった\t昨日の夜の会議、雨が降った\tcasual\n"
        piece = [{"context": "", "input": "キノウノヨルノカイギ", "output": "昨日の夜の会議"}]  # 7 chars (< default min 8)
        # Off by default: 7 chars is below default min containment length 8 and not whole sentence.
        self._check_overlap(ts_clause, piece, check_clauses=False)
        # With check_clauses=True: exact clause match catches it.
        with self.assertRaises(TestsetOverlapError):
            self._check_overlap(ts_clause, piece, check_clauses=True)

    def test_non_overlaps_do_not_false_positive(self) -> None:
        # Same reading, different kanji -> should NOT trigger overlap.
        ts = "せいさいをかいた\t精彩を欠いた\thomophone\n"
        self._check_overlap(ts, [{"context": "", "input": "セイサイヲカイタ", "output": "制裁を書いた"}])
        # First 6 characters as right_context -> too short (<8), should NOT trigger overlap.
        ts2 = "あさから雨がふっていたのでかさをもってあるいた\t朝から雨が降っていたので傘を持って歩いた\tlong\n"
        self._check_overlap(
            ts2,
            [{"context": "", "right_context": "朝から雨が降", "input": "べつのぶん", "output": "別の文です"}],
        )


class Blocking4RequireTestsetAndRejectEmptyTest(unittest.TestCase):
    """BLOCKING 4: Refuse without --testset unless --no-testset-check; reject empty testsets."""

    def test_log_to_pairs_requires_testset_or_opt_out(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            log_dir = root / "logs"
            log_dir.mkdir()
            (log_dir / "typing-2026-12.jsonl").write_text(
                json.dumps({"id": 1, "context": "", "reading": "てすとです", "output": "テストです"}, ensure_ascii=False) + "\n",
                encoding="utf-8",
            )
            # Without --testset or --no-testset-check: must fail!
            stderr = io.StringIO()
            with redirect_stderr(stderr):
                rc = log_to_pairs.main(["--log-dir", str(log_dir), "--out", str(root / "out1")])
            self.assertNotEqual(rc, 0)
            self.assertFalse((root / "out1/train.jsonl").exists())

            # With --no-testset-check: succeeds with a visible warning.
            stderr2 = io.StringIO()
            with redirect_stderr(stderr2):
                rc2 = log_to_pairs.main(
                    ["--log-dir", str(log_dir), "--out", str(root / "out2"), "--no-testset-check"]
                )
            self.assertEqual(rc2, 0)
            self.assertIn("WARNING", stderr2.getvalue().upper())

            # Empty testset must fail loudly.
            empty_ts = root / "empty.tsv"
            empty_ts.write_text("reading\texpected\tcategory\n", encoding="utf-8")
            rc3 = log_to_pairs.main(
                ["--log-dir", str(log_dir), "--out", str(root / "out3"), "--testset", str(empty_ts)]
            )
            self.assertNotEqual(rc3, 0)
            self.assertFalse((root / "out3/train.jsonl").exists())


class Blocking5MockDetectionAndModelLabelTest(unittest.TestCase):
    """BLOCKING 5: Never mislabel mock/other server as real Zenz; exclude mock from English overall."""

    def _start_mock_server(self) -> tuple[HTTPServer, threading.Thread, str]:
        port = pick_free_loopback_port()

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, fmt: str, *a: object) -> None:
                pass

            def do_GET(self) -> None:
                if self.path == "/health":
                    body = b'{"status":"ok","mock":true}'
                elif self.path == "/props":
                    body = b'{"mock":true}'
                else:
                    self.send_response(404)
                    self.end_headers()
                    return
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.end_headers()
                self.wfile.write(body)

            def do_POST(self) -> None:
                n = int(self.headers.get("Content-Length", "0"))
                _ = self.rfile.read(n)
                body = json.dumps({"content": "much", "mock": True}).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        httpd = HTTPServer(("127.0.0.1", port), Handler)
        th = threading.Thread(target=httpd.serve_forever, daemon=True)
        th.start()
        return httpd, th, f"http://127.0.0.1:{port}"

    def test_score_japanese_server_url_does_not_claim_default_zenz_and_auto_detects_mock(self) -> None:
        httpd, th, url = self._start_mock_server()
        try:
            with tempfile.TemporaryDirectory() as td:
                root = Path(td)
                ts = root / "ts.tsv"
                ts.write_text("reading\texpected\tcategory\nてすと\tテスト\tcasual\n", encoding="utf-8")
                out_md = root / "jp.md"
                # Without --model-label on a server whose /props gives no model_path: must fail!
                stderr = io.StringIO()
                with redirect_stderr(stderr):
                    rc_no_label = score_japanese.main(
                        ["--testset", str(ts), "--server-url", url, "--out", str(out_md)]
                    )
                self.assertNotEqual(rc_no_label, 0)

                # With --model-label: auto-detects "mock": true from server response!
                out_json = root / "jp.json"
                rc = score_japanese.main(
                    [
                        "--testset", str(ts),
                        "--server-url", url,
                        "--model-label", "custom-test-endpoint",
                        "--out", str(out_md),
                        "--out-json", str(out_json),
                    ]
                )
                self.assertEqual(rc, 0)
                md = out_md.read_text(encoding="utf-8")
                self.assertNotIn("zenz-v3.2-small-Q5_K_M.gguf", md)
                self.assertIn("MOCK", md)
                self.assertTrue(json.loads(out_json.read_text(encoding="utf-8"))["is_mock"])
        finally:
            httpd.shutdown()
            httpd.server_close()
            th.join(timeout=2)

    def test_score_english_auto_detects_mock_and_excludes_mock_from_overall(self) -> None:
        httpd, th, url = self._start_mock_server()
        try:
            with tempfile.TemporaryDirectory() as td:
                root = Path(td)
                freq = root / "freq.txt"
                freq.write_text("algorithm 50000\nreceive 80000\n", encoding="utf-8")
                ts = root / "en.tsv"
                ts.write_text(
                    "typed\texpected\tkind\n"
                    "alg\talgorithm\tcompletion\n"
                    "zzzz\treceive\ttypo\n"  # deliberate miss -> real rows = 1/2 = 50%
                    "thank you very\tmuch\tnext-word\n",
                    encoding="utf-8",
                )
                out_md = root / "en.md"
                out_json = root / "en.json"
                rc = score_english.main(
                    [
                        "--testset", str(ts),
                        "--freq-dict", str(freq),
                        "--server-url", url,
                        "--model-label", "mock-en-endpoint",
                        "--out", str(out_md),
                        "--out-json", str(out_json),
                    ]
                )
                self.assertEqual(rc, 0)
                md = out_md.read_text(encoding="utf-8")
                data = json.loads(out_json.read_text(encoding="utf-8"))
                self.assertTrue(data["is_mock"])
                self.assertIn("n/a (mock)", md)
                # Overall must be computed from the 2 real rows only (1/2 = 50.00%), NOT 2/3 (66.67%)!
                self.assertEqual(data["total"], 2)
                self.assertEqual(data["top1_correct"], 1)
                self.assertEqual(data["top1_pct"], 50.0)
        finally:
            httpd.shutdown()
            httpd.server_close()
            th.join(timeout=2)


@unittest.skipUnless(_sudachi_available(), "SudachiPy not installed")
class Blocking6PersonalDictCapitalsTest(unittest.TestCase):
    """BLOCKING 6: personal.tsv entries with capitals or full-width letters must work."""

    def test_capitals_and_fullwidth_in_personal_tsv(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            personal = Path(td) / "personal.tsv"
            personal.write_text(
                "\ufeffもずきー\tMozkey\t固有名詞\tIME\n"
                "ぎっとはぶ\tGitHub\t固有名詞\thost\n",
                encoding="utf-8",
            )
            with make_japanese_pairs.SudachiReadingExtractor(personal) as ext:
                reading = ext.sentence_to_katakana_reading("MozkeyをGitHubとＧｉｔＨｕｂで管理する。")
            self.assertIn("モズキー", reading)
            self.assertGreaterEqual(reading.count("ギットハブ"), 2)


class Blocking7DirectScriptHelpTest(unittest.TestCase):
    """BLOCKING 7: Every script in tools/ai/ must run directly with --help without PYTHONPATH."""

    def test_all_scripts_run_help_directly(self) -> None:
        env = dict(os.environ)
        env.pop("PYTHONPATH", None)
        scripts = [
            "tools/ai/zenz_prompt.py",
            "tools/ai/testset_guard.py",
            "tools/ai/make_japanese_pairs.py",
            "tools/ai/log_to_pairs.py",
            "tools/ai/score_japanese.py",
            "tools/ai/score_english.py",
        ]
        for rel in scripts:
            proc = subprocess.run(
                [sys.executable, str(REPO_ROOT / rel), "--help"],
                cwd=str(REPO_ROOT),
                env=env,
                capture_output=True,
                text=True,
            )
            self.assertEqual(proc.returncode, 0, f"{rel} --help failed: {proc.stderr}")


class Blocking8NoSilentOverwriteAndOwnerJsonlTest(unittest.TestCase):
    """BLOCKING 8: Generators refuse to overwrite without --force; log pairs feed into owner bucket."""

    def test_log_to_pairs_refuses_overwrite_without_force(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            log_dir = root / "logs"
            log_dir.mkdir()
            (log_dir / "typing-2026-12.jsonl").write_text(
                json.dumps({"id": 1, "context": "", "reading": "てすとです", "output": "テストです"}, ensure_ascii=False) + "\n",
                encoding="utf-8",
            )
            ts = root / "ts.tsv"
            ts.write_text("reading\texpected\tcategory\nべつ\t別の文です\tcasual\n", encoding="utf-8")
            out = root / "pairs"

            rc1 = log_to_pairs.main(["--log-dir", str(log_dir), "--out", str(out), "--testset", str(ts)])
            self.assertEqual(rc1, 0)
            # Second run into same folder without --force must fail!
            rc2 = log_to_pairs.main(["--log-dir", str(log_dir), "--out", str(out), "--testset", str(ts)])
            self.assertNotEqual(rc2, 0)
            # With --force: succeeds.
            rc3 = log_to_pairs.main(["--log-dir", str(log_dir), "--out", str(out), "--testset", str(ts), "--force"])
            self.assertEqual(rc3, 0)

    def test_make_japanese_pairs_accepts_owner_jsonl_and_refuses_overwrite(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            owner_jsonl = root / "log_train.jsonl"
            owner_jsonl.write_text(
                json.dumps({"context": "", "input": "キョウハヨイテンキデス。", "output": "今日は良い天気です。"}, ensure_ascii=False) + "\n",
                encoding="utf-8",
            )
            ts = root / "ts.tsv"
            ts.write_text("reading\texpected\tcategory\nべつ\t全く別の文です\tcasual\n", encoding="utf-8")
            out = root / "mix"

            rc1 = make_japanese_pairs.main(
                ["--owner-jsonl", str(owner_jsonl), "--testset", str(ts), "--out-dir", str(out)]
            )
            self.assertEqual(rc1, 0)
            rc2 = make_japanese_pairs.main(
                ["--owner-jsonl", str(owner_jsonl), "--testset", str(ts), "--out-dir", str(out)]
            )
            self.assertNotEqual(rc2, 0)
            rc3 = make_japanese_pairs.main(
                ["--owner-jsonl", str(owner_jsonl), "--testset", str(ts), "--out-dir", str(out), "--force"]
            )
            self.assertEqual(rc3, 0)


class NonBlockingRegressionsTest(unittest.TestCase):
    """Tests covering required NON-BLOCKING items 1-6, 8-13."""

    def test_nb1_busy_mac_warning_and_english_python_lookup_label(self) -> None:
        busy = score_japanese.HostLoadInfo(
            load_1m=18.5, load_5m=14.0, load_15m=10.0, cpu_count=8, is_busy=True
        )
        jp_md = score_japanese.format_markdown_report(
            [], model_label="m", host_load=busy
        )
        self.assertIn("measured on a busy Mac, not a speed result", jp_md)
        self.assertIn("18.50", jp_md)

        en_summary = score_english.EnglishSummary(
            testset_path="en.tsv",
            total=1,
            mock_rows_excluded=0,
            top1_correct=1,
            topk_correct=1,
            errors=0,
            top1_pct=100.0,
            topk_pct=100.0,
            mean_ms=0.01,
            p50_ms=0.01,
            p95_ms=0.01,
            is_mock=False,
            per_kind={
                "completion": {
                    "top1_correct": 1,
                    "topk_correct": 1,
                    "total": 1,
                    "errors": 0,
                    "top1_pct": 100.0,
                    "topk_pct": 100.0,
                    "mean_ms": 0.01,
                    "p95_ms": 0.01,
                    "is_mock": False,
                }
            },
        )
        en_md = score_english.format_english_markdown(
            en_summary, model_label="none", dict_label="freq.txt", host_load=busy
        )
        self.assertIn("measured on a busy Mac, not a speed result", en_md)
        self.assertIn("Python reference lookup (not IME C++ speed)", en_md)

    def test_nb2_nb3_nb5_nb9_nb13_log_to_pairs_hardening(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            log_dir = root / "logs"
            log_dir.mkdir()
            # Mix valid UTF-8, BOM, invalid UTF-8 byte, unhashable revert list,
            # hiragana exclude match against katakana reading, and forbidden </s> in output.
            raw_bytes = (
                b"\xef\xbb\xbf"
                + json.dumps({"id": 1, "context": "前の文", "reading": "ひみつけいかく", "output": "秘密計画"}, ensure_ascii=False).encode("utf-8") + b"\n"
                + b"\xff\xfe bad utf8 bytes\n"
                + b'{"revert": [1, 2]}\n'
                + json.dumps({"id": 2, "context": "", "reading": "わるいしゅつりょく", "output": "悪い</s>出力"}, ensure_ascii=False).encode("utf-8") + b"\n"
                + json.dumps({"id": 3, "context": "コンテキストA", "reading": "あんていぶんかつ", "output": "安定分割"}, ensure_ascii=False).encode("utf-8") + b"\n"
                + json.dumps({"id": 4, "context": "コンテキストB", "reading": "あんていぶんかつ", "output": "安定分割"}, ensure_ascii=False).encode("utf-8") + b"\n"
            )
            (log_dir / "typing-2026-12.jsonl").write_bytes(raw_bytes)
            exclude = root / "exclude.txt"
            exclude.write_text("\ufeffひみつ\n", encoding="utf-8")
            ts = root / "ts.tsv"
            ts.write_text("reading\texpected\tcategory\nべつ\t関係ない文です\tcasual\n", encoding="utf-8")

            out1 = root / "out1"
            out2 = root / "out2"
            rc1 = log_to_pairs.main(
                ["--log-dir", str(log_dir), "--out", str(out1), "--exclude", str(exclude), "--testset", str(ts), "--left-context-max-chars", "24"]
            )
            rc2 = log_to_pairs.main(
                ["--log-dir", str(log_dir), "--out", str(out2), "--exclude", str(exclude), "--testset", str(ts), "--left-context-max-chars", "4", "--empty-context-ratio", "0.5"]
            )
            self.assertEqual(rc1, 0)
            self.assertEqual(rc2, 0)

            # NB 2: owner-only permissions (0700 dir, 0600 files).
            self.assertEqual(stat.S_IMODE(out1.stat().st_mode), 0o700)
            self.assertEqual(stat.S_IMODE((out1 / "train.jsonl").stat().st_mode), 0o600)
            self.assertEqual(stat.S_IMODE((out1 / "check.jsonl").stat().st_mode), 0o600)

            # NB 9 + NB 13: 秘密計画 (hiragana exclude) and 悪い</s>出力 (special token) both dropped.
            rows1 = [json.loads(l) for p in (out1 / "train.jsonl", out1 / "check.jsonl") for l in p.read_text(encoding="utf-8").splitlines() if l.strip()]
            self.assertTrue(all(r["output"] == "安定分割" for r in rows1))
            self.assertEqual(len(rows1), 2)

            # NB 5: Same (input, output) with different contexts lands in the SAME split,
            # and changing left-context-max-chars / empty-context-ratio never moves it!
            t1 = [json.loads(l)["output"] for l in (out1 / "train.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
            c1 = [json.loads(l)["output"] for l in (out1 / "check.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
            t2 = [json.loads(l)["output"] for l in (out2 / "train.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
            c2 = [json.loads(l)["output"] for l in (out2 / "check.jsonl").read_text(encoding="utf-8").splitlines() if l.strip()]
            self.assertTrue((len(t1) == 2 and len(c1) == 0) or (len(t1) == 0 and len(c1) == 2))
            self.assertEqual(len(t1), len(t2))
            self.assertEqual(len(c1), len(c2))

    def test_nb6_latex_ruby_wrapped_lines_and_leftovers(self) -> None:
        tex = (
            "\\documentclass{article}\n\\begin{document}\n"
            "\\begin{CJK}{UTF8}{min}\n"
            "これは\\ruby{漢字}{かんじ}の\\textcolor{red}{強調}と\\color{blue}テストです。\n"
            "二行に分かれた\n日本語の文章です。\n"
            "\\verb|x = y + 1|のあとの文です。\n"
            "\\begin{tabularx}{\\linewidth}{XX}\nA & B \\\\\n\\end{tabularx}\n"
            "\\end{CJK}\n\\end{document}\n"
        )
        stripped = make_japanese_pairs.strip_latex(tex)
        self.assertIn("これは漢字の強調とテストです。", stripped)
        self.assertNotIn("かんじ", stripped)
        self.assertNotIn("red", stripped)
        self.assertNotIn("blue", stripped)
        self.assertNotIn("UTF8", stripped)
        self.assertNotIn("x = y + 1", stripped)
        self.assertNotIn("A & B", stripped)
        # Wrapped sentence in .tex must be joined into one complete sentence.
        self.assertIn("二行に分かれた日本語の文章です。", stripped)

    @unittest.skipUnless(_sudachi_available(), "SudachiPy not installed")
    def test_nb4_nb8_nb12_nb13_make_japanese_pairs_encodings_case_right_ctx_and_clean_output(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            corpus = root / "corpus"
            corpus.mkdir()
            # Shift_JIS file should be warned & skipped, NOT silently corrupted as English.
            (corpus / "sjis.txt").write_bytes("日本語のシフトジス文書です。\n".encode("cp932"))
            # UTF-8 with BOM + normal prose + line with U+FFFD + line with </s> + Latin case.
            (corpus / "utf8_bom.txt").write_text(
                "\ufeffGitHubとPython3を使って日本語のツールを開発します。次の文が右コンテキストになります。さらに三番目の文も続きます。四番目の文も続きます。五番目の文も続きます。\n"
                "壊れた文字\ufffdを含む文です。\n"
                "特殊トークン</s>を含む文です。\n",
                encoding="utf-8",
            )
            with make_japanese_pairs.SudachiReadingExtractor() as ext:
                stderr = io.StringIO()
                with redirect_stderr(stderr):
                    pairs, stats = make_japanese_pairs.extract_pairs_from_dir(
                        corpus, ext, right_context_ratio=1.0, empty_context_ratio=0.0
                    )
            # NB 4: sjis warning names the file, U+FFFD dropped.
            self.assertIn("sjis.txt", stderr.getvalue())
            self.assertEqual(stats["encoding_errors"], 1)
            self.assertGreaterEqual(stats["bad_encoding"], 1)
            # NB 13: </s> output dropped.
            self.assertGreaterEqual(stats["invalid_output"], 1)
            # NB 8: Latin tokens preserve case (matching C++ ASCII_INPUT_MODE).
            by_out = {p["output"]: p for p in pairs}
            target = "GitHubとPython3を使って日本語のツールを開発します。"
            self.assertIn(target, by_out)
            reading = by_out[target]["input"]
            self.assertIn("GitHub", reading)
            self.assertIn("Python3", reading)
            # NB 12: right_context populated up to 6 chars when enabled (default 30%).
            self.assertEqual(by_out[target].get("right_context"), "次の文が右コ")

    def test_nb10_next_word_prompt_has_no_trailing_space(self) -> None:
        self.assertEqual(score_english.format_next_word_prompt("thank you very "), "thank you very")
        self.assertEqual(score_english.format_next_word_prompt("see you"), "see you")

    def test_nb11_nb12_score_japanese_handles_http400_and_optional_right_context(self) -> None:
        port = pick_free_loopback_port()
        seen_prompts: list[str] = []

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, fmt: str, *a: object) -> None:
                pass

            def do_GET(self) -> None:
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.end_headers()
                if self.path == "/props":
                    self.wfile.write(b'{"model_path":"/tmp/test-model.gguf"}')
                else:
                    self.wfile.write(b'{"status":"ok"}')

            def do_POST(self) -> None:
                n = int(self.headers.get("Content-Length", "0"))
                body = json.loads(self.rfile.read(n).decode("utf-8"))
                prompt = body["prompt"]
                seen_prompts.append(prompt)
                if "ナガイ" in prompt:
                    self.send_response(400)
                    self.end_headers()
                    self.wfile.write(b'{"error":"prompt exceeds context"}')
                    return
                resp = json.dumps({"content": "正解"}, ensure_ascii=False).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(resp)))
                self.end_headers()
                self.wfile.write(resp)

        httpd = HTTPServer(("127.0.0.1", port), Handler)
        th = threading.Thread(target=httpd.serve_forever, daemon=True)
        th.start()
        try:
            with tempfile.TemporaryDirectory() as td:
                root = Path(td)
                # File WITH right_context column + a row that triggers HTTP 400.
                ts_with_rc = root / "with_rc.tsv"
                ts_with_rc.write_text(
                    "reading\texpected\tcategory\tcontext\tright_context\n"
                    "せいかい\t正解\tcasual\t左\t右側の文脈です\n"
                    "ながい\t長い\tlong\t\t\n",
                    encoding="utf-8",
                )
                # File WITHOUT right_context column.
                ts_no_rc = root / "no_rc.tsv"
                ts_no_rc.write_text(
                    "reading\texpected\tcategory\n"
                    "せいかい\t正解\tcasual\n",
                    encoding="utf-8",
                )
                out_json = root / "res.json"
                rc = score_japanese.main(
                    [
                        "--testset", str(ts_with_rc),
                        "--general", str(ts_no_rc),
                        "--server-url", f"http://127.0.0.1:{port}",
                        "--out-json", str(out_json),
                    ]
                )
                self.assertEqual(rc, 0)
                data = json.loads(out_json.read_text(encoding="utf-8"))
                self.assertEqual(data["model"], "test-model.gguf")
                # HTTP 400 row counted as miss + error=1 instead of crashing!
                self.assertEqual(data["datasets"][0]["correct"], 1)
                self.assertEqual(data["datasets"][0]["total"], 2)
                self.assertEqual(data["datasets"][0]["errors"], 1)
                self.assertTrue(data["datasets"][0]["used_right_context"])
                self.assertFalse(data["datasets"][1]["used_right_context"])
                # First prompt carried U+EE07 + 6-char right context; third had no U+EE07.
                self.assertIn("\uee07右側の文脈で", seen_prompts[0])
                self.assertNotIn("\uee07", seen_prompts[2])
        finally:
            httpd.shutdown()
            httpd.server_close()
            th.join(timeout=2)


if __name__ == "__main__":
    unittest.main()
