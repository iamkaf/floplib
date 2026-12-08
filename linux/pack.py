#!/usr/bin/env python3
"""linux/pack.py: pack a Linux executable linked by packed.ld into one that
unpacks itself.

    python3 floplib/linux/pack.py LINKED.ELF LINKED.MAP OUT

LINKED.MAP is GNU ld's -Map. Beside OUT it writes OUT.parts, what the file
is made of, for a size report: a line a part, its bytes, its kind and its
name; the packed program's parts indented under it.

The output is a new file: an ELF header, two program headers, the stub and
the decoder (the .stub section, as linked), then the FNV-1a hash of what
follows it, the size the stream unpacks to, and the raw LZMA stream of the
program split into streams (../heddle/split.py): .data, the zeros up to
the page .prog starts on, and .prog. The stub unpacks the streams to
__scratch, in the bss, and puts the program together from them in place
(../heddle/unsplit.c). Its program headers:

    1  the program, from __prog to the end of .bss: no bytes in the file,
       zero-filled by the kernel, read and write; the stub makes .prog's
       pages read and execute once it has unpacked them
    2  the file itself, from its first byte, mapped at __file: read and
       execute only

So no memory is ever both writable and executable. No section headers: the
kernel never reads them. Any other shape of input is refused, with the
reason: the packer was not written for it, and would lose what it does not
know about.

The reference: floplib's packer in C packs the same way (flop-pack
linux, pack/exe.c), which linux/build runs and which needs no Python;
tests/pack.py holds its files to these, byte for byte.
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "heddle"))
import heddle  # noqa: E402  ../heddle/heddle.py

PAGE = 0x1000
HEAD = 64 + 2 * 56          # also in packed.ld
FNV_SEED = 0x811C9DC5       # stub.c
ALLOC, PROGBITS, NOBITS, SYMTAB = 2, 1, 8, 2
# The sections packed.ld makes, and what each must be.
KNOWN = {".data": PROGBITS, ".prog": PROGBITS, ".bss": NOBITS, ".stub": PROGBITS}
SYMS = ("__prog", "__prog_size", "__code", "__code_size", "__file", "__stream", "__scratch",
        "__text_end")


def die(msg):
    sys.exit(f"floplib linux/pack: {msg}")


def read_elf(img):
    """{name: (type, addr, offset, size)} of the allocated sections, and
    {name: value} of the symbols."""
    if img[:5] != b"\x7fELF\x02" or struct.unpack_from("<HH", img, 16) != (2, 62):
        die("not an x86-64 ELF executable")
    entry, phoff, shoff = struct.unpack_from("<QQQ", img, 24)
    shnum, shstrndx = struct.unpack_from("<HH", img, 60)
    if not shnum or shoff + 64 * shnum > len(img):
        die("no section headers")
    hdrs = [struct.unpack_from("<IIQQQQII", img, shoff + 64 * i) for i in range(shnum)]

    def cstr(at):
        return img[at:img.index(b"\0", at)].decode()

    secs, syms = {}, {}
    for name, typ, flags, addr, off, size, link, _ in hdrs:
        name = cstr(hdrs[shstrndx][4] + name)
        if typ == SYMTAB:
            strs = hdrs[link][4]
            for o in range(off, off + size, 24):
                n, _, _, _, value = struct.unpack_from("<IBBHQ", img, o)
                if n:
                    syms[cstr(strs + n)] = value
        if flags & ALLOC and size:
            if KNOWN.get(name) != typ:
                die(f"section {name} is not one pack was written for "
                    f"({', '.join(KNOWN)}); packed.ld lets nothing else through")
            if typ == PROGBITS and off + size > len(img):
                die(f"{name} runs past the end of the file")
            secs[name] = (typ, addr, off, size)
    return entry, secs, syms


def read_map(path):
    """GNU ld's -Map: input sections as (addr, size, object). A long section
    name puts the address on the next line; *fill* lines have no object."""
    text = open(path).read()
    return [(int(a, 16), int(s, 16), o.rsplit("/", 1)[-1]) for a, s, o in
            re.findall(r"^ \.\S+\s+0x([0-9a-f]+)\s+0x([0-9a-f]+) (\S+\.o)$", text, re.M)]


# What each object is, for the parts file; any other is the core's, linked
# in, named after its source.
OBJ = {"unpack.o": ("decoder", "unpack.c"), "unsplit.o": ("decoder", "unsplit.c"),
       "image.o": ("shell", "image.c"), "rt.o": ("shell", "rt.c"),
       "main.o": ("shell", "main.c"), "stub.o": ("shell", "stub.c"), "card.o": ("shell", "card.c")}


def what(obj):
    return OBJ.get(obj, ("core", obj[:-2] + ".c"))


def member(mem, lo, hi):
    """Heddle's member of mem, its code at [lo, hi), and the scratch it asks
    for, unpacked again to prove it."""
    stream = heddle.pack(bytes(mem), (lo, hi), heddle.CORE_LZMA)
    if heddle.unpack(stream) != bytes(mem):
        die("the packed program does not unpack to itself")
    return stream, struct.unpack_from("<I", stream, 8)[0]


def tally(lmap, start, size):
    """{(kind, label): bytes} of the input sections in [start, start + size),
    in order of first appearance; what none covers is alignment."""
    out, covered = {}, 0
    for addr, n, obj in lmap:
        if start <= addr < start + size:
            k = what(obj)
            out[k] = out.get(k, 0) + n
            covered += n
    if size > covered:
        out[("padding", "alignment")] = size - covered
    return out


def write_parts(path, lmap, stubsec, prog, data, streamsize, filesize):
    """OUT.parts. Exact, but for the share of the stream each part of the
    program gets, which a reader estimates from these unpacked sizes. The zeros between .data and .prog
    are left out of them: they cost the stream next to nothing."""
    lines = [f"# {path[:-len('.parts')]}, written by floplib/linux/pack",
             f"{HEAD:<9,} format   headers"]
    lines += [f"{n:<9,} {k:8} {lab}" for (k, lab), n in tally(lmap, stubsec[1], stubsec[3]).items()]
    lines.append(f"{8:<9,} format   hash and size")
    unpacked = prog[3] + (data[3] if data else 0)
    lines.append(f"{streamsize:<9,} packed   program, unpacked to {unpacked:,} bytes")
    parts = tally(lmap, prog[1], prog[3])
    if data:
        for k, n in tally(lmap, data[1], data[3]).items():
            parts[k] = parts.get(k, 0) + n
    lines += [f"  {n:<7,} {k:8} {lab}" for (k, lab), n in parts.items()]
    assert HEAD + stubsec[3] + 8 + streamsize == filesize
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")


def main():
    if len(sys.argv) != 4:
        die("usage: linux/pack.py LINKED.ELF LINKED.MAP OUT")
    src, mapfile, out = sys.argv[1:]
    img = open(src, "rb").read()
    entry, secs, syms = read_elf(img)
    for s in (".prog", ".bss", ".stub"):
        if s not in secs:
            die(f"no section {s}")
    for s in SYMS:
        if s not in syms:
            die(f"no symbol {s}")
    prog, bss, stub = secs[".prog"], secs[".bss"], secs[".stub"]
    data = secs.get(".data")
    start, code = syms["__prog"], syms["__code"]
    end = bss[1] + bss[3]
    top = syms["__file"]
    # What the stub assumes: the program from __prog, .data first and .prog
    # on a page of its own, the bss on pages after it, the stub and the
    # stream mapped from __file, just past the headers.
    if start % PAGE or code % PAGE or top % PAGE \
            or prog[1] != code or syms["__code_size"] != prog[3] \
            or syms["__prog_size"] != code + prog[3] - start \
            or (data and not start <= data[1] and data[1] + data[3] <= code) \
            or (not data and code != start) \
            or bss[1] % PAGE or bss[1] < code + prog[3] or top < end \
            or not bss[1] <= syms["__scratch"] <= end \
            or not code <= syms["__text_end"] <= code + prog[3] \
            or stub[1] != top + HEAD or syms["__stream"] != stub[1] + stub[3] \
            or not stub[1] <= entry < stub[1] + stub[3]:
        die("the sections are not where packed.ld puts them")

    mem = bytearray(syms["__prog_size"])
    for s in (data, prog):
        if s:
            mem[s[1] - start:s[1] - start + s[3]] = img[s[2]:s[2] + s[3]]
    stream, scratch = member(mem, code - start, syms["__text_end"] - start)
    if end - syms["__scratch"] < scratch:
        die(f"the bss past __scratch holds {end - syms['__scratch']:,} bytes, "
            f"less than the program's {scratch:,} bytes of streams")
    hashed = struct.pack("<I", scratch) + stream
    h = FNV_SEED
    for b in hashed:
        h = (h ^ b) * 16777619 & 0xFFFFFFFF
    body = img[stub[2]:stub[2] + stub[3]] + struct.pack("<I", h) + hashed
    size = HEAD + len(body)
    head = (b"\x7fELF\x02\x01\x01" + bytes(9)
            + struct.pack("<HHIQQQIHHHHHH", 2, 62, 1, entry, 64, 0, 0, 64, 56, 2, 0, 0, 0)
            + struct.pack("<IIQQQQQQ", 1, 6, 0, start, start, 0, end - start, PAGE)
            + struct.pack("<IIQQQQQQ", 1, 5, 0, top, top, size, size, PAGE))
    assert len(head) == HEAD
    with open(out, "wb") as f:
        f.write(head + body)
    os.chmod(out, 0o755)            # a fresh file is not executable otherwise
    write_parts(out + ".parts", read_map(mapfile), stub, prog, data, len(stream), size)
    print(f"{out}: {size} bytes; program {len(mem)} bytes packed to {len(stream)}, "
          f"stub and decoder {stub[3]}, headers {HEAD}, hash and size 8")


if __name__ == "__main__":
    main()
