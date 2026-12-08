"""pack/card.py: CARD, the picture a shell draws while the rest of the data
file is still being read (../base/card.c), before there is a core. A game
makes its picture as it likes, and section() makes the section of it. The
packer puts the section first in the file, when the game's sections list
names its module first, so a shell has it within the file's first bytes.
A core skips it. card.h is the same in C, for a maker in C, held to this
by tests/pack.py.

The section, little-endian, all of it unpacked:
    u32 FNV-1a of the rest, from the data file's seed: a floppy's read can
        fail silently, and this part is drawn before the file's own
        checksum can be checked
    u32 n, the colours, 1 to 64
    u32 lit[n], dark[n], glow[n], each 0x00RRGGBB: a colour as drawn, before
        the read reaches it, and at the read's edge
    u8  px[GAME_W * GAME_H], each an index below n, row by row
    u8  order[GAME_W * GAME_H]: 0 always lit; else 1 to 255, the step of the
        read at which it lights
"""
import struct

from datafile import SEED, fnv

MAX_COLOURS = 64


def section(lit, dark, glow, px, order, size=None):
    """CARD of three tables of n colours (0x00RRGGBB), each pixel's colour by
    number and each pixel's step. size: (w, h), to check px and order by.
    Raises ValueError."""
    n = len(lit)
    if not 1 <= n <= MAX_COLOURS or len(dark) != n or len(glow) != n:
        raise ValueError(f"a card has 1 to {MAX_COLOURS} colours, the same number in each table, not {n}")
    if len(px) != len(order) or size and len(px) != size[0] * size[1]:
        raise ValueError("a card's pixels and their order are each the picture's size")
    if max(px, default=0) >= n:
        raise ValueError("a card's pixel names a colour it does not have")
    body = struct.pack(f"<I{3 * n}I", n, *lit, *dark, *glow) + bytes(px) + bytes(order)
    return struct.pack("<I", fnv(body, SEED)) + body
