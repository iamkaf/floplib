"""example/look.py: LOOK, the example's colours, from look.txt (--look):
five little-endian u32s, 0x00RRGGBB, in the order of NAMES. The example's
one section, which its core finds by its tag (core.c, ../base/data.c).
For the Python packer, the reference: look.c is the same maker for
floplib's packer in C, which the example's build uses."""
import struct
import sys

OPTIONS = [("--look", "look.txt")]
NAMES = ("sky-top", "sky-bottom", "square", "sounding", "pad")


def pack(a):
    if not a.look:
        return []
    colours = {}
    with open(a.look, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            w = line.split("#")[0].split()
            if not w:
                continue
            if len(w) != 2 or w[0] not in NAMES or w[0] in colours or len(w[1]) != 6:
                sys.exit(f"{a.look}:{n}: not one of {', '.join(NAMES)}, each once, and its RRGGBB")
            colours[w[0]] = int(w[1], 16)
    if len(colours) != len(NAMES):
        sys.exit(f"{a.look}: no {', '.join(k for k in NAMES if k not in colours)}")
    return [("LOOK", struct.pack(f"<{len(NAMES)}I", *(colours[k] for k in NAMES)))]
