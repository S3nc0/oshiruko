#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Regression tests for the third B4 review (2026-12-03-review-b4-3.md)."""

from __future__ import annotations

from contextlib import redirect_stderr, redirect_stdout
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import importlib.util
import io
import json
import os
from pathlib import Path
import random
import re
import shutil
import socket
import stat
import subprocess
import tempfile
import threading
import time
import unittest
from unittest import mock

from tools.ai import log_to_pairs, make_japanese_pairs, score_english, score_japanese, testset_guard

REPO_ROOT = Path(__file__).resolve().parents[3]
WIDTH_TSV = REPO_ROOT / "src/data/preedit/fullwidthascii-halfwidthascii.tsv"
VALIDATOR_CC = REPO_ROOT / "src/session/zenz_output_validator.cc"

# Symbols in the reading-side TSV (or near it) that the IME never repairs.
NOT_REPAIRED = [
    ("達成率は80％です", "達成率は80%です"),
    ("気温は−5度です", "気温は-5度です"),
    ("赤＋青の配色", "赤+青の配色"),
    ("入力／出力", "入力/出力"),
    ("甲＝乙とする", "甲=乙とする"),
    ("質問＆回答", "質問&回答"),
    ("番号＃三", "番号#三"),
    ("＄5の商品", "$5の商品"),
    ("￥500のお釣り", "\\500のお釣り"),
    ("注＊印の項目", "注*印の項目"),
    ("甲＜乙の場合", "甲<乙の場合"),
    ("甲＞乙の場合", "甲>乙の場合"),
    ("宛先＠会社", "宛先@会社"),
    ("山＾印", "山^印"),
    ("下線＿印", "下線_印"),
    ("記号｀印", "記号`印"),
    ("縦線｜印", "縦線|印"),
    ("引用”印", '引用"印'),
    ("引用’印", "引用'印"),
    ("全角　空白", "全角 空白"),
]


class _Server:
    """Loopback server answering /completion from a list, in order."""

    def __init__(
        self,
        answers: list[str],
        *,
        props: dict | None = None,
        die_after: int | None = None,
        hang_after: int | None = None,
        drop_after: int | None = None,
        status_after: tuple[int, int] | None = None,
        broken_json_after: int | None = None,
    ) -> None:
        self.calls = 0
        self.props_calls = 0
        outer = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, *a: object) -> None:
                pass

            def _send(self, obj: dict) -> None:
                body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def do_GET(self) -> None:
                if self.path == "/props":
                    outer.props_calls += 1
                    self._send(props or {})
                else:
                    self._send({"status": "ok"})

            def do_POST(self) -> None:
                self.rfile.read(int(self.headers.get("Content-Length", "0")))
                n = outer.calls
                outer.calls += 1
                if hang_after is not None and n >= hang_after:
                    time.sleep(0.4)
                    return
                if drop_after is not None and n >= drop_after:
                    self.connection.shutdown(socket.SHUT_RDWR)
                    return
                if broken_json_after is not None and n >= broken_json_after:
                    body = b'{"content": "truncated'
                    self.send_response(200)
                    self.send_header("Content-Length", str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)
                    return
                if status_after is not None and n >= status_after[0]:
                    code = status_after[1]
                    body = b'{"error": "forced"}'
                    self.send_response(code)
                    self.send_header("Content-Length", str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)
                    return
                if die_after is not None and n + 1 >= die_after:
                    # Stop listening, then answer this last request.
                    outer.httpd.socket.close()
                self._send({"content": answers[n % len(answers)]})

        self.httpd = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.httpd.daemon_threads = True
        self.httpd.handle_error = lambda *a: None  # type: ignore[method-assign]
        self.url = f"http://127.0.0.1:{self.httpd.server_address[1]}"
        self._thread = threading.Thread(target=self._serve, daemon=True)

    def _serve(self) -> None:
        try:
            self.httpd.serve_forever(poll_interval=0.05)
        except (OSError, ValueError):
            pass  # listening socket closed by die_after

    def __enter__(self) -> "_Server":
        self._thread.start()
        return self

    def __exit__(self, *a: object) -> None:
        self.httpd.shutdown()
        self.httpd.server_close()
        self._thread.join(timeout=2)


def _score(
    rows: list[tuple[str, str, str]], *extra: str, **server_kw: object
) -> tuple[int, dict | None, str]:
    """Score (reading, expected, model answer) rows; return rc, dataset JSON, output."""
    with tempfile.TemporaryDirectory() as td:
        ts = Path(td) / "ts.tsv"
        ts.write_text(
            "reading\texpected\tcategory\n"
            + "".join(f"{r}\t{e}\tformal\n" for r, e, _ in rows),
            encoding="utf-8",
        )
        out_json = Path(td) / "out.json"
        buf = io.StringIO()
        with _Server([a for _, _, a in rows], **server_kw) as srv:  # type: ignore[arg-type]
            with redirect_stdout(buf), redirect_stderr(buf):
                rc = score_japanese.main(
                    ["--testset", str(ts), "--server-url", srv.url,
                     "--model-label", "fake", "--out-json", str(out_json), *extra]
                )
        data = json.loads(out_json.read_text("utf-8")) if out_json.exists() else None
        return rc, data, buf.getvalue()


def _correct(reading: str, expected: str, answer: str) -> bool:
    _, data, _ = _score([(reading, expected, answer)])
    assert data is not None
    return data["datasets"][0]["correct"] == 1


def _cpp_function_body(name: str) -> str:
    src = VALIDATOR_CC.read_text(encoding="utf-8")
    start = src.index(name)
    return src[start : src.index("\n}\n", start)]


def _cpp_style_groups() -> list[tuple[str, bool]]:
    body = _cpp_function_body("std::string ZenzOutputValidator::RestoreUserVisibleSymbolStyle(")
    groups = re.findall(
        r"restored, \{([^}]*(?:U'\}'[^}]*)?)\},\s*/\*avoid_ascii_token_fallback_when_widening=\*/(true|false)",
        body,
    )
    parsed = [("".join(re.findall(r"U'(.)'", g)), flag == "true") for g, flag in groups]
    # Every call in the C++ must have been parsed.
    assert len(parsed) == body.count("RestoreSymbolGroupStyleFromKeyOrMozc("), parsed
    return parsed


class SymbolForgivenessTest(unittest.TestCase):
    """BLOCKING 1: forgive only what RepairUserControlledSymbols repairs."""

    def test_forgiven_symbols_are_exactly_the_cpp_groups(self) -> None:
        groups = _cpp_style_groups()
        self.assertEqual(len(groups), 13)
        cpp_pairs = {
            frozenset((a, b)) for g, _ in groups for a in g for b in g if a != b
        }
        tsv_pairs = {
            frozenset(line.rstrip("\r\n").split("\t"))
            for line in WIDTH_TSV.read_text(encoding="utf-8").split("\n")
            if line.strip("\r\n") and not line.rstrip("\r\n").split("\t")[1].isalnum()
        }
        rows, pairs = [], []
        for pair in sorted(cpp_pairs | tsv_pairs, key=sorted):
            a, b = sorted(pair)
            for want, got in ((a, b), (b, a)):
                rows.append((f"あか{want}あお", f"赤{want}青", f"赤{got}青"))
                pairs.append(pair)
        forgiven = {
            pair for row, pair in zip(rows, pairs) if _correct(*row)
        }
        self.assertEqual(forgiven, cpp_pairs)

    def test_python_groups_equal_the_cpp_source(self) -> None:
        from tools.ai.zenz_symbol_repair import STYLE_GROUPS, TRAILING_GROUPS

        self.assertEqual(list(STYLE_GROUPS), _cpp_style_groups())
        body = _cpp_function_body("UserControlledTrailingSymbolGroups() {")
        rows = [re.findall(r"U'(.)'", ln) for ln in body.splitlines()]
        self.assertEqual(list(TRAILING_GROUPS), ["".join(r) for r in rows if r])

    def test_reviewer_20_rows_with_unrepaired_symbols_score_zero(self) -> None:
        self.assertEqual(len(NOT_REPAIRED), 20)
        # The reading only has to carry the symbol; the fake model ignores it.
        rc, data, _ = _score([(want, want, got) for want, got in NOT_REPAIRED])
        self.assertEqual(rc, 0)
        assert data is not None
        self.assertEqual(data["datasets"][0]["correct"], 0)

    def test_repairs_follow_the_cpp_steps_not_just_the_table(self) -> None:
        # Repaired.
        self.assertTrue(_correct("ほんとうに？", "本当に？", "本当に?"))
        self.assertTrue(_correct("かいぎ(あした)", "会議(明日)", "会議（明日）"))
        # A half-width reading in the test file still means the expected style.
        self.assertTrue(_correct("ほんとうに?", "本当に？", "本当に?"))
        # The IME leaves ":" beside an ASCII digit alone.
        self.assertFalse(_correct("じかん：10じ", "時間：10時", "時間:10時"))
        # The IME removes final punctuation the user did not type...
        self.assertTrue(_correct("きょうはあめ", "今日は雨", "今日は雨。"))
        # ...but never adds it, and never touches 、 or words.
        self.assertFalse(_correct("きょうはあめ。", "今日は雨。", "今日は雨"))
        self.assertFalse(_correct("きょうはあめ", "今日は雨", "今日は雨、"))
        self.assertFalse(_correct("ほんとうに？", "本当に？", "本等に?"))

    def test_report_counts_each_kind_of_repair(self) -> None:
        rc, data, out = _score(
            [
                ("ほんとうに？", "本当に？", "本当に?"),
                ("きょうはあめ", "今日は雨", "今日は雨。"),
                ("あしたははれ", "明日は晴れ", "明日は晴れ"),
            ]
        )
        self.assertEqual(rc, 0)
        assert data is not None
        ds = data["datasets"][0]
        self.assertEqual(ds["correct"], 3)
        self.assertEqual(ds["symbol_width_rescued"], 1)
        self.assertEqual(ds["trailing_symbol_rescued"], 1)
        self.assertIn("trailing_symbol_rescued=1", out)


@unittest.skipUnless(shutil.which("c++"), "no C++ compiler")
class RepairMatchesCompiledCppTest(unittest.TestCase):
    """Compile the real repair functions and compare them with the Python port."""

    def test_port_equals_compiled_cpp_on_random_text(self) -> None:
        from tools.ai.zenz_symbol_repair import repair_user_controlled_symbols

        src = VALIDATOR_CC.read_text(encoding="utf-8")
        helpers = src[
            src.index("bool DecodeOneUtf8(") : src.index("size_t LongestLeftContextSuffixPrefixChars(")
        ]
        public = src[
            src.index("std::string ZenzOutputValidator::RepairUserControlledSymbols(") :
            src.index("bool ZenzOutputValidator::ContainsSpecialToken(")
        ]
        program = (
            "#include <algorithm>\n#include <cstddef>\n#include <iostream>\n"
            "#include <string>\n#include <string_view>\n#include <vector>\n"
            "namespace absl { using std::string_view; }\n"
            "struct ZenzOutputValidator {\n"
            "  static std::string RepairUserControlledSymbols(absl::string_view, absl::string_view, absl::string_view);\n"
            "  static std::string RestoreUserVisibleSymbolStyle(absl::string_view, absl::string_view, absl::string_view);\n"
            "};\n" + helpers + public +
            "int main() { std::string k, m, z;\n"
            "  while (std::getline(std::cin, k) && std::getline(std::cin, m) && std::getline(std::cin, z))\n"
            "    std::cout << ZenzOutputValidator::RepairUserControlledSymbols(k, m, z) << '\\n'; }\n"
        )
        rng = random.Random(20261203)
        alphabet = "~～〜(（)）[［]］{｛}｝!！?？:：;；,，.．。、…‥%％+＋-−/￥\\ 　赤青あ5a"
        cases = [
            tuple(
                "".join(rng.choice(alphabet) for _ in range(rng.randrange(0, 9)))
                for _ in range(3)
            )
            for _ in range(20000)
        ]
        # Width-only variants hit the repair branches far more often.
        swap = {"!": "！", "?": "？", "(": "（", ")": "）", ":": "：", ".": "．", "~": "〜", ",": "，"}
        swap.update({v: k for k, v in swap.items()})
        for _ in range(20000):
            key = "".join(rng.choice("!！?？(（)）:：.．~〜,，赤5") for _ in range(rng.randrange(1, 9)))
            value = "".join(swap.get(c, c) if rng.random() < 0.5 else c for c in key)
            cases.append((key, rng.choice([key, value, "赤"]), value))

        with tempfile.TemporaryDirectory() as td:
            cc, exe = Path(td) / "repair.cc", Path(td) / "repair"
            cc.write_text(program, encoding="utf-8")
            subprocess.run(["c++", "-std=c++17", "-w", "-o", str(exe), str(cc)], check=True)
            proc = subprocess.run(
                [str(exe)],
                input="".join(f"{k}\n{m}\n{z}\n" for k, m, z in cases).encode("utf-8"),
                stdout=subprocess.PIPE,
                check=True,
            )
        expected = proc.stdout.decode("utf-8").split("\n")[:-1]
        self.assertEqual(len(expected), len(cases))
        self.assertGreater(sum(e != z for e, (_, _, z) in zip(expected, cases)), 5000)
        for case, want in zip(cases, expected):
            self.assertEqual(repair_user_controlled_symbols(*case), want, case)


class DeadServerTest(unittest.TestCase):
    """NB 1: a server that dies mid-run is a failed run, not a low score."""

    ROWS = [("あめ", "雨", "雨")] * 12

    def _assert_aborted(self, result: tuple[int, dict | None, str]) -> None:
        rc, data, out = result
        self.assertNotEqual(rc, 0)
        self.assertIsNone(data)
        self.assertNotIn("% exact", out)
        self.assertIn("ERROR", out)
        self.assertNotIn("雨", out)

    def test_connection_refused_after_some_rows(self) -> None:
        self._assert_aborted(_score(self.ROWS, die_after=4))

    def test_connection_dropped_without_answer(self) -> None:
        self._assert_aborted(_score(self.ROWS, drop_after=4))

    def test_server_that_stops_answering(self) -> None:
        self._assert_aborted(
            _score(self.ROWS, "--request-timeout", "0.1", hang_after=4)
        )

    def test_five_consecutive_5xx_aborts(self) -> None:
        rc, data, out = _score(self.ROWS, status_after=(2, 500))
        self.assertEqual(rc, 3)
        self._assert_aborted((rc, data, out))

    def test_six_consecutive_400_stays_alive(self) -> None:
        rows = [("あめ", "雨", "雨")] * 8
        rc, data, out = _score(rows, status_after=(2, 400))
        self.assertEqual(rc, 0, out)
        assert data is not None
        ds = data["datasets"][0]
        self.assertEqual(ds["correct"], 2)
        self.assertEqual(ds["errors"], 6)

    def test_broken_json_aborts_cleanly_without_traceback(self) -> None:
        rc, data, out = _score(self.ROWS, broken_json_after=2)
        self.assertEqual(rc, 3)
        self._assert_aborted((rc, data, out))
        self.assertNotIn("Traceback", out)
        self.assertIn("malformed JSON", out)

    def test_stale_reports_removed_when_server_dies(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            ts = root / "ts.tsv"
            ts.write_text(
                "reading\texpected\tcategory\n" + "あめ\t雨\tformal\n" * 12,
                encoding="utf-8",
            )
            out_md = root / "old.md"
            out_json = root / "old.json"
            out_md.write_text("stale score 99%", encoding="utf-8")
            out_json.write_text('{"stale": true}', encoding="utf-8")
            buf = io.StringIO()
            with _Server(["雨"], die_after=4) as srv:
                with redirect_stdout(buf), redirect_stderr(buf):
                    rc = score_japanese.main(
                        ["--testset", str(ts), "--server-url", srv.url,
                         "--model-label", "fake",
                         "--out", str(out_md), "--out-json", str(out_json)]
                    )
            self.assertEqual(rc, 3)
            self.assertFalse(out_md.exists())
            self.assertFalse(out_json.exists())

    def test_english_scorer_also_fails(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            (root / "freq.txt").write_text("much 100\n", encoding="utf-8")
            (root / "en.tsv").write_text(
                "typed\texpected\tkind\n" + "thank you very\tmuch\tnext-word\n" * 12,
                encoding="utf-8",
            )
            out_md = root / "en.md"
            out_json = root / "en.json"
            out_md.write_text("stale english report", encoding="utf-8")
            out_json.write_text('{"stale": true}', encoding="utf-8")
            buf = io.StringIO()
            with _Server([" much"], die_after=4) as srv:
                with redirect_stdout(buf), redirect_stderr(buf):
                    rc = score_english.main(
                        ["--testset", str(root / "en.tsv"), "--freq-dict", str(root / "freq.txt"),
                         "--server-url", srv.url, "--model-label", "fake",
                         "--out", str(out_md), "--out-json", str(out_json)]
                    )
            self.assertEqual(rc, 3)
            self.assertFalse(out_md.exists())
            self.assertFalse(out_json.exists())


class MockInPropsTest(unittest.TestCase):
    """NB 6: a mock marked only in /props is found even with --model-label."""

    def test_mock_marked_only_in_props(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            ts = root / "ts.tsv"
            ts.write_text("reading\texpected\tcategory\nあめ\t雨\tformal\n", encoding="utf-8")
            out_md = root / "mock.md"
            out_json = root / "mock.json"
            buf = io.StringIO()
            with _Server(["雨"], props={"mock": True}) as srv:
                with redirect_stdout(buf), redirect_stderr(buf):
                    rc = score_japanese.main(
                        ["--testset", str(ts), "--server-url", srv.url,
                         "--model-label", "fake",
                         "--out", str(out_md), "--out-json", str(out_json)]
                    )
            self.assertEqual(rc, 0)
            data = json.loads(out_json.read_text("utf-8"))
            self.assertTrue(data["is_mock"])
            self.assertNotRegex(buf.getvalue(), r"\d+(\.\d+)?%")
            md = out_md.read_text("utf-8")
            self.assertIn("- Symbol-width rescued rows: **n/a (mock)**", md)
            self.assertIn("- Trailing-symbol rescued rows: **n/a (mock)**", md)

    def test_props_fetched_once_without_model_label(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            ts = root / "ts.tsv"
            ts.write_text("reading\texpected\tcategory\nあめ\t雨\tformal\n", encoding="utf-8")
            (root / "freq.txt").write_text("much 100\n", encoding="utf-8")
            (root / "en.tsv").write_text(
                "typed\texpected\tkind\nthank you very\tmuch\tnext-word\n",
                encoding="utf-8",
            )
            buf = io.StringIO()
            with _Server(["雨"], props={"model_alias": "zenz-test.gguf"}) as srv:
                with redirect_stdout(buf), redirect_stderr(buf):
                    rc = score_japanese.main(["--testset", str(ts), "--server-url", srv.url])
                self.assertEqual(rc, 0)
                self.assertEqual(srv.props_calls, 1)
            with _Server([" much"], props={"model_alias": "smollm2-test.gguf"}) as srv:
                with redirect_stdout(buf), redirect_stderr(buf):
                    rc = score_english.main(
                        ["--testset", str(root / "en.tsv"), "--freq-dict", str(root / "freq.txt"),
                         "--server-url", srv.url]
                    )
                self.assertEqual(rc, 0)
                self.assertEqual(srv.props_calls, 1)


class LatexBreakTest(unittest.TestCase):
    """NB 2, 3 and 5: text lost or glued around LaTeX breaks."""

    def _sentences(self, body: str) -> list[str]:
        stripped = make_japanese_pairs.strip_latex(
            "\\begin{document}\n" + body + "\n\\end{document}\n"
        )
        return [s for p in testset_guard.split_paragraphs_and_sentences(stripped) for s in p]

    def test_newline_linebreak_and_par_separate_text(self) -> None:
        for cmd in ("\\newline", "\\linebreak", "\\linebreak[4]", "\\par"):
            with self.subTest(cmd=cmd):
                self.assertEqual(
                    self._sentences(f"四節の見出し{cmd}\n文章が始まるのです。"),
                    ["四節の見出し", "文章が始まるのです。"],
                )

    def test_linebreak_with_length_does_not_delete_following_text(self) -> None:
        self.assertEqual(
            self._sentences(
                "最初の見出し\\\\[4pt]\n一つ目の文です。\n\n二つ目の文です。\n\\[ x=1 \\]\n三つ目の文です。"
            ),
            ["最初の見出し", "一つ目の文です。", "二つ目の文です。", "三つ目の文です。"],
        )
        self.assertEqual(
            self._sentences("最初の見出し\\\\(注)一つ目の文です。\n\n二つ目の文\\(x\\)です。\n\n三つ目の文です。")[:2],
            ["最初の見出し", "(注)一つ目の文です。"],
        )

    def test_display_math_directly_after_linebreak_is_still_removed(self) -> None:
        self.assertEqual(
            self._sentences("一つ目の文です。\\\\\\[ x=1 \\]\n\n二つ目の文です。")[-1],
            "二つ目の文です。",
        )
        self.assertNotIn("x=1", "".join(self._sentences("文です。\\\\\\[ x=1 \\]\n\n次です。")))

    def test_itemsep_is_not_an_item(self) -> None:
        self.assertEqual(
            self._sentences(
                "\\begin{itemize}\n\\itemsep0pt\n\\item 入力の正規化\n\\itemsep 2pt\n\\item 候補の並べ替え\n\\end{itemize}"
            ),
            ["入力の正規化", "候補の並べ替え"],
        )

    def test_nested_item_label_does_not_leave_bracket_debris(self) -> None:
        self.assertEqual(
            self._sentences(
                "\\begin{itemize}\n"
                "\\item[{[一]}] 最初の項目です。\n"
                "\\item[{見出し]補足}] 二つ目の項目です。\n"
                "\\end{itemize}"
            ),
            ["最初の項目です。", "二つ目の項目です。"],
        )


class PairFollowUpTest(unittest.TestCase):
    """Tests for lazy line-number lookup and private parent directory modes."""

    @unittest.skipUnless(
        importlib.util.find_spec("sudachipy") is not None,
        "SudachiPy not installed",
    )
    def test_extract_defers_line_lookup_and_resolves_on_overlap(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            corpus = root / "corpus"
            corpus.mkdir()
            tex = corpus / "big.tex"
            # Sentences with inline commands near the start used to trigger
            # quadratic full-file rescans during extraction.
            body = "\n".join(
                f"\\textbf{{項目{i}}}の変換品質を確認する長い文章です。"
                for i in range(40)
            )
            tex.write_text(
                "\\begin{document}\n" + body + "\nテスト重複確認用の固有な文章です。\n\\end{document}\n",
                encoding="utf-8",
            )
            ts_clean = root / "clean.tsv"
            ts_clean.write_text(
                "reading\texpected\tcategory\nべつのぶんしょう\tまったく別の文章です。\tcasual\n",
                encoding="utf-8",
            )
            ts_hit = root / "hit.tsv"
            ts_hit.write_text(
                "reading\texpected\tcategory\nてすとちょうふくかくにんようのこゆうなぶんしょうです。\tテスト重複確認用の固有な文章です。\tcasual\n",
                encoding="utf-8",
            )

            buf = io.StringIO()
            with mock.patch.object(
                make_japanese_pairs,
                "_find_line_number",
                wraps=make_japanese_pairs._find_line_number,
            ) as spy:
                with redirect_stdout(buf), redirect_stderr(buf):
                    rc = make_japanese_pairs.main(
                        [
                            "--corpus-dir", str(corpus),
                            "--testset", str(ts_clean),
                            "--out-dir", str(root / "out_clean"),
                        ]
                    )
                self.assertEqual(rc, 0, buf.getvalue())
                self.assertEqual(spy.call_count, 0)

            err_buf = io.StringIO()
            with redirect_stdout(err_buf), redirect_stderr(err_buf):
                rc_hit = make_japanese_pairs.main(
                    [
                        "--corpus-dir", str(corpus),
                        "--testset", str(ts_hit),
                        "--out-dir", str(root / "out_hit"),
                    ]
                )
            self.assertEqual(rc_hit, 2)
            # Line 42: line 1 is \begin{document}, lines 2..41 are the 40 items, line 42 is the hit.
            self.assertIn(f"{tex}:42", err_buf.getvalue())

    def test_newly_created_parent_dirs_are_0700_while_existing_ancestor_unchanged(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            existing = root / "existing_755"
            existing.mkdir(mode=0o755)
            os.chmod(existing, 0o755)

            make_out = existing / "new_parent_a" / "new_child_a"
            make_japanese_pairs._ensure_out_dir(make_out)
            self.assertEqual(stat.S_IMODE(existing.stat().st_mode), 0o755)
            self.assertEqual(stat.S_IMODE((existing / "new_parent_a").stat().st_mode), 0o700)
            self.assertEqual(stat.S_IMODE(make_out.stat().st_mode), 0o700)

            log_out = existing / "new_parent_b" / "new_child_b"
            log_to_pairs._ensure_out_dir(log_out)
            self.assertEqual(stat.S_IMODE(existing.stat().st_mode), 0o755)
            self.assertEqual(stat.S_IMODE((existing / "new_parent_b").stat().st_mode), 0o700)
            self.assertEqual(stat.S_IMODE(log_out.stat().st_mode), 0o700)


if __name__ == "__main__":
    unittest.main()
