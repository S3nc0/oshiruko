#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Self-test of src/build_tools/check_third_party_notices.py on made-up bundles."""

from __future__ import annotations

import pathlib
import sys
import tempfile
import unittest

SRC = pathlib.Path(__file__).resolve().parents[2] / "src"
sys.path.insert(0, str(SRC / "build_tools"))

import check_third_party_notices as checker  # noqa: E402

MANIFEST = {
    "components": {
        "mozc": {"heading": "### Mozc", "texts": ["BSD"]},
        "qt": {"heading": "### Qt", "texts": ["LGPL"]},
        "abseil": {"heading": "### Abseil"},
        "dict": {"heading": "### Dictionary"},
        "notices": {"heading": "## Notice files"},
    },
    "binaries": ["mozc"],
    "dictionary_binary": "Resources/Conv.app/Contents/MacOS/Conv",
    "dictionary_components": ["dict"],
    "config_binary": "Resources/Config.app/Contents/MacOS/Config",
    "config_components": [],
    "symbols": [{"pattern": "absl::", "component": "abseil"}],
    "linked_libraries": [{"pattern": "QtCore.framework", "component": "qt"}],
    "system_library_prefixes": ["/System/Library/", "/usr/lib/"],
    "app_files": [
        {"glob": "MacOS/Mozc", "components": ["binaries"]},
        {"glob": "Resources/*.app/Contents/MacOS/*", "components": ["binaries"]},
        {"glob": "**/Info.plist", "components": ["mozc"]},
        {"glob": "Resources/THIRD_PARTY_NOTICES.md", "components": ["notices"]},
    ],
    "package_files": [],
    "module_deps": {"abseil-cpp": "abseil", "googletest": "not shipped: tests"},
}

FULL_NOTICES = "# N\n## Notice files\n### Mozc\nBSD\n### Qt\nLGPL\n### Abseil\n### Dictionary\n"
MACHO = b"\xcf\xfa\xed\xfe" + b"\0" * 28


class CheckThirdPartyNoticesTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.notices = pathlib.Path(self._tmp.name) / "THIRD_PARTY_NOTICES.md"
        self.notices.write_text(FULL_NOTICES, encoding="utf-8")
        self._saved = checker.NOTICES
        checker.NOTICES = self.notices
        self.addCleanup(setattr, checker, "NOTICES", self._saved)

    def make_app(self, files: dict[str, bytes]) -> pathlib.Path:
        app = pathlib.Path(self._tmp.name) / "Mozc.app"
        for rel, data in files.items():
            path = app / "Contents" / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        return app

    def check(self, app, symbols="", libs=()):
        found, problems = checker.check_app(
            MANIFEST, app, nm=lambda _p: symbols, libs=lambda _p: list(libs))
        text = self.notices.read_text(encoding="utf-8")
        return found, problems + checker.check_notices_text(MANIFEST, text, found)

    def base_files(self) -> dict[str, bytes]:
        return {
            "Info.plist": b"x",
            "MacOS/Mozc": MACHO,
            "Resources/THIRD_PARTY_NOTICES.md": self.notices.read_bytes(),
        }

    def test_complete_app_passes(self) -> None:
        files = self.base_files()
        files["Resources/Conv.app/Contents/MacOS/Conv"] = MACHO
        found, problems = self.check(
            self.make_app(files), symbols="T absl::Mutex::Lock()",
            libs=["/usr/lib/libc++.1.dylib",
                  "@rpath/QtCore.framework/Versions/A/QtCore"])
        self.assertEqual(problems, [])
        self.assertEqual(found, {"mozc", "abseil", "qt", "dict", "notices"})

    def test_missing_notices_file_fails(self) -> None:
        files = self.base_files()
        del files["Resources/THIRD_PARTY_NOTICES.md"]
        _, problems = self.check(self.make_app(files))
        self.assertTrue(any("is missing from the built app" in p
                            for p in problems), problems)

    def test_stale_notices_copy_fails(self) -> None:
        files = self.base_files()
        files["Resources/THIRD_PARTY_NOTICES.md"] = b"old"
        _, problems = self.check(self.make_app(files))
        self.assertTrue(any("differs from" in p for p in problems), problems)

    def test_unknown_file_fails(self) -> None:
        files = self.base_files()
        files["Resources/new_model.gguf"] = b"weights"
        _, problems = self.check(self.make_app(files))
        self.assertTrue(any("Resources/new_model.gguf is not covered" in p
                            for p in problems), problems)

    def test_unknown_linked_library_fails(self) -> None:
        _, problems = self.check(
            self.make_app(self.base_files()),
            libs=["@rpath/libsomething.dylib"])
        self.assertTrue(any('links "@rpath/libsomething.dylib"' in p
                            for p in problems), problems)

    def test_component_without_entry_fails(self) -> None:
        self.notices.write_text(
            FULL_NOTICES.replace("### Abseil\n", ""), encoding="utf-8")
        files = self.base_files()
        _, problems = self.check(self.make_app(files),
                                 symbols="absl::StrCat")
        self.assertTrue(any('no entry for "abseil"' in p for p in problems),
                        problems)

    def test_missing_licence_text_fails(self) -> None:
        text = FULL_NOTICES.replace("LGPL", "")
        problems = checker.check_notices_text(MANIFEST, text, {"qt"})
        self.assertEqual(problems, [
            'THIRD_PARTY_NOTICES.md entry for "qt" lacks the text "LGPL"'])

    def test_quote_removed_from_its_own_section_fails(self) -> None:
        manifest = {"components": {"dict": {
            "heading": "### Dictionary",
            "section_texts": ["personal use only", "a quoted sentence"]}}}
        text = ("### Dictionary\n\nOnly in the owner's build; personal\n"
                "use only. It says a quoted\nsentence.\n\n"
                "### Next\n\n```text\n### not a heading\n```\n")
        self.assertEqual(checker.check_notices_text(manifest, text), [])
        # The same words elsewhere in the file do not count.
        moved = ("### Dictionary\n\nOnly in the owner's build.\n\n"
                 "### Next\n\npersonal use only, a quoted sentence\n")
        problems = checker.check_notices_text(manifest, moved)
        self.assertEqual(len(problems), 2, problems)
        self.assertIn('lacks the text "personal use only"', problems[0])

    def test_section_ends_at_same_level_heading_outside_fences(self) -> None:
        text = ("## A\nx\n```text\n## inside\n```\ny\n### A.1\nz\n"
                "## B\nw\n")
        self.assertEqual(checker.section(text, "## A"),
                         "x\n```text\n## inside\n```\ny\n### A.1\nz")
        self.assertEqual(checker.section(text, "## Missing"), "")

    def test_build_leftovers_are_not_accepted(self) -> None:
        manifest = checker.load_manifest()
        for leftover in (
                "Resources/bazel-out/darwin_arm64-opt/bin/renderer/"
                "renderer_style.inc",
                "Resources/ConfigDialog.app/Contents/Resources/bazel-out/x/"
                "bin/renderer/renderer_style.inc"):
            self.assertIsNone(
                checker.components_for(manifest["app_files"], manifest,
                                       leftover), leftover)

    def test_unclassified_module_dependency_fails(self) -> None:
        module = ('bazel_dep(\n    name = "abseil-cpp",\n)\n'
                  'http_archive(\n    name = "newlib",\n    url = "x",\n)\n'
                  'bazel_dep(\n    name = "googletest",\n)\n')
        self.assertEqual(checker.module_dependency_names(module),
                         ["abseil-cpp", "newlib", "googletest"])
        problems = checker.check_module_deps(MANIFEST, module)
        self.assertEqual(len(problems), 1)
        self.assertIn('"newlib"', problems[0])

    def test_glob(self) -> None:
        self.assertTrue(checker._glob_match("a/b/Info.plist", "**/Info.plist"))
        self.assertTrue(checker._glob_match("Info.plist", "**/Info.plist"))
        self.assertFalse(checker._glob_match("a/b.app/x", "*.app/x/**"))
        self.assertTrue(checker._glob_match(
            "Resources/X.app/Contents/MacOS/X", "Resources/*.app/Contents/MacOS/*"))
        self.assertFalse(checker._glob_match(
            "Resources/X.app/Contents/MacOS/sub/X",
            "Resources/*.app/Contents/MacOS/*"))

    def test_repository_manifest_and_notices_pass_source_check(self) -> None:
        checker.NOTICES = self._saved
        self.assertEqual(checker.check_source(checker.load_manifest()), [])


if __name__ == "__main__":
    unittest.main()
