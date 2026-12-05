#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Checks the model the Colab notebook trained on papers (all papers, or
computer science papers with general English) and compares it with today's
English next-word model.

Steps:
  1. Reads the downloaded folder (or the .zip Google Drive makes of it),
     checks manifest.json: format, pinned base and data revisions, only
     pinned peS2o train files and FineWeb-Edu files, the tokenizer files
     unchanged, and the SHA-256 of every file. Refuses a smoke-run export
     unless --accept-smoke.
  2. Converts it to GGUF and quantizes it to Q8_0 exactly as
     tools/english/prepare_next_word_model.sh does (pinned llama.cpp,
     offline), in a temporary folder. With --base-dir it first converts the
     unchanged base model the same way and requires today's model's SHA-256.
  3. Starts the runtime's llama-server for each model in turn (own process,
     free port, random key, temporary folder; stopped at the end) and scores
     the three test sets (computer science papers, all papers, everyday
     text) the way the app asks (next_word_score.py), with request time and
     memory.
  4. Prints the verdict: BETTER ON ALL (could replace today's model), BETTER
     ON CS (worth a general / computer science setting; better on computer
     science and not worse on everyday text) or NOT BETTER. "Better" on a
     set means a higher top-3 and a paired sign test with p < 0.05.

Usage:
  LLAMA_CPP_DIR=~/ime/build-tools/llama.cpp-v0.7.0 \\
  PYTHON=~/ime/build-tools/venv-ai-train/bin/python \\
    python3 tools/english/check_papers_model.py \\
      --export ~/ime/models/english-cs/SmolLM2-135M-cs-low_lr \\
      --today ~/ime/build-tools/smollm2/smollm2-135m-Q8_0.gguf \\
      --server ~/ime/models/zenz-runtime-llama-v0.7.0/llama-server \\
      --words ~/ime/user-dicts/frequency_dictionary_en_82_765.txt \\
      --everyday ~/ime/build-tools/datasets/english-next-word-eval/everyday_test.txt \\
      --papers ~/ime/build-tools/datasets/english-next-word-eval/papers_test.tsv \\
      --cs ~/ime/build-tools/datasets/english-next-word-eval/cs_test.tsv \\
      --base-dir ~/ime/build-tools/smollm2/SmolLM2-135M \\
      --out ~/ime/results/2026-12-06-english-cs/after-colab

The new GGUF is written to --out as smollm2-135m-cs-Q8_0.gguf (or
smollm2-135m-papers-Q8_0.gguf for a run on all papers); nothing in the app
or its source tree is changed.
"""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tools.english.colab.english_papers import (  # noqa: E402
    BASE_FILES,
    BASE_REVISION,
    EXPORT_FILES,
    FINEWEB_FILES,
    FINEWEB_REVISION,
    MANIFEST_FORMAT,
    PES2O_REVISION,
    PES2O_TRAIN_FILES,
    UNCHANGED_BASE_FILES,
    sha256_file,
)
from tools.english import next_word_score as score  # noqa: E402

LLAMA_CPP_COMMIT = "620d2225cc436ab0b001e3200e590e3b286ef9ab"
TODAY_SHA256 = "698cd0168a9b28c2b899215a9184d1d4d993e90a4157ae488ac3cc514d3df5f9"
QUANT = "Q8_0"


def model_kind(manifest: dict) -> str:
    """"cs" for a computer science run, "papers" for a run on all papers."""
    return "cs" if manifest.get("data", {}).get("cs_only") else "papers"


def gguf_name(kind: str) -> str:
    return f"smollm2-135m-{kind}-Q8_0.gguf"


def source_dir_name(kind: str) -> str:
    """The folder name becomes the model name inside the GGUF."""
    return f"SmolLM2-135M-{kind}"


class CheckError(RuntimeError):
    pass


def find_export(path: Path, tmp: Path) -> Path:
    """The folder that holds manifest.json; a .zip is unpacked into tmp."""
    path = Path(path).expanduser()
    if path.is_file() and path.suffix == ".zip":
        with zipfile.ZipFile(path) as z:
            for member in z.namelist():
                target = (tmp / member).resolve()
                if not str(target).startswith(str(tmp.resolve())):
                    raise CheckError(f"unsafe path in zip: {member}")
            z.extractall(tmp)
        path = tmp
    found = [p.parent for p in path.rglob("manifest.json")] if path.is_dir() else []
    if len(found) != 1:
        raise CheckError(f"expected exactly one manifest.json under {path}, found {len(found)}")
    return found[0]


def check_manifest(folder: Path, accept_smoke: bool = False) -> dict:
    manifest = json.loads((folder / "manifest.json").read_text())
    if manifest.get("format") != MANIFEST_FORMAT:
        raise CheckError(f"unknown manifest format {manifest.get('format')!r}")
    if manifest.get("smoke") and not accept_smoke:
        raise CheckError("this is a smoke-run export, not a real training run")
    base = manifest.get("base", {})
    if base.get("revision") != BASE_REVISION or base.get("files") != BASE_FILES:
        raise CheckError("base model revision or files are not the pinned SmolLM2-135M")
    data = manifest.get("data", {})
    if data.get("revision") != PES2O_REVISION:
        raise CheckError("peS2o revision is not the pinned one")
    if not manifest.get("smoke"):
        files = data.get("files") or []
        if not files:
            raise CheckError("manifest lists no training files")
        for entry in files:
            pinned = PES2O_TRAIN_FILES.get(entry.get("path"))
            if pinned is None or entry.get("sha256") != pinned[1]:
                raise CheckError(f"not a pinned peS2o train file: {entry}")
        general = data.get("general")
        if general is not None:
            if general.get("revision") != FINEWEB_REVISION:
                raise CheckError("FineWeb-Edu revision is not the pinned one")
            for entry in general.get("files") or []:
                pinned = FINEWEB_FILES.get(entry.get("path"))
                if pinned is None or entry.get("sha256") != pinned[1]:
                    raise CheckError(f"not a pinned FineWeb-Edu file: {entry}")
    listed = manifest.get("files", {})
    present = {p.name for p in folder.iterdir() if p.is_file() and not p.name.startswith(".")}
    expected = set(EXPORT_FILES) | {"manifest.json"}
    if set(listed) != set(EXPORT_FILES) or not expected <= present:
        raise CheckError(f"files differ from the expected set: listed {sorted(listed)}, present {sorted(present)}")
    extra = present - expected
    if extra:
        raise CheckError(f"unexpected files in the folder: {sorted(extra)}")
    for name, sha in listed.items():
        got = sha256_file(folder / name)
        if got != sha:
            raise CheckError(f"{name}: SHA-256 {got} does not match the manifest")
    for name in UNCHANGED_BASE_FILES:
        if listed[name] != BASE_FILES[name]:
            raise CheckError(f"{name} differs from the base model's (tokenizer or model card)")
    return manifest


def convert(folder: Path, work: Path, llama_dir: Path, python: str, quantize: Path,
            name: str = "SmolLM2-135M-papers", out_name: str = "smollm2-135m-papers-Q8_0.gguf") -> Path:
    head = subprocess.run(["git", "-C", str(llama_dir), "rev-parse", "HEAD"], capture_output=True,
                          text=True, check=True).stdout.strip()
    if head != LLAMA_CPP_COMMIT:
        raise CheckError(f"{llama_dir} is not at llama.cpp {LLAMA_CPP_COMMIT}")
    if not os.access(quantize, os.X_OK):
        raise CheckError(f"llama-quantize not found: {quantize}")
    source = work / name
    source.mkdir(parents=True)
    for name in EXPORT_FILES:
        if name != "NOTICE.txt":
            shutil.copyfile(folder / name, source / name)
    f16 = work / "model-f16.gguf"
    env = {**os.environ, "HF_HOME": str(work / "hf-home"), "HF_HUB_OFFLINE": "1",
           "TRANSFORMERS_OFFLINE": "1", "HF_HUB_DISABLE_TELEMETRY": "1"}
    subprocess.run([python, str(llama_dir / "convert_hf_to_gguf.py"), str(source),
                    "--outtype", "f16", "--outfile", str(f16)], check=True, env=env, cwd=work)
    out = work / out_name
    subprocess.run([str(quantize), str(f16), str(out), QUANT], check=True, cwd=work)
    f16.unlink()
    return out


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--export", required=True, type=Path, help="downloaded folder or .zip")
    parser.add_argument("--today", required=True, type=Path, help="today's smollm2-135m-Q8_0.gguf")
    parser.add_argument("--server", required=True, type=Path)
    parser.add_argument("--words", required=True, type=Path)
    parser.add_argument("--everyday", required=True, type=Path)
    parser.add_argument("--papers", required=True, type=Path)
    parser.add_argument("--cs", required=True, type=Path, help="computer science test passages (cs_test.tsv)")
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--threads", type=int, default=score.THREADS)
    parser.add_argument("--base-dir", type=Path,
                        help="pinned SmolLM2-135M files: first prove the toolchain rebuilds today's model")
    parser.add_argument("--accept-smoke", action="store_true", help="allow a smoke-run export (tests only)")
    args = parser.parse_args(argv)

    llama_dir = Path(os.environ.get("LLAMA_CPP_DIR", "")).expanduser()
    python = os.environ.get("PYTHON", "")
    if not llama_dir.is_dir() or not python:
        parser.error("set LLAMA_CPP_DIR (llama.cpp v0.7.0 checkout) and PYTHON (see the usage)")
    quantize = Path(os.environ.get("QUANTIZE", llama_dir / "build-quantize/bin/llama-quantize"))
    if sha256_file(args.today) != TODAY_SHA256:
        raise CheckError(f"{args.today} is not today's shipped model (SHA-256 {TODAY_SHA256})")

    args.out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="papers-model-") as tmp_name:
        tmp = Path(tmp_name)
        (tmp / "unzipped").mkdir()
        folder = find_export(args.export, tmp / "unzipped")
        manifest = check_manifest(folder, args.accept_smoke)
        kind = model_kind(manifest)
        training = manifest["training"]
        print(f"Manifest OK: setting {training['setting']['name']}, {training['tokens_trained']:,} tokens, "
              f"step {training['chosen_step']} of {training['steps']} chosen, every file's SHA-256 matches.")
        if training.get("everyday_guard_failed"):
            print("Note: every checkpoint had a higher everyday loss than the base model.")
        if args.base_dir:
            from tools.english.colab.english_papers import verify_base_model
            verify_base_model(args.base_dir)
            rebuilt = convert(args.base_dir, tmp / "self-check", llama_dir, python, quantize, "SmolLM2-135M")
            if sha256_file(rebuilt) != TODAY_SHA256:
                raise CheckError("the toolchain does not rebuild today's model from the base files")
            print("Toolchain OK: converting the base model gives today's model byte for byte.")
            shutil.rmtree(tmp / "self-check")
        gguf = convert(folder, tmp / "convert", llama_dir, python, quantize, source_dir_name(kind), gguf_name(kind))
        new_path = args.out / gguf_name(kind)
        shutil.copyfile(gguf, new_path)
    new_sha = sha256_file(new_path)
    print(f"Converted: {new_path} ({new_path.stat().st_size / 1e6:.1f} MB, SHA-256 {new_sha})")

    words = score.load_words(args.words)
    case_sets = score.build_case_sets(args.everyday, args.papers, args.cs)
    today = score.score_model("today", args.today, args.server, words, case_sets, args.threads)
    new = score.score_model(kind, new_path, args.server, words, case_sets, args.threads)
    table = score.format_markdown([today, new], case_sets)

    results = {}
    lines = []
    for name in ("cs", "papers", "everyday"):
        result, gained, lost, p = score.compare_set(new.sets[name], today.sets[name])
        results[name] = result
        lines.append(f"- {name}: {result} (top-3 {today.sets[name].top3:.1%} -> {new.sets[name].top3:.1%}; "
                     f"{gained} words only the new model gets, {lost} only today's; p = {p:.3g})")
    speed_ok = new.median_ms <= today.median_ms * 1.2 + 0.5
    memory_ok = (new.rss_mb_peak or 0) <= (today.rss_mb_peak or 0) * 1.1 + 10
    lines.append(f"- speed: {'same' if speed_ok else 'SLOWER'} (median {today.median_ms:.1f} -> {new.median_ms:.1f} ms)")
    lines.append(f"- memory: {'same' if memory_ok else 'HIGHER'} (peak {today.rss_mb_peak:.0f} -> {new.rss_mb_peak:.0f} MB)")
    final = score.verdict(results["cs"], results["papers"], results["everyday"])
    if final.startswith("BETTER") and not (speed_ok and memory_ok):
        final += " (but check speed and memory first)"
    report = "\n".join([table, "", *lines, "", f"Verdict: {final}"])
    print()
    print(report)
    (args.out / "verdict.md").write_text(
        f"# English next-word model trained on {'computer science papers' if kind == 'cs' else 'papers'}\n\n"
        f"New GGUF: `{new_path}` (SHA-256 `{new_sha}`)\n\n"
        f"{report}\n")
    (args.out / "scores.json").write_text(json.dumps(
        {"today": score.to_json([today])[0], "new": score.to_json([new])[0], "kind": kind, "verdict": final,
         "results": results, "manifest_training": training}) + "\n")
    print(f"\nWritten: {args.out / 'verdict.md'}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except CheckError as error:
        sys.exit(f"check_papers_model.py: {error}")
