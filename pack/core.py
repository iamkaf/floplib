"""pack/core.py: CORE, the core's image, which a shell built with --image
loads from the data file (../base/image.c), as pack/image wrote it into
the directory --core names (--blind-core: a game's checks' second image).
When the game's manifest names GAME_CORE, the command that makes it,
CMD [--blind] DIR is run first. Stored whole, not packed again: the image
is a Heddle member already. Its parts, the image's objects, go into the
file's parts for a size report."""
import subprocess
import sys

OPTIONS = [("--core", "build/core"), ("--blind-core", None)]
TUNE = {"CORE": None}


def pack(a):
    out, blind = (a.blind_core, ["--blind"]) if a.blind_core else (a.core, [])
    if not out:
        return []
    cmd = a.defs.get("CORE")
    if cmd:
        p = subprocess.run([cmd, *blind, out], capture_output=True, text=True)
        if p.returncode:
            sys.exit(f"{a.prog}: {cmd} failed:\n{p.stdout}{p.stderr}")
    return built(a)


def built(a):
    """The section as pack/image left it in the directory --core names:
    --add-core's, whose caller builds the image itself."""
    with open(f"{a.blind_core or a.core}/CORE", "rb") as f:
        return [("CORE", f.read())]


def parts(a):
    """{tag: [(bytes, label)]}: the image's objects, by their unpacked bytes."""
    out = a.blind_core or a.core
    if not out:
        return {}
    with open(f"{out}/CORE.parts") as f:
        return {"CORE": [line.split(None, 1) for line in f if line.strip() and not line.startswith("#")]}
