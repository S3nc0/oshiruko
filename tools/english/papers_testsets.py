#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Builds the paper test sets for the English next-word model (all papers,
and computer science papers) and checks the everyday test set.

Paper passages come only from the peS2o v2 *validation* files (papers
published after 2022-12-01), checked by SHA-256. The Colab notebook reads
only v2 *train* files (papers before that date) and refuses any other path.
As a second guard, this script writes tools/english/colab/heldout_papers.tsv
(the test documents' corpus ids and a hash of each test paragraph after the
same cleaning); the notebook drops any training document with one of those
ids or paragraphs and reports how many it dropped.

One passage per document: a cleaned paragraph of 40 to 200 words, cut to at
most 700 characters at a sentence end (or a word end).

The computer science set (--cs-out) takes other documents from the same
validation files that pass the computer science filter at its strict test
threshold (CS_TEST_THRESHOLD; no false positives among the hand-labelled
papers). Its titles go to a side file for a check by hand; papers judged not
computer science are listed in --cs-reject (one id per line) and replaced by
the next ones. Both sets go into the held-out list.

Usage:
  python3 tools/english/papers_testsets.py \\
      --validation-dir ~/ime/build-tools/datasets/pes2o/v2-raw \\
      --everyday ~/ime/build-tools/datasets/english-next-word-eval/everyday_test.txt \\
      --out ~/ime/build-tools/datasets/english-next-word-eval/papers_test.tsv \\
      --cs-out ~/ime/build-tools/datasets/english-next-word-eval/cs_test.tsv \\
      --cs-reject ~/ime/build-tools/datasets/english-next-word-eval/cs_test_rejected.txt

Standard library only; reads the files once as a stream.
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import sys
from typing import Callable

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tools.english.colab.english_papers import (  # noqa: E402
    CS_TEST_THRESHOLD,
    EVERYDAY_DEV_PATH,
    HELDOUT_PATH,
    PES2O_REVISION,
    PES2O_VALIDATION_FILES,
    bucket,
    clean_document,
    cs_score,
    iter_jsonl_lines,
    load_everyday_dev,
    paragraph_hash,
    sha256_file,
)
from tools.english.next_word_score import (  # noqa: E402
    everyday_cases,
    paper_cases,
    read_everyday,
)

MAX_PASSAGE_CHARS = 700
MIN_PASSAGE_WORDS = 40
MAX_PARAGRAPH_WORDS = 200


def cut_passage(paragraph: str, limit: int = MAX_PASSAGE_CHARS) -> str:
    if len(paragraph) <= limit:
        return paragraph
    head = paragraph[:limit]
    end = max(head.rfind(". "), head.rfind("? "), head.rfind("! "))
    if end >= limit // 2:
        return head[:end + 1]
    return head[:head.rfind(" ")]


def choose_passage(doc_id: str, paragraphs: list[str], seed: int) -> str | None:
    fitting = [p for p in paragraphs if MIN_PASSAGE_WORDS <= len(p.split()) <= MAX_PARAGRAPH_WORDS]
    if not fitting:
        return None
    return min(fitting, key=lambda p: bucket(seed, "passage", doc_id, paragraph_hash(p)))


def title_of(text: str) -> str:
    return text.split("\n", 1)[0].strip()


def select(path: Path, count: int, seed: int, rate: float, *, tag: str = "test",
           accept: Callable[[str], bool] | None = None, exclude: frozenset[str] = frozenset(),
           titles: dict[str, str] | None = None) -> list[tuple[str, str, str, str]]:
    """(id, source, passage, hash of the whole paragraph) for `count` documents;
    with `accept`, only documents whose raw text it accepts."""
    out = []
    for _, line in iter_jsonl_lines(path):
        doc = json.loads(line)
        doc_id = str(doc["id"])
        if bucket(seed, tag, doc_id) >= rate or doc_id in exclude:
            continue
        if accept is not None and not accept(doc["text"]):
            continue
        result = clean_document(doc["text"], doc["source"])
        if result.text is None:
            continue
        paragraph = choose_passage(doc_id, result.paragraphs, seed)
        if paragraph is None or "\t" in paragraph:
            continue
        out.append((doc_id, doc["source"], cut_passage(paragraph), paragraph_hash(paragraph)))
        if titles is not None:
            titles[doc_id] = title_of(doc["text"])
        if len(out) == count:
            break
    if len(out) < count:
        raise SystemExit(f"{path.name}: only {len(out)} passages, wanted {count}")
    return out


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--validation-dir", required=True, type=Path)
    parser.add_argument("--everyday", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--heldout", type=Path, default=HELDOUT_PATH)
    parser.add_argument("--fulltext", type=int, default=250)
    parser.add_argument("--abstracts", type=int, default=150)
    parser.add_argument("--seed", type=int, default=20261205)
    parser.add_argument("--cs-out", type=Path, help="computer science test set to write")
    parser.add_argument("--cs-reject", type=Path, help="ids judged not computer science by hand")
    parser.add_argument("--cs-fulltext", type=int, default=200)
    parser.add_argument("--cs-abstracts", type=int, default=120)
    args = parser.parse_args(argv)

    # Everyday set: made-up lines, at least 300, none shared with the dev set.
    everyday = read_everyday(args.everyday)
    dev = {line.strip().lower() for line in load_everyday_dev(EVERYDAY_DEV_PATH)}
    shared = [line for line in everyday if line.strip().lower() in dev]
    if shared:
        raise SystemExit(f"everyday test lines also in the dev set: {shared[:3]}")
    if len(set(everyday)) != len(everyday):
        raise SystemExit("everyday test set has duplicate lines")
    if len(everyday) < 300:
        raise SystemExit(f"everyday test set has only {len(everyday)} lines")

    files = {}
    for path, (size, sha) in PES2O_VALIDATION_FILES.items():
        local = args.validation_dir / Path(path).name
        if local.stat().st_size != size or sha256_file(local) != sha:
            raise SystemExit(f"{local} is not the pinned peS2o v2 validation file")
        files[path] = local

    # validation-00000 holds abstracts (s2ag), validation-00001 full text (s2orc).
    rows = select(files["data/v2/validation-00001-of-00002.json.gz"], args.fulltext, args.seed, 0.05)
    rows += select(files["data/v2/validation-00000-of-00002.json.gz"], args.abstracts, args.seed, 0.02)
    if len({r[0] for r in rows}) != len(rows):
        raise SystemExit("a document was chosen twice")

    cs_rows: list[tuple[str, str, str, str]] = []
    titles: dict[str, str] = {}
    if args.cs_out:
        rejected = set()
        if args.cs_reject and args.cs_reject.is_file():
            rejected = {line.split()[0] for line in args.cs_reject.read_text().splitlines()
                        if line.strip() and not line.startswith("#")}
        exclude = frozenset({r[0] for r in rows} | rejected)
        strict = lambda text: cs_score(text) >= CS_TEST_THRESHOLD  # noqa: E731
        cs_rows = select(files["data/v2/validation-00001-of-00002.json.gz"], args.cs_fulltext, args.seed, 0.15,
                         tag="cs-test", accept=strict, exclude=exclude, titles=titles)
        cs_rows += select(files["data/v2/validation-00000-of-00002.json.gz"], args.cs_abstracts, args.seed,
                          0.12, tag="cs-test", accept=strict, exclude=exclude, titles=titles)
        if len({r[0] for r in rows + cs_rows}) != len(rows) + len(cs_rows):
            raise SystemExit("a document was chosen twice")

    args.out.parent.mkdir(parents=True, exist_ok=True)
    with open(args.out, "w", encoding="utf-8") as f:
        f.write(f"# peS2o v2 validation passages (revision {PES2O_REVISION}, ODC-BY), one per paper.\n")
        f.write("# id<TAB>source<TAB>passage\n")
        for doc_id, source, passage, _ in rows:
            f.write(f"{doc_id}\t{source}\t{passage}\n")
    if args.cs_out:
        with open(args.cs_out, "w", encoding="utf-8") as f:
            f.write(f"# peS2o v2 validation passages (revision {PES2O_REVISION}, ODC-BY), one per paper,\n")
            f.write(f"# computer science papers (filter score >= {CS_TEST_THRESHOLD:g}, titles checked by hand).\n")
            f.write("# id<TAB>source<TAB>passage\n")
            for doc_id, source, passage, _ in cs_rows:
                f.write(f"{doc_id}\t{source}\t{passage}\n")
        titles_path = args.cs_out.with_name(args.cs_out.stem + "_titles.tsv")
        with open(titles_path, "w", encoding="utf-8") as f:
            for doc_id, source, _, _ in cs_rows:
                f.write(f"{doc_id}\t{source}\t{titles[doc_id]}\n")
    with open(args.heldout, "w", encoding="utf-8") as f:
        f.write("# Paper test documents (all papers and computer science; peS2o v2 validation): corpus\n")
        f.write("# id and the hash of the test paragraph after cleaning. Training drops any document\n")
        f.write("# that matches either.\n")
        f.write("# Written by tools/english/papers_testsets.py.\n")
        for doc_id, _, _, digest in sorted(rows + cs_rows):
            f.write(f"{doc_id}\t{digest}\n")

    from tools.english.next_word_score import read_papers
    paper_n = len(paper_cases(read_papers(args.out)))
    every_n = len(everyday_cases(everyday))
    print(f"papers: {len(rows)} passages ({args.fulltext} full text, {args.abstracts} abstracts), "
          f"{paper_n} scored words -> {args.out}")
    print(f"everyday: {len(everyday)} lines, {every_n} scored words; dev set {len(dev)} lines, no overlap")
    if args.cs_out:
        cs_n = len(paper_cases(read_papers(args.cs_out)))
        print(f"computer science: {len(cs_rows)} passages ({args.cs_fulltext} full text, {args.cs_abstracts} "
              f"abstracts), {cs_n} scored words -> {args.cs_out} (titles: {titles_path})")
    print(f"held-out list: {args.heldout}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
