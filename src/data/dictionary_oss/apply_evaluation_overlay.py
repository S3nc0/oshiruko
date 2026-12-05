#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Apply an improvement-only overlay to evaluation.tsv when extra UT files exist.

When no extra dictionary files are present, copies base evaluation.tsv
byte-for-byte. When extra dictionary files are present, applies every row in
the overlay file and fails closed if any overlay row:
  - is not an improvement (FAILED: -> OK:),
  - fails to match exactly one row in evaluation.tsv, or
  - changes nothing.
"""
from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import sys

try:
    from build_tools import mozc_version
except ImportError:  # pragma: no cover - fallback when run outside Bazel
    mozc_version = None


def load_overlay(overlay_path: Path) -> dict[tuple[str, str, str], tuple[str, str]]:
    """Return {(input, command, argument): (status, output)} from overlay TSV."""
    entries: dict[tuple[str, str, str], tuple[str, str]] = {}
    with overlay_path.open("r", encoding="utf-8", newline="") as f:
        for lineno, raw in enumerate(f, start=1):
            line = raw.rstrip("\r\n")
            if not line or line.startswith("#"):
                continue
            cols = line.split("\t")
            if len(cols) != 5:
                raise ValueError(
                    f"{overlay_path}:{lineno}: expected 5 tab-separated columns, got {len(cols)}"
                )
            status, key, output, command, argument = cols
            if status != "OK:":
                raise ValueError(
                    f"{overlay_path}:{lineno}: only FAILED: -> OK: improvements are allowed (got {status!r})"
                )
            identity = (key, command, argument)
            if identity in entries:
                raise ValueError(
                    f"{overlay_path}:{lineno}: duplicate overlay entry for {identity!r}"
                )
            entries[identity] = (status, output)

    if not entries:
        raise ValueError(f"{overlay_path}: overlay file must contain at least one row")
    return entries


def resolve_version(version_file: Path | None, data_type: str, explicit_version: str | None) -> str:
    if explicit_version is not None:
        return explicit_version
    if version_file is None:
        return ""
    if mozc_version is None:
        raise RuntimeError("mozc_version module is unavailable; pass --version_string")
    version = mozc_version.MozcVersion(str(version_file))
    return version.GetShortVersionString(use_build_oss=(data_type == "oss"))


def apply_overlay(
    base_path: Path,
    overlay_path: Path,
    output_path: Path,
    version_string: str,
    has_extra_files: bool,
) -> int:
    output_path.parent.mkdir(parents=True, exist_ok=True)
    if not has_extra_files:
        shutil.copyfile(base_path, output_path)
        return 0

    overlay = load_overlay(overlay_path)
    match_counts: dict[tuple[str, str, str], int] = {k: 0 for k in overlay}
    out_lines: list[str] = []
    changed = 0

    with base_path.open("r", encoding="utf-8", newline="") as f:
        for raw in f:
            line = raw.rstrip("\r\n")
            if not line or line.startswith("#"):
                out_lines.append(line)
                continue
            cols = line.split("\t")
            if len(cols) != 6:
                out_lines.append(line)
                continue
            base_status, key, base_output, command, argument, _base_ver = cols
            identity = (key, command, argument)
            if identity not in overlay:
                out_lines.append(line)
                continue

            match_counts[identity] += 1
            if match_counts[identity] > 1:
                raise ValueError(f"Overlay key matched multiple rows in {base_path}: {identity!r}")

            new_status, new_output = overlay[identity]
            if base_status != "FAILED:":
                raise ValueError(
                    f"Overlay row {identity!r} must target a FAILED: row in {base_path}, "
                    f"found {base_status!r}"
                )
            new_line = "\t".join([new_status, key, new_output, command, argument, version_string])
            if new_line == line:
                raise ValueError(f"Overlay row {identity!r} changed nothing")
            out_lines.append(new_line)
            changed += 1

    unmatched = [k for k, count in match_counts.items() if count == 0]
    if unmatched:
        raise ValueError(
            f"Overlay rows did not match any row in {base_path}: {unmatched!r}"
        )
    if changed == 0:
        raise ValueError("Overlay changed nothing")

    output_path.write_text("\n".join(out_lines) + "\n", encoding="utf-8", newline="\n")
    return changed


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--base", type=Path, required=True)
    ap.add_argument("--overlay", type=Path, required=True)
    ap.add_argument("--version_file", type=Path, default=None)
    ap.add_argument("--version_string", type=str, default=None)
    ap.add_argument("--data_type", type=str, default="oss")
    ap.add_argument("--output", type=Path, required=True)
    ap.add_argument("--all_srcs", nargs="*", default=[])
    args = ap.parse_args(argv)

    known = {
        args.base.resolve(),
        args.overlay.resolve(),
    }
    if args.version_file is not None:
        known.add(args.version_file.resolve())

    extra_files = [p for p in args.all_srcs if Path(p).resolve() not in known]
    version_string = resolve_version(args.version_file, args.data_type, args.version_string)
    apply_overlay(
        base_path=args.base,
        overlay_path=args.overlay,
        output_path=args.output,
        version_string=version_string,
        has_extra_files=bool(extra_files),
    )
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (ValueError, RuntimeError, OSError) as exc:
        print(f"EVALUATION_OVERLAY_ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
