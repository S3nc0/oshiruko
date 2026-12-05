#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Tests for the papers notebook module, the notebook and the Mac-side check
(standard library only; no torch, transformers or network)."""

from __future__ import annotations

import ast
from array import array
import gzip
import hashlib
import io
import json
from pathlib import Path
import re
import sys
import tempfile
import unittest
from unittest import mock

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO))

from tools.english import check_papers_model as check  # noqa: E402
from tools.english.colab import english_papers as ep  # noqa: E402

NOTEBOOK = REPO / "tools/english/colab/finetune_english.ipynb"
PREPARE = REPO / "tools/english/prepare_next_word_model.sh"


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


class PinsTest(unittest.TestCase):
    def test_base_model_matches_the_build_script(self):
        script = PREPARE.read_text()
        self.assertIn(f"REVISION={ep.BASE_REVISION}", script)
        self.assertIn(f"REPO={ep.BASE_REPO}", script)
        pinned = dict(re.findall(r'^  "(\S+) ([0-9a-f]{64})"$', script, re.MULTILINE))
        self.assertEqual(pinned, ep.BASE_FILES)

    def test_conversion_matches_the_build_script(self):
        script = PREPARE.read_text()
        self.assertIn(f"LLAMA_CPP_COMMIT={check.LLAMA_CPP_COMMIT}", script)
        self.assertIn(f"SHA256={check.TODAY_SHA256}", script)
        self.assertIn(f"QUANT={check.QUANT}", script)
        self.assertIn("--outtype f16", script)

    def test_only_train_files_can_be_downloaded(self):
        self.assertEqual(len(ep.PES2O_TRAIN_FILES), 20)
        for path in ep.PES2O_VALIDATION_FILES:
            with self.assertRaises(ValueError):
                ep.dataset_url(path)
        for path in ("../x", "data/v1/train-00000-of-00020.json.gz", ""):
            with self.assertRaises(ValueError):
                ep.dataset_url(path)
        url = ep.dataset_url(ep.DEFAULT_FULLTEXT_FILES[0])
        self.assertIn(f"/resolve/{ep.PES2O_REVISION}/data/v2/train-", url)
        self.assertTrue(set(ep.DEFAULT_FULLTEXT_FILES + ep.DEFAULT_ABSTRACT_FILES) <= set(ep.PES2O_TRAIN_FILES))
        with self.assertRaises(ValueError):
            ep.base_url("pytorch_model.bin")

    def test_only_pinned_general_files_can_be_downloaded(self):
        self.assertRegex(ep.FINEWEB_REVISION, r"^[0-9a-f]{40}$")
        self.assertIn("ODC-BY", ep.FINEWEB_LICENSE)
        self.assertTrue(set(ep.DEFAULT_GENERAL_FILES) <= set(ep.FINEWEB_FILES))
        for path, (size, digest) in ep.FINEWEB_FILES.items():
            self.assertTrue(path.startswith("sample/10BT/") and path.endswith(".parquet"))
            self.assertRegex(digest, r"^[0-9a-f]{64}$")
            self.assertGreater(size, 1e9)
        url = ep.general_url(ep.DEFAULT_GENERAL_FILES[0])
        self.assertEqual(url, f"https://huggingface.co/datasets/HuggingFaceFW/fineweb-edu/resolve/"
                              f"{ep.FINEWEB_REVISION}/sample/10BT/000_00000.parquet")
        for path in ("sample/10BT/001_00000.parquet", "data/CC-MAIN-2024-10/000_00000.parquet", "../x", ""):
            with self.assertRaises(ValueError):
                ep.general_url(path)

    def test_export_keeps_the_model_card_for_the_converter(self):
        # Without README.md the converter writes other metadata than the
        # shipped model has (checked: the hash differs).
        self.assertIn("README.md", ep.UNCHANGED_BASE_FILES)
        self.assertIn("README.md", ep.EXPORT_FILES)

    def test_only_allowed_package(self):
        self.assertEqual(ep.PINNED_PACKAGES, ("transformers==5.25.1",))


class FakeResponse(io.BytesIO):
    def __init__(self, data: bytes, status: int = 200):
        super().__init__(data)
        self.status = status

    def __enter__(self):
        return self

    def __exit__(self, *args):
        self.close()


class DownloadTest(unittest.TestCase):
    DATA = b"peS2o test bytes " * 1000

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dest = Path(self.tmp.name) / "file.gz"
        self.requests = []

    def tearDown(self):
        self.tmp.cleanup()

    def opener(self, honour_range=True):
        def open_(request, timeout):
            self.requests.append(dict(request.header_items()))
            rng = request.get_header("Range")
            if rng and honour_range:
                start = int(rng.split("=")[1].rstrip("-"))
                return FakeResponse(self.DATA[start:], 206)
            return FakeResponse(self.DATA, 200)
        return open_

    def test_downloads_and_checks(self):
        ep.download_file("https://example.invalid/f", self.dest, sha(self.DATA), len(self.DATA), opener=self.opener(), log=lambda _: None)
        self.assertEqual(self.dest.read_bytes(), self.DATA)
        self.assertNotIn("Authorization", self.requests[0])

    def test_wrong_hash_keeps_nothing(self):
        with self.assertRaises(ep.HashMismatchError):
            ep.download_file("https://example.invalid/f", self.dest, "0" * 64, len(self.DATA), opener=self.opener(), log=lambda _: None)
        self.assertFalse(self.dest.exists())
        self.assertFalse(self.dest.with_name("file.gz.part").exists())

    def test_resumes_a_part_file(self):
        self.dest.with_name("file.gz.part").write_bytes(self.DATA[:5000])
        ep.download_file("https://example.invalid/f", self.dest, sha(self.DATA), len(self.DATA), opener=self.opener(), log=lambda _: None)
        self.assertEqual(self.requests[0]["Range"], "bytes=5000-")
        self.assertEqual(self.dest.read_bytes(), self.DATA)

    def test_server_ignoring_the_range_starts_again(self):
        self.dest.with_name("file.gz.part").write_bytes(self.DATA[:5000])
        ep.download_file("https://example.invalid/f", self.dest, sha(self.DATA), len(self.DATA),
                         opener=self.opener(honour_range=False), log=lambda _: None)
        self.assertEqual(self.dest.read_bytes(), self.DATA)

    def test_file_in_place_is_checked_again(self):
        self.dest.write_bytes(b"damaged")
        ep.download_file("https://example.invalid/f", self.dest, sha(self.DATA), len(self.DATA), opener=self.opener(), log=lambda _: None)
        self.assertEqual(self.dest.read_bytes(), self.DATA)


PROSE = ("The results of this study show that the proposed method improves the accuracy of the model "
         "in most of the cases that were tested, and it is also faster than the methods used before.")


def fulltext(*sections: str) -> str:
    return "\n\n".join(sections)


class CleaningTest(unittest.TestCase):
    def test_reference_and_back_matter_sections_are_dropped(self):
        text = fulltext(
            "A title of a paper",
            "Introduction\n" + "\n".join([PROSE] * 10),
            "References\n[1] Smith J, Doe A. A paper. J Test. 2019;1:1-2.\nThis line is in the reference section too.",
            "Acknowledgments\nWe thank the funding agency for its kind support of this work over the years.",
        )
        result = ep.clean_document(text, "s2orc/train")
        self.assertIsNotNone(result.text)
        self.assertNotIn("Smith", result.text)
        self.assertNotIn("funding", result.text)
        self.assertNotIn("Introduction", result.text)
        self.assertEqual(result.dropped["section"], 2)

    def test_latex_numbers_references_and_names(self):
        cases = {
            r"We define the loss as \frac{1}{n} \sum_i of all of the terms in the batch here.": "latex",
            "The value is $x^2 + y$ for every sample that we have seen in the data set.": "latex",
            "0.12 0.34 0.56 0.78 1.23 4.56 7.89 1.11 2.22 3.33 table": "numbers",
            "[12] Smith A, Jones B. Learning things. Nature 2020; 5: 1-10.": "reference",
            "Author contributions: A.B. C.D. E.F. G.H. wrote the paper and I.J. checked it.": "names",
            "Too short to keep.": "short",
        }
        for paragraph, reason in cases.items():
            self.assertEqual(ep.paragraph_problem(ep.clean_paragraph(paragraph)), reason, paragraph)
        self.assertIsNone(ep.paragraph_problem(PROSE))

    def test_inline_cleanup(self):
        cleaned = ep.clean_paragraph("It grows fast [3, 4]. 1,2 Then it stops (5) and\tends <|endoftext|> here .")
        self.assertEqual(cleaned, "It grows fast. Then it stops and ends < endoftext|> here.")

    def test_short_and_non_english_documents(self):
        self.assertEqual(ep.clean_document(PROSE, "s2orc/train").reason, "short")
        german = " ".join(["Die Ergebnisse dieser Studie zeigen eine deutliche Verbesserung bei allen Proben."] * 40)
        self.assertEqual(ep.clean_document(german, "s2orc/train").reason, "language")
        abstract = fulltext("Title of the abstract", " ".join([PROSE] * 3))
        self.assertIsNotNone(ep.clean_document(abstract, "s2ag/train").text)

    def test_heldout_matches_id_or_paragraph(self):
        heldout = ep.Heldout(frozenset({"42"}), frozenset({ep.paragraph_hash(PROSE)}))
        self.assertTrue(heldout.matches("42", []))
        self.assertTrue(heldout.matches("7", ["other", "  " + PROSE.upper() + " "]))
        self.assertFalse(heldout.matches("7", ["other text"]))


class HeldoutFileTest(unittest.TestCase):
    def test_heldout_file(self):
        heldout = ep.load_heldout()
        self.assertGreaterEqual(len(heldout.ids), 300)
        self.assertEqual(len(heldout.ids), len(heldout.hashes))
        self.assertTrue(all(re.fullmatch(r"[0-9a-f]{16}", h) for h in heldout.hashes))
        self.assertTrue(all(i.isdigit() for i in heldout.ids))

    def test_everyday_dev(self):
        lines = ep.load_everyday_dev()
        self.assertGreaterEqual(len(lines), 100)
        self.assertEqual(len(lines), len(set(lines)))


def doc(i: int, source: str = "s2orc/train", text: str | None = None) -> dict:
    body = text or fulltext(f"Title {i}", "Methods\n" + "\n".join([f"Paper {i} says: {PROSE}"] * 10))
    return {"id": str(i), "source": source, "text": body}


def fake_encode(texts):
    return [[1 + (ord(c) % 200) for c in t[:50]] for t in texts]


class PrepareTest(unittest.TestCase):
    def run_prep(self, docs, target=600, val=120, heldout=ep.Heldout(frozenset(), frozenset()), share=0.3):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        manifest = ep.prepare_tokens({"a": ep.Stream(iter(docs), 1.0)}, fake_encode, Path(tmp.name),
                                     target_tokens=target, val_tokens=val, heldout=heldout, seed=1,
                                     val_share=share, batch_docs=4, log=lambda _: None)
        train = array("H")
        train.frombytes((Path(tmp.name) / "train.bin").read_bytes())
        val_tokens = array("H")
        val_tokens.frombytes((Path(tmp.name) / "val.bin").read_bytes())
        return manifest, list(train), list(val_tokens)

    def test_split_by_document_and_target(self):
        docs = [doc(i) for i in range(100)]
        manifest, train, val = self.run_prep(docs)
        stats = manifest["stats"]
        self.assertGreaterEqual(stats["train_tokens"], 600)
        self.assertLess(stats["train_tokens"], 600 + 51)
        self.assertEqual(len(train), stats["train_tokens"])
        self.assertEqual(train[0], ep.EOS_ID)
        self.assertEqual(train.count(ep.EOS_ID), stats["docs_train"])
        self.assertEqual(val.count(ep.EOS_ID), stats["docs_val"])
        # Every document went wholly to one side, decided by its id.
        val_ids = {d["id"] for d in docs if ep.is_val_doc(d["id"], 1, 0.3)}
        self.assertTrue(val_ids)
        self.assertEqual(manifest["train_bin_sha256"], sha(array("H", train).tobytes()))

    def test_heldout_documents_never_trained(self):
        docs = [doc(i) for i in range(20)]
        heldout = ep.Heldout(frozenset({"3"}), frozenset({ep.paragraph_hash(f"Paper 5 says: {PROSE}")}))
        manifest, _, _ = self.run_prep(docs, target=10_000, heldout=heldout)
        self.assertEqual(manifest["stats"]["docs_heldout"], 2)
        self.assertEqual(manifest["stats"]["docs_train"] + manifest["stats"]["docs_val"], 18)
        self.assertEqual(manifest["stats"]["exhausted"], ["a"])

    def test_deterministic(self):
        docs = [doc(i) for i in range(60)]
        self.assertEqual(self.run_prep(docs)[0]["train_bin_sha256"], self.run_prep(docs)[0]["train_bin_sha256"])

    def test_streams_follow_their_shares(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        streams = {"full": ep.Stream(iter([doc(i) for i in range(200)]), 0.7),
                   "abs": ep.Stream(iter([doc(1000 + i, "s2ag/train", fulltext("T", " ".join([PROSE] * 3)))
                                          for i in range(200)]), 0.3)}
        manifest = ep.prepare_tokens(streams, fake_encode, Path(tmp.name), target_tokens=5000, val_tokens=0,
                                     heldout=ep.Heldout(frozenset(), frozenset()), seed=1, val_share=0.0,
                                     batch_docs=2, log=lambda _: None)
        by = manifest["stats"]["tokens_by_stream"]
        self.assertAlmostEqual(by["full"] / (by["full"] + by["abs"]), 0.7, delta=0.05)


class SamplingTest(unittest.TestCase):
    def test_passes_add_new_documents_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "x.json.gz"
            with gzip.open(path, "wt") as f:
                for i in range(300):
                    f.write(json.dumps({"id": str(i), "source": "s2ag", "text": "t"}) + "\n")
            seen = [d["id"] for d in ep.iter_sampled_docs([path], seed=3, rate=0.3)]
            self.assertEqual(sorted(seen, key=int), [str(i) for i in range(300)])
            first = [d["id"] for _, d in zip(range(50), ep.iter_sampled_docs([path], seed=3, rate=0.3))]
            self.assertNotEqual(first, [str(i) for i in range(50)])  # spread, not the file's start

    def test_sample_rate(self):
        self.assertAlmostEqual(ep.sample_rate(100, 1000, 1), 0.15)
        self.assertEqual(ep.sample_rate(1e12, 1000, 1), 1.0)


CS_PAPER = ("Graph neural networks for intrusion detection in software-defined networks\n\n"
            "We propose a deep learning framework that uses a graph neural network to detect attacks in "
            "software-defined networks. The model is trained on a public dataset and outperforms "
            "state-of-the-art classifiers in accuracy and latency.")
MEDICAL_PAPER = ("Risk factors of postoperative infection in patients after cardiac surgery\n\n"
                 "We studied 300 patients after cardiac surgery in a tertiary hospital. Infection was "
                 "associated with diabetes, age and the duration of surgery; mortality was higher among "
                 "patients with infection.")
APPLIED_ML = ("Convolutional neural networks for the classification of plant disease from leaf images\n\n"
              "We train a convolutional neural network on a dataset of leaf images and compare it with "
              "transfer learning from pre-trained models; the best model reaches an accuracy of 97 percent.")


class CsFilterTest(unittest.TestCase):
    def test_computer_science_and_other_fields(self):
        self.assertGreaterEqual(ep.cs_score(CS_PAPER), ep.CS_TEST_THRESHOLD)
        self.assertTrue(ep.is_cs(CS_PAPER))
        self.assertLess(ep.cs_score(MEDICAL_PAPER), 0)
        self.assertFalse(ep.is_cs(MEDICAL_PAPER))
        # Applied machine learning about the model counts (as labelled by hand).
        self.assertTrue(ep.is_cs(APPLIED_ML))
        self.assertLess(ep.CS_THRESHOLD, ep.CS_TEST_THRESHOLD)

    def test_terms_count_once_and_title_counts_more(self):
        once = "A study\n\nThis uses software."
        self.assertEqual(ep.cs_score(once), 4.0)
        self.assertEqual(ep.cs_score(once.replace("software.", "software, software, Software.")), 4.0)
        self.assertEqual(ep.cs_score("Software study\n\nThis uses software."), 8.0)
        many = "x\n\n" + " ".join(f"{t}." for t in ("software", "compiler", "database", "algorithm",
                                                     "computing", "robotics", "malware", "encryption"))
        self.assertEqual(ep.cs_score(many), 4.0 * 6)  # at most six distinct terms per list

    def test_case_word_start_and_head_only(self):
        self.assertEqual(ep.cs_score("x\n\nWe use DEEP LEARNING."), ep.cs_score("x\n\nWe use deep learning."))
        self.assertEqual(ep.cs_score("x\n\nThe neuralgia ward."), 4.0)  # "neural" at a word start
        self.assertEqual(ep.cs_score("x\n\nA hypersoftware tool."), 0.0)  # not inside a word
        late = "x\n\n" + "a " * ep.CS_HEAD_CHARS + "software compiler database"
        self.assertEqual(ep.cs_score(late), 0.0)

    def test_general_cleaning(self):
        text = "Title\n\n  How   bees\x07 make honey <|endoftext|>  \n" + " ".join(["word"] * 60)
        result = ep.clean_general(text)
        self.assertIsNone(result.reason)
        self.assertNotIn("<|", result.text)
        self.assertNotIn("\x07", result.text)
        self.assertEqual(result.text.split("\n")[:2], ["Title", "How bees make honey < endoftext|>"])
        self.assertEqual(ep.clean_general("too short " * 10).reason, "short")


def cs_doc(i: int, source: str = "s2orc/train") -> dict:
    body = CS_PAPER.split("\n\n")[0] + f" {i}\n\n" + "\n\n".join(
        ["Abstract\n" + CS_PAPER.split("\n\n")[1]] + [f"Methods\nPaper {i} says: {PROSE}"] * 10)
    return {"id": str(i), "source": source, "text": body}


def general_doc(i: int) -> dict:
    return {"id": f"web:{i}", "source": ep.GENERAL_SOURCE,
            "text": f"Page {i}\n" + " ".join(["How plants grow in spring and why they need light."] * 8)}


class MixTest(unittest.TestCase):
    def prep(self, streams, target=6000, val_share=0.2):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        return ep.prepare_tokens(streams, fake_encode, Path(tmp.name), target_tokens=target, val_tokens=10_000,
                                 heldout=ep.Heldout(frozenset({"web:3"}), frozenset()), seed=1,
                                 val_share=val_share, batch_docs=2, log=lambda _: None)

    def test_cs_filter_general_share_and_validation_from_papers_only(self):
        papers = [cs_doc(i) if i % 3 == 0 else doc(i) for i in range(600)]
        streams = {"cs full text": ep.Stream(iter(papers), 0.7, cs_only=True),
                   "general": ep.Stream(iter([general_doc(i) for i in range(600)]), 0.3, general=True)}
        stats = self.prep(streams)["stats"]
        by = stats["tokens_by_stream"]
        self.assertAlmostEqual(by["general"] / (by["general"] + by["cs full text"]), 0.3, delta=0.05)
        # Two papers in three are not computer science and are never used.
        read, rejected = stats["docs_read_by_stream"]["cs full text"], stats["not_cs_by_stream"]["cs full text"]
        self.assertGreater(rejected, 0)
        self.assertAlmostEqual(rejected / read, 2 / 3, delta=0.02)
        self.assertNotIn("general", stats["not_cs_by_stream"])
        # Validation documents are papers only, and web pages skip the held-out list.
        self.assertGreater(stats["docs_val"], 0)
        val_papers = sum(1 for i in range(0, 600, 3) if ep.is_val_doc(str(i), 1, 0.2))
        self.assertLessEqual(stats["docs_val"], val_papers)
        self.assertEqual(stats["docs_heldout"], 0)

    def test_general_documents_never_go_to_validation(self):
        streams = {"general": ep.Stream(iter([general_doc(i) for i in range(100)]), 1.0, general=True)}
        stats = self.prep(streams, target=10**9, val_share=0.9)["stats"]
        self.assertEqual(stats["docs_val"], 0)
        self.assertEqual(stats["docs_train"], 100)

    def test_stream_shares(self):
        shares = ep.stream_shares(ep.DEFAULT_FULLTEXT_SHARE, ep.DEFAULT_GENERAL_SHARE)
        self.assertEqual(set(shares), {"full text", "abstracts", "general"})
        self.assertAlmostEqual(shares["full text"], 0.49)
        self.assertAlmostEqual(shares["abstracts"], 0.21)
        self.assertAlmostEqual(shares["general"], 0.3)
        self.assertAlmostEqual(sum(shares.values()), 1.0)
        self.assertEqual(set(ep.stream_shares(0.7, 0.0)), {"full text", "abstracts"})
        self.assertEqual(set(ep.stream_shares(1.0, 0.5)), {"full text", "general"})
        for bad in ((0.7, 1.0), (0.7, -0.1), (1.2, 0.3)):
            with self.assertRaises(ValueError):
                ep.stream_shares(*bad)

    def test_parquet_rows_are_sampled_like_lines(self):
        def batches(path):
            yield [f"text {i}" for i in range(0, 120)]
            yield [f"text {i}" for i in range(120, 250)]

        docs = list(ep.iter_parquet_docs([Path("x.parquet")], seed=3, rate=0.3, read_batches=batches))
        self.assertEqual(sorted(int(d["text"].split()[1]) for d in docs), list(range(250)))
        self.assertTrue(all(d["source"] == ep.GENERAL_SOURCE and d["id"] == f"x.parquet:{d['text'].split()[1]}"
                            for d in docs))
        first = [int(d["text"].split()[1]) for d in docs[:50]]
        self.assertNotEqual(first, list(range(50)))

    def test_run_and_export_names(self):
        low = ep.SETTINGS["low_lr"]
        self.assertEqual(ep.run_name(low, False), "low_lr")  # the first run's folder, kept
        self.assertEqual(ep.run_name(low, True), "cs-low_lr")
        self.assertEqual(ep.export_name(low), "SmolLM2-135M-papers-low_lr")
        self.assertEqual(ep.export_name(low, True), "SmolLM2-135M-cs-low_lr")


class ExportTest(unittest.TestCase):
    def test_manifest_and_notice_name_both_datasets(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / "run/best").mkdir(parents=True)
            for name in ("model.safetensors", "config.json", "generation_config.json"):
                (tmp / "run/best" / name).write_bytes(name.encode())
            (tmp / "base").mkdir()
            for name in ep.UNCHANGED_BASE_FILES:
                (tmp / "base" / name).write_bytes(name.encode())
            data = {"stats": {"train_tokens": 10, "val_tokens": 1}, "train_bin_sha256": "a", "val_bin_sha256": "b",
                    "cs_only": True, "cs_filter": {"version": ep.CS_FILTER_VERSION, "threshold": ep.CS_THRESHOLD},
                    "general_files": list(ep.DEFAULT_GENERAL_FILES), "general_share": 0.3}
            best = {"step": 2, "tokens": 5, "paper_loss": 1.0, "everyday_loss": 1.0, "guard_failed": False}
            result = ep.TrainResult(best, {"step": 0, "paper_loss": 2.0, "everyday_loss": 1.0}, [best],
                                    ep.plan_run(512 * 128, ep.SETTINGS["low_lr"]), None)
            manifest = ep.export_model(run_dir=tmp / "run", base_dir=tmp / "base", export_dir=tmp / "export",
                                       data_manifest=data, data_files=list(ep.DEFAULT_FULLTEXT_FILES),
                                       result=result, setting=ep.SETTINGS["low_lr"],
                                       gpu=ep.GPU_PROFILES["T4"], seed=1)
            notice = (tmp / "export/NOTICE.txt").read_text()
            self.assertIn("peS2o", notice)
            self.assertIn(f"FineWeb-Edu ({ep.FINEWEB_REPO}, revision {ep.FINEWEB_REVISION}", notice)
            general = manifest["data"]["general"]
            self.assertEqual(general["revision"], ep.FINEWEB_REVISION)
            self.assertEqual(general["files"][0]["sha256"], ep.FINEWEB_FILES[ep.DEFAULT_GENERAL_FILES[0]][1])
            self.assertTrue(manifest["data"]["cs_only"])
            self.assertEqual(check.model_kind(manifest), "cs")
            self.assertEqual(json.loads((tmp / "export/manifest.json").read_text())["files"],
                             manifest["files"])


class PlanTest(unittest.TestCase):
    def test_settings_limit_forgetting(self):
        low, few = ep.SETTINGS["low_lr"], ep.SETTINGS["few_tokens"]
        self.assertLess(low.peak_lr, few.peak_lr)
        self.assertLess(few.token_share, low.token_share)

    def test_plan_and_schedule(self):
        plan = ep.plan_run(200_000_000, ep.SETTINGS["low_lr"])
        self.assertEqual(plan.total_steps, 200_000_000 // ep.SEQ_LEN // ep.SEQS_PER_STEP)
        self.assertEqual(plan.tokens_trained, plan.total_steps * ep.SEQ_LEN * ep.SEQS_PER_STEP)
        few = ep.plan_run(200_000_000, ep.SETTINGS["few_tokens"])
        self.assertAlmostEqual(few.total_steps / plan.total_steps, 0.25, delta=0.01)
        self.assertEqual(ep.plan_run(200_000_000, ep.SETTINGS["low_lr"], max_steps=5).total_steps, 5)
        with self.assertRaises(ValueError):
            ep.plan_run(100, ep.SETTINGS["low_lr"])
        w, n = plan.warmup_steps, plan.total_steps
        self.assertAlmostEqual(ep.lr_factor(w - 1, n, w), 1.0)
        self.assertLess(ep.lr_factor(0, n, w), 0.1)
        self.assertAlmostEqual(ep.lr_factor(n, n, w), ep.MIN_LR_SHARE)
        factors = [ep.lr_factor(s, n, w) for s in range(w, n)]
        self.assertEqual(factors, sorted(factors, reverse=True))

    def test_estimates_cover_each_gpu_and_setting(self):
        table = ep.estimate_table(200_000_000)
        for gpu in ("T4", "L4", "A100"):
            for setting in ep.SETTINGS:
                self.assertRegex(table, rf"{gpu}\s+{setting}\s")

    def test_detect_gpu(self):
        self.assertEqual(ep.detect_gpu("Tesla T4", True).precision, "fp16")
        self.assertEqual(ep.detect_gpu("NVIDIA L4", True).precision, "bf16")
        self.assertEqual(ep.detect_gpu("NVIDIA A100-SXM4-40GB", True).name, "A100")
        self.assertEqual(ep.detect_gpu("Other", False).precision, "fp16")
        for gpu in ep.GPU_PROFILES.values():
            self.assertEqual(ep.SEQS_PER_STEP % gpu.micro_batch, 0)

    def test_choose_best(self):
        base = {"step": 0, "paper_loss": 3.0, "everyday_loss": 3.5}
        history = [base,
                   {"step": 200, "tokens": 1, "paper_loss": 2.8, "everyday_loss": 3.52},
                   {"step": 400, "tokens": 2, "paper_loss": 2.7, "everyday_loss": 3.60},
                   {"step": 600, "tokens": 3, "paper_loss": 2.75, "everyday_loss": 3.53}]
        best = ep.choose_best(history, base)
        self.assertEqual((best["step"], best["guard_failed"]), (600, False))
        bad = [base, {"step": 200, "tokens": 1, "paper_loss": 2.0, "everyday_loss": 4.0},
               {"step": 400, "tokens": 2, "paper_loss": 2.5, "everyday_loss": 3.8}]
        self.assertEqual((ep.choose_best(bad, base)["step"], ep.choose_best(bad, base)["guard_failed"]), (400, True))
        self.assertIsNone(ep.choose_best([base], base))

    def test_best_changes_only_to_the_newest_checkpoint(self):
        # The trainer saves weights only when the newest evaluation is chosen.
        import random
        rng = random.Random(5)
        base = {"step": 0, "paper_loss": 3.0, "everyday_loss": 3.5}
        for _ in range(200):
            history, chosen = [base], None
            for step in range(1, 12):
                history.append({"step": step, "tokens": step, "paper_loss": rng.uniform(2, 3),
                                "everyday_loss": rng.uniform(3.4, 3.7)})
                now = ep.choose_best(history, base)["step"]
                self.assertIn(now, (chosen, step))
                chosen = now

    def test_data_key_depends_on_settings(self):
        keys = {ep.data_key(files=["a"], fulltext_share=0.7, target_tokens=t, val_tokens=1, seed=1)
                for t in (1, 2)}
        self.assertEqual(len(keys), 2)
        common = dict(files=["a"], fulltext_share=0.7, target_tokens=1, val_tokens=1, seed=1)
        keys = {ep.data_key(**common),
                ep.data_key(**common, cs_only=True),
                ep.data_key(**common, cs_only=True, general_files=["g"], general_share=0.3),
                ep.data_key(**common, cs_only=True, general_files=["g"], general_share=0.2)}
        self.assertEqual(len(keys), 4)


class NotebookTest(unittest.TestCase):
    def setUp(self):
        self.nb = json.loads(NOTEBOOK.read_text())
        self.code = "\n".join("".join(c["source"]) for c in self.nb["cells"] if c["cell_type"] == "code")

    def test_cells_parse_and_have_no_outputs(self):
        for cell in self.nb["cells"]:
            if cell["cell_type"] == "code":
                ast.parse("".join(cell["source"]))
                self.assertEqual(cell["outputs"], [])
                self.assertIsNone(cell["execution_count"])

    def test_calls_only_module_functions_that_exist(self):
        for name in set(re.findall(r"\bep\.([A-Za-z_]+)", self.code)):
            self.assertTrue(hasattr(ep, name), name)

    def test_no_secrets_or_logins(self):
        text = NOTEBOOK.read_text()
        for pattern in (r"hf_[A-Za-z0-9]{20,}", r"(?i)token\s*=", r"(?i)login\(", r"(?i)api[_-]?key",
                        r"(?i)files\.upload", r"(?i)password", r"@gmail", r"/Users/"):
            self.assertIsNone(re.search(pattern, text), pattern)
        self.assertIn('os.environ["HF_HUB_OFFLINE"] = "1"', self.code)

    def test_settings_and_installs(self):
        self.assertRegex(self.code, r'SETTING = "low_lr"')
        self.assertIn("TARGET_TOKENS = 200_000_000", self.code)
        installs = re.findall(r"pip.*", self.code)
        self.assertEqual(len(installs), 1)
        self.assertIn("ep.PINNED_PACKAGES", installs[0])
        self.assertIn("ep.estimate_table(TARGET_TOKENS)", self.code)
        self.assertNotIn("gguf", self.code.lower().replace("do not convert", ""))

    def test_cs_and_general_settings_match_the_module(self):
        settings = {}
        for node in ast.parse(self.code).body:
            if isinstance(node, ast.Assign) and isinstance(node.targets[0], ast.Name):
                try:
                    settings[node.targets[0].id] = ast.literal_eval(node.value)
                except ValueError:
                    pass
        self.assertIs(settings["CS_ONLY"], True)
        self.assertEqual(settings["GENERAL_SHARE"], ep.DEFAULT_GENERAL_SHARE)
        self.assertEqual(settings["GENERAL_SHARE"], 0.3)
        self.assertEqual(settings["FULLTEXT_SHARE"], ep.DEFAULT_FULLTEXT_SHARE)
        self.assertEqual(tuple(settings["FULLTEXT_FILES"]), ep.DEFAULT_FULLTEXT_FILES)
        self.assertEqual(tuple(settings["ABSTRACT_FILES"]), ep.DEFAULT_ABSTRACT_FILES)
        self.assertEqual(tuple(settings["GENERAL_FILES"]), ep.DEFAULT_GENERAL_FILES)
        self.assertIn("pyarrow.__version__", self.code)
        self.assertIn('os.environ["USE_HUB_KERNELS"] = "NO"', self.code)


def make_export(folder: Path, tokenizer_bytes: bytes) -> dict:
    folder.mkdir(parents=True)
    for name in ep.EXPORT_FILES:
        data = tokenizer_bytes + name.encode() if name in ep.UNCHANGED_BASE_FILES else name.encode()
        (folder / name).write_bytes(data)
    files = {name: ep.sha256_file(folder / name) for name in ep.EXPORT_FILES}
    path = ep.DEFAULT_FULLTEXT_FILES[0]
    manifest = {
        "format": ep.MANIFEST_FORMAT, "smoke": False,
        "base": {"repo": ep.BASE_REPO, "revision": ep.BASE_REVISION, "files": None},
        "data": {"revision": ep.PES2O_REVISION,
                 "files": [{"path": path, "sha256": ep.PES2O_TRAIN_FILES[path][1]}]},
        "files": files,
    }
    return manifest


class CheckManifestTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.folder = Path(self.tmp.name) / "export"
        self.manifest = make_export(self.folder, b"tok")
        base = dict(ep.BASE_FILES)
        for name in ep.UNCHANGED_BASE_FILES:
            base[name] = self.manifest["files"][name]
        self.manifest["base"]["files"] = base
        self.patch = mock.patch.object(check, "BASE_FILES", base)
        self.patch.start()
        self.write()

    def tearDown(self):
        self.patch.stop()
        self.tmp.cleanup()

    def write(self):
        (self.folder / "manifest.json").write_text(json.dumps(self.manifest))

    def test_good_export(self):
        self.assertEqual(check.check_manifest(self.folder)["format"], ep.MANIFEST_FORMAT)

    def test_changed_file(self):
        (self.folder / "model.safetensors").write_bytes(b"other")
        with self.assertRaisesRegex(check.CheckError, "model.safetensors"):
            check.check_manifest(self.folder)

    def test_extra_file(self):
        (self.folder / "pickle.bin").write_bytes(b"x")
        with self.assertRaisesRegex(check.CheckError, "unexpected"):
            check.check_manifest(self.folder)

    def test_unpinned_data_file(self):
        self.manifest["data"]["files"] = [{"path": "data/v2/validation-00000-of-00002.json.gz",
                                           "sha256": "x"}]
        self.write()
        with self.assertRaisesRegex(check.CheckError, "train file"):
            check.check_manifest(self.folder)

    def test_general_files_must_be_pinned(self):
        path = ep.DEFAULT_GENERAL_FILES[0]
        self.manifest["data"].update(cs_only=True, general={
            "revision": ep.FINEWEB_REVISION, "files": [{"path": path, "sha256": ep.FINEWEB_FILES[path][1]}]})
        self.write()
        manifest = check.check_manifest(self.folder)
        self.assertEqual(check.model_kind(manifest), "cs")
        self.assertEqual(check.gguf_name("cs"), "smollm2-135m-cs-Q8_0.gguf")
        self.manifest["data"]["general"]["files"] = [{"path": "sample/10BT/001_00000.parquet", "sha256": "x"}]
        self.write()
        with self.assertRaisesRegex(check.CheckError, "FineWeb-Edu file"):
            check.check_manifest(self.folder)
        self.manifest["data"]["general"] = {"revision": "main", "files": []}
        self.write()
        with self.assertRaisesRegex(check.CheckError, "FineWeb-Edu revision"):
            check.check_manifest(self.folder)

    def test_first_run_export_is_a_papers_model(self):
        self.assertEqual(check.model_kind(check.check_manifest(self.folder)), "papers")

    def test_smoke_refused_by_default(self):
        self.manifest["smoke"] = True
        self.write()
        with self.assertRaisesRegex(check.CheckError, "smoke"):
            check.check_manifest(self.folder)
        self.assertTrue(check.check_manifest(self.folder, accept_smoke=True)["smoke"])

    def test_wrong_base_revision(self):
        self.manifest["base"]["revision"] = "0" * 40
        self.write()
        with self.assertRaisesRegex(check.CheckError, "base model"):
            check.check_manifest(self.folder)

    def test_changed_tokenizer(self):
        (self.folder / "vocab.json").write_bytes(b"new vocab")
        self.manifest["files"]["vocab.json"] = ep.sha256_file(self.folder / "vocab.json")
        self.write()
        with self.assertRaisesRegex(check.CheckError, "tokenizer"):
            check.check_manifest(self.folder)

    def test_changed_model_card(self):
        (self.folder / "README.md").write_bytes(b"other card")
        self.manifest["files"]["README.md"] = ep.sha256_file(self.folder / "README.md")
        self.write()
        with self.assertRaisesRegex(check.CheckError, "model card"):
            check.check_manifest(self.folder)

    def test_zip_is_unpacked_safely(self):
        import zipfile
        archive = Path(self.tmp.name) / "export.zip"
        with zipfile.ZipFile(archive, "w") as z:
            for p in self.folder.iterdir():
                z.write(p, f"SmolLM2-135M-papers-low_lr/{p.name}")
        out = Path(self.tmp.name) / "unzipped"
        out.mkdir()
        found = check.find_export(archive, out)
        self.assertEqual(found.name, "SmolLM2-135M-papers-low_lr")
        evil = Path(self.tmp.name) / "evil.zip"
        with zipfile.ZipFile(evil, "w") as z:
            z.writestr("../outside.txt", "x")
        out2 = Path(self.tmp.name) / "unzipped2"
        out2.mkdir()
        with self.assertRaisesRegex(check.CheckError, "unsafe"):
            check.find_export(evil, out2)


if __name__ == "__main__":
    unittest.main()
