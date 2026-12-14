#!/usr/bin/env python3
"""tools/land/land.py: floplib's landing tool, game/floplib/land/land.py,
with this game's settings in tools/land/land.toml (its README.md)."""
import os
import subprocess
import sys

root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
if not os.path.isfile(os.path.join(root, "game", "floplib", "land", "land.py")):    # run from a copy
    root = subprocess.run(["git", "rev-parse", "--show-toplevel"], capture_output=True, text=True).stdout.strip()
tool = os.path.join(root, "game", "floplib", "land", "land.py")
os.execv(sys.executable, [sys.executable, tool] + sys.argv[1:])
