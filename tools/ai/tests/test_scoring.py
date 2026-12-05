#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Unit tests for score_japanese.py and score_english.py."""

from __future__ import annotations

from http.server import BaseHTTPRequestHandler, HTTPServer
import io
import json
from pathlib import Path
import tempfile
import threading
import unittest
from contextlib import redirect_stdout

from tools.ai import score_english, score_japanese
from tools.ai.llama_server_client import pick_free_loopback_port


class _FakeZenzServer:
    def __init__(self, mapping: dict[str, str]) -> None:
        self._mapping = mapping
        self._port = pick_free_loopback_port()
        self._httpd: HTTPServer | None = None
        self._thread: threading.Thread | None = None

    @property
    def url(self) -> str:
        return f"http://127.0.0.1:{self._port}"

    def __enter__(self) -> "_FakeZenzServer":
        mapping = self._mapping

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, format: str, *args: object) -> None:
                return

            def do_GET(self) -> None:
                if self.path == "/health":
                    self.send_response(200)
                    self.end_headers()
                    self.wfile.write(b'{"status":"ok"}')
                else:
                    self.send_response(404)
                    self.end_headers()

            def do_POST(self) -> None:
                length = int(self.headers.get("Content-Length", "0"))
                body = json.loads(self.rfile.read(length).decode("utf-8"))
                prompt = body["prompt"]
                out = mapping.get(prompt, "ハズレ")
                payload = json.dumps({"content": out}, ensure_ascii=False).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(payload)))
                self.end_headers()
                self.wfile.write(payload)

        self._httpd = HTTPServer(("127.0.0.1", self._port), Handler)
        self._thread = threading.Thread(target=self._httpd.serve_forever, daemon=True)
        self._thread.start()
        return self

    def __exit__(self, *args: object) -> None:
        if self._httpd is not None:
            self._httpd.shutdown()
            self._httpd.server_close()
        if self._thread is not None:
            self._thread.join(timeout=2)


class JapaneseScoringTest(unittest.TestCase):
    def test_score_japanese_testset_and_general(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            testset = root / "testset.tsv"
            testset.write_text(
                "reading\texpected\tcategory\n"
                "きょうはいいてんきです\t今日はいい天気です\tcasual\n"
                "せいさいをかいた\t精彩を欠いた\thomophone\n",
                encoding="utf-8",
            )
            general = root / "general.tsv"
            general.write_text(
                "reading\texpected\tcategory\n"
                "あしたはあめです\t明日は雨です\tgeneral\n",
                encoding="utf-8",
            )
            out_md = root / "report.md"
            out_json = root / "report.json"

            mapping = {
                "\uee02\uee00キョウハイイテンキデス\uee01": "今日はいい天気です",
                "\uee02\uee00セイサイヲカイタ\uee01": "制裁をかいた",  # deliberate miss
                "\uee02\uee00アシタハアメデス\uee01": "明日は雨です</s>",
            }
            with _FakeZenzServer(mapping) as srv:
                rc = score_japanese.main(
                    [
                        "--testset", str(testset),
                        "--general", str(general),
                        "--server-url", srv.url,
                        "--model-label", "fake-zenz-unit-test",
                        "--out", str(out_md),
                        "--out-json", str(out_json),
                    ]
                )
            self.assertEqual(rc, 0)
            data = json.loads(out_json.read_text(encoding="utf-8"))
            self.assertEqual(len(data["datasets"]), 2)
            self.assertEqual(data["datasets"][0]["correct"], 1)
            self.assertEqual(data["datasets"][0]["total"], 2)
            self.assertEqual(data["datasets"][0]["accuracy_pct"], 50.0)
            self.assertEqual(data["datasets"][1]["correct"], 1)
            self.assertEqual(data["datasets"][1]["total"], 1)
            self.assertEqual(data["datasets"][1]["accuracy_pct"], 100.0)

            md = out_md.read_text(encoding="utf-8")
            self.assertIn("Owner testset", md)
            self.assertIn("General set", md)
            # No private test sentences printed in the default Markdown report.
            self.assertNotIn("今日はいい天気です", md)


class EnglishScoringTest(unittest.TestCase):
    def test_symspell_completion_and_typo_rules(self) -> None:
        idx = score_english.SymSpellIndex(max_edit_distance=2)
        for word, freq in [
            ("algorithm", 50000),
            ("algebra", 20000),
            ("all", 900000),
            ("receive", 80000),
            ("separate", 60000),
            ("definitely", 40000),
        ]:
            idx.add_word(word, freq)
        idx.build()

        # Completion ranked by descending frequency, excluding exact prefix itself.
        self.assertEqual(idx.complete_prefix("alg", top_k=5), ["algorithm", "algebra"])
        self.assertEqual(idx.complete_prefix("all", top_k=5), [])

        # Typo fixes: transposition (edit dist 1), substitution (1), edit dist 2.
        self.assertEqual(idx.suggest_typo("recieve", top_k=3)[0], "receive")
        self.assertEqual(idx.suggest_typo("seperate", top_k=3)[0], "separate")
        self.assertEqual(idx.suggest_typo("definately", top_k=3)[0], "definitely")

        # Words already in dictionary must produce NO typo suggestions.
        self.assertEqual(idx.suggest_typo("receive", top_k=3), [])

    def test_score_english_mock_next_word_labels_report_as_mock(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            freq_dict = root / "freq.txt"
            freq_dict.write_text(
                "algorithm 50000\nalgebra 20000\nreceive 80000\nseparate 60000\n",
                encoding="utf-8",
            )
            english_tsv = root / "english.tsv"
            english_tsv.write_text(
                "typed\texpected\tkind\n"
                "alg\talgorithm\tcompletion\n"
                "recieve\treceive\ttypo\n"
                "thank you very\tmuch\tnext-word\n",
                encoding="utf-8",
            )
            out_md = root / "en_mock.md"
            out_json = root / "en_mock.json"

            buf = io.StringIO()
            with redirect_stdout(buf):
                rc = score_english.main(
                    [
                        "--testset", str(english_tsv),
                        "--freq-dict", str(freq_dict),
                        "--mock-next-word",
                        "--out", str(out_md),
                        "--out-json", str(out_json),
                    ]
                )
            self.assertEqual(rc, 0)
            stdout_text = buf.getvalue()
            md_text = out_md.read_text(encoding="utf-8")
            data = json.loads(out_json.read_text(encoding="utf-8"))

            self.assertTrue(data["is_mock"])
            self.assertIn("MOCK", stdout_text)
            self.assertIn("MOCK RESULT", md_text)
            self.assertIn("NOT A REAL MODEL SCORE", md_text)
            self.assertEqual(data["per_kind"]["completion"]["top1_correct"], 1)
            self.assertEqual(data["per_kind"]["typo"]["top1_correct"], 1)
            self.assertTrue(data["per_kind"]["next-word"]["is_mock"])


if __name__ == "__main__":
    unittest.main()
