"""land/conf.py: the game the landing tools work on, and its settings.

    ROOT        the worktree a command runs in: the one this file stands in
                (a game's game/floplib/land/), else git's top level of the
                directory it runs from (the copy of the tools beside the
                records that main's check after runs: land.py start_after)
    CONF        the game's tools/land/land.toml, read with tomllib
    get(k, d)   a setting by its dotted name ("remote.ssh"), or d

Every setting is optional but `name`; README.md lists them. Standard
library only."""

import os
import subprocess
import sys
import tomllib

HERE = os.path.dirname(os.path.abspath(__file__))
CHECK = os.path.join(os.path.dirname(HERE), "check")      # floplib's check/: port.py
FILE = os.path.join("tools", "land", "land.toml")


def _root():
    up = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
    if os.path.isfile(os.path.join(up, FILE)):
        return up
    p = subprocess.run(["git", "rev-parse", "--show-toplevel"], capture_output=True, text=True)
    return p.stdout.strip() or os.getcwd()


ROOT = os.environ.get("FLOP_LAND_ROOT") or _root()
try:
    with open(os.path.join(ROOT, FILE), "rb") as _f:
        CONF = tomllib.load(_f)
except OSError:
    sys.exit(f"land: no {FILE} in {ROOT}: the game's settings for floplib's landing tools (game/floplib/land/README.md)")


def get(key, default=None):
    v = CONF
    for k in key.split("."):
        if not isinstance(v, dict) or k not in v:
            return default
        v = v[k]
    return v


NAME = get("name") or sys.exit(f"land: {FILE} names no game (name = \"...\")")
HERE_NAME = get("here", "here")           # this machine, as verdicts say it
REMOTE = get("remote.ssh") and get("remote.name", "the remote")   # the remote's name, or None for none
if CHECK not in sys.path:
    sys.path.insert(1, CHECK)
if HERE not in sys.path:
    sys.path.insert(1, HERE)
