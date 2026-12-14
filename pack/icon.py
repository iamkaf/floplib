"""pack/icon.py: ICON, the game's icon on its window and the taskbar, which a
core's flop_icon hands the shells (base/icon.h), from one master picture
(--icon, content/art/icon.png by default): a square 8-bit RGBA PNG, not
interlaced, whose side is a multiple of 64 (such as 1024), at most 16384.

The master is reduced to 64 and 32 pixels by the area average, its edges'
alpha mixed as the colours are (premultiplied), so the rounded corners of
an icon stay clean on any taskbar. The sums are Pillow's, made exact:
Image.convert("RGBa").resize(BOX).convert("RGBA"), which is how such an
icon was first made, gives the same pixels (tests/makers.py holds them to
it where Pillow is installed). In integers:

    premultiplied   c * a + 128, then (t + (t >> 8)) >> 8
    each pass       across, then down, each a row of the side's ratio s
                    of pixels: (2^21 + sum(p * k)) >> 22, k = round(2^22 / s),
                    kept in 8 bits between the passes
    unpremultiplied an alpha of 0 or 255 as it is, else 255 * c // a

The section, little-endian: the 64 pixel picture and then the 32, each a
u32 side, then side * side pixels, row by row, each 0xAARRGGBB as four
bytes.

icon.c is the same maker in C, which a game needs no Python for, and this
is its reference, byte for byte (tests/makers.py): datafile.py runs it in
place of pack() when pack.c packs (C). Standard library only."""
import struct
import sys
import zlib

OPTIONS = [("--icon", "content/art/icon.png")]
C = ["icon.c"]
SIDES = (64, 32)


def rgba(path):
    """(side, bytes of side * side RGBA pixels) of the master at path."""
    try:
        data = open(path, "rb").read()
    except OSError:
        sys.exit(f"floplib pack/icon.py: cannot read {path}")
    if data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR" or len(data) < 33:
        sys.exit(f"floplib pack/icon.py: {path}: not a PNG")
    w, h, depth, kind, _, _, laced = struct.unpack(">IIBBBBB", data[16:29])
    if w != h or depth != 8 or kind != 6 or laced or not w or w % 64 or w > 16384:
        sys.exit(f"floplib pack/icon.py: {path}: not a square 8-bit RGBA PNG, not interlaced, "
                 "its side a multiple of 64")
    at, idat = 8, b""
    while at + 8 <= len(data):
        n, tag = struct.unpack(">I4s", data[at:at + 8])
        if tag == b"IDAT":
            idat += data[at + 8:at + 8 + n]
        elif tag == b"IEND":
            break
        at += 12 + n
    try:
        raw = zlib.decompress(idat)
    except zlib.error:
        sys.exit(f"floplib pack/icon.py: {path}: its pixels are damaged")
    stride = w * 4
    if len(raw) < (stride + 1) * w:
        sys.exit(f"floplib pack/icon.py: {path}: its pixels are damaged")
    out, prev = bytearray(), bytearray(stride)
    for y in range(w):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        if f > 4:
            sys.exit(f"floplib pack/icon.py: {path}: its pixels are damaged")
        for i in range(stride):
            a = line[i - 4] if i >= 4 else 0
            b = prev[i]
            c = prev[i - 4] if i >= 4 else 0
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + b) & 255
            elif f == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        out += line
        prev = line
    return w, bytes(out)


def premultiplied(px):
    out = bytearray(px)
    for i in range(0, len(px), 4):
        a = px[i + 3]
        for j in range(3):
            t = px[i + j] * a + 128
            out[i + j] = (t + (t >> 8)) >> 8
    return out


def reduce(px, w, side):
    """The premultiplied pixels px, w by w, reduced to side by side, and
    unpremultiplied: RGBA bytes."""
    s = w // side
    k, half = int(0.5 + 1.0 / s * (1 << 22)), 1 << 21
    across = bytearray(side * w * 4)
    for y in range(w):
        for x in range(side):
            for c in range(4):
                at = (y * w + x * s) * 4 + c
                across[(y * side + x) * 4 + c] = min(255, (half + k * sum(px[at:at + s * 4:4])) >> 22)
    out = bytearray(side * side * 4)
    for y in range(side):
        for x in range(side):
            for c in range(4):
                at = (y * s * side + x) * 4 + c
                out[(y * side + x) * 4 + c] = min(255, (half + k * sum(across[at:at + s * side * 4:side * 4])) >> 22)
    for i in range(0, len(out), 4):
        a = out[i + 3]
        if a and a < 255:
            for j in range(3):
                out[i + j] = min(255, 255 * out[i + j] // a)
    return out


def pack(a):
    if not a.icon:
        return []
    w, px = rgba(a.icon)
    px = premultiplied(px)
    out = bytearray()
    for side in SIDES:
        p = reduce(px, w, side)
        out += struct.pack("<I", side)
        for i in range(0, len(p), 4):
            out += bytes((p[i + 2], p[i + 1], p[i], p[i + 3]))
    return [("ICON", bytes(out))]
