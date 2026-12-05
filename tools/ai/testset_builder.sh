#!/bin/sh
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

# Start the test sentence builder: a page on 127.0.0.1 that gives you one writing
# prompt at a time and saves your sentences as test rows.
#
# Usage: tools/ai/testset_builder.sh [--lang ja|en] [--port N] [--no-browser] [--data-dir DIR]
#
# Uses the Python in ~/ime/build-tools/venv-ai (SudachiPy). Set OSHIRUKO_AI_VENV to
# another virtualenv, or OSHIRUKO_BUILD_TOOLS_DIR to another build-tools folder.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tools_dir=${OSHIRUKO_BUILD_TOOLS_DIR:-$HOME/ime/build-tools}
venv=${OSHIRUKO_AI_VENV:-$tools_dir/venv-ai}
if [ ! -x "$venv/bin/python" ]; then
  echo "Python virtualenv not found: $venv (needs SudachiPy; see docs/ai_data_and_scoring.md)" >&2
  exit 2
fi
exec "$venv/bin/python" "$here/testset_builder.py" "$@"
