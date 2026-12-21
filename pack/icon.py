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
    each pass       across, then down, each pixel the sum of the n the
                    box takes (spans(): s = w / side of them, or, where s is
                    not whole, those whose centres it holds):
                    (2^21 + sum(p * k)) >> 22, k = round(2^22 / n),
                    kept in 8 bits between the passes
    unpremultiplied an alpha of 0 or 255 as it is, else 255 * c // a

The section, little-endian: the 64 pixel picture and then the 32, each a
u32 side, then side * side pixels, row by row, each 0xAARRGGBB as four
bytes.

icon.c is the same maker in C, which a game needs no Python for, and this
is its reference, byte for byte (tests/makers.py): datafile.py runs it in
place of pack() when pack.c packs (C). The same master gives the Windows
executable its icon (rsrc(), below). Standard library only."""
import os
import struct
import sys
import zlib

OPTIONS = [("--icon", "content/art/icon.png")]
C = ["icon.c"]
SIDES = (64, 32)


def rgba(path, exact=0):
    """(side, bytes of side * side RGBA pixels) of the master at path, or of
    a picture of the one side exact."""
    try:
        data = open(path, "rb").read()
    except OSError:
        sys.exit(f"floplib pack/icon.py: cannot read {path}")
    if data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR" or len(data) < 33:
        sys.exit(f"floplib pack/icon.py: {path}: not a PNG")
    w, h, depth, kind, _, _, laced = struct.unpack(">IIBBBBB", data[16:29])
    if w != h or depth != 8 or kind != 6 or laced or not w or (w != exact if exact else w % 64) or w > 16384:
        sys.exit(f"floplib pack/icon.py: {path}: not a square 8-bit RGBA PNG, not interlaced, "
                 f"its side {exact or 'a multiple of 64'}")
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


def spans(w, side):
    """For each of side pixels across, (first, count, k): the run of the
    master's w pixels it sums, Pillow's box (a pixel counted when its
    centre lies in (centre - s/2, centre + s/2], s = w / side, in doubles),
    and its weight, round(2^22 / count). A whole ratio sums s pixels."""
    scale = w / side
    support, ss = scale * 0.5, 1.0 / scale
    out = []
    for xx in range(side):
        center = (xx + 0.5) * scale
        lo, hi = max(0, int(center - support + 0.5)), min(w, int(center + support + 0.5))
        got = [x for x in range(lo, hi) if -0.5 < (x - center + 0.5) * ss <= 0.5]
        out.append((got[0], len(got), int(0.5 + 1.0 / len(got) * (1 << 22))))
    return out


def reduce(px, w, side):
    """The premultiplied pixels px, w by w, reduced to side by side, and
    unpremultiplied: RGBA bytes."""
    half, runs = 1 << 21, spans(w, side)
    across = bytearray(side * w * 4)
    for y in range(w):
        for x, (first, n, k) in enumerate(runs):
            for c in range(4):
                at = (y * w + first) * 4 + c
                across[(y * side + x) * 4 + c] = min(255, (half + k * sum(px[at:at + n * 4:4])) >> 22)
    out = bytearray(side * side * 4)
    for y, (first, n, k) in enumerate(runs):
        for x in range(side):
            for c in range(4):
                at = (first * side + x) * 4 + c
                out[(y * side + x) * 4 + c] = min(255, (half + k * sum(across[at:at + n * side * 4:side * 4])) >> 22)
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


# ---- The executable's icon: windows/pack.py's --icon ----
#
# Explorer, a shortcut and the taskbar show a program's icon from its
# resources: RT_ICON pictures and an RT_GROUP_ICON that lists them, as an
# .ico file does. The master gives them at EXE_SIDES (reduce() at any
# side), each a PNG, which Windows reads in an icon at any side since
# Vista; where a render blurs at 16, a picture drawn by hand beside the
# master (icon-16.png beside icon.png, 16 by 16) is the 16's own; the packer lays them into .stub at an address, with the tree of
# directories the loader finds them by (rsrc()). png() and deflate() make
# the PNGs: the rows filtered each of six ways (filtered()), the smallest
# kept; LZ77 over a 32 KiB window, each match the longest of the last
# CHAIN places its first three bytes were seen (the latest of equals, 258
# at once), taken greedily; one block of Huffman codes made for it, at
# most 15 bits long (7 for the code lengths' code), the frequencies halved,
# rounded up, until they fit. icon.h is the same in C, byte for byte
# (tests/pack.py, through the packers).

EXE_SIDES = (16, 32, 48, 256)
CHAIN = 128
LBASE = [3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115,
         131, 163, 195, 227, 258]
LEXTRA = [0] * 8 + [1] * 4 + [2] * 4 + [3] * 4 + [4] * 4 + [5] * 4 + [0]
DBASE = [1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537,
         2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577]
DEXTRA = [0, 0, 0, 0] + [i // 2 for i in range(2, 28)]
ORDER = [16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15]


def code_of(base, v):
    """The code whose base is the greatest not above v."""
    i = 0
    while i + 1 < len(base) and base[i + 1] <= v:
        i += 1
    return i


def lz77(d):
    """Tokens: a byte, or (length, distance)."""
    head, prev, out, i, n = [-1] * 32768, [-1] * 32768, [], 0, len(d)

    def insert(p):
        if p + 3 <= n:
            h = (d[p] << 10 ^ d[p + 1] << 5 ^ d[p + 2]) & 32767
            prev[p & 32767], head[h] = head[h], p

    while i < n:
        best, dist = 0, 0
        if i + 3 <= n:
            cand, left, most = head[(d[i] << 10 ^ d[i + 1] << 5 ^ d[i + 2]) & 32767], CHAIN, min(258, n - i)
            while cand >= 0 and i - cand <= 32768 and left:
                if d[cand + best] == d[i + best] if best < most else False:
                    k = 0
                    while k < most and d[cand + k] == d[i + k]:
                        k += 1
                    if k > best:
                        best, dist = k, i - cand
                        if k == most:
                            break
                cand, left = prev[cand & 32767], left - 1
        if best >= 3:
            out.append((best, dist))
            for p in range(i, i + best):
                insert(p)
            i += best
        else:
            out.append(d[i])
            insert(i)
            i += 1
    return out


def huffman(freq, limit):
    """Code lengths for freq, at most limit bits: Huffman's, the two least
    weights joined first (on a tie the one made or met first), with at
    least two codes."""
    freq = list(freq)
    for s in range(len(freq)):
        if sum(1 for f in freq if f) >= 2:
            break
        freq[s] = freq[s] or 1
    while True:
        weight = list(freq)
        parent = [-1] * len(freq)
        live = [s for s in range(len(freq)) if freq[s]]
        while len(live) > 1:
            a = min(live, key=lambda x: (weight[x], x))
            live.remove(a)
            b = min(live, key=lambda x: (weight[x], x))
            live.remove(b)
            weight.append(weight[a] + weight[b])
            parent.append(-1)
            parent[a] = parent[b] = len(weight) - 1
            live.append(len(weight) - 1)
        out = []
        for s in range(len(freq)):
            k, p = 0, s
            while freq[s] and parent[p] >= 0:
                k, p = k + 1, parent[p]
            out.append(k)
        if max(out) <= limit:
            return out
        freq = [(f + 1) // 2 for f in freq]


def codes(lengths):
    """The canonical codes of lengths, each bit-reversed, to be written
    from its least significant bit."""
    count, nxt, out = [0] * 16, [0] * 16, []
    for k in lengths:
        count[k] += 1
    count[0], code = 0, 0
    for k in range(1, 16):
        code = (code + count[k - 1]) << 1
        nxt[k] = code
    for k in lengths:
        c, r = nxt[k], 0
        nxt[k] += 1
        for _ in range(k):
            r, c = r << 1 | c & 1, c >> 1
        out.append(r)
    return out


class Bits:
    def __init__(self):
        self.out, self.acc, self.n = bytearray(), 0, 0

    def put(self, v, k):
        self.acc |= v << self.n
        self.n += k
        while self.n >= 8:
            self.out.append(self.acc & 255)
            self.acc >>= 8
            self.n -= 8

    def done(self):
        if self.n:
            self.out.append(self.acc & 255)
        return bytes(self.out)


def deflate(d):
    """d in one zlib stream: a dynamic block."""
    toks = lz77(d)
    lf, df = [0] * 286, [0] * 30
    lf[256] = 1
    for t in toks:
        if isinstance(t, int):
            lf[t] += 1
        else:
            lf[257 + code_of(LBASE, t[0])] += 1
            df[code_of(DBASE, t[1])] += 1
    ll, dl = huffman(lf, 15), huffman(df, 15)
    nl = max(257, max(s for s in range(286) if ll[s]) + 1)
    nd = max(1, max(s for s in range(30) if dl[s]) + 1)
    seq, i, both = [], 0, ll[:nl] + dl[:nd]
    while i < len(both):
        v, run = both[i], 1
        while i + run < len(both) and both[i + run] == v:
            run += 1
        i += run
        if v == 0:
            while run >= 11:
                k = min(run, 138)
                seq.append((18, k - 11))
                run -= k
            if run >= 3:
                seq.append((17, run - 3))
                run = 0
        else:
            seq.append((v, 0))
            run -= 1
            while run >= 3:
                k = min(run, 6)
                seq.append((16, k - 3))
                run -= k
        seq += [(v, 0)] * run
    cf = [0] * 19
    for s, _ in seq:
        cf[s] += 1
    cl = huffman(cf, 7)
    nc = 19
    while nc > 4 and not cl[ORDER[nc - 1]]:
        nc -= 1
    lc, dc, cc = codes(ll), codes(dl), codes(cl)
    b = Bits()
    b.put(1, 1), b.put(2, 2), b.put(nl - 257, 5), b.put(nd - 1, 5), b.put(nc - 4, 4)
    for s in ORDER[:nc]:
        b.put(cl[s], 3)
    for s, x in seq:
        b.put(cc[s], cl[s])
        if s >= 16:
            b.put(x, (2, 3, 7)[s - 16])
    for t in toks:
        if isinstance(t, int):
            b.put(lc[t], ll[t])
            continue
        n, dist = t
        c = code_of(LBASE, n)
        b.put(lc[257 + c], ll[257 + c])
        b.put(n - LBASE[c], LEXTRA[c])
        c = code_of(DBASE, dist)
        b.put(dc[c], dl[c])
        b.put(dist - DBASE[c], DEXTRA[c])
    b.put(lc[256], ll[256])
    return b"\x78\xda" + b.done() + struct.pack(">I", zlib.adler32(d))


def filtered(px, side, how):
    """The rows of px, side by side, each after its filter byte: filter how
    (0 to 4) on every row, or, how 5, on each row the filter whose bytes
    sum least as signed numbers (the lowest of equals)."""
    stride, raw, prev = side * 4, bytearray(), bytes(side * 4)
    for y in range(side):
        line, best = px[y * stride:(y + 1) * stride], None
        for f in (range(5) if how == 5 else (how,)):
            row = bytearray(stride)
            for i in range(stride):
                a = line[i - 4] if i >= 4 else 0
                b, c = prev[i], prev[i - 4] if i >= 4 else 0
                if f == 4:
                    p = a + b - c
                    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                    a = a if pa <= pb and pa <= pc else b if pb <= pc else c
                row[i] = line[i] - (0, a, b, (a + b) // 2, a)[f] & 255
            cost = sum(v if v < 128 else 256 - v for v in row)
            if best is None or cost < best[0]:
                best = (cost, f, row)
        raw += bytes((best[1],)) + best[2]
        prev = line
    return bytes(raw)


def png(px, side):
    """RGBA pixels px, side by side, as a PNG: of the six ways filtered()
    has, the one that deflates smallest (the first of equals)."""
    best = None
    for how in range(6):
        z = deflate(filtered(px, side, how))
        if best is None or len(z) < len(best):
            best = z

    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", side, side, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", best) + chunk(b"IEND", b""))


def rsrc(path, rva):
    """The resources of the master at path, laid at rva: RT_ICON 1 to 4
    (EXE_SIDES' PNGs) and RT_GROUP_ICON 1 listing them, each in the
    neutral language. Little-endian, each part 8-byte aligned: the root
    (types 3 and 14), the RT_ICON directory, the RT_GROUP_ICON directory,
    a language directory each, a data entry each (its rva and size), then
    the pictures and the group."""
    w, px = rgba(path)
    if any(w < s for s in EXE_SIDES):
        sys.exit(f"floplib pack/icon.py: {path}: smaller than {max(EXE_SIDES)} pixels")
    px = premultiplied(px)
    pics = [png(reduce(px, w, s), s) for s in EXE_SIDES]
    drawn = path[:-4] + "-16.png"
    if path.endswith(".png") and os.path.exists(drawn):
        pics[0] = png(reduce(premultiplied(rgba(drawn, 16)[1]), 16, 16), 16)
    group = struct.pack("<HHH", 0, 1, len(pics)) + b"".join(
        struct.pack("<BBBBHHIH", s & 255, s & 255, 0, 0, 1, 32, len(p), i + 1)
        for i, (s, p) in enumerate(zip(EXE_SIDES, pics)))
    blobs, n = pics + [group], len(pics) + 1

    def directory(entries):
        return struct.pack("<IIHHHH", 0, 0, 0, 0, 0, len(entries)) + b"".join(
            struct.pack("<II", k, v) for k, v in entries)
    sub = 0x80000000
    langs = 32 + 16 + 8 * len(pics) + 24
    entries = langs + 24 * n
    data = entries + 16 * n
    out = directory([(3, sub | 32), (14, sub | 32 + 16 + 8 * len(pics))])
    out += directory([(i + 1, sub | langs + 24 * i) for i in range(len(pics))])
    out += directory([(1, sub | langs + 24 * len(pics))])
    for i in range(n):
        out += directory([(0, entries + 16 * i)])
    at = data
    for b in blobs:
        out += struct.pack("<IIII", rva + at, len(b), 0, 0)
        at += -(-len(b) // 8) * 8
    for b in blobs:
        out += b + bytes(-len(b) % 8)
    return bytes(out)
