#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Draw the app icons from oshiruko-logo-48.png (macOS, needs Pillow).

The logo takes 3/4 of every icon, so each size is a whole-number scale of the
48 px original and the pixels stay sharp.
"""

import pathlib
import shutil
import subprocess
import tempfile

from PIL import Image

LOGO = pathlib.Path(__file__).resolve().parent / 'oshiruko-logo-48.png'
IMAGES = LOGO.parents[2] / 'src/data/images'


def make_icon(size):
  logo = Image.open(LOGO).convert('RGBA')
  side = size * 3 // 4
  resample = Image.Resampling.NEAREST if side >= 48 else Image.Resampling.BOX
  icon = Image.new('RGBA', (size, size))
  icon.paste(logo.resize((side, side), resample), ((size - side) // 2,) * 2)
  return icon


def main():
  make_icon(128).save(IMAGES / 'product_icon_32bpp-128.png')
  with tempfile.TemporaryDirectory() as tmp:
    iconset = pathlib.Path(tmp) / 'product_icon.iconset'
    iconset.mkdir()
    for points in (16, 32, 128, 256, 512):
      for scale, suffix in ((1, ''), (2, '@2x')):
        name = f'icon_{points}x{points}{suffix}.png'
        make_icon(points * scale).save(iconset / name)
        # The checked-in copies are named "at2x" instead of "@2x".
        shutil.copy(
            iconset / name,
            IMAGES / 'mac/product_icon.iconset' / name.replace('@', 'at'))
    subprocess.run(
        ['/usr/bin/iconutil', '-c', 'icns', iconset,
         '-o', IMAGES / 'mac/product_icon.icns'], check=True)


if __name__ == '__main__':
  main()
