#!/usr/bin/env python3
"""windows/pack.py: pack a linked Windows executable into one that unpacks
itself.

    python3 floplib/windows/pack.py LINKED.EXE LINKED.MAP OUT.EXE [--icon PNG]

LINKED.MAP is lld-link's -lldmap. Beside OUT.EXE it writes OUT.EXE.parts,
what the file is made of, as linux/pack.py does.

The input is linked at a fixed address with no relocations, its entry point
is stub() in stub.c, and its last section, .stub, holds the stub, the decoder
and the import tables. Every section before it is the program. The output
keeps every section where it was linked, but the program's bytes leave the
file: its sections become zero-fill, writable and not executable while the
stub unpacks into them (it makes the code read and execute only after, so
no page is ever both: Defender's models take a writable, executable section
for a packer's), and the raw LZMA stream of their bytes, the code (.text) split into
streams (../heddle/split.py), follows .stub's own, with its FNV-1a hash for the
stub to check. The stub unpacks the streams into the program's own bss,
just past its last byte, and puts the program together from them in
place (../heddle/unsplit.c), which leaves that bss zero again. The
loader still finds and fills the imports in .stub; the stub fills in the
rest. Any other shape of input is
refused: the packer was not written for it.

With --icon, the game's icon from its master (../pack/icon.py says it)
follows the streams in .stub, 8-byte aligned, as the program's resources
(../pack/icon.py's rsrc(): RT_ICON and RT_GROUP_ICON), with data directory
2 naming them, so Explorer, a shortcut and the taskbar show it: they read
a program's resources from its file, which keeps .stub as it is.

The reference: floplib's packer in C packs the same way (flop-pack
windows, pack/exe.c), which windows/build runs and which needs no Python;
tests/pack.py holds its files to these, byte for byte.
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "heddle"))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "pack"))
import heddle  # noqa: E402  ../heddle/heddle.py
import icon  # noqa: E402  ../pack/icon.py

WRITE, EXEC, CODE, DATA = 0x80000000, 0x20000000, 0x20, 0x40
FNV_SEED = 0x811C9DC5  # stub.c


def die(msg):
    sys.exit(f"floplib windows/pack: {msg}")


def member(mem, lo, hi):
    """Heddle's member of mem, its code at [lo, hi), and the scratch it asks
    for, unpacked again to prove it."""
    stream = heddle.pack(bytes(mem), (lo, hi), heddle.CORE_LZMA)
    if heddle.unpack(stream) != bytes(mem):
        die("the packed program does not unpack to itself")
    return stream, struct.unpack_from("<I", stream, 8)[0]


def read_map(path):
    """lld-link's -lldmap: input sections as (rva, size, object, section) and
    symbols as (rva, name). Columns: address, size, align, then the output
    section, an input section or a symbol, told apart by their indent."""
    secs, syms = [], []
    for line in open(path):
        m = re.match(r"([0-9a-f]+) ([0-9a-f]+) +\d+ (\s*)(\S.*)$", line.rstrip("\n"))
        if not m:
            continue
        rva, size, indent, what = int(m[1], 16), int(m[2], 16), len(m[3]), m[4]
        if indent == 8:
            o = re.match(r"(.*):\((.*)\)$", what)
            if o:
                secs.append((rva, size, o[1].rsplit("/", 1)[-1], o[2]))
        elif indent == 16:
            syms.append((rva, what))
    return dict(sections=secs, symbols=syms)


# What each object of the program is, for the parts file; every other object
# is a file of the core, named after its source.
OBJ = {"rt.o": ("shell", "rt.c"), "image.o": ("shell", "image.c"),
       "main.o": ("shell", "main.c"), "stub.o": ("shell", "stub"), "card.o": ("shell", "card.c")}


def label(span, at, size, what):
    for i in range(max(at, 0), min(at + size, len(span))):
        span[i] = what


def tally(span):
    """{(kind, label): bytes}, in order of first appearance; unlabelled bytes
    are alignment."""
    out = {}
    for what in span:
        what = what or ("padding", "alignment")
        out[what] = out.get(what, 0) + 1
    return out


def imports(img, ptr, va, size):
    """(rva, size) of every import table in .stub: the directory, then per
    DLL its lookup and address tables, its name, and its hint/name entries."""
    def off(rva):
        return ptr + rva - va

    def cstr(rva):
        return img.index(b"\0", off(rva)) - off(rva) + 1

    out = []
    pe = struct.unpack_from("<I", img, 0x3C)[0]
    rva = struct.unpack_from("<I", img, pe + 24 + 112 + 8)[0]   # data directory 1
    n = 0
    while any(img[off(rva) + 20 * n:off(rva) + 20 * n + 20]):
        ilt, _, _, name, iat = struct.unpack_from("<IIIII", img, off(rva) + 20 * n)
        k = 0
        while struct.unpack_from("<Q", img, off(ilt) + 8 * k)[0]:
            e = struct.unpack_from("<Q", img, off(ilt) + 8 * k)[0]
            if not e >> 63:
                out.append((e, -(-(2 + cstr(e + 2)) // 2) * 2))
            k += 1
        out += [(ilt, 8 * (k + 1)), (iat, 8 * (k + 1)), (name, cstr(name))]
        n += 1
    out.append((rva, 20 * (n + 1)))
    return out


def write_parts(path, img, lmap, stub, hdrsize, stubsize, streamsize, iconsize, filesize, start, mem):
    """OUT.EXE.parts, all of it exact."""
    va = stub["va"]
    body = [None] * stubsize
    for rva, size in imports(img, stub["ptr"], va, stubsize):
        label(body, rva - va, size, ("format", "imports"))
    for rva, size, obj, sec in lmap["sections"]:
        if va <= rva < va + stubsize:
            label(body, rva - va, size, ("decoder", "decoder")
                  if sec == ".stub" else ("shell", "stub"))
    # stub() itself, up to the next symbol or the end of its input section.
    ends = sorted({r + s for r, s, _, _ in lmap["sections"]} | {r for r, _ in lmap["symbols"]})
    fn = [r for r, n in lmap["symbols"] if n == "stub"][0]
    label(body, fn - va, min(e for e in ends if e > fn) - fn, ("shell", "stub"))

    prog = [None] * len(mem)
    for rva, size, obj, sec in lmap["sections"]:
        if start <= rva < start + len(mem):
            label(prog, rva - start, size, OBJ.get(obj, ("core", obj[:-2] + ".c")))

    lines = [f"# {path[:-len('.parts')]}, written by floplib/windows/pack",
             f"{hdrsize:<9,} format   headers"]
    lines += [f"{n:<9,} {k:8} {lab}" for (k, lab), n in tally(body).items()]
    lines.append(f"{streamsize:<9,} packed   program, unpacked to {len(mem):,} bytes")
    lines += [f"  {n:<7,} {k:8} {lab}" for (k, lab), n in tally(prog).items()]
    if iconsize:
        lines.append(f"{iconsize:<9,} icon     resources")
    lines.append(f"{filesize - hdrsize - stubsize - streamsize - iconsize:<9,} padding  alignment")
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")


def main():
    args, master = sys.argv[1:], None
    if len(args) == 5 and args[3] == "--icon":
        args, master = args[:3], args[4]
    if len(args) != 3:
        die("usage: windows/pack.py LINKED.EXE LINKED.MAP OUT.EXE [--icon PNG]")
    src, mapfile, out = args
    img = bytearray(open(src, "rb").read())
    pe = struct.unpack_from("<I", img, 0x3C)[0]
    if img[:2] != b"MZ" or img[pe:pe + 6] != b"PE\0\0\x64\x86":
        die(f"{src} is not an x86-64 PE file")
    nsec, optsize = struct.unpack_from("<H12xH", img, pe + 6)
    opt = pe + 24
    if struct.unpack_from("<H", img, opt)[0] != 0x20B:
        die(f"{src} is not PE32+")
    entry = struct.unpack_from("<I", img, opt + 16)[0]
    base, salign, falign = struct.unpack_from("<QII", img, opt + 24)
    table = opt + optsize
    secs = []
    for i in range(nsec):
        o = table + 40 * i
        name = img[o:o + 8].rstrip(b"\0").decode()
        vsize, va, raw, ptr = struct.unpack_from("<IIII", img, o + 8)
        chars = struct.unpack_from("<I", img, o + 36)[0]
        if raw and not vsize:
            die(f"{name} has {raw} bytes of raw data and no virtual size")
        if raw and ptr + raw > len(img):
            die(f"{name} runs past the end of the file")
        if secs and va < secs[-1]["va"] + secs[-1]["vsize"]:
            die(f"{name} is not after the section before it")
        secs.append(dict(o=o, name=name, vsize=vsize, va=va, raw=raw, ptr=ptr, chars=chars))
    if len(secs) < 2:
        die("no program before .stub")
    stub = secs[-1]
    if stub["name"] != ".stub":
        die(f"the last section is {stub['name']}, not .stub")
    if stub["raw"] < stub["vsize"]:
        die(".stub is not all in the file")
    if not stub["va"] <= entry < stub["va"] + stub["vsize"]:
        die("the entry point is outside .stub")
    prog = secs[:-1]

    # The program: from its first section to its last byte with content.
    start = prog[0]["va"]
    end = max((s["va"] + min(s["raw"], s["vsize"]) for s in prog if s["raw"]), default=start)
    if end == start:
        die("the program has no bytes to pack")
    mem = bytearray(end - start)
    for s in prog:
        n = min(s["raw"], s["vsize"])
        mem[s["va"] - start:s["va"] - start + n] = img[s["ptr"]:s["ptr"] + n]
    for s in secs:
        if s["name"] in (".sbss", ".stub") and s["va"] < end:
            die(f"{s['name']} lies inside the program, which unpacking overwrites")

    # Everything the loader reads must stay in the file: in .stub.
    ndir = struct.unpack_from("<I", img, opt + 108)[0]
    for d in range(ndir):
        rva, size = struct.unpack_from("<II", img, opt + 112 + 8 * d)
        if size and not stub["va"] <= rva < rva + size <= stub["va"] + stub["vsize"]:
            die(f"data directory {d} is outside .stub")

    lmap = read_map(mapfile)
    at = [a for a, n in lmap["symbols"] if n == "packed"]
    if len(at) != 1:
        die(f"not one symbol `packed` in {mapfile}")
    at = at[0] - stub["va"]

    # Its code: the .text sections, which lld puts first, before .rdata.
    spans = [(r, n, sec) for r, n, _, sec in lmap["sections"] if start <= r < end and n]
    hi = max(r + n for r, n, sec in spans if sec.startswith(".text"))
    if min(r for r, _, _ in spans) != start \
            or any(r < hi and not sec.startswith(".text") for r, _, sec in spans):
        die("the program's code is not all at its start, before its data")
    stream, scratch = member(mem, 0, hi - start)
    if not any(s["va"] <= end and end + scratch <= s["va"] + s["vsize"] for s in prog):
        die(f"no bss past the program's last byte holds its {scratch:,} bytes of streams")
    body = bytearray(img[stub["ptr"]:stub["ptr"] + stub["vsize"]])
    if not 0 <= at <= len(body) - 28 or any(body[at:at + 28]):
        die("`packed` is not 28 zero bytes in .stub")
    if prog[0]["name"] != ".text" or any(s["chars"] & EXEC for s in prog[1:]):
        die("the program's code is not its first section, .text, alone")
    h = FNV_SEED
    for b in stream:
        h = (h ^ b) * 16777619 & 0xFFFFFFFF
    struct.pack_into("<IIIIIII", body, at, start, len(mem), stub["va"] + len(body), len(stream), h,
                     scratch, prog[0]["vsize"])
    stubsize = len(body)
    body += stream
    res = b""
    if master:
        if ndir < 3:
            die("no data directory 2, for the icon")
        body += bytes(-len(body) % 8)
        try:
            res = icon.rsrc(master, stub["va"] + len(body))
        except SystemExit as e:     # icon.py's words, in the packer's name
            die(str(e).removeprefix("floplib pack/icon.py: "))
        struct.pack_into("<II", img, opt + 112 + 16, stub["va"] + len(body), len(res))
        body += res

    # The headers as linked, less the DOS program, so that four section
    # headers fit in one 512-byte block; then .stub alone.
    def up(n, a):
        return -(-n // a) * a
    hdrsize = up(0x40 + table + 40 * nsec - pe, falign)
    struct.pack_into("<I", img, opt + 60, hdrsize)                  # SizeOfHeaders
    for s in prog:      # data, the code too, until the stub has written it
        rw = s["chars"] & ~(EXEC | CODE) | DATA | WRITE if s["va"] < end else s["chars"]
        struct.pack_into("<IIII", img, s["o"] + 8, s["vsize"], s["va"], 0, 0)
        struct.pack_into("<I", img, s["o"] + 36, rw)
    struct.pack_into("<IIII", img, stub["o"] + 8, len(body), stub["va"], up(len(body), falign),
                     hdrsize)
    struct.pack_into("<I", img, opt + 56, up(stub["va"] + len(body), salign))   # SizeOfImage
    # SizeOfCode: the raw bytes of code sections, and only .stub has any now.
    struct.pack_into("<I", img, opt + 4, up(len(body), falign) if stub["chars"] & CODE else 0)
    head = img[:0x3C] + struct.pack("<I", 0x40) + img[pe:table + 40 * nsec]
    data = head + bytes(hdrsize - len(head)) + body
    data += bytes(up(len(data), falign) - len(data))
    with open(out, "wb") as f:
        f.write(data)
    write_parts(out + ".parts", img, lmap, stub, hdrsize, stubsize, len(stream), len(res), len(data),
                start, mem)
    print(f"{out}: {len(data)} bytes; program {len(mem)} bytes packed to {len(stream)}, "
          f"stub with decoder and imports {stubsize}" + (f", icon {len(res)}" if res else ""))


if __name__ == "__main__":
    main()
