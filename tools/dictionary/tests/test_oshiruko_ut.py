#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Offline unit tests for Oshiruko optional UT input pinning and profiling."""
from __future__ import annotations

import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
REPO = ROOT.parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(REPO / "src" / "data" / "dictionary_oss"))

from apply_evaluation_overlay import apply_overlay  # noqa: E402
from oshiruko_ut_inputs import (  # noqa: E402
    OSHIRUKO_ENABLED_FLAGS,
    patch_staged,
    read_lock,
    select_make_flags,
    verify_children,
)
from profile_oshiruko_ut import (  # noqa: E402
    Entry,
    OSHIRUKO_BASE_COST,
    OSHIRUKO_EXISTING_READING_FLOOR,
    cost_for,
    profile_dictionary,
)


SAMPLE_MAKE_SH = """#!/bin/sh
#alt_cannadic="true"
#edict2="true"
jawiki="true"
#neologd="true"
personal_names="true"
place_names="true"
#skk_jisyo="true"
sudachidict="true"
#generate_latest="true"

rm -rf mozcdic-ut*
if [ "$jawiki" = "true" ] && [ "$generate_latest" != "true" ]; then
    git clone --depth 1 https://github.com/utuhiro78/mozcdic-ut-jawiki.git
fi
if [ "$neologd" = "true" ] && [ "$generate_latest" != "true" ]; then
    git clone --depth 1 https://github.com/utuhiro78/mozcdic-ut-neologd.git
fi
python merge_dictionaries.py mozcdic-ut.txt
"""

SAMPLE_MERGE_PY = """import os
from pathlib import Path
import bz2
# MOZKEY_DICTIONARY_OSS_DIR
def generate_jawiki_hit_dict():
    # jawiki-latest-pages-articles-multistream-index.txt.bz2
    jawiki_index_file = 'latest.bz2'
    jawiki_index = []
    return jawiki_index
"""


class OshirukoInputsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.lock = read_lock(ROOT / "locks" / "oshiruko_ut_sources.json")

    def test_lock_pins_exact_revisions_and_hashes(self) -> None:
        self.assertEqual(
            self.lock["merge_ut"]["revision"],
            "640844881690e877d0e54dff024edb8ec7b77290",
        )
        by_name = {c["name"]: c for c in self.lock["merge_ut"]["children"]}
        self.assertEqual(set(by_name), {"mozcdic-ut-jawiki", "mozcdic-ut-neologd"})
        self.assertEqual(
            by_name["mozcdic-ut-jawiki"]["revision"],
            "cd3c637e2e41042da3d66e6268891d619eb8951f",
        )
        self.assertEqual(
            by_name["mozcdic-ut-neologd"]["revision"],
            "d8307abf02b830b185c9320822cffa0d0787c54e",
        )
        for child in by_name.values():
            self.assertEqual(len(child["sha256"]), 64)
            self.assertGreater(child["bytes"], 0)

    def test_select_make_flags_enables_only_jawiki_and_neologd(self) -> None:
        patched = select_make_flags(SAMPLE_MAKE_SH, enabled=OSHIRUKO_ENABLED_FLAGS)
        self.assertTrue(patched.startswith("#!/bin/sh\nset -eo pipefail\n"))
        self.assertIn('\njawiki="true"\n', patched)
        self.assertIn('\nneologd="true"\n', patched)
        for disabled in (
            "alt_cannadic",
            "edict2",
            "personal_names",
            "place_names",
            "skk_jisyo",
            "sudachidict",
            "generate_latest",
        ):
            self.assertIn(f'\n#{disabled}="true"\n', patched)
        self.assertIn("\npython3 merge_dictionaries.py", patched)
        self.assertNotIn("\npython merge_dictionaries.py", patched)

    def test_select_make_flags_fails_when_flag_missing(self) -> None:
        broken = SAMPLE_MAKE_SH.replace('#neologd="true"\n', "")
        with self.assertRaisesRegex(RuntimeError, "neologd found 0 times"):
            select_make_flags(broken)

    def test_patch_staged_pins_child_clones_and_wiki(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            make_path = Path(td) / "make.sh"
            py_path = Path(td) / "merge_dictionaries.py"
            make_path.write_text(SAMPLE_MAKE_SH, encoding="utf-8")
            py_path.write_text(SAMPLE_MERGE_PY, encoding="utf-8")

            patch_staged(make_path, py_path, self.lock)
            make_out = make_path.read_text(encoding="utf-8")
            py_out = py_path.read_text(encoding="utf-8")

            self.assertNotIn("git clone --depth 1", make_out)
            for child in self.lock["merge_ut"]["children"]:
                self.assertIn(f"fetch --depth 1 origin {child['revision']}", make_out)
            self.assertIn("MOZKEY_JAWIKI_INDEX_BZ2", py_out)
            self.assertNotIn("jawiki-latest", py_out)

    def test_verify_children_checks_commit_and_archive_hash(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            merge_dir = Path(td)
            child_dir = merge_dir / "mozcdic-ut-jawiki"
            child_dir.mkdir()
            payload = b"fake-bz2-payload"
            archive = child_dir / "mozcdic-ut-jawiki.txt.bz2"
            archive.write_bytes(payload)

            subprocess.run(["git", "-C", str(child_dir), "init", "-q"], check=True)
            subprocess.run(["git", "-C", str(child_dir), "config", "user.email", "test@example.invalid"], check=True)
            subprocess.run(["git", "-C", str(child_dir), "config", "user.name", "Test"], check=True)
            subprocess.run(["git", "-C", str(child_dir), "add", "."], check=True)
            subprocess.run(["git", "-C", str(child_dir), "commit", "-q", "-m", "init"], check=True)
            rev = subprocess.check_output(
                ["git", "-C", str(child_dir), "rev-parse", "HEAD"], text=True
            ).strip()

            fake_lock = {
                "merge_ut": {
                    "children": [
                        {
                            "name": "mozcdic-ut-jawiki",
                            "repository": "utuhiro78/mozcdic-ut-jawiki",
                            "revision": rev,
                            "archive": "mozcdic-ut-jawiki.txt.bz2",
                            "sha256": hashlib.sha256(payload).hexdigest().upper(),
                            "bytes": len(payload),
                        }
                    ]
                }
            }
            verify_children(merge_dir, fake_lock)

            # Corrupt archive must fail closed.
            archive.write_bytes(b"corrupted")
            with self.assertRaisesRegex(RuntimeError, "Archive hash/size mismatch"):
                verify_children(merge_dir, fake_lock)

            # Wrong revision must fail closed.
            archive.write_bytes(payload)
            fake_lock["merge_ut"]["children"][0]["revision"] = "0" * 40
            with self.assertRaisesRegex(RuntimeError, "Revision mismatch"):
                verify_children(merge_dir, fake_lock)

    def test_read_lock_rejects_bad_archive_hash(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            bad = json.loads((ROOT / "locks" / "oshiruko_ut_sources.json").read_text(encoding="utf-8"))
            bad["merge_ut"]["children"][0]["sha256"] = "not-a-hash"
            bad_path = Path(td) / "bad.json"
            bad_path.write_text(json.dumps(bad), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "SHA-256"):
                read_lock(bad_path)


class OshirukoProfilerTests(unittest.TestCase):
    def test_drops_duplicates_kana_existing_and_leading_digit_existing(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            existing = root / "base.txt"
            existing.write_text(
                "\n".join(
                    [
                        "よねずけんし\t1921\t1921\t4175\t米津玄師",
                        "しゅうせいこう\t1851\t1851\t8657\t修正稿",
                        "みもふたもない\t1851\t1851\t14949\t身も蓋もない",
                        "ひとり\t1851\t1851\t3453\t一人",
                    ]
                )
                + "\n",
                encoding="utf-8",
            )
            raw = root / "raw.txt"
            raw.write_text(
                "\n".join(
                    [
                        "よねずけんし\t1851\t1851\t8400\t米津玄師",      # exact dup
                        "よねずけんし\t1851\t1851\t8400\tヨネズケンシ",  # kana-only on existing reading
                        "まったなし\t1851\t1851\t8400\tまったなし",      # same hiragana key==value
                        "ひとり\t1851\t1851\t9935\t1人",                # leading digit on existing reading
                        "しゅうせいこう\t1851\t1851\t8400\t蕭正浩",      # existing reading -> kept but demoted
                        "みもふたもない\t1851\t1851\t14922\t身もふたもない",  # existing reading -> weaker than 14949
                        "しんごとうろく\t1851\t1851\t7800\t新語登録",    # brand-new reading -> kept at weaker base cost
                        "しんごとうろく\t1851\t1851\t8000\t新語登録",    # duplicate in input
                    ]
                )
                + "\n",
                encoding="utf-8",
            )
            out = root / "out.txt"
            stats = profile_dictionary(raw, out, [existing])

            self.assertEqual(stats["kept"], 3)
            self.assertEqual(stats["dropped_duplicate_existing"], 1)
            self.assertEqual(stats["dropped_kana_only_existing_reading"], 1)
            self.assertEqual(stats["dropped_same_hiragana_key_value"], 1)
            self.assertEqual(stats["dropped_leading_digit_existing_reading"], 1)
            self.assertEqual(stats["dropped_duplicate_new"], 1)

            rows = [line.split("\t") for line in out.read_text(encoding="utf-8").splitlines()]
            by_pair = {(r[0], r[4]): int(r[3]) for r in rows}
            self.assertEqual(
                set(by_pair),
                {
                    ("しゅうせいこう", "蕭正浩"),
                    ("みもふたもない", "身もふたもない"),
                    ("しんごとうろく", "新語登録"),
                },
            )
            self.assertGreaterEqual(by_pair[("しゅうせいこう", "蕭正浩")], OSHIRUKO_EXISTING_READING_FLOOR)
            self.assertGreater(by_pair[("みもふたもない", "身もふたもない")], 14949)
            self.assertGreaterEqual(by_pair[("しんごとうろく", "新語登録")], OSHIRUKO_BASE_COST)

    def test_fails_closed_when_existing_file_missing(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            raw = root / "raw.txt"
            raw.write_text("てすと\t1851\t1851\t8000\tテスト\n", encoding="utf-8")
            with self.assertRaises(FileNotFoundError):
                profile_dictionary(raw, root / "out.txt", [root / "missing.txt"])

    def test_cost_modifiers_for_short_and_new_entries(self) -> None:
        short = Entry("あめ", 1851, 1851, 8000, "飴")
        long_new = Entry("あたらしいごい", 1851, 1851, 7800, "新しい語彙")
        d_short = cost_for(short, None)
        d_long = cost_for(long_new, None)
        self.assertGreater(d_short.cost, d_long.cost)
        self.assertGreaterEqual(d_long.cost, OSHIRUKO_BASE_COST)


class EvaluationOverlayTests(unittest.TestCase):
    BASE_TSV = (
        "# status\tinput\toutput\tcommand\targument\tversion\n"
        "OK:\tにせんえんさつ\t二千円札\tConversion Expected 2\t二千円札\t3.33.6141\n"
        "FAILED:\tごひゃくえんさつ\t五百円紙幣\tConversion Expected 2\t五百円札\t3.33.6141\n"
    )
    GOOD_OVERLAY = (
        "# improvement only\n"
        "OK:\tごひゃくえんさつ\t五百円紙幣\tConversion Expected 2\t五百円札\n"
    )

    def test_without_extra_copies_base_verbatim(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            base = root / "evaluation.tsv"
            overlay = root / "overlay.tsv"
            out = root / "out.tsv"
            base.write_text(self.BASE_TSV, encoding="utf-8")
            overlay.write_text(self.GOOD_OVERLAY, encoding="utf-8")
            changed = apply_overlay(base, overlay, out, "3.33.6153", has_extra_files=False)
            self.assertEqual(changed, 0)
            self.assertEqual(out.read_bytes(), base.read_bytes())

    def test_with_extra_applies_improvement_and_stamps_version(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            base = root / "evaluation.tsv"
            overlay = root / "overlay.tsv"
            out = root / "out.tsv"
            base.write_text(self.BASE_TSV, encoding="utf-8")
            overlay.write_text(self.GOOD_OVERLAY, encoding="utf-8")
            changed = apply_overlay(base, overlay, out, "3.33.6153", has_extra_files=True)
            self.assertEqual(changed, 1)
            lines = out.read_text(encoding="utf-8").splitlines()
            self.assertEqual(
                lines[2],
                "OK:\tごひゃくえんさつ\t五百円紙幣\tConversion Expected 2\t五百円札\t3.33.6153",
            )

    def test_rejects_unmatched_non_improvement_and_empty_overlays(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            base = root / "evaluation.tsv"
            out = root / "out.tsv"
            base.write_text(self.BASE_TSV, encoding="utf-8")

            # Unmatched row must fail.
            missing = root / "missing.tsv"
            missing.write_text(
                "OK:\tそんざいしない\t存在しない\tConversion Expected 2\t存在しない\n",
                encoding="utf-8",
            )
            with self.assertRaisesRegex(ValueError, "did not match"):
                apply_overlay(base, missing, out, "3.33.6153", has_extra_files=True)

            # Targeting an already-OK row must fail.
            already_ok = root / "already_ok.tsv"
            already_ok.write_text(
                "OK:\tにせんえんさつ\t二千円札\tConversion Expected 2\t二千円札\n",
                encoding="utf-8",
            )
            with self.assertRaisesRegex(ValueError, "must target a FAILED: row"):
                apply_overlay(base, already_ok, out, "3.33.6153", has_extra_files=True)

            # Non-OK overlay row (e.g. regression) must fail.
            regression = root / "regression.tsv"
            regression.write_text(
                "FAILED:\tにせんえんさつ\t二千円札\tConversion Expected 2\t二千円札\n",
                encoding="utf-8",
            )
            with self.assertRaisesRegex(ValueError, "only FAILED: -> OK:"):
                apply_overlay(base, regression, out, "3.33.6153", has_extra_files=True)

            # Empty overlay must fail.
            empty = root / "empty.tsv"
            empty.write_text("# comment only\n", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "at least one row"):
                apply_overlay(base, empty, out, "3.33.6153", has_extra_files=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)
