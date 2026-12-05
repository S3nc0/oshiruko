#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Regression tests for B4 re-review (2026-12-03-review-b4-2.md)."""

from __future__ import annotations

from contextlib import redirect_stderr, redirect_stdout
from http.server import BaseHTTPRequestHandler, HTTPServer, ThreadingHTTPServer
import io
import json
import os
from pathlib import Path
import stat
import tempfile
import threading
import time
import unittest

from tools.ai import log_to_pairs, make_japanese_pairs, score_english, score_japanese, testset_guard
from tools.ai.llama_server_client import pick_free_loopback_port
from tools.ai.zenz_prompt import fullwidth_ascii_to_halfwidth_ascii

REPO_ROOT = Path(__file__).resolve().parents[3]
WIDTH_TSV = REPO_ROOT / "src/data/preedit/fullwidthascii-halfwidthascii.tsv"


def _sudachi_available() -> bool:
    try:
        import sudachipy  # noqa: F401
        import sudachidict_core  # noqa: F401
        return True
    except ImportError:
        return False


class Blocking1SymbolWidthTest(unittest.TestCase):
    """BLOCKING 1: Load fullwidthascii-halfwidthascii.tsv; apply to all readings; rescue symbol width in scorer."""

    def test_width_helper_matches_mozc_tsv_exactly(self) -> None:
        tsv_map: dict[str, str] = {}
        with WIDTH_TSV.open(encoding="utf-8") as f:
            for line in f:
                line = line.rstrip("\r\n")
                if not line:
                    continue
                src, dst = line.split("\t")
                tsv_map[src] = dst

        # Every mapping in Mozc's TSV must match exactly.
        for src, dst in tsv_map.items():
            self.assertEqual(
                fullwidth_ascii_to_halfwidth_ascii(src),
                dst,
                f"TSV mismatch for U+{ord(src):04X} ({src!r})",
            )

        # Characters NOT in Mozc's TSV must NOT be converted.
        for untouched in ("\uff02", "\uff07", "\uff0d", "\uff3c", "\uff5e"):
            self.assertNotIn(untouched, tsv_map)
            self.assertEqual(
                fullwidth_ascii_to_halfwidth_ascii(untouched),
                untouched,
                f"Non-TSV char U+{ord(untouched):04X} should stay unchanged",
            )

    @unittest.skipUnless(_sudachi_available(), "SudachiPy not installed")
    def test_readings_normalized_to_halfwidth_in_corpus_log_jsonl_and_scoring(self) -> None:
        # 1) Corpus path: full-width symbols in readings become half-width; output stays as written.
        with make_japanese_pairs.SudachiReadingExtractor() as ext:
            self.assertEqual(ext.sentence_to_katakana_reading("本当に？"), "ホントウニ?")
            self.assertEqual(ext.sentence_to_katakana_reading("（税込）です。"), "(ゼイコミ)デス。")
            self.assertEqual(ext.sentence_to_katakana_reading("価格は＄5です。"), "カカクハ$5デス。")
            self.assertEqual(ext.sentence_to_katakana_reading("全角　スペースです。"), "ゼンカク スペースデス。")

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            ts = root / "ts.tsv"
            ts.write_text("reading\texpected\tcategory\nべつのぶん\t別の文です\tcasual\n", encoding="utf-8")

            # 2) Typing log path
            log_dir = root / "logs"
            log_dir.mkdir()
            (log_dir / "typing-2026-12.jsonl").write_text(
                json.dumps(
                    {"id": 1, "context": "", "reading": "ほんとうに？", "output": "本当に？"},
                    ensure_ascii=False,
                ) + "\n",
                encoding="utf-8",
            )
            log_out = root / "log_out"
            rc = log_to_pairs.main(
                ["--log-dir", str(log_dir), "--out", str(log_out), "--testset", str(ts)]
            )
            self.assertEqual(rc, 0)
            log_rows = [
                json.loads(l)
                for p in (log_out / "train.jsonl", log_out / "check.jsonl")
                for l in p.read_text(encoding="utf-8").splitlines()
                if l.strip()
            ]
            self.assertEqual(log_rows[0]["input"], "ホントウニ?")
            self.assertEqual(log_rows[0]["output"], "本当に？")

            # 3) JSONL path (general_jsonl)
            gen_jsonl = root / "gen.jsonl"
            gen_jsonl.write_text(
                json.dumps(
                    {"context": "", "input": "（ゼイコミ）デス。", "output": "（税込）です。"},
                    ensure_ascii=False,
                ) + "\n",
                encoding="utf-8",
            )
            gen_loaded = make_japanese_pairs.load_jsonl_pairs(gen_jsonl)
            self.assertEqual(gen_loaded[0]["input"], "(ゼイコミ)デス。")
            self.assertEqual(gen_loaded[0]["output"], "（税込）です。")

            # 4) Scoring path: sends half-width symbol in prompt AND rescues width-only output diff.
            seen_prompts: list[str] = []
            port = pick_free_loopback_port()

            class Handler(BaseHTTPRequestHandler):
                def log_message(self, fmt: str, *a: object) -> None:
                    pass

                def do_GET(self) -> None:
                    self.send_response(200)
                    self.send_header("Content-Type", "application/json")
                    self.end_headers()
                    if self.path == "/props":
                        self.wfile.write(b'{"model_path":"zenz-test.gguf"}')
                    else:
                        self.wfile.write(b'{"status":"ok"}')

                def do_POST(self) -> None:
                    n = int(self.headers.get("Content-Length", "0"))
                    body = json.loads(self.rfile.read(n).decode("utf-8"))
                    seen_prompts.append(body["prompt"])
                    resp = json.dumps({"content": "会議(明日)の資料"}, ensure_ascii=False).encode("utf-8")
                    self.send_response(200)
                    self.send_header("Content-Type", "application/json")
                    self.send_header("Content-Length", str(len(resp)))
                    self.end_headers()
                    self.wfile.write(resp)

            httpd = HTTPServer(("127.0.0.1", port), Handler)
            th = threading.Thread(target=httpd.serve_forever, daemon=True)
            th.start()
            try:
                eval_ts = root / "eval.tsv"
                eval_ts.write_text(
                    "reading\texpected\tcategory\n"
                    "かいぎ（あした）のしりょう\t会議（明日）の資料\tformal\n",
                    encoding="utf-8",
                )
                out_md = root / "score.md"
                out_json = root / "score.json"
                rc_s = score_japanese.main(
                    [
                        "--testset", str(eval_ts),
                        "--server-url", f"http://127.0.0.1:{port}",
                        "--out", str(out_md),
                        "--out-json", str(out_json),
                    ]
                )
                self.assertEqual(rc_s, 0)
                self.assertEqual(seen_prompts[0], "\uee02\uee00カイギ(アシタ)ノシリョウ\uee01")
                data = json.loads(out_json.read_text(encoding="utf-8"))
                self.assertEqual(data["datasets"][0]["correct"], 1)
                self.assertEqual(data["datasets"][0]["symbol_width_rescued"], 1)
                self.assertIn("symbol-width", out_md.read_text(encoding="utf-8").lower())
            finally:
                httpd.shutdown()
                httpd.server_close()
                th.join(timeout=2)


class Blocking2LatexListHeadingAndWrapTest(unittest.TestCase):
    """BLOCKING 2 + NB 7: lists, headings after \\\\, wrapped prose, \\verb and mid-sentence display math."""

    def test_latex_itemize_list_not_glued(self) -> None:
        tex = (
            "\\documentclass{article}\n\\begin{document}\n"
            "\\begin{itemize}\n"
            "\\item 入力文字列の正規化\n"
            "\\item 候補の並べ替え\n"
            "\\item 学習結果の保存\n"
            "\\end{itemize}\n"
            "\\end{document}\n"
        )
        stripped = make_japanese_pairs.strip_latex(tex)
        paras = testset_guard.split_paragraphs_and_sentences(stripped)
        flat = [s for p in paras for s in p]
        self.assertEqual(
            flat,
            ["入力文字列の正規化", "候補の並べ替え", "学習結果の保存"],
        )

    def test_latex_heading_after_forced_linebreak_not_glued(self) -> None:
        tex = (
            "\\documentclass{article}\n\\begin{document}\n"
            "実験条件の概要\\\\以下の手順で評価を行いました。\n\n"
            "\\textbf{結果まとめ}\\\\[4pt]\n"
            "処理速度が向上しました。\n"
            "\\end{document}\n"
        )
        stripped = make_japanese_pairs.strip_latex(tex)
        paras = testset_guard.split_paragraphs_and_sentences(stripped)
        flat = [s for p in paras for s in p]
        self.assertEqual(
            flat,
            [
                "実験条件の概要",
                "以下の手順で評価を行いました。",
                "結果まとめ",
                "処理速度が向上しました。",
            ],
        )

    def test_latex_normal_wrapped_prose_still_joined(self) -> None:
        tex = (
            "\\documentclass{article}\n\\begin{document}\n"
            "二行に分かれた\n"
            "日本語の文章です。\n"
            "\\end{document}\n"
        )
        stripped = make_japanese_pairs.strip_latex(tex)
        paras = testset_guard.split_paragraphs_and_sentences(stripped)
        flat = [s for p in paras for s in p]
        self.assertEqual(flat, ["二行に分かれた日本語の文章です。"])

    @unittest.skipUnless(_sudachi_available(), "SudachiPy not installed")
    def test_nb7_verb_and_mid_sentence_equation_dropped(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            corpus = Path(td)
            (corpus / "frag.tex").write_text(
                "\\documentclass{article}\n\\begin{document}\n"
                "\\verb|foo|を実行すると結果が表示されます。\n\n"
                "エネルギーは次の式\n"
                "\\begin{equation}\n"
                "E = mc^2\n"
                "\\end{equation}\n"
                "で表されることが知られている。\n\n"
                "測定結果は再現可能である。\n"
                "\\begin{equation}\n"
                "a = b + c\n"
                "\\end{equation}\n"
                "次の節で詳細を述べる。\n"
                "\\end{document}\n",
                encoding="utf-8",
            )
            with make_japanese_pairs.SudachiReadingExtractor() as ext:
                pairs, stats = make_japanese_pairs.extract_pairs_from_dir(corpus, ext)
            outputs = [p["output"] for p in pairs]
            self.assertEqual(outputs, ["測定結果は再現可能である。", "次の節で詳細を述べる。"])
            self.assertGreaterEqual(stats["lost_math"], 2)


class Blocking3JapaneseMockNoPercentagesTest(unittest.TestCase):
    """BLOCKING 3: No percentages at all for a mock server in Japanese scorer text or JSON."""

    def test_score_japanese_mock_prints_no_percentages_and_null_json(self) -> None:
        port = pick_free_loopback_port()

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, fmt: str, *a: object) -> None:
                pass

            def do_GET(self) -> None:
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.end_headers()
                if self.path == "/props":
                    self.wfile.write(b'{"mock":true}')
                else:
                    self.wfile.write(b'{"status":"ok","mock":true}')

            def do_POST(self) -> None:
                n = int(self.headers.get("Content-Length", "0"))
                _ = self.rfile.read(n)
                body = json.dumps({"content": "テスト", "mock": True}, ensure_ascii=False).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        httpd = HTTPServer(("127.0.0.1", port), Handler)
        th = threading.Thread(target=httpd.serve_forever, daemon=True)
        th.start()
        try:
            with tempfile.TemporaryDirectory() as td:
                root = Path(td)
                ts = root / "ts.tsv"
                ts.write_text(
                    "reading\texpected\tcategory\n"
                    "てすと\tテスト\tcasual\n"
                    "あめ\t雨\tcasual\n",
                    encoding="utf-8",
                )
                out_md = root / "mock.md"
                out_json = root / "mock.json"
                buf = io.StringIO()
                with redirect_stdout(buf):
                    rc = score_japanese.main(
                        [
                            "--testset", str(ts),
                            "--server-url", f"http://127.0.0.1:{port}",
                            "--model-label", "mock-zenz",
                            "--out", str(out_md),
                            "--out-json", str(out_json),
                        ]
                    )
                self.assertEqual(rc, 0)
                stdout_text = buf.getvalue()
                md_text = out_md.read_text(encoding="utf-8")
                data = json.loads(out_json.read_text(encoding="utf-8"))

                # No percentages in stdout or Markdown body (headers like "Exact Match %" excluded by checking digits+%).
                self.assertNotRegex(stdout_text, r"\d+(\.\d+)?%")
                self.assertNotRegex(md_text, r"\d+(\.\d+)?%")
                self.assertIn("n/a (mock)", md_text)
                self.assertIn("n/a (mock)", stdout_text)

                ds = data["datasets"][0]
                self.assertTrue(data["is_mock"])
                self.assertIsNone(ds["correct"])
                self.assertIsNone(ds["accuracy_pct"])
                self.assertIsNone(ds["cer_pct"])
                self.assertIsNone(ds["per_category"]["casual"]["correct"])
                self.assertIsNone(ds["per_category"]["casual"]["accuracy_pct"])
                self.assertIsNone(ds["per_category"]["casual"]["cer_pct"])
        finally:
            httpd.shutdown()
            httpd.server_close()
            th.join(timeout=2)


class NonBlockingRetry2Test(unittest.TestCase):
    """Tests for NB 1 (--drop-overlaps + source file:line), NB 4, NB 6, NB 8, NB 9."""

    def test_nb1_overlap_reports_source_file_and_line_and_drop_overlaps_works(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            log_dir = root / "logs"
            log_dir.mkdir()
            log_file = log_dir / "typing-2026-12.jsonl"
            log_file.write_text(
                json.dumps({"id": 1, "context": "", "reading": "おせわになっております", "output": "お世話になっております"}, ensure_ascii=False) + "\n"
                + json.dumps({"id": 2, "context": "", "reading": "あたらしいきのう", "output": "新しい機能"}, ensure_ascii=False) + "\n",
                encoding="utf-8",
            )
            ts = root / "ts.tsv"
            ts.write_text("reading\texpected\tcategory\nおせわになっております\tお世話になっております\tformal\n", encoding="utf-8")

            # Default stops and names source file:line (NOT the text!).
            stderr = io.StringIO()
            with redirect_stderr(stderr):
                rc_stop = log_to_pairs.main(
                    ["--log-dir", str(log_dir), "--out", str(root / "out_stop"), "--testset", str(ts)]
                )
            self.assertEqual(rc_stop, 2)
            err_msg = stderr.getvalue()
            self.assertIn(f"{log_file}:1", err_msg)
            self.assertNotIn("お世話になっております", err_msg)

            # With --drop-overlaps: drops the overlapping row, prints count, writes remaining row.
            out_drop = root / "out_drop"
            stdout = io.StringIO()
            with redirect_stdout(stdout):
                rc_drop = log_to_pairs.main(
                    [
                        "--log-dir", str(log_dir),
                        "--out", str(out_drop),
                        "--testset", str(ts),
                        "--drop-overlaps",
                    ]
                )
            self.assertEqual(rc_drop, 0)
            self.assertIn("1", stdout.getvalue())
            rows = [
                json.loads(l)
                for p in (out_drop / "train.jsonl", out_drop / "check.jsonl")
                for l in p.read_text(encoding="utf-8").splitlines()
                if l.strip()
            ]
            self.assertEqual([r["output"] for r in rows], ["新しい機能"])

    def test_nb4_owner_jsonl_min_chars_2_and_prints_counts(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            owner_jsonl = root / "log_train.jsonl"
            owner_jsonl.write_text(
                "\n".join(
                    json.dumps(r, ensure_ascii=False)
                    for r in (
                        {"context": "", "input": "ア", "output": "あ"},           # 1 char -> dropped
                        {"context": "", "input": "シリョウ", "output": "資料"},   # 2 chars -> kept!
                        {"context": "", "input": "カイギノ", "output": "会議の"}, # 3 chars -> kept!
                        {"context": "", "input": "カクニンシマシタ", "output": "確認しました"},
                    )
                ) + "\n",
                encoding="utf-8",
            )
            ts = root / "ts.tsv"
            ts.write_text("reading\texpected\tcategory\nべつのぶん\t別の文です\tcasual\n", encoding="utf-8")
            out_dir = root / "mix"
            stdout = io.StringIO()
            with redirect_stdout(stdout):
                rc = make_japanese_pairs.main(
                    ["--owner-jsonl", str(owner_jsonl), "--testset", str(ts), "--out-dir", str(out_dir)]
                )
            self.assertEqual(rc, 0)
            self.assertIn("Source [owner_jsonl]", stdout.getvalue())
            rows = [
                json.loads(l)
                for p in (out_dir / "train.jsonl", out_dir / "check.jsonl")
                for l in p.read_text(encoding="utf-8").splitlines()
                if l.strip()
            ]
            outputs = {r["output"] for r in rows}
            self.assertEqual(outputs, {"資料", "会議の", "確認しました"})

    def test_nb6_existing_output_folder_permissions_not_changed(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            existing_out = root / "existing_755"
            existing_out.mkdir(mode=0o755)
            os.chmod(existing_out, 0o755)

            log_dir = root / "logs"
            log_dir.mkdir()
            (log_dir / "typing-2026-12.jsonl").write_text(
                json.dumps({"id": 1, "context": "", "reading": "てすとです", "output": "テストです"}, ensure_ascii=False) + "\n",
                encoding="utf-8",
            )
            ts = root / "ts.tsv"
            ts.write_text("reading\texpected\tcategory\nべつ\t別の文です\tcasual\n", encoding="utf-8")

            rc = log_to_pairs.main(
                ["--log-dir", str(log_dir), "--out", str(existing_out), "--testset", str(ts)]
            )
            self.assertEqual(rc, 0)
            # Pre-existing folder keeps 0755; files inside are still 0600.
            self.assertEqual(stat.S_IMODE(existing_out.stat().st_mode), 0o755)
            self.assertEqual(stat.S_IMODE((existing_out / "train.jsonl").stat().st_mode), 0o600)

    @unittest.skipUnless(_sudachi_available(), "SudachiPy not installed")
    def test_nb8_encoding_error_count_repeated_at_end(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            corpus = root / "corpus"
            corpus.mkdir()
            (corpus / "bad.txt").write_bytes("シフトジス文書です。\n".encode("cp932"))
            (corpus / "good.txt").write_text("これは正常な日本語の文です。\n", encoding="utf-8")
            ts = root / "ts.tsv"
            ts.write_text("reading\texpected\tcategory\nべつ\t全く別の文です\tcasual\n", encoding="utf-8")
            stdout, stderr = io.StringIO(), io.StringIO()
            with redirect_stdout(stdout), redirect_stderr(stderr):
                rc = make_japanese_pairs.main(
                    ["--corpus-dir", str(corpus), "--testset", str(ts), "--out-dir", str(root / "out")]
                )
            self.assertEqual(rc, 0)
            # End-of-run summary repeats skipped non-UTF-8 file count.
            self.assertIn("skipped 1 non-UTF-8 file", stdout.getvalue())

    def test_nb9_timeout_recorded_as_miss_instead_of_aborting(self) -> None:
        port = pick_free_loopback_port()

        class SlowHandler(BaseHTTPRequestHandler):
            def log_message(self, fmt: str, *a: object) -> None:
                pass

            def do_GET(self) -> None:
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.end_headers()
                if self.path == "/props":
                    self.wfile.write(b'{"model_path":"slow-test.gguf"}')
                else:
                    self.wfile.write(b'{"status":"ok"}')

            def do_POST(self) -> None:
                n = int(self.headers.get("Content-Length", "0"))
                body = json.loads(self.rfile.read(n).decode("utf-8"))
                if "オソイ" in body["prompt"]:
                    time.sleep(1.5)
                resp = json.dumps({"content": "正解"}, ensure_ascii=False).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(resp)))
                self.end_headers()
                self.wfile.write(resp)

        httpd = ThreadingHTTPServer(("127.0.0.1", port), SlowHandler)
        th = threading.Thread(target=httpd.serve_forever, daemon=True)
        th.start()
        try:
            with tempfile.TemporaryDirectory() as td:
                root = Path(td)
                ts = root / "ts.tsv"
                ts.write_text(
                    "reading\texpected\tcategory\n"
                    "おそい\t遅い\tcasual\n"
                    "せいかい\t正解\tcasual\n",
                    encoding="utf-8",
                )
                out_json = root / "res.json"
                rc = score_japanese.main(
                    [
                        "--testset", str(ts),
                        "--server-url", f"http://127.0.0.1:{port}",
                        "--request-timeout", "0.3",
                        "--out-json", str(out_json),
                    ]
                )
                self.assertEqual(rc, 0)
                data = json.loads(out_json.read_text(encoding="utf-8"))
                self.assertEqual(data["datasets"][0]["total"], 2)
                self.assertEqual(data["datasets"][0]["correct"], 1)
                self.assertEqual(data["datasets"][0]["errors"], 1)
        finally:
            httpd.shutdown()
            httpd.server_close()
            th.join(timeout=2)


if __name__ == "__main__":
    unittest.main()
