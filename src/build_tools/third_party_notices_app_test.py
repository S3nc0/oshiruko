# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Bazel test: the built Mozc.app carries THIRD_PARTY_NOTICES.md and every
component found in it has an entry there (build_tools/check_third_party_notices.py).
"""

import os
import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))

import check_third_party_notices as checker  # pylint: disable=g-import-not-at-top


def find_app_zip():
  root = pathlib.Path(os.environ.get('TEST_SRCDIR', '.'))
  for repo in ('_main', 'mozc'):
    candidate = root / repo / 'mac' / 'mozc_macos.zip'
    if candidate.is_file():
      return candidate
  return None


class ThirdPartyNoticesAppTest(unittest.TestCase):

  def test_built_app_carries_notices_for_every_component(self):
    app_zip = find_app_zip()
    self.assertIsNotNone(app_zip, 'mac/mozc_macos.zip is not in the runfiles')
    self.assertEqual(checker.main(['--app-zip', str(app_zip)]), 0)

  def test_notices_name_every_listed_component(self):
    manifest = checker.load_manifest()
    text = checker.NOTICES.read_text(encoding='utf-8')
    self.assertEqual(checker.check_notices_text(manifest, text), [])


if __name__ == '__main__':
  unittest.main()
