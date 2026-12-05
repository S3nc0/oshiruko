#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Time from starting llama-server (app settings) until /health answers.

Run it first after a restart to get the cold time (model file not in the
page cache), then again for the warm time.

Usage: python3 load_time.py LLAMA_SERVER MODEL.gguf [MODEL.gguf ...]
"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from common import Server  # noqa: E402

for model in sys.argv[2:]:
    s = Server(sys.argv[1], model)
    mem = s.stop()
    print(f"{os.path.basename(model)}\tload_s={s.load_s:.2f}\t"
          f"max_rss_mb={mem.get('max_rss_mb', 0):.0f}")
