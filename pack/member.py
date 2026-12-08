"""pack/member.py: the Heddle member of a core's image, made by Heddle's C
packer (../heddle/pack.c) and checked by its round trip (unpacked.c beside
this), each built for this machine once and kept in BIN by a hash of the
compiler and its files (split.built()), so every checkout on the machine
runs the same two. The LZMA is Python's, so the member is the same bytes
as heddle.py's own split makes, in a fifth of the time.

BIN is $FLOPLIB_BIN, else floplib/bin under $XDG_CACHE_HOME (~/.cache)."""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
HEDDLE = os.path.join(HERE, "..", "heddle")
sys.path.insert(0, HEDDLE)
import heddle  # noqa: E402  ../heddle/heddle.py
import split  # noqa: E402  ../heddle/split.py

BIN = os.environ.get("FLOPLIB_BIN") or os.path.join(
    os.environ.get("XDG_CACHE_HOME") or os.path.expanduser("~/.cache"), "floplib", "bin")


def packer():
    """Heddle's C packer, for heddle.pack(native=...), built once."""
    return split.native(BIN)


def pack(image, lo, hi, check=True):
    """The member of image, its code at [lo, hi), and the scratch it asks
    for; checked by the round trip unless check is false."""
    member = heddle.pack(image, (lo, hi), heddle.CORE_LZMA, native=packer())
    scratch, = struct.unpack_from("<I", member, 8)
    if check:
        split.check(member, scratch, image, BIN, os.path.join(HERE, "unpacked.c"))
    return member, scratch
