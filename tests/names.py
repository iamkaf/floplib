"""tests/names.py: no two of floplib's sources a game links define a function
of the same name. Run from the repository's root:

  python3 tests/names.py

A game links what it takes of base/, render/, sound/ and model/ as one
program, so a name defined in two files (each
built alone, by a test or the example, without the other) stops the game
that takes both from building. Each file's own definitions under #if count
once. A function's name is read where it is defined: at a line's start, its
type before it, not static, its ( open on the line without a ; after it.
"""
import collections
import glob
import os
import re
import sys

# floplib's own, which a game links; the pinned libraries hold their own
# names (Yapper's voices are each the same calls, a game taking one), and
# the shells, the tools, the makers and the tests are programs of their own
LINKED = ("base", "render", "sound", "model")
DEFINED = re.compile(r"^(?!static\b|extern\b|typedef\b|return\b|else\b)[A-Za-z_][\w \*]*?[\s\*]([a-z_][a-z0-9_]*)\s*\([^;]*$")


def defined():
    where = collections.defaultdict(set)
    for d in LINKED:
        for f in sorted(glob.glob(os.path.join(d, "**", "*.c"), recursive=True)):
            with open(f, errors="replace") as src:
                for line in src:
                    m = DEFINED.match(line)
                    if m:
                        where[m.group(1)].add(f)
    return where


def main():
    where = defined()
    if len(where) < 250:
        print(f"FAIL names: only {len(where)} functions found; the reading of a definition has gone wrong")
        return 1
    twice = {name: sorted(files) for name, files in where.items() if len(files) > 1}
    for name, files in sorted(twice.items()):
        print(f"FAIL names: {name} is defined in {' and '.join(files)}")
    if twice:
        return 1
    print(f"ok   names: {len(where)} functions, each defined in one file")
    return 0


if __name__ == "__main__":
    sys.exit(main())
