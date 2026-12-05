#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Validate and enforce pinned Oshiruko optional UT dictionary inputs."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import subprocess
import sys

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from pin_dictionary_inputs import (  # noqa: E402
    patch_merge_make,
    patch_merge_python,
    stage_wiki,
    verify,
)

ALL_MERGE_UT_FLAGS = (
    "alt_cannadic",
    "edict2",
    "jawiki",
    "neologd",
    "personal_names",
    "place_names",
    "skk_jisyo",
    "sudachidict",
    "generate_latest",
)
OSHIRUKO_ENABLED_FLAGS = ("jawiki", "neologd")


def read_lock(path: Path) -> dict:
    data = json.loads(path.read_text(encoding="utf-8-sig"))
    if data.get("schema_version") != 1:
        raise ValueError("Unsupported Oshiruko dictionary lock schema")

    merge_ut = data["merge_ut"]
    if not re.fullmatch(r"[a-f0-9]{40}", merge_ut["revision"]):
        raise ValueError("Malformed pinned merge_ut revision")
    if not re.fullmatch(r"[a-f0-9]{40}", merge_ut["merge_script_blob"]):
        raise ValueError("Malformed pinned merge_script_blob")

    children = merge_ut["children"]
    if not isinstance(children, list) or not children:
        raise ValueError("merge_ut.children must be a non-empty list")
    for child in children:
        if not re.fullmatch(r"mozcdic-ut-[a-z-]+", child["name"]):
            raise ValueError(f"Unexpected child repository name: {child['name']}")
        if child["repository"] != "utuhiro78/" + child["name"]:
            raise ValueError(f"Unexpected child repository identity: {child['repository']}")
        if not re.fullmatch(r"[a-f0-9]{40}", child["revision"]):
            raise ValueError(f"Malformed pinned child revision for {child['name']}")
        if child["archive"] != f"{child['name']}.txt.bz2":
            raise ValueError(f"Unexpected child archive name for {child['name']}")
        if not re.fullmatch(r"[0-9A-Fa-f]{64}", child["sha256"]):
            raise ValueError(f"Malformed archive SHA-256 for {child['name']}")
        if not isinstance(child["bytes"], int) or child["bytes"] <= 0:
            raise ValueError(f"Malformed archive byte count for {child['name']}")

    wiki = data["wikipedia"]
    if not re.fullmatch(r"[0-9A-Fa-f]{64}", wiki["sha256"]):
        raise ValueError("Malformed wikipedia SHA-256")
    if not isinstance(wiki["bytes"], int) or wiki["bytes"] <= 0:
        raise ValueError("Malformed wikipedia byte count")
    expected_filename = f"jawiki-{wiki['snapshot']}-pages-articles-multistream-index.txt.bz2"
    if wiki["filename"] != expected_filename:
        raise ValueError("Wikipedia filename/snapshot mismatch")
    expected_url = f"https://dumps.wikimedia.org/jawiki/{wiki['snapshot']}/{wiki['filename']}"
    if wiki["url"] != expected_url:
        raise ValueError("Wikipedia must use a dated snapshot, not latest")

    return data


def select_make_flags(
    make_text: str,
    enabled: tuple[str, ...] = OSHIRUKO_ENABLED_FLAGS,
) -> str:
    unknown = set(enabled) - set(ALL_MERGE_UT_FLAGS)
    if unknown:
        raise ValueError(f"Unknown merge-ut flags: {sorted(unknown)}")

    text = make_text
    for flag in ALL_MERGE_UT_FLAGS:
        line = f'{flag}="true"'
        replacement = line if flag in enabled else "#" + line
        text, count = re.subn(rf"(?m)^#?{re.escape(line)}$", replacement, text)
        if count != 1:
            raise RuntimeError(f"make.sh changed: {flag} found {count} times")

    text = re.sub(r"(?m)^python\s+", "python3 ", text)
    shebang, rest = text.split("\n", 1)
    if not shebang.startswith("#!"):
        raise RuntimeError("make.sh is missing a shebang line")
    return f"{shebang}\nset -eo pipefail\n{rest}"


def patch_staged(
    make_path: Path,
    merge_script_path: Path,
    lock: dict,
    enabled: tuple[str, ...] = OSHIRUKO_ENABLED_FLAGS,
) -> None:
    make_text = make_path.read_text(encoding="utf-8")
    py_text = merge_script_path.read_text(encoding="utf-8")

    selected_make = select_make_flags(make_text, enabled=enabled)
    pinned_make = patch_merge_make(selected_make, lock)
    pinned_py = patch_merge_python(py_text)

    make_path.write_text(pinned_make, encoding="utf-8", newline="\n")
    merge_script_path.write_text(pinned_py, encoding="utf-8", newline="\n")


def verify_children(merge_dir: Path, lock: dict) -> None:
    children = lock["merge_ut"]["children"]
    if not children:
        raise RuntimeError("No pinned children in lock")
    for child in children:
        name = child["name"]
        child_dir = merge_dir / name
        if not child_dir.is_dir():
            raise RuntimeError(f"Missing cloned child directory: {child_dir}")
        proc = subprocess.run(
            ["git", "-C", str(child_dir), "rev-parse", "HEAD"],
            capture_output=True,
            text=True,
            check=False,
        )
        if proc.returncode != 0:
            raise RuntimeError(f"git rev-parse failed for {name}: {proc.stderr.strip()}")
        actual_rev = proc.stdout.strip()
        if actual_rev != child["revision"]:
            raise RuntimeError(
                f"Revision mismatch for {name}: expected {child['revision']}, got {actual_rev}"
            )
        archive_path = child_dir / child["archive"]
        if not verify(archive_path, child):
            raise RuntimeError(
                f"Archive hash/size mismatch for {archive_path} (expected {child['bytes']} bytes, {child['sha256']})"
            )


def get_lock_field(lock: dict, dotted_key: str) -> str:
    value: object = lock
    for part in dotted_key.split("."):
        if isinstance(value, list):
            value = value[int(part)]
        elif isinstance(value, dict):
            value = value[part]
        else:
            raise KeyError(dotted_key)
    return str(value)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--lock", type=Path, required=True)
    sub = ap.add_subparsers(dest="action", required=True)

    sub.add_parser("validate")

    p_field = sub.add_parser("print-field")
    p_field.add_argument("--key", required=True)

    p_wiki = sub.add_parser("stage-wiki")
    p_wiki.add_argument("--repo-root", type=Path, required=True)

    p_patch = sub.add_parser("patch-staged-merge")
    p_patch.add_argument("--make", type=Path, required=True)
    p_patch.add_argument("--merge-script", type=Path, required=True)

    p_verify = sub.add_parser("verify-children")
    p_verify.add_argument("--merge-dir", type=Path, required=True)

    args = ap.parse_args(argv)
    lock = read_lock(args.lock)

    if args.action == "validate":
        print("OSHIRUKO_LOCK_SCHEMA=PASS")
    elif args.action == "print-field":
        print(get_lock_field(lock, args.key))
    elif args.action == "stage-wiki":
        print(stage_wiki(args.repo_root, lock))
    elif args.action == "patch-staged-merge":
        patch_staged(args.make, args.merge_script, lock)
        print("OSHIRUKO_PATCH_STAGED=PASS")
    elif args.action == "verify-children":
        verify_children(args.merge_dir, lock)
        print("OSHIRUKO_VERIFY_CHILDREN=PASS")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (RuntimeError, ValueError, KeyError, OSError) as exc:
        print(f"OSHIRUKO_INPUT_LOCK_ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
