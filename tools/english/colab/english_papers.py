#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Continued training of the English next-word model on open academic papers.

The model is SmolLM2-135M (Apache 2.0) at the revision that
tools/english/prepare_next_word_model.sh pins; the papers come from peS2o v2
(allenai/peS2o, ODC-BY) and general English from FineWeb-Edu
(HuggingFaceFW/fineweb-edu, ODC-BY), each at a pinned revision. Everything
here runs on Google Colab from finetune_english.ipynb; the notebook only calls
this module.

What the module does:
  - downloads pinned files anonymously and checks each one by SHA-256;
  - reads peS2o v2 *train* files only (any other path is refused), keeps only
    computer science papers if asked (a keyword filter on title and abstract),
    cleans the papers (reference sections, number tables, LaTeX leftovers,
    very short or non-English documents are dropped), drops documents of the
    local paper test sets (heldout_papers.tsv), splits by document into train
    and validation, mixes in a share of general English, tokenizes and stops
    at a target token count;
  - trains with fp16 (T4) or bf16 (L4, A100), saves resumable checkpoints,
    keeps the best model by validation loss on papers and on everyday English
    (everyday_dev.txt), and exports it as safetensors with a manifest.

Torch, transformers and numpy are imported only inside the functions that
need them, so the data and planning logic is tested with the standard library
(tools/english/tests/test_english_papers.py).

Usage (local smoke run on a tiny slice, CPU, a few minutes):
  PYTHON -m tools.english.colab.english_papers smoke \\
      --pes2o-file ~/ime/build-tools/datasets/pes2o/v2-raw/validation-00000-of-00002.json.gz \\
      --base-dir ~/ime/build-tools/smollm2/SmolLM2-135M --work-dir /tmp/papers-smoke
"""

from __future__ import annotations

import argparse
from array import array
from dataclasses import asdict, dataclass, field
import gzip
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import sys
import time
from typing import Any, Callable, Iterable, Iterator, Sequence
import urllib.request

HERE = Path(__file__).resolve().parent
EVERYDAY_DEV_PATH = HERE / "everyday_dev.txt"
HELDOUT_PATH = HERE / "heldout_papers.tsv"

MANIFEST_FORMAT = "oshiruko-english-papers-v1"
DATA_MANIFEST_FORMAT = "oshiruko-english-papers-data-v1"

# ---------------------------------------------------------------------------
# Pins
# ---------------------------------------------------------------------------

PES2O_REPO = "allenai/peS2o"
PES2O_REVISION = "636a503e44a3ca1b58e01fb61eab0825cd574de0"
PES2O_LICENSE = "ODC-BY 1.0"

# Path -> (bytes, SHA-256), from the dataset's file tree at PES2O_REVISION.
# Files 00000-00009 hold titles and abstracts (s2ag), 00010-00019 full text
# (s2orc). The train split has papers published before 2022-12-01; the
# validation split (used only for the local test set) has later ones.
PES2O_TRAIN_FILES: dict[str, tuple[int, str]] = {
    "data/v2/train-00000-of-00020.json.gz": (1575272287, "3d611791c7d89d7915a4089e5f70e6dfc66b0c3e85ace1e5e624e2b96f0e2a29"),
    "data/v2/train-00001-of-00020.json.gz": (1574560033, "d0e21450d520e13375336ab2698e887d3846ea973450867627f22096bdbd74a0"),
    "data/v2/train-00002-of-00020.json.gz": (1575994864, "a5d42ab3006c5ea74198519f66be6574c0f6f4799198f5d28d0eec9c9c26905c"),
    "data/v2/train-00003-of-00020.json.gz": (1572347188, "00d1728fdd678b5ddafabf940832f1249bac4c969202c34164d13143ea87e2c3"),
    "data/v2/train-00004-of-00020.json.gz": (1576378492, "903f763ac424f1e9846d6fc5f1b7800b40c8ed6dc12fb658df12c17e5b89317c"),
    "data/v2/train-00005-of-00020.json.gz": (1573107724, "e7b34125faaa2a4bf67dce970d6bf5498de04e61d4ec9f579312854c6c9d5308"),
    "data/v2/train-00006-of-00020.json.gz": (1574387579, "26d04d202017bde5c73f69e286294c7d4adad1bf2bdc58a46ac68e137791e22f"),
    "data/v2/train-00007-of-00020.json.gz": (1573938451, "ee886df1514155eb63fc7a6b26ba60c7ff9c3c3e189759371182eadac1758c45"),
    "data/v2/train-00008-of-00020.json.gz": (1575673927, "51b6e423b5fb6bc46431141f12723ddb33b6f77fe3bed30cc787688a27ce7b26"),
    "data/v2/train-00009-of-00020.json.gz": (1572398251, "74107fba608238311ad379b264102c5bceb54d5eaf353c7e6901b0a772a10fe8"),
    "data/v2/train-00010-of-00020.json.gz": (7086709998, "8fc46efbe19683654170d298895f5348bd02041cc9676c8cc5358bebcf53a1f6"),
    "data/v2/train-00011-of-00020.json.gz": (7067300169, "a5a26513ea7f65330bf3b89310855c1c94e3fc6b05db475bcd8a4cea05633d50"),
    "data/v2/train-00012-of-00020.json.gz": (7074816377, "9c5d4c02e5928d849c7422edbf07676964ee88a67e790956f575b50065507d6b"),
    "data/v2/train-00013-of-00020.json.gz": (7091633287, "a27fb84971d6afd627c50e0043bf8cec03243ced8d117dc4e20a4a58189f1caa"),
    "data/v2/train-00014-of-00020.json.gz": (7073407816, "e9674b27212b346e1d0295de8396f6148a7d44c972c27e6d7c515842be794b29"),
    "data/v2/train-00015-of-00020.json.gz": (7086214722, "cdaee0f6ebf05104d24272a82dce5c6f1e1abf996614f857a35c28e26af7ed72"),
    "data/v2/train-00016-of-00020.json.gz": (7080203587, "6ace7319488203d7aef0c46d28a8b9d1ecf098785b9224c90f28c44ecc2703af"),
    "data/v2/train-00017-of-00020.json.gz": (7094041709, "5d39ad6e5ec8c271d2a1ee31bb3c85eb20fa072187c1cd8b744100f6061663e9"),
    "data/v2/train-00018-of-00020.json.gz": (7084182657, "bf5f3ca10799111f9911edb848c97a6c972d8cdaf8caa32b9e4e0dba9493e3f5"),
    "data/v2/train-00019-of-00020.json.gz": (7089800772, "bf4d20868a3b6e40d3dd7de642a993569934cd490180a96f70ff620dc13b6fc7"),
}

# Only for the local paper test set (tools/english/papers_testsets.py).
PES2O_VALIDATION_FILES: dict[str, tuple[int, str]] = {
    "data/v2/validation-00000-of-00002.json.gz": (62400020, "aaef92cda11feb66d64a76e0748ed8c9086bef235fdc1a62deea4ea50ec7bee7"),
    "data/v2/validation-00001-of-00002.json.gz": (494441994, "32d5696a1df222ca512f3705b4bb4c732ae1814d3aca66f94f538e28663ba2c7"),
}

# One full-text file (about 7 GB) and two abstract files (about 1.6 GB each)
# hold more computer science papers than a 200M-token run needs (see
# EST_CS_SHARE); the reader samples documents spread through each file.
DEFAULT_FULLTEXT_FILES = ("data/v2/train-00010-of-00020.json.gz",)
DEFAULT_ABSTRACT_FILES = ("data/v2/train-00000-of-00020.json.gz", "data/v2/train-00001-of-00020.json.gz")
# Share of the paper tokens that is full text (the rest is abstracts).
DEFAULT_FULLTEXT_SHARE = 0.7
# Rough tokens per file, to pick a sampling rate (from the dataset card).
EST_TOKENS_PER_FULLTEXT_FILE = 4.5e9
EST_TOKENS_PER_ABSTRACT_FILE = 0.75e9

# General English mixed in, so that everyday suggestions do not get worse:
# FineWeb-Edu (educational web pages from Common Crawl), its random 10B-token
# sample. One file of 14 holds about 0.7B tokens.
FINEWEB_REPO = "HuggingFaceFW/fineweb-edu"
FINEWEB_REVISION = "87f09149ef4734204d70ed1d046ddc9ca3f2b8f9"
FINEWEB_LICENSE = "ODC-BY 1.0 (use is also subject to the Common Crawl terms of use)"
FINEWEB_FILES: dict[str, tuple[int, str]] = {
    "sample/10BT/000_00000.parquet": (2152819114, "b1ba7b2ce4cb5ea6ef42dca40263eabb85f37700d01693a68e9b30a31d78e871"),
}
DEFAULT_GENERAL_FILES = ("sample/10BT/000_00000.parquet",)
# Share of all train tokens that is general English (the rest is papers).
DEFAULT_GENERAL_SHARE = 0.3
EST_TOKENS_PER_GENERAL_FILE = 10e9 / 14
GENERAL_SOURCE = "fineweb-edu"

# Same revision and files as tools/english/prepare_next_word_model.sh.
BASE_REPO = "HuggingFaceTB/SmolLM2-135M"
BASE_REVISION = "93efa2f097d58c2a74874c7e644dbc9b0cee75a2"
BASE_LICENSE = "Apache-2.0"
BASE_FILES: dict[str, str] = {
    "README.md": "d1ba68cae64a89b6b434b11526e6e2271ee5ffd2c914ec35ed515f9d84c6085c",
    "config.json": "1d556eab73b69c7f11f64c557a2f9c6f440bd4c6b89bb2584a6b498c92603843",
    "generation_config.json": "2056c988e990b0d13670f63f2f3b87b3b6d07edaf7a3416998ba27dab2d8a059",
    "merges.txt": "0b54e8aa4e53d5383e2e4bc635a56b43f9647f7b13832d5d9ecd8f82dac4f510",
    "model.safetensors": "80521b40281d6ce74e35c9282c22539e75aa0ac8578892b2a59955ef78d55da1",
    "special_tokens_map.json": "e786b595b9a23148bf1630df78d9037a048ea671e48bfd3549a1e3c233742bb3",
    "tokenizer.json": "9ca9acddb6525a194ec8ac7a87f24fbba7232a9a15ffa1af0c1224fcd888e47c",
    "tokenizer_config.json": "4bb9af56a342753d39374f4016a16574cab299fe088e896f425ce3c433f61424",
    "vocab.json": "82b84012e3add4d01d12ba14442026e49b8cbbaead1f79ecf3d919784f82dc79",
}
TOKENIZER_FILES = (
    "merges.txt",
    "special_tokens_map.json",
    "tokenizer.json",
    "tokenizer_config.json",
    "vocab.json",
)
# Copied unchanged from the base model. The model card (README.md) is read by
# llama.cpp's converter into the GGUF metadata, as in the shipped model.
UNCHANGED_BASE_FILES = (*TOKENIZER_FILES, "README.md")
# Files the exported folder holds; anything else is refused on the Mac.
EXPORT_FILES = (
    "model.safetensors",
    "config.json",
    "generation_config.json",
    *UNCHANGED_BASE_FILES,
    "NOTICE.txt",
)
EOS_TOKEN = "<|endoftext|>"
EOS_ID = 0
VOCAB_SIZE = 49152

# Only colab dependency beyond the preinstalled torch; same pin as the Zenz
# notebook. tokenizers and safetensors come with it.
PINNED_PACKAGES = ("transformers==5.25.1",)

# Colab ships the `kernels` package, with which transformers 5.x fetches GPU
# kernels (for example rotary embeddings) from the Hugging Face Hub at run
# time. This notebook downloads only pinned files, so those are switched off;
# set before transformers is imported, and again in the notebook's first cell.
os.environ.setdefault("USE_HUB_KERNELS", "NO")
# Less fragmentation of GPU memory between the training and evaluation shapes.
os.environ.setdefault("PYTORCH_CUDA_ALLOC_CONF", "expandable_segments:True")

USER_AGENT = "oshiruko-english-papers/1"


# ---------------------------------------------------------------------------
# Downloads
# ---------------------------------------------------------------------------


def dataset_url(path: str) -> str:
    """URL of a pinned peS2o *train* file. Every other path is refused."""
    if path not in PES2O_TRAIN_FILES:
        raise ValueError(f"not a pinned peS2o v2 train file: {path!r}")
    return f"https://huggingface.co/datasets/{PES2O_REPO}/resolve/{PES2O_REVISION}/{path}"


def general_url(path: str) -> str:
    """URL of a pinned FineWeb-Edu file. Every other path is refused."""
    if path not in FINEWEB_FILES:
        raise ValueError(f"not a pinned FineWeb-Edu file: {path!r}")
    return f"https://huggingface.co/datasets/{FINEWEB_REPO}/resolve/{FINEWEB_REVISION}/{path}"


def base_url(name: str) -> str:
    if name not in BASE_FILES:
        raise ValueError(f"not a pinned SmolLM2 file: {name!r}")
    return f"https://huggingface.co/{BASE_REPO}/resolve/{BASE_REVISION}/{name}"


def sha256_file(path: Path, chunk: int = 8 << 20) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            block = f.read(chunk)
            if not block:
                return digest.hexdigest()
            digest.update(block)


class HashMismatchError(RuntimeError):
    pass


def download_file(
    url: str,
    dest: Path,
    sha256: str,
    size: int | None = None,
    *,
    opener: Callable[..., Any] = urllib.request.urlopen,
    log: Callable[[str], None] = print,
    chunk: int = 8 << 20,
) -> Path:
    """Downloads `url` to `dest` without any account, resuming a `.part` file.

    The file is hashed while it is written; it is renamed into place only when
    its SHA-256 (and size, if given) match. A file already in place is hashed
    again and kept only if it matches.
    """
    dest = Path(dest)
    dest.parent.mkdir(parents=True, exist_ok=True)
    if dest.is_file():
        if sha256_file(dest) == sha256:
            log(f"  ok (already there) {dest.name}")
            return dest
        dest.unlink()
    part = dest.with_name(dest.name + ".part")
    digest = hashlib.sha256()
    have = 0
    if part.is_file():
        with open(part, "rb") as f:
            while True:
                block = f.read(chunk)
                if not block:
                    break
                digest.update(block)
                have += len(block)
        if size is not None and have > size:
            part.unlink()
            digest, have = hashlib.sha256(), 0
    headers = {"User-Agent": USER_AGENT}
    if have:
        headers["Range"] = f"bytes={have}-"
    request = urllib.request.Request(url, headers=headers)
    started = time.monotonic()
    last_report = started
    with opener(request, timeout=60) as response:
        status = getattr(response, "status", 200)
        if have and status != 206:
            # The server ignored the range: start again.
            digest, have = hashlib.sha256(), 0
            mode = "wb"
        else:
            mode = "ab" if have else "wb"
        with open(part, mode) as out:
            while True:
                block = response.read(chunk)
                if not block:
                    break
                out.write(block)
                digest.update(block)
                have += len(block)
                now = time.monotonic()
                if size and now - last_report > 30:
                    rate = have / max(now - started, 1e-6) / 1e6
                    log(f"  {dest.name}: {have / size:.0%} ({rate:.0f} MB/s)")
                    last_report = now
    if size is not None and have != size:
        raise HashMismatchError(f"{dest.name}: got {have} bytes, expected {size}")
    if digest.hexdigest() != sha256:
        part.unlink()
        raise HashMismatchError(
            f"{dest.name}: SHA-256 {digest.hexdigest()} does not match the pinned {sha256}"
        )
    os.replace(part, dest)
    log(f"  ok {dest.name} ({have / 1e6:.0f} MB, SHA-256 checked)")
    return dest


def download_base_model(dest_dir: Path, **kwargs: Any) -> Path:
    """Pinned SmolLM2-135M files, each checked by SHA-256. Folder name fixed."""
    dest_dir = Path(dest_dir)
    for name, sha in BASE_FILES.items():
        download_file(base_url(name), dest_dir / name, sha, **kwargs)
    return dest_dir


def verify_base_model(base_dir: Path) -> None:
    for name, sha in BASE_FILES.items():
        got = sha256_file(Path(base_dir) / name)
        if got != sha:
            raise HashMismatchError(f"{name}: SHA-256 {got} is not the pinned {sha}")


def download_pes2o(paths: Sequence[str], dest_dir: Path, **kwargs: Any) -> list[Path]:
    out = []
    for path in paths:
        size, sha = PES2O_TRAIN_FILES.get(path, (None, None))
        url = dataset_url(path)  # refuses anything but train files
        out.append(download_file(url, Path(dest_dir) / Path(path).name, sha, size, **kwargs))
    return out


def download_general(paths: Sequence[str], dest_dir: Path, **kwargs: Any) -> list[Path]:
    out = []
    for path in paths:
        url = general_url(path)  # refuses anything but the pinned files
        size, sha = FINEWEB_FILES[path]
        out.append(download_file(url, Path(dest_dir) / ("fineweb-edu-" + Path(path).name), sha, size, **kwargs))
    return out


# ---------------------------------------------------------------------------
# Cleaning
# ---------------------------------------------------------------------------

_WS_RE = re.compile(r"\s+")
_NUM_CITATION_RE = re.compile(r"(?<=\S)\s?\[\s*\d{1,3}(?:\s*[-\u2013,;]\s*\d{1,3})*\s*\]")
_PAREN_CITATION_RE = re.compile(r"(?<=\S)\s?\(\s*\d{1,3}(?:\s*[-\u2013,;]\s*\d{1,3})*\s*\)")
# Footnote numbers left after a sentence: "the extremities. 1,2 It begins".
_FOOTNOTE_RE = re.compile(r"(?<=[.!?])\s+\d{1,3}(?:\s*[-\u2013,]\s*\d{1,3})*(?=\s+[A-Z])")
_INITIALS_RE = re.compile(r"\b[A-Z][a-z]?\.\s?[A-Z]?\.?")
_LATEX_RE = re.compile(r"\\[A-Za-z]{2,}|\$[^$\n]{1,300}\$|\\[\[\(\]\)]|\{\\|\^\{|_\{")
_YEAR_RE = re.compile(r"\b(?:19|20)\d\d[a-z]?\b")
_REF_ENTRY_RE = re.compile(r"^\s*(?:\[\d{1,3}\]|\d{1,3}\.)\s+[A-Z]")
_LINK_RE = re.compile(r"\bdoi\s*[:.]|https?://|www\.|\barxiv\s*:", re.IGNORECASE)

# Section headings whose whole section is dropped.
_DROP_SECTION_RE = re.compile(
    r"^(?:\d+(?:\.\d+)*\.?\s+)?(?:references?|bibliography|literature cited|works cited|"
    r"acknowledge?ments?|funding(?: information)?|conflicts? of interests?|competing interests?|"
    r"declaration of (?:competing )?interests?|author contributions?|data availability(?: statement)?|"
    r"supplementary (?:material|information|data)|abbreviations|ethics statement|"
    r"disclosure(?: statement)?|notes)\s*:?$",
    re.IGNORECASE,
)

# Common English function words for the language check.
_ENGLISH_WORDS = frozenset(
    "the of and to in a is that for with as on are by this be was were from at an "
    "or it which we these their has have not between can also than been our its "
    "but more such may two using used both into".split()
)

MIN_PARAGRAPH_WORDS = 8
MIN_DOC_WORDS = {"s2orc": 300, "s2ag": 60}
MIN_ENGLISH_SHARE = 0.15
MIN_ASCII_LETTER_SHARE = 0.95


def normalize_space(text: str) -> str:
    return _WS_RE.sub(" ", text).strip()


def paragraph_hash(paragraph: str) -> str:
    """Short hash of a cleaned paragraph, for the held-out test documents."""
    key = normalize_space(paragraph).lower()
    return hashlib.sha256(key.encode("utf-8")).hexdigest()[:16]


def is_heading(line: str) -> bool:
    words = line.split()
    return 0 < len(words) <= 14 and not line.rstrip().endswith((".", "?", "!", ":", ";"))


def paragraph_problem(paragraph: str) -> str | None:
    """Why a cleaned paragraph is dropped, or None to keep it."""
    words = paragraph.split()
    if len(words) < MIN_PARAGRAPH_WORDS:
        return "short"
    if _LATEX_RE.search(paragraph):
        return "latex"
    if _REF_ENTRY_RE.match(paragraph) and _YEAR_RE.search(paragraph):
        return "reference"
    if _LINK_RE.search(paragraph) and len(_YEAR_RE.findall(paragraph)) >= 1 and len(words) < 80:
        return "reference"
    if len(_YEAR_RE.findall(paragraph)) >= 3 and paragraph.count(",") > 0.25 * len(words):
        return "reference"
    if len(_INITIALS_RE.findall(paragraph)) >= max(4, len(words) // 8):
        return "names"
    numeric = sum(1 for w in words if any(c.isdigit() for c in w) and not re.search(r"[A-Za-z]{3}", w))
    if numeric >= 0.25 * len(words):
        return "numbers"
    chars = [c for c in paragraph if not c.isspace()]
    letters = sum(1 for c in chars if c.isalpha())
    if letters < 0.7 * len(chars):
        return "numbers"
    return None


def clean_paragraph(paragraph: str) -> str:
    paragraph = _NUM_CITATION_RE.sub("", paragraph)
    paragraph = _PAREN_CITATION_RE.sub("", paragraph)
    paragraph = _FOOTNOTE_RE.sub("", paragraph)
    # Same as the app: "<|" never reaches the model as a special token.
    paragraph = paragraph.replace("<|", "< ")
    paragraph = "".join(" " if (ord(c) < 0x20 or ord(c) == 0x7F) else c for c in paragraph)
    paragraph = normalize_space(paragraph)
    paragraph = re.sub(r"\s+([,.;:)])", r"\1", paragraph)
    return paragraph


@dataclass
class CleanResult:
    text: str | None
    reason: str | None  # why the whole document was dropped
    paragraphs: list[str] = field(default_factory=list)
    dropped: dict[str, int] = field(default_factory=dict)


def source_kind(source: str) -> str:
    return "s2orc" if source.startswith("s2orc") else "s2ag"


def clean_document(text: str, source: str) -> CleanResult:
    """Cleans one peS2o document; paragraphs are joined by newlines."""
    kind = source_kind(source)
    kept: list[str] = []
    dropped: dict[str, int] = {}
    for section in re.split(r"\n\s*\n", text):
        lines = [line.strip() for line in section.split("\n") if line.strip()]
        if not lines:
            continue
        if is_heading(lines[0]):
            if _DROP_SECTION_RE.match(lines[0].strip()):
                dropped["section"] = dropped.get("section", 0) + 1
                continue
            lines = lines[1:]
            dropped["heading"] = dropped.get("heading", 0) + 1
        for line in lines:
            paragraph = clean_paragraph(line)
            problem = paragraph_problem(paragraph)
            if problem:
                dropped[problem] = dropped.get(problem, 0) + 1
                continue
            kept.append(paragraph)
    words = [w for p in kept for w in p.split()]
    if len(words) < MIN_DOC_WORDS[kind]:
        return CleanResult(None, "short", kept, dropped)
    english = sum(1 for w in words if w.lower().strip(".,;:()") in _ENGLISH_WORDS)
    letters = [c for p in kept for c in p if c.isalpha()]
    ascii_letters = sum(1 for c in letters if c.isascii())
    if english < MIN_ENGLISH_SHARE * len(words) or ascii_letters < MIN_ASCII_LETTER_SHARE * len(letters):
        return CleanResult(None, "language", kept, dropped)
    return CleanResult("\n".join(kept), None, kept, dropped)


MIN_GENERAL_WORDS = 50
_CONTROL_RE = re.compile(r"[\x00-\x08\x0b-\x1f\x7f]")


def clean_general(text: str) -> CleanResult:
    """Light cleaning of a general English web page (FineWeb-Edu is already
    filtered and deduplicated): control characters and "<|" go, spaces are
    normalised per line, empty lines are dropped, and so is a page with fewer
    than MIN_GENERAL_WORDS words."""
    kept = []
    for line in text.split("\n"):
        line = normalize_space(_CONTROL_RE.sub(" ", line.replace("<|", "< ")))
        if line:
            kept.append(line)
    if sum(len(line.split()) for line in kept) < MIN_GENERAL_WORDS:
        return CleanResult(None, "short", kept, {})
    return CleanResult("\n".join(kept), None, kept, {})


# ---------------------------------------------------------------------------
# Computer science filter
# ---------------------------------------------------------------------------
#
# peS2o has no subject labels, so papers are classified by their title and
# the start of the abstract (the first CS_HEAD_CHARS characters of the text)
# with weighted keyword lists: each distinct strong computing term counts 4,
# each distinct weak one 1, each distinct term of other fields (medicine,
# biology, materials, physics, social science) -1.5, at most 6 distinct
# terms per list, and terms in the title count once more (at most 2).
# "Computer science" here means the paper's main contribution is computing:
# algorithms, machine learning and AI (also applied, when the paper is about
# the model), software, systems, networks and security, HCI, data systems,
# vision, language processing, robotics, computer architecture, theory.
# Tuned on 152 hand-labelled peS2o v2 validation papers; measured on 240
# other hand-labelled ones (see docs/english_papers_colab.md).

CS_HEAD_CHARS = 2000
# Training data: precision about 0.85, recall about 0.8 (measured).
CS_THRESHOLD = 14.0
# Test set: no false positives among the labelled papers; titles checked by hand.
CS_TEST_THRESHOLD = 26.0
CS_FILTER_VERSION = 1

_CS_STRONG = (
    r"neural|deep learning|machine learning|reinforcement learning|representation learning|meta-learning|"
    r"contrastive learning|self-supervised|semi-supervised|unsupervised learning|supervised learning|"
    r"transfer learning|federated learning|multi-task learning|few-shot|zero-shot|"
    r"convolution\w*|transformer-based|self-attention|attention mechanism|sparse attention|"
    r"natural language processing|\bNLP\b|computer vision|language models?|\bLLMs?\b|\bBERT\b|\bGPT\b|"
    r"\bLSTM\b|\bRNNs?\b|\bCNNs?\b|\bGANs?\b|generative adversarial|autoencoders?|auto-encoders?|"
    r"diffusion models?|generative models?|siamese|end-to-end|pre-?trained|fine-tun\w+|"
    r"software|compilers?|programming|source code|operating systems?|"
    r"distributed systems?|cloud computing|edge computing|fog computing|high performance comput\w+|\bHPC\b|"
    r"blockchains?|smart contracts?|cryptograph\w*|encryption|cyber-?\w*|malware|intrusion detection|"
    r"internet of things|internet-of-things|\bIoT\b|databases?|\bSQL\b|quer(?:y|ies)|data mining|big data|"
    r"\bGPUs?\b|\bFPGAs?\b|human-computer interaction|user interfaces?|user experience|"
    r"recommend(?:er|ation) systems?|object detection|semantic segmentation|image segmentation|"
    r"image classification|image coding|video coding|codecs?|"
    r"computational complexity|NP-hard|polynomial[- ]time|approximation algorithms?|"
    r"artificial intelligence|\bAI\b|chatbots?|robot\w*|multi-agent|agents?\b|"
    r"software-defined|\bSDN\b|virtual machines?|microservices?|content delivery|"
    r"sensor networks?|network protocols?|routing|jamming|"
    r"algorithms?|computing|computer|computational|classifiers?|"
    r"datasets?|benchmarks?|state-of-the-art|embeddings?|feature extraction|"
    r"support vector|random forests?|\bSVM\b|XGBoost|metaheuristic|genetic algorithm|optimization algorithm"
)
_CS_WEAK = (
    r"web\b|online|mobile app\w*|smartphones?|digital|automat\w+|"
    r"simulat\w+|framework|architecture|implementation|open-source|\bAPIs?\b|latency|throughput|"
    r"scalab\w+|privacy|security|attacks?|wireless|\b[56]G\b|networks?|learn\w*|model\w*|"
    r"accuracy|prediction|detection|classification|optimi[sz]\w+|images?|video|text\b|graphs?\b|data\b"
)
_CS_OTHER_FIELDS = (
    r"patients?|clinical|clinicians?|hospital\w*|surg\w+|therap\w+|"
    r"tumou?rs?|cancer|carcinoma|disease|syndrome|infection|mortality|"
    r"cells?\b|proteins?|genes?\b|genom\w+|mice|rats?\b|species|plants?\b|soil|crops?\b|farm\w*|"
    r"pregnan\w+|children|adolescents?|students?|teachers?|nurses?|health\w*|"
    r"alloys?|concrete|steel|polymers?|catalys\w+|spectroscop\w+|optical|photonic|laser|"
    r"quantum|magnetic|plasma|fluid|thermal|"
    r"COVID-19|SARS-CoV-2|policy|economic\w*|social|survey|participants?|questionnaire"
)
# Matched on lowercased text and only at the start of a word (about ten times
# faster than case-insensitive matching anywhere).
_CS_LISTS = tuple(
    (weight, re.compile(r"\b(?:" + pattern.lower() + ")"))
    for weight, pattern in ((4.0, _CS_STRONG), (1.0, _CS_WEAK), (-1.5, _CS_OTHER_FIELDS))
)
_CS_MAX_TERMS = 6
_CS_MAX_TITLE_TERMS = 2


def cs_score(text: str) -> float:
    """Keyword score of a peS2o document (title on the first line, then the
    abstract); higher means more likely computer science."""
    head = text[:CS_HEAD_CHARS].lower()
    title = head.split("\n", 1)[0]
    score = 0.0
    for weight, pattern in _CS_LISTS:
        terms = len(set(pattern.findall(head)))
        title_terms = len(set(pattern.findall(title)))
        score += weight * (min(terms, _CS_MAX_TERMS) + min(title_terms, _CS_MAX_TITLE_TERMS))
    return score


def is_cs(text: str, threshold: float = CS_THRESHOLD) -> bool:
    return cs_score(text) >= threshold


# ---------------------------------------------------------------------------
# Held-out test documents
# ---------------------------------------------------------------------------


@dataclass(frozen=True)
class Heldout:
    ids: frozenset[str]
    hashes: frozenset[str]

    def matches(self, doc_id: str, paragraphs: Iterable[str]) -> bool:
        return doc_id in self.ids or any(paragraph_hash(p) in self.hashes for p in paragraphs)


def load_heldout(path: Path = HELDOUT_PATH) -> Heldout:
    ids, hashes = set(), set()
    with open(path, encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            doc_id, digest = line.rstrip("\n").split("\t")
            ids.add(doc_id)
            hashes.add(digest)
    return Heldout(frozenset(ids), frozenset(hashes))


# ---------------------------------------------------------------------------
# Sampling and tokenizing
# ---------------------------------------------------------------------------


def bucket(*parts: object) -> float:
    """Deterministic number in [0, 1) for the given parts."""
    key = ":".join(str(p) for p in parts).encode("utf-8")
    return int(hashlib.sha256(key).hexdigest()[:13], 16) / float(16**13)


def iter_jsonl_lines(path: Path) -> Iterator[tuple[int, str]]:
    opener = gzip.open if str(path).endswith(".gz") else open
    with opener(path, "rt", encoding="utf-8") as f:
        for number, line in enumerate(f):
            yield number, line


def iter_sampled_docs(paths: Sequence[Path], *, seed: int, rate: float) -> Iterator[dict]:
    """Documents spread through the files: pass p keeps lines whose bucket is
    in [p*rate, (p+1)*rate), so later passes only add new documents."""
    rate = min(max(rate, 1e-6), 1.0)
    passes = math.ceil(1.0 / rate)
    for p in range(passes):
        low, high = p * rate, min((p + 1) * rate, 1.0)
        for path in paths:
            name = Path(path).name
            for number, line in iter_jsonl_lines(Path(path)):
                if low <= bucket(seed, name, number) < high:
                    try:
                        yield json.loads(line)
                    except json.JSONDecodeError:
                        continue


def _parquet_text_batches(path: Path, batch_rows: int = 1024) -> Iterator[list[str]]:
    """The text column in small batches, so Colab's memory stays low."""
    import pyarrow.parquet as pq

    parquet = pq.ParquetFile(path)
    for batch in parquet.iter_batches(batch_size=batch_rows, columns=["text"]):
        yield [str(t) for t in batch.column(0).to_pylist()]


def iter_parquet_docs(
    paths: Sequence[Path],
    *,
    seed: int,
    rate: float,
    read_batches: Callable[[Path], Iterator[list[str]]] = _parquet_text_batches,
) -> Iterator[dict]:
    """General English pages spread through the parquet files, sampled by
    row number like iter_sampled_docs."""
    rate = min(max(rate, 1e-6), 1.0)
    passes = math.ceil(1.0 / rate)
    for p in range(passes):
        low, high = p * rate, min((p + 1) * rate, 1.0)
        for path in paths:
            name = Path(path).name
            number = 0
            for texts in read_batches(Path(path)):
                for text in texts:
                    if low <= bucket(seed, name, number) < high:
                        yield {"id": f"{name}:{number}", "source": GENERAL_SOURCE, "text": text}
                    number += 1


def sample_rate(needed_tokens: float, tokens_per_file: float, n_files: int, margin: float = 1.5) -> float:
    return min(1.0, margin * needed_tokens / max(tokens_per_file * n_files, 1.0))


@dataclass
class PrepStats:
    docs_read: int = 0
    docs_train: int = 0
    docs_val: int = 0
    docs_heldout: int = 0
    docs_dropped: dict[str, int] = field(default_factory=dict)
    paragraphs_dropped: dict[str, int] = field(default_factory=dict)
    tokens_by_stream: dict[str, int] = field(default_factory=dict)
    docs_read_by_stream: dict[str, int] = field(default_factory=dict)
    not_cs_by_stream: dict[str, int] = field(default_factory=dict)
    train_tokens: int = 0
    val_tokens: int = 0
    exhausted: list[str] = field(default_factory=list)


def is_val_doc(doc_id: str, seed: int, val_share: float) -> bool:
    return bucket("val", seed, doc_id) < val_share


@dataclass
class Stream:
    """Documents of one kind and their share of the train tokens."""
    docs: Iterator[dict]
    share: float
    cs_only: bool = False  # keep only papers the computer science filter accepts
    general: bool = False  # general English: light cleaning, never validation


def prepare_tokens(
    streams: dict[str, Stream],
    encode_batch: Callable[[list[str]], list[list[int]]],
    out_dir: Path,
    *,
    target_tokens: int,
    val_tokens: int,
    heldout: Heldout,
    seed: int,
    val_share: float = 0.01,
    batch_docs: int = 64,
    log: Callable[[str], None] = print,
) -> dict:
    """Writes train.bin and val.bin (uint16 tokens, each document starts with
    <|endoftext|>, as the app's prompts do) and returns the data manifest.

    `streams` maps a name to its documents and share of the train tokens.
    A paper goes wholly to train or wholly to validation, by its id; general
    English only goes to train, so the validation loss is on papers alone.
    """
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    stats = PrepStats(tokens_by_stream={name: 0 for name in streams},
                      docs_read_by_stream={name: 0 for name in streams},
                      not_cs_by_stream={name: 0 for name in streams if streams[name].cs_only})
    shares = {name: s.share for name, s in streams.items()}
    iters = {name: iter(s.docs) for name, s in streams.items()}
    started = time.monotonic()
    last_log = started
    with open(out_dir / "train.bin.part", "wb") as train_f, open(out_dir / "val.bin.part", "wb") as val_f:
        while stats.train_tokens < target_tokens and iters:
            # The stream furthest below its share goes next.
            name = min(iters, key=lambda n: stats.tokens_by_stream[n] / max(shares[n], 1e-9))
            stream = streams[name]
            texts: list[str] = []
            ids: list[str] = []
            for doc in iters[name]:
                stats.docs_read += 1
                stats.docs_read_by_stream[name] += 1
                raw = str(doc.get("text", ""))
                if stream.cs_only and not is_cs(raw):
                    stats.not_cs_by_stream[name] += 1
                    continue
                if stream.general:
                    result = clean_general(raw)
                else:
                    result = clean_document(raw, str(doc.get("source", "")))
                for reason, count in result.dropped.items():
                    stats.paragraphs_dropped[reason] = stats.paragraphs_dropped.get(reason, 0) + count
                doc_id = str(doc.get("id", ""))
                if not stream.general and heldout.matches(doc_id, result.paragraphs):
                    stats.docs_heldout += 1
                    continue
                if result.text is None:
                    stats.docs_dropped[result.reason or "?"] = stats.docs_dropped.get(result.reason or "?", 0) + 1
                    continue
                texts.append(result.text)
                ids.append(doc_id)
                if len(texts) >= batch_docs:
                    break
            else:
                stats.exhausted.append(name)
                del iters[name]
            if not texts:
                continue
            for doc_id, tokens in zip(ids, encode_batch(texts)):
                if tokens and max(tokens) >= 65536:
                    raise ValueError("token id does not fit in uint16")
                data = array("H", [EOS_ID, *tokens])
                if not stream.general and is_val_doc(doc_id, seed, val_share):
                    if stats.val_tokens < val_tokens:
                        val_f.write(data.tobytes())
                        stats.val_tokens += len(data)
                        stats.docs_val += 1
                    continue  # never moved to train
                if stats.train_tokens >= target_tokens:
                    continue
                train_f.write(data.tobytes())
                stats.train_tokens += len(data)
                stats.tokens_by_stream[name] += len(data)
                stats.docs_train += 1
            now = time.monotonic()
            if now - last_log > 60:
                rate = stats.train_tokens / max(now - started, 1e-6)
                left = (target_tokens - stats.train_tokens) / max(rate, 1e-6)
                log(f"  {stats.train_tokens / 1e6:.1f}M / {target_tokens / 1e6:.0f}M tokens, "
                    f"{rate / 1e3:.0f}k tokens/s, about {left / 60:.0f} min left")
                last_log = now
    os.replace(out_dir / "train.bin.part", out_dir / "train.bin")
    os.replace(out_dir / "val.bin.part", out_dir / "val.bin")
    if stats.train_tokens < target_tokens:
        log(f"WARNING: only {stats.train_tokens:,} train tokens; the files ran out before {target_tokens:,}.")
    manifest = {
        "format": DATA_MANIFEST_FORMAT,
        "seed": seed,
        "target_tokens": target_tokens,
        "val_share": val_share,
        "stats": asdict(stats),
        "train_bin_sha256": sha256_file(out_dir / "train.bin"),
        "val_bin_sha256": sha256_file(out_dir / "val.bin"),
        "seconds": round(time.monotonic() - started, 1),
    }
    return manifest


def describe_prep(manifest: dict) -> str:
    s = manifest["stats"]
    lines = [
        f"train tokens: {s['train_tokens']:,} from {s['docs_train']:,} documents",
        f"validation tokens: {s['val_tokens']:,} from {s['docs_val']:,} documents",
        f"tokens by source: {s['tokens_by_stream']}",
        f"documents read: {s['docs_read']:,}; dropped: {s['docs_dropped']}; "
        f"held-out test documents dropped: {s['docs_heldout']}",
        f"paragraphs dropped: {s['paragraphs_dropped']}",
    ]
    for name, rejected in s.get("not_cs_by_stream", {}).items():
        read = s["docs_read_by_stream"][name]
        lines.append(f"{name}: {read - rejected:,} of {read:,} papers read passed the computer science filter "
                     f"({(read - rejected) / max(read, 1):.1%})")
    return "\n".join(lines)


CLEANING_VERSION = 2


def data_key(*, files: Sequence[str], fulltext_share: float, target_tokens: int, val_tokens: int,
             seed: int, general_files: Sequence[str] = (), general_share: float = 0.0,
             cs_only: bool = False) -> str:
    """Identifies prepared data, so a run after a disconnect reuses it."""
    payload = {
        "files": list(files),
        "fulltext_share": fulltext_share,
        "target_tokens": target_tokens,
        "val_tokens": val_tokens,
        "seed": seed,
        "revision": PES2O_REVISION,
        "heldout": sha256_file(HELDOUT_PATH),
        "cleaning": CLEANING_VERSION,
        "general_files": list(general_files),
        "general_share": general_share,
        "general_revision": FINEWEB_REVISION,
        "cs_only": cs_only,
        "cs_filter": [CS_FILTER_VERSION, CS_THRESHOLD] if cs_only else None,
    }
    return hashlib.sha256(json.dumps(payload, sort_keys=True).encode()).hexdigest()


# Measured share of papers the filter accepts, in the peS2o v2 validation
# files (papers from 2022-12 on); used to pick the sampling rate.
EST_CS_SHARE_FULLTEXT = 0.11
EST_CS_SHARE_ABSTRACTS = 0.075


def stream_shares(fulltext_share: float, general_share: float) -> dict[str, float]:
    """Share of the train tokens per stream: papers (full text and
    abstracts) and general English."""
    if not 0.0 <= general_share < 1.0 or not 0.0 <= fulltext_share <= 1.0:
        raise ValueError("shares must be between 0 and 1 (general below 1)")
    papers = 1.0 - general_share
    shares = {"full text": papers * fulltext_share, "abstracts": papers * (1.0 - fulltext_share),
              "general": general_share}
    return {name: share for name, share in shares.items() if share > 0}


def prepare_or_reuse_data(
    *,
    drive_data_dir: Path,
    local_data_dir: Path,
    download_dir: Path,
    base_dir: Path,
    fulltext_files: Sequence[str],
    abstract_files: Sequence[str],
    fulltext_share: float,
    target_tokens: int,
    val_tokens: int,
    seed: int,
    general_files: Sequence[str] = (),
    general_share: float = 0.0,
    cs_only: bool = False,
    log: Callable[[str], None] = print,
) -> dict:
    """Prepared tokens in local_data_dir, taken from Drive when an earlier
    session made them with the same settings; otherwise downloads the pinned
    files, prepares the tokens and copies them to Drive.

    With cs_only, only papers the computer science filter accepts are used;
    general_share of the tokens come from general_files (FineWeb-Edu)."""
    for path in (*fulltext_files, *abstract_files):
        dataset_url(path)  # refuses anything but pinned train files
    for path in general_files:
        general_url(path)  # refuses anything but the pinned files
    shares = stream_shares(fulltext_share, general_share if general_files else 0.0)
    key = data_key(files=[*fulltext_files, *abstract_files], fulltext_share=fulltext_share,
                   target_tokens=target_tokens, val_tokens=val_tokens, seed=seed,
                   general_files=general_files, general_share=shares.get("general", 0.0), cs_only=cs_only)
    drive_data_dir, local_data_dir = Path(drive_data_dir), Path(local_data_dir)
    local_data_dir.mkdir(parents=True, exist_ok=True)
    drive_manifest = drive_data_dir / "data_manifest.json"
    if drive_manifest.is_file():
        manifest = json.loads(drive_manifest.read_text())
        if manifest.get("key") == key:
            for name, sha_key in (("train.bin", "train_bin_sha256"), ("val.bin", "val_bin_sha256")):
                local = local_data_dir / name
                if not (local.is_file() and sha256_file(local) == manifest[sha_key]):
                    shutil.copyfile(drive_data_dir / name, local)
                    if sha256_file(local) != manifest[sha_key]:
                        raise HashMismatchError(f"{name} on Drive is damaged; delete {drive_data_dir}")
            log("Reusing the prepared data from Drive.")
            return manifest
        log("Prepared data on Drive was made with other settings; preparing again.")

    from transformers import AutoTokenizer
    tokenizer = AutoTokenizer.from_pretrained(str(base_dir))
    if tokenizer.convert_tokens_to_ids(EOS_TOKEN) != EOS_ID:
        raise RuntimeError("unexpected tokenizer: <|endoftext|> is not id 0")

    def encode(texts: list[str]) -> list[list[int]]:
        return tokenizer(texts, add_special_tokens=False)["input_ids"]

    log("Downloading the pinned peS2o train files (SHA-256 checked) ...")
    full = download_pes2o(fulltext_files, download_dir, log=log)
    abstracts = download_pes2o(abstract_files, download_dir, log=log)
    general = []
    if "general" in shares:
        log("Downloading the pinned FineWeb-Edu file (SHA-256 checked) ...")
        general = download_general(general_files, download_dir, log=log)
    # The sampling rate allows for the papers the filter leaves out.
    cs_full = EST_CS_SHARE_FULLTEXT if cs_only else 1.0
    cs_abstracts = EST_CS_SHARE_ABSTRACTS if cs_only else 1.0
    prefix = "cs " if cs_only else ""
    streams: dict[str, Stream] = {}
    if full and "full text" in shares:
        rate = sample_rate(target_tokens * shares["full text"], EST_TOKENS_PER_FULLTEXT_FILE * cs_full, len(full))
        streams[prefix + "full text"] = Stream(iter_sampled_docs(full, seed=seed, rate=rate),
                                               shares["full text"], cs_only=cs_only)
    if abstracts and "abstracts" in shares:
        rate = sample_rate(target_tokens * shares["abstracts"], EST_TOKENS_PER_ABSTRACT_FILE * cs_abstracts,
                           len(abstracts))
        streams[prefix + "abstracts"] = Stream(iter_sampled_docs(abstracts, seed=seed, rate=rate),
                                               shares["abstracts"], cs_only=cs_only)
    if general:
        rate = sample_rate(target_tokens * shares["general"], EST_TOKENS_PER_GENERAL_FILE, len(general))
        streams["general"] = Stream(iter_parquet_docs(general, seed=seed, rate=rate), shares["general"],
                                    general=True)
    log("Cleaning, filtering and tokenizing ...")
    manifest = prepare_tokens(streams, encode, local_data_dir, target_tokens=target_tokens,
                              val_tokens=val_tokens, heldout=load_heldout(), seed=seed, log=log)
    manifest.update(key=key, files=[*fulltext_files, *abstract_files], fulltext_share=fulltext_share,
                    general_files=list(general_files) if general else [],
                    general_share=shares.get("general", 0.0), cs_only=cs_only,
                    cs_filter={"version": CS_FILTER_VERSION, "threshold": CS_THRESHOLD} if cs_only else None)
    (local_data_dir / "data_manifest.json").write_text(json.dumps(manifest, indent=1))
    drive_data_dir.mkdir(parents=True, exist_ok=True)
    for name in ("train.bin", "val.bin"):
        shutil.copyfile(local_data_dir / name, drive_data_dir / name)
    # The manifest goes last: without it the Drive copy is never reused.
    shutil.copyfile(local_data_dir / "data_manifest.json", drive_manifest)
    for path in (*full, *abstracts, *general):
        path.unlink()  # free the Colab disk; the tokens are on Drive
    return manifest


# ---------------------------------------------------------------------------
# Plans, settings and time estimates
# ---------------------------------------------------------------------------


@dataclass(frozen=True)
class TrainSetting:
    name: str
    peak_lr: float
    token_share: float  # share of the prepared train tokens that is trained on
    description: str


# Both limit forgetting of everyday English; pick one with SETTING.
SETTINGS: dict[str, TrainSetting] = {
    "low_lr": TrainSetting("low_lr", 3e-5, 1.0, "all prepared tokens at a low learning rate (3e-5)"),
    "few_tokens": TrainSetting("few_tokens", 1e-4, 0.25, "a quarter of the tokens at a usual rate (1e-4)"),
}

SEQ_LEN = 512
SEQS_PER_STEP = 128  # 65,536 tokens per optimizer step
WARMUP_SHARE = 0.02
MIN_LR_SHARE = 0.1
WEIGHT_DECAY = 0.01
GRAD_CLIP = 1.0
EVAL_EVERY_STEPS = 200
PAPER_EVAL_TOKENS = 500_000
# A checkpoint counts only if its everyday loss is at most this much (relative)
# above the base model's.
EVERYDAY_TOLERANCE = 0.01


@dataclass(frozen=True)
class GpuProfile:
    name: str
    precision: str  # "fp16" or "bf16"
    micro_batch: int
    est_tokens_per_s: float
    cu_per_hour: float  # Colab compute units, approximate
    prep_minutes: float  # download, filtering, cleaning and tokenizing 200M tokens (about 12 GB of files)


# Micro batches sized from a measured out-of-memory on a T4 (14.5 GB): 16
# sequences of 512 tokens needed about 13 GB (the 49,152-word output layer is
# most of it), so about 0.7 GB per sequence plus about 2 GB for the model and
# optimizer. Each profile keeps about half of its GPU free. Training results do
# not depend on the micro batch (gradient accumulation keeps SEQS_PER_STEP).
GPU_PROFILES: dict[str, GpuProfile] = {
    "T4": GpuProfile("T4", "fp16", 8, 18_000, 1.2, 50),
    "L4": GpuProfile("L4", "bf16", 16, 40_000, 1.8, 40),
    "A100": GpuProfile("A100", "bf16", 32, 100_000, 5.4, 35),
}


def detect_gpu(device_name: str, bf16_supported: bool) -> GpuProfile:
    upper = device_name.upper()
    for key in ("A100", "L4", "T4"):
        if key in upper:
            return GPU_PROFILES[key]
    if bf16_supported:
        return GpuProfile(device_name, "bf16", 16, 40_000, 0.0, 40)
    return GpuProfile(device_name, "fp16", 8, 18_000, 0.0, 50)


@dataclass(frozen=True)
class RunPlan:
    n_seqs: int
    used_seqs: int
    total_steps: int
    tokens_trained: int
    warmup_steps: int


def plan_run(train_tokens: int, setting: TrainSetting, seq_len: int = SEQ_LEN,
             seqs_per_step: int = SEQS_PER_STEP, max_steps: int | None = None) -> RunPlan:
    n_seqs = train_tokens // seq_len
    used = int(n_seqs * setting.token_share)
    steps = used // seqs_per_step
    if max_steps is not None:
        steps = min(steps, max_steps)
    if steps < 1:
        raise ValueError(f"too few tokens for one step: {train_tokens}")
    return RunPlan(n_seqs, steps * seqs_per_step, steps, steps * seqs_per_step * seq_len,
                   max(1, int(steps * WARMUP_SHARE)))


def lr_factor(step: int, total_steps: int, warmup_steps: int) -> float:
    """Linear warm-up, then cosine down to MIN_LR_SHARE of the peak."""
    if step < warmup_steps:
        return (step + 1) / warmup_steps
    progress = min(1.0, (step - warmup_steps) / max(1, total_steps - warmup_steps))
    return MIN_LR_SHARE + (1 - MIN_LR_SHARE) * 0.5 * (1 + math.cos(math.pi * progress))


def estimate_table(target_tokens: int) -> str:
    """Hours and compute units per GPU and setting, before anything runs."""
    rows = ["GPU   setting      train tokens  data prep  training  total    compute units"]
    for gpu in GPU_PROFILES.values():
        for setting in SETTINGS.values():
            tokens = target_tokens * setting.token_share
            train_h = tokens / gpu.est_tokens_per_s / 3600 * 1.05  # + evaluations
            prep_h = gpu.prep_minutes / 60 * target_tokens / 200e6
            total = train_h + prep_h
            rows.append(
                f"{gpu.name:<5} {setting.name:<12} {tokens / 1e6:>8.0f}M     {prep_h * 60:>5.0f} min  "
                f"{train_h:>5.1f} h   {total:>4.1f} h   about {total * gpu.cu_per_hour:.1f}"
            )
    rows.append("Estimates; the notebook prints the measured speed and time left after the first steps.")
    rows.append("Compute units per hour are approximate (T4 ~1.2, L4 ~1.8, A100 ~5.4); Colab shows the real rate.")
    return "\n".join(rows)


def choose_best(history: Sequence[dict], base: dict, tolerance: float = EVERYDAY_TOLERANCE) -> dict | None:
    """The checkpoint to export: lowest paper loss among those whose everyday
    loss stays within `tolerance` of the base model's; if none does, the one
    with the lowest everyday loss (marked guard_failed)."""
    trained = [h for h in history if h["step"] > 0]
    if not trained:
        return None
    limit = base["everyday_loss"] * (1 + tolerance)
    eligible = [h for h in trained if h["everyday_loss"] <= limit]
    if eligible:
        return dict(min(eligible, key=lambda h: (h["paper_loss"], h["step"])), guard_failed=False)
    return dict(min(trained, key=lambda h: (h["everyday_loss"], h["step"])), guard_failed=True)


def run_fingerprint(data_manifest: dict, setting: TrainSetting, plan: RunPlan, seed: int) -> str:
    payload = {
        "base": BASE_REVISION,
        "data": [data_manifest["train_bin_sha256"], data_manifest["val_bin_sha256"]],
        "setting": asdict(setting),
        "plan": asdict(plan),
        "seed": seed,
        "seq_len": SEQ_LEN,
        "seqs_per_step": SEQS_PER_STEP,
        "everyday_dev": sha256_file(EVERYDAY_DEV_PATH),
    }
    return hashlib.sha256(json.dumps(payload, sort_keys=True).encode()).hexdigest()


def load_everyday_dev(path: Path = EVERYDAY_DEV_PATH) -> list[str]:
    with open(path, encoding="utf-8") as f:
        return [line.rstrip("\n") for line in f if line.strip() and not line.startswith("#")]


# ---------------------------------------------------------------------------
# Training (torch, transformers and numpy are imported here only)
# ---------------------------------------------------------------------------


def _atomic_dir_replace(tmp: Path, final: Path) -> None:
    old = final.with_name(final.name + ".old")
    if old.exists():
        shutil.rmtree(old)
    if final.exists():
        os.replace(final, old)
    os.replace(tmp, final)
    if old.exists():
        shutil.rmtree(old)


def evaluate(model: Any, val_tokens: Any, everyday_ids: list[list[int]], *, device: str,
             precision: str, seq_len: int = SEQ_LEN, max_tokens: int = PAPER_EVAL_TOKENS,
             batch: int = 8) -> dict:
    """Mean loss per predicted token on held-out papers and on everyday lines."""
    import numpy as np
    import torch
    import torch.nn.functional as F

    dtype = {"fp16": torch.float16, "bf16": torch.bfloat16}.get(precision)
    use_amp = dtype is not None and device.startswith("cuda")

    def summed_loss(input_ids: Any, labels: Any) -> tuple[float, int]:
        with torch.autocast(device_type="cuda", dtype=dtype, enabled=use_amp):
            logits = model(input_ids=input_ids).logits
        logits = logits[:, :-1].float()
        targets = labels[:, 1:]
        loss = F.cross_entropy(logits.reshape(-1, logits.size(-1)), targets.reshape(-1),
                               ignore_index=-100, reduction="sum")
        return float(loss), int((targets != -100).sum())

    model.eval()
    total, count = 0.0, 0
    with torch.no_grad():
        n = min(len(val_tokens) // seq_len, max(1, max_tokens // seq_len))
        for start in range(0, n, batch):
            rows = [np.asarray(val_tokens[i * seq_len:(i + 1) * seq_len], dtype=np.int64)
                    for i in range(start, min(n, start + batch))]
            x = torch.from_numpy(np.stack(rows)).to(device)
            loss, k = summed_loss(x, x)
            total, count = total + loss, count + k
        paper = total / max(count, 1)
        total, count = 0.0, 0
        for start in range(0, len(everyday_ids), 32):
            chunk = [[EOS_ID, *ids] for ids in everyday_ids[start:start + 32]]
            width = max(len(c) for c in chunk)
            x = torch.full((len(chunk), width), EOS_ID, dtype=torch.long)
            y = torch.full((len(chunk), width), -100, dtype=torch.long)
            for i, c in enumerate(chunk):
                x[i, :len(c)] = torch.tensor(c)
                y[i, 1:len(c)] = torch.tensor(c[1:])
            loss, k = summed_loss(x.to(device), y.to(device))
            total, count = total + loss, count + k
        everyday = total / max(count, 1)
    model.train()
    return {"paper_loss": paper, "everyday_loss": everyday}


@dataclass
class TrainResult:
    best: dict | None
    base: dict
    history: list[dict]
    plan: RunPlan
    export_dir: Path | None


def train(
    *,
    data_dir: Path,
    data_manifest: dict,
    base_dir: Path,
    run_dir: Path,
    setting: TrainSetting,
    gpu: GpuProfile,
    device: str,
    seed: int = 1234,
    seq_len: int = SEQ_LEN,
    seqs_per_step: int = SEQS_PER_STEP,
    micro_batch: int | None = None,
    eval_every_steps: int = EVAL_EVERY_STEPS,
    paper_eval_tokens: int = PAPER_EVAL_TOKENS,
    max_steps: int | None = None,
    stop_after_steps: int | None = None,
    log: Callable[[str], None] = print,
) -> TrainResult:
    """Trains from the base model or resumes from run_dir/state.pt.

    Checkpoints (model, optimizer, scheduler, scaler, step, history) go to
    run_dir after every evaluation, written to a temporary name and renamed,
    so a disconnect loses at most one evaluation interval. The best model so
    far (choose_best) is kept in run_dir/best.
    """
    import numpy as np
    import torch
    from transformers import AutoModelForCausalLM

    run_dir = Path(run_dir)
    run_dir.mkdir(parents=True, exist_ok=True)
    tokens = np.memmap(Path(data_dir) / "train.bin", dtype=np.uint16, mode="r")
    val_tokens = np.memmap(Path(data_dir) / "val.bin", dtype=np.uint16, mode="r")
    plan = plan_run(len(tokens), setting, seq_len, seqs_per_step, max_steps)
    fingerprint = run_fingerprint(data_manifest, setting, plan, seed)
    micro = micro_batch or gpu.micro_batch
    if seqs_per_step % micro:
        raise ValueError("seqs_per_step must be a multiple of the micro batch")
    accum = seqs_per_step // micro

    from transformers import AutoTokenizer
    tokenizer = AutoTokenizer.from_pretrained(str(base_dir))
    if tokenizer.convert_tokens_to_ids(EOS_TOKEN) != EOS_ID:
        raise RuntimeError("unexpected tokenizer: <|endoftext|> is not id 0")
    everyday_ids = tokenizer(load_everyday_dev(), add_special_tokens=False)["input_ids"]

    torch.manual_seed(seed)
    generator = torch.Generator().manual_seed(seed)
    order = torch.randperm(plan.n_seqs, generator=generator)[: plan.used_seqs].numpy()

    model = AutoModelForCausalLM.from_pretrained(str(base_dir), dtype=torch.float32).to(device)
    model.config.use_cache = False
    decay = [p for n, p in model.named_parameters() if p.dim() >= 2]
    no_decay = [p for n, p in model.named_parameters() if p.dim() < 2]
    optimizer = torch.optim.AdamW(
        [{"params": decay, "weight_decay": WEIGHT_DECAY}, {"params": no_decay, "weight_decay": 0.0}],
        lr=setting.peak_lr, betas=(0.9, 0.95), eps=1e-8,
        fused=device.startswith("cuda"),
    )
    scheduler = torch.optim.lr_scheduler.LambdaLR(
        optimizer, lambda s: lr_factor(s, plan.total_steps, plan.warmup_steps))
    use_cuda = device.startswith("cuda")
    amp_dtype = torch.float16 if gpu.precision == "fp16" else torch.bfloat16
    scaler = torch.amp.GradScaler("cuda", enabled=use_cuda and gpu.precision == "fp16")

    state_path = run_dir / "state.pt"
    history: list[dict] = []
    base: dict | None = None
    step = 0
    if state_path.is_file():
        state = torch.load(state_path, map_location="cpu", weights_only=False)
        if state["fingerprint"] != fingerprint:
            raise RuntimeError(
                f"{state_path} belongs to another run (other data or settings). "
                "Use another RUN_NAME, or delete that folder to start again.")
        model.load_state_dict(state["model"])
        optimizer.load_state_dict(state["optimizer"])
        scheduler.load_state_dict(state["scheduler"])
        if state.get("scaler"):
            scaler.load_state_dict(state["scaler"])
        torch.set_rng_state(state["rng"])
        step, history, base = state["step"], state["history"], state["base"]
        log(f"Resumed at step {step} of {plan.total_steps}.")
    if base is None:
        log("Validation loss of the base model ...")
        base = evaluate(model, val_tokens, everyday_ids, device=device, precision=gpu.precision,
                        seq_len=seq_len, max_tokens=paper_eval_tokens)
        base = {"step": 0, "tokens": 0, **base}
        history = [base]
        log(f"  base: papers {base['paper_loss']:.4f}, everyday {base['everyday_loss']:.4f}")

    def save_state() -> None:
        tmp = run_dir / "state.pt.tmp"
        torch.save({
            "fingerprint": fingerprint,
            "model": model.state_dict(),
            "optimizer": optimizer.state_dict(),
            "scheduler": scheduler.state_dict(),
            "scaler": scaler.state_dict() if scaler.is_enabled() else None,
            "rng": torch.get_rng_state(),
            "step": step,
            "history": history,
            "base": base,
            "plan": asdict(plan),
            "setting": asdict(setting),
        }, tmp)
        os.replace(tmp, state_path)
        (run_dir / "history.json").write_text(json.dumps(
            {"fingerprint": fingerprint, "base": base, "history": history}, indent=1))

    def save_best() -> None:
        import copy
        tmp = run_dir / "best.tmp"
        if tmp.exists():
            shutil.rmtree(tmp)
        clone = copy.deepcopy(model).to(torch.bfloat16)
        clone.config.use_cache = True
        clone.save_pretrained(str(tmp), safe_serialization=True)
        del clone
        _atomic_dir_replace(tmp, run_dir / "best")

    model.train()
    started = time.monotonic()
    start_step = step
    window_loss, window_steps = 0.0, 0
    while step < plan.total_steps:
        first = step * seqs_per_step
        for m in range(accum):
            idx = order[first + m * micro: first + (m + 1) * micro]
            rows = [np.asarray(tokens[i * seq_len:(i + 1) * seq_len], dtype=np.int64) for i in idx]
            x = torch.from_numpy(np.stack(rows)).to(device, non_blocking=True)
            with torch.autocast(device_type="cuda", dtype=amp_dtype, enabled=use_cuda):
                loss = model(input_ids=x, labels=x).loss / accum
            scaler.scale(loss).backward()
            window_loss += float(loss.detach())
        scaler.unscale_(optimizer)
        torch.nn.utils.clip_grad_norm_(model.parameters(), GRAD_CLIP)
        scaler.step(optimizer)
        scaler.update()
        optimizer.zero_grad(set_to_none=True)
        scheduler.step()
        step += 1
        window_steps += 1
        if step % 10 == 0 or step == plan.total_steps or step - start_step == 3:
            elapsed = time.monotonic() - started
            speed = (step - start_step) * seqs_per_step * seq_len / max(elapsed, 1e-6)
            left = (plan.total_steps - step) * seqs_per_step * seq_len / max(speed, 1e-6)
            log(f"step {step}/{plan.total_steps}  loss {window_loss / window_steps:.4f}  "
                f"lr {scheduler.get_last_lr()[0]:.2e}  {speed / 1e3:.1f}k tokens/s  "
                f"about {left / 3600:.2f} h left")
            window_loss, window_steps = 0.0, 0
        if step % eval_every_steps == 0 or step == plan.total_steps:
            result = evaluate(model, val_tokens, everyday_ids, device=device, precision=gpu.precision,
                              seq_len=seq_len, max_tokens=paper_eval_tokens)
            entry = {"step": step, "tokens": step * seqs_per_step * seq_len, **result}
            history.append(entry)
            best = choose_best(history, base)
            note = ""
            if best is not None and best["step"] == step:
                save_best()
                note = "  (new best, saved)"
            log(f"  eval at step {step}: papers {result['paper_loss']:.4f} "
                f"(base {base['paper_loss']:.4f}), everyday {result['everyday_loss']:.4f} "
                f"(base {base['everyday_loss']:.4f}){note}")
            save_state()
            if stop_after_steps is not None and step >= stop_after_steps:
                log(f"Stopped after step {step} (simulated disconnect); run again to resume.")
                break
    best = choose_best(history, base)
    return TrainResult(best, base, history, plan, None)


def export_model(
    *,
    run_dir: Path,
    base_dir: Path,
    export_dir: Path,
    data_manifest: dict,
    data_files: Sequence[str],
    result: TrainResult,
    setting: TrainSetting,
    gpu: GpuProfile,
    seed: int,
    smoke: bool = False,
) -> dict:
    """Copies the best model and the unchanged tokenizer into export_dir and
    writes manifest.json with the SHA-256 of every file."""
    if result.best is None:
        raise RuntimeError("no trained checkpoint to export")
    best_dir = Path(run_dir) / "best"
    export_dir = Path(export_dir)
    tmp = export_dir.with_name(export_dir.name + ".tmp")
    if tmp.exists():
        shutil.rmtree(tmp)
    tmp.mkdir(parents=True)
    for name in ("model.safetensors", "config.json", "generation_config.json"):
        shutil.copyfile(best_dir / name, tmp / name)
    for name in UNCHANGED_BASE_FILES:
        shutil.copyfile(Path(base_dir) / name, tmp / name)
    general_files = list(data_manifest.get("general_files") or [])
    notice = (f"Continued training of {BASE_REPO} (revision {BASE_REVISION}, {BASE_LICENSE}) on\n"
              f"peS2o v2 ({PES2O_REPO}, revision {PES2O_REVISION}, {PES2O_LICENSE}),\n"
              "Soldaini and Lo, 2023, Allen Institute for AI")
    if general_files:
        notice += (f",\nand FineWeb-Edu ({FINEWEB_REPO}, revision {FINEWEB_REVISION}, {FINEWEB_LICENSE}),\n"
                   "Lozhkov, Ben Allal, von Werra and Wolf, 2024, Hugging Face")
    (tmp / "NOTICE.txt").write_text(notice + ". Private use only.\n")
    files = {name: sha256_file(tmp / name) for name in EXPORT_FILES}
    manifest = {
        "format": MANIFEST_FORMAT,
        "smoke": smoke,
        "base": {"repo": BASE_REPO, "revision": BASE_REVISION, "files": dict(BASE_FILES)},
        "data": {
            "repo": PES2O_REPO,
            "revision": PES2O_REVISION,
            "files": [{"path": p, "bytes": PES2O_TRAIN_FILES.get(p, (None, None))[0],
                       "sha256": PES2O_TRAIN_FILES.get(p, (None, None))[1]} for p in data_files],
            "cs_only": bool(data_manifest.get("cs_only")),
            "cs_filter": data_manifest.get("cs_filter"),
            "general": {
                "repo": FINEWEB_REPO,
                "revision": FINEWEB_REVISION,
                "license": FINEWEB_LICENSE,
                "share": data_manifest.get("general_share", 0.0),
                "files": [{"path": p, "bytes": FINEWEB_FILES[p][0], "sha256": FINEWEB_FILES[p][1]}
                          for p in general_files],
            } if general_files else None,
            "train_tokens_prepared": data_manifest["stats"]["train_tokens"],
            "val_tokens": data_manifest["stats"]["val_tokens"],
            "train_bin_sha256": data_manifest["train_bin_sha256"],
            "val_bin_sha256": data_manifest["val_bin_sha256"],
            "heldout_sha256": sha256_file(HELDOUT_PATH),
            "stats": data_manifest["stats"],
        },
        "training": {
            "setting": asdict(setting),
            "tokens_trained": result.plan.tokens_trained,
            "steps": result.plan.total_steps,
            "chosen_step": result.best["step"],
            "chosen_tokens": result.best["tokens"],
            "everyday_guard_failed": result.best["guard_failed"],
            "seq_len": SEQ_LEN,
            "seqs_per_step": SEQS_PER_STEP,
            "warmup_share": WARMUP_SHARE,
            "min_lr_share": MIN_LR_SHARE,
            "weight_decay": WEIGHT_DECAY,
            "seed": seed,
            "precision": gpu.precision,
            "gpu": gpu.name,
            "everyday_dev_sha256": sha256_file(EVERYDAY_DEV_PATH),
        },
        "losses": {"base": result.base, "chosen": result.best, "history": result.history},
        "files": files,
    }
    (tmp / "manifest.json").write_text(json.dumps(manifest, indent=1) + "\n")
    _atomic_dir_replace(tmp, export_dir)
    return manifest


def run_name(setting: TrainSetting, cs_only: bool) -> str:
    """Folder under runs/ and export/; a computer science run never resumes
    or overwrites a run on all papers."""
    return f"cs-{setting.name}" if cs_only else setting.name


def export_name(setting: TrainSetting, cs_only: bool = False) -> str:
    return f"SmolLM2-135M-{'cs' if cs_only else 'papers'}-{setting.name}"


def train_and_export(
    *,
    data_dir: Path,
    data_manifest: dict,
    base_dir: Path,
    drive_root: Path,
    setting_name: str,
    seed: int,
    log: Callable[[str], None] = print,
) -> Path:
    """Trains on the GPU (resuming if a checkpoint is on Drive) and exports
    the best model to drive_root/export. Returns the export folder."""
    import torch

    if not torch.cuda.is_available():
        raise RuntimeError("No GPU. Choose Runtime > Change runtime type > T4 GPU (or L4), then run again.")
    gpu = detect_gpu(torch.cuda.get_device_name(0), torch.cuda.is_bf16_supported())
    setting = SETTINGS[setting_name]
    plan = plan_run(data_manifest["stats"]["train_tokens"], setting)
    hours = plan.tokens_trained / gpu.est_tokens_per_s / 3600 * 1.05
    log(f"GPU {torch.cuda.get_device_name(0)} -> {gpu.precision}, micro batch {gpu.micro_batch}.")
    log(f"Setting {setting.name}: {setting.description}; {plan.total_steps} steps, "
        f"{plan.tokens_trained / 1e6:.0f}M tokens, estimated {hours:.1f} h.")
    cs_only = bool(data_manifest.get("cs_only"))
    run_dir = Path(drive_root) / "runs" / run_name(setting, cs_only)
    result = train(data_dir=data_dir, data_manifest=data_manifest, base_dir=base_dir,
                   run_dir=run_dir, setting=setting, gpu=gpu, device="cuda", seed=seed, log=log)
    export_dir = Path(drive_root) / "export" / export_name(setting, cs_only)
    manifest = export_model(run_dir=run_dir, base_dir=base_dir,
                            export_dir=export_dir, data_manifest=data_manifest,
                            data_files=data_manifest["files"], result=result, setting=setting,
                            gpu=gpu, seed=seed)
    base, chosen = manifest["losses"]["base"], manifest["losses"]["chosen"]
    log(f"Chosen step {chosen['step']}: papers loss {base['paper_loss']:.4f} -> {chosen['paper_loss']:.4f}, "
        f"everyday loss {base['everyday_loss']:.4f} -> {chosen['everyday_loss']:.4f}.")
    if chosen["guard_failed"]:
        log("Note: every checkpoint had a higher everyday loss than the base model.")
    return export_dir


# ---------------------------------------------------------------------------
# Local smoke run
# ---------------------------------------------------------------------------


def _smoke(args: argparse.Namespace) -> int:
    """Whole path on a tiny slice of a local file, on CPU: prepare, train a
    few steps, evaluate, export. The manifest says smoke: true."""
    import torch
    from transformers import AutoTokenizer

    torch.set_num_threads(args.threads)
    work = Path(args.work_dir)
    verify_base_model(Path(args.base_dir))
    tokenizer = AutoTokenizer.from_pretrained(args.base_dir)
    encode = lambda texts: tokenizer(texts, add_special_tokens=False)["input_ids"]  # noqa: E731
    heldout = load_heldout()
    path = Path(args.pes2o_file)
    general_share = args.general_share if args.general_file else 0.0
    rate = 0.1 if args.cs else 0.02
    streams = {"papers": Stream(iter_sampled_docs([path], seed=args.seed, rate=rate), 1.0 - general_share,
                                cs_only=args.cs)}
    if args.general_file:
        streams["general"] = Stream(iter_parquet_docs([Path(args.general_file)], seed=args.seed, rate=0.5),
                                    general_share, general=True)
    data = prepare_tokens(streams, encode, work / "data", target_tokens=args.tokens,
                          val_tokens=args.tokens // 10, heldout=heldout, seed=args.seed,
                          val_share=0.1, batch_docs=2)
    data.update(cs_only=args.cs, general_files=[], general_share=general_share)
    print(describe_prep(data))
    gpu = GpuProfile("cpu", "fp32", 2, 1000, 0.0, 0)
    setting = SETTINGS[args.setting]
    result = train(data_dir=work / "data", data_manifest=data, base_dir=Path(args.base_dir),
                   run_dir=work / "run", setting=setting, gpu=gpu, device="cpu",
                   seed=args.seed, seq_len=128, seqs_per_step=4, micro_batch=2,
                   eval_every_steps=args.eval_every, paper_eval_tokens=4096, max_steps=args.steps,
                   stop_after_steps=args.stop_after)
    if args.stop_after is not None and args.stop_after < result.plan.total_steps:
        return 0
    manifest = export_model(run_dir=work / "run", base_dir=Path(args.base_dir),
                            export_dir=work / "export" / "SmolLM2-135M-smoke",
                            data_manifest=data, data_files=[path.name], result=result,
                            setting=setting, gpu=gpu, seed=args.seed, smoke=True)
    print(json.dumps(manifest["losses"]["history"], indent=1))
    print("Exported", work / "export" / "SmolLM2-135M-smoke")
    return 0


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    est = sub.add_parser("estimate", help="print time estimates")
    est.add_argument("--tokens", type=int, default=200_000_000)
    smoke = sub.add_parser("smoke", help="tiny local run on CPU")
    smoke.add_argument("--pes2o-file", required=True)
    smoke.add_argument("--base-dir", required=True)
    smoke.add_argument("--work-dir", required=True)
    smoke.add_argument("--tokens", type=int, default=60_000)
    smoke.add_argument("--steps", type=int, default=4)
    smoke.add_argument("--setting", default="low_lr", choices=sorted(SETTINGS))
    smoke.add_argument("--seed", type=int, default=1234)
    smoke.add_argument("--threads", type=int, default=4)
    smoke.add_argument("--eval-every", type=int, default=2)
    smoke.add_argument("--stop-after", type=int, help="stop after this step, to test resuming")
    smoke.add_argument("--cs", action="store_true", help="only papers the computer science filter accepts")
    smoke.add_argument("--general-file", help="a local parquet file with a text column (general English)")
    smoke.add_argument("--general-share", type=float, default=DEFAULT_GENERAL_SHARE)
    args = parser.parse_args(argv)
    if args.command == "estimate":
        print(estimate_table(args.tokens))
        return 0
    return _smoke(args)


if __name__ == "__main__":
    sys.exit(main())
