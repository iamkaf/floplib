"""check/flopgame.py: the game a check is of, as floplib's check finds it.

    ROOT       the game's root: $FLOP_ROOT, else the nearest directory above
               floplib's own that holds a manifest.h, else one that is a git
               checkout (floplib itself, for its example)
    MANIFEST   the game's manifest.h: $FLOP_MANIFEST (from ROOT), else
               ROOT/manifest.h
    define(K)  the manifest's #define GAME_K "value", or None
    hooks()    the game's check module, the manifest's GAME_CHECK (a Python
               file, from the manifest's directory), loaded once: what the game gives floplib's
               check, every name optional (check/README.md lists them); an
               empty module where there is none
    share()    the machine's share the game's work runs in: the module its
               hooks' share() gives, else floplib's check/share.py

Everything floplib's check runs is started from ROOT. Standard library
only, and nothing imported but by name, so port.py may import it."""

import os
import sys
import types

HERE = os.path.dirname(os.path.abspath(__file__))


def _slashed(path):
    return path.replace("\\", "/") if os.name == "nt" else path


def _root():
    if os.environ.get("FLOP_ROOT"):
        return _slashed(os.path.abspath(os.environ["FLOP_ROOT"]))
    d, git = os.path.dirname(HERE), None
    while True:
        if os.path.isfile(os.path.join(d, "manifest.h")):
            return _slashed(d)
        if git is None and os.path.exists(os.path.join(d, ".git")):
            git = d
        if os.path.dirname(d) == d:
            return _slashed(git or os.path.dirname(HERE))
        d = os.path.dirname(d)


ROOT = _root()
MANIFEST = os.path.join(ROOT, os.environ.get("FLOP_MANIFEST") or "manifest.h")
_defines = None


def define(key):
    """The manifest's #define GAME_<key> "value", or None (no manifest, no line)."""
    global _defines
    if _defines is None:
        _defines = {}
        try:
            with open(MANIFEST) as f:
                for line in f:
                    w = line.split(None, 2)
                    if len(w) == 3 and w[0] == "#define" and w[1].startswith("GAME_") and w[2].startswith('"'):
                        _defines[w[1][5:]] = w[2][1:].split('"', 1)[0]
        except OSError:
            pass
    return _defines.get(key)


_hooks = None


def hooks():
    global _hooks
    if _hooks is None:
        path = define("CHECK")
        _hooks = types.ModuleType("flop_game")
        if path:
            path = os.path.join(os.path.dirname(MANIFEST), path)
            _hooks.__file__ = path
            sys.modules["flop_game"] = _hooks
            with open(path) as f:
                exec(compile(f.read(), path, "exec"), _hooks.__dict__)
    return _hooks


_share = None


def share():
    global _share
    if _share is None:
        give = getattr(hooks(), "share", None)
        _share = give() if give else None
        if _share is None:
            import importlib.util
            spec = importlib.util.spec_from_file_location("flop_share", os.path.join(HERE, "share.py"))
            _share = importlib.util.module_from_spec(spec)
            sys.modules["flop_share"] = _share
            spec.loader.exec_module(_share)
    return _share


def hook(name, default=None):
    """The game's hook name, or default."""
    return getattr(hooks(), name, default)
