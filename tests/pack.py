"""tests/pack.py: floplib's packer in C (pack/pack.c) held to the Python
(pack/pack, datafile.py, image, card.py), the reference, byte for byte.
Run from the repository's root:

  python3 tests/pack.py [--made FILE --data FILE] [--image DIR]

pack.c, built by gcc and by clang with every warning an error, as it is
and with liblzma (-DHEDDLE_LIBLZMA), and: the liblzma build's files the
Python's byte for byte, whose LZMA is liblzma's too; the build as it is,
whose streams the LZMA SDK's encoder makes, its files the Python's but for
the streams' bytes, each stream read back to the same section. Of:
- the example's data file, its .parts and its .index, from its sections by
  each packer (look.c beside look.py), and by pack.c again with no Python
  on PATH;
- sections of every kind of stream (each key a section's TUNE may set, a
  preset of each kind, stored, and with parts), packed by datafile.py,
  which writes them for pack.c's --from (--made), and by pack.c from them;
  and by datafile.py handing them to pack.c (write(c=...)), its index's
  extra keys too;
- the example's core linked as an image (tests/pack/table.c), its CORE,
  core.img and CORE.parts by pack/image and by pack.c's image, and --blind
  too; and an image with an 8 KB stack frame (tests/pack/deep.c), which
  both refuse;
- cards made by card.h (tests/pack/card.c) and by card.py, and those both
  refuse.

A game holds the C to its own files: --made FILE --data FILE packs FILE,
which its packer wrote with --made, by the liblzma build, and compares it
with its data file; --image DIR makes the section of DIR/core.elf and
DIR/core.map and compares it with DIR's CORE, core.img and CORE.parts.

Python here is only the test and its reference: the packer is C, and needs
none.
"""
import lzma
import os
import random
import shutil
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "build", "tests", "pack")
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(ROOT, "pack"))
import card  # noqa: E402  pack/card.py
import datafile  # noqa: E402  pack/datafile.py
fails = []


def run(*cmd, **kw):
    return subprocess.run(cmd, check=True, capture_output=True, **kw)


def check(what, ok, why=""):
    print(f"  {'ok ' if ok else 'FAIL'} {what}" + ("" if ok else f": {why}"))
    if not ok:
        fails.append(what)


def read(path):
    with open(path, "rb") as f:
        return f.read()


def same(what, a, b):
    x, y = read(a), read(b)
    check(what, x == y, f"{a} ({len(x)} bytes) and {b} ({len(y)} bytes) differ")


def build():
    """pack.c by gcc and clang, -Wall -Wextra -Werror, as it is (sdk) and
    with liblzma (xz): {kind: gcc's}, which the rest uses."""
    made = {}
    for cc in ("gcc", "clang"):
        for kind, extra in (("sdk", []), ("xz", ["-DHEDDLE_LIBLZMA", "-llzma"])):
            exe = os.path.join(OUT, f"flop-pack-{kind}-{cc}")
            r = subprocess.run([cc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "pack/pack.c", "pack/heddle.c",
                                *extra, "-o", exe], cwd=ROOT, capture_output=True, text=True)
            check(f"pack.c builds with {cc}{' and liblzma' if kind == 'xz' else ''}", not r.returncode,
                  r.stderr.strip())
            made.setdefault(kind, exe)
    return made


def unpacked(stream, tune):
    """A section's stream read back whole, as base/data.c's decoder must:
    its bytes, or None."""
    tune = tune or {}
    d = lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[{
        "id": lzma.FILTER_LZMA1, "dict_size": 1 << 26, **{k: tune.get(k, v) for k, v in (("lc", 3), ("lp", 0), ("pb", 2))}}])
    try:
        out = d.decompress(stream)
    except lzma.LZMAError:
        return None
    return out if d.eof and not d.unused_data else None


def alike(what, a, b, tunes=None):
    """a, a file of the build as it is, is b's, the Python's, but for its
    streams' bytes: the same sections, each stream read back to b's, and
    the same stored bytes."""
    x, y = datafile.read(a), datafile.read(b)
    ok = len(x) == len(y)
    for (tag, raw, s), (tag2, raw2, s2) in zip(x, y):
        tune = (tunes or {}).get(tag, {})
        ok = ok and tag == tag2 and raw == raw2 and (s == s2 if tune is None else
                                                     unpacked(s, tune) == unpacked(s2, tune) is not None)
    check(what, ok, f"{a}'s sections are not {b}'s")


def example(c):
    """The example's data file by each packer, then by pack.c with no Python on PATH."""
    ex, into = os.path.join(ROOT, "example"), os.path.join(OUT, "example")
    shutil.rmtree(into, ignore_errors=True)
    names = ["EXAMPLE.DAT", "EXAMPLE.DAT.parts", "EXAMPLE.DAT.index"]
    run(sys.executable, "../pack/pack", "--into", into, cwd=ex)
    for n in names:
        os.replace(os.path.join(into, n), os.path.join(into, n + ".py"))
    run(c["xz"], "--into", into, cwd=ex)
    for n in names:
        same(f"the example's {n[11:] or 'data file'}, by each packer", os.path.join(into, n + ".py"),
             os.path.join(into, n))
    run(c["sdk"], "--into", into, cwd=ex)
    alike("the example's data file, by the SDK's encoder", os.path.join(into, "EXAMPLE.DAT"),
          os.path.join(into, "EXAMPLE.DAT.py"))
    os.replace(os.path.join(into, "EXAMPLE.DAT"), os.path.join(into, "EXAMPLE.DAT.sdk"))
    # No Python: PATH holds only the compiler and what it runs.
    bare = os.path.join(OUT, "bare")
    shutil.rmtree(bare, ignore_errors=True)
    os.makedirs(bare)
    for tool in ("cc", "gcc", "as", "ld"):
        if shutil.which(tool):
            os.symlink(shutil.which(tool), os.path.join(bare, tool))
    found = [p for p in os.listdir(bare) if "python" in p]
    shutil.rmtree(os.path.join(into, "makers"), ignore_errors=True)
    r = subprocess.run([c["sdk"], "--into", into], cwd=ex, capture_output=True, text=True,
                       env={"PATH": bare, "HOME": os.environ.get("HOME", "/")})
    check("the example's data file with no Python on PATH", not r.returncode and not found
          and read(os.path.join(into, "EXAMPLE.DAT")) == read(os.path.join(into, "EXAMPLE.DAT.sdk")),
          r.stderr.strip() or "other bytes")


def streams(c):
    """Every kind of stream: datafile.py's file, and pack.c's of what --made
    wrote; and datafile.py's handing them to pack.c."""
    rng = random.Random(7)
    words = [bytes(rng.choice(b"abcdefgh ") for _ in range(rng.randrange(2, 9))) for _ in range(200)]

    def prose(n):
        return b" ".join(rng.choice(words) for _ in range(n))
    sections = [("ZERO", b""), ("TEXT", prose(3000)), ("RAND", rng.randbytes(5000)),
                ("NICE", prose(2000)), ("DEEP", prose(2000)), ("DICT", prose(4000)), ("LCPB", prose(2000)),
                ("MFHC", prose(2000)), ("FAST", prose(2000)), ("PRE6", prose(2000)), ("KEPT", rng.randbytes(300)),
                ("PRE0", prose(2000)), ("PRE3", prose(2000)), ("PRE4", prose(2000)), ("PR3E", prose(2000)),
                ("PR5E", prose(2000)), ("TEXT", prose(100))]
    extreme = lzma.PRESET_EXTREME
    tunes = {"NICE": {"nice_len": 27}, "DEEP": {"nice_len": 12, "depth": 6}, "DICT": {"dict_size": 1 << 16},
             "LCPB": {"lc": 0, "lp": 2, "pb": 0}, "MFHC": {"mf": lzma.MF_HC4},
             "FAST": {"mode": lzma.MODE_FAST, "mf": lzma.MF_HC3, "nice_len": 16}, "PRE6": {"preset": 6},
             "KEPT": None, "PRE0": {"preset": 0}, "PRE3": {"preset": 3}, "PRE4": {"preset": 4},
             "PR3E": {"preset": 3 | extreme}, "PR5E": {"preset": 5 | extreme}}
    under = {"KEPT": [("100", "first.c\n"), ("200", " the second one.c ")]}
    out = os.path.join(OUT, "streams", "S.DAT")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    datafile.write(out, sections, under, tunes=tunes)
    datafile.write_made(out + ".made", sections, tunes, under)
    for n in ("", ".parts", ".index"):
        os.replace(out + n, out + n + ".py")
    run(c["xz"], "-o", out, "--from", out + ".made")
    for n in ("", ".parts", ".index"):
        same(f"every kind of stream: the file{n}", out + n + ".py", out + n)
    run(c["sdk"], "-o", out, "--from", out + ".made")
    alike("every kind of stream, by the SDK's encoder", out, out + ".py", tunes)
    extra = {"lines": ["ab", "cd"]}
    py = datafile.write(out, sections, under, True, tunes, extra)
    for n in ("", ".parts", ".index"):
        os.replace(out + n, out + n + ".py")
    cc = datafile.write(out, sections, under, True, tunes, extra, c=c["xz"])
    for n in ("", ".parts", ".index"):
        same(f"every kind of stream, handed to pack.c: the file{n}", out + n + ".py", out + n)
    check("every kind of stream, handed to pack.c: the report", py[1] == cc[1], f"{py[1]} against {cc[1]}")


def bulk(d):
    """A C file of 600 small functions that call each other, for an image
    whose code is large enough that Heddle packs it in blocks, with its
    opcodes' dictionary, as a game's is: the example's core alone is 4 KB."""
    rng = random.Random(11)
    path = os.path.join(d, "bulk.c")
    os.makedirs(d, exist_ok=True)
    lines = ["#include <stdint.h>", "uint8_t bulk_room[1 << 18];   /* the bss Heddle's scratch is unpacked into */",
             "uint32_t bulk0(uint32_t x) { bulk_room[x & 0x3ffff] = (uint8_t)x; return x * 2654435761u; }"]
    for k in range(1, 600):
        a, b, j = rng.choice((3, 5, 7, 9, 2654435761, 40503, 69069)), rng.randrange(1, 31), rng.randrange(k)
        cases = " ".join(f"case {i}: x = (x << {rng.randrange(1, 31)}) ^ {rng.randrange(256)}u; break;"
                         for i in range(rng.randrange(2, 9)))
        lines.append(f"uint32_t bulk{k}(uint32_t x) {{ x = x * {a}u + {b}u; if (x & {1 << rng.randrange(32)}u) "
                     f"x ^= bulk{j}(x >> {b}); else x += bulk{k - 1}(x); switch (x & 7) {{ {cases} default: x = ~x; }} return x; }}")
    lines.append("__attribute__((used, section(\".flop_table\"))) const void *const bulk_entry = (const void *)bulk599;")
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")
    return path


def image(c):
    """The example's core as an image, by pack/image and by pack.c's image."""
    d = os.path.join(OUT, "image")
    shutil.rmtree(d, ignore_errors=True)
    flags = ["-std=c11", "-Os", "-ffreestanding", "-nostdlib", "-fno-stack-protector",
             "-fno-asynchronous-unwind-tables", "-ffunction-sections", "-fdata-sections", "-fPIE",
             "-mno-red-zone", "-Wall", "-Wextra", "-Werror", "-include", "example/manifest.h"]
    link = ["gcc", "-nostdlib", "-nostartfiles", "-pie", "-Wl,--gc-sections", "-Wl,--build-id=none",
            "-Wl,-z,norelro", "-Wl,--no-dynamic-linker", "-Wl,--no-warn-rwx-segments", "-Wl,-T,pack/image.ld"]

    def linked(name, extra=()):
        o = os.path.join(d, name)
        os.makedirs(o, exist_ok=True)
        objs = []
        for src in ("example/core.c", "base/rt.c", "base/data.c", "heddle/unpack.c", "tests/pack/table.c", *extra):
            obj = os.path.join(o, os.path.basename(src)[:-2] + ".o")
            run("gcc", *flags, "-c", src, "-o", obj, cwd=ROOT)
            objs.append(obj)
        elf, mapfile = os.path.join(o, "core.elf"), os.path.join(o, "core.map")
        run(*link, f"-Wl,-Map,{mapfile}", "-o", elf, *objs, cwd=ROOT)
        return elf, mapfile

    elf, mapfile = linked("core", [bulk(d)])
    for blind in ([], ["--blind"]):
        py, cc, sdk = (os.path.join(d, k + "".join(blind)) for k in ("py", "c", "sdk"))
        os.makedirs(py), os.makedirs(cc), os.makedirs(sdk)
        run(sys.executable, "pack/image", elf, mapfile, py, *blind, cwd=ROOT)
        run(c["xz"], "image", elf, mapfile, cc, *blind, cwd=ROOT)
        run(c["sdk"], "image", elf, mapfile, sdk, *blind, cwd=ROOT)
        for n in ("CORE", "core.img", "CORE.parts"):
            same(f"the example's core{' ' + blind[0] if blind else ''}: {n}", os.path.join(py, n), os.path.join(cc, n))
        for n in ("core.img", "CORE.parts"):
            same(f"the example's core{' ' + blind[0] if blind else ''} by the SDK's encoder: {n}",
                 os.path.join(py, n), os.path.join(sdk, n))
        a, b = read(os.path.join(sdk, "CORE")), read(os.path.join(py, "CORE"))
        rel = struct.unpack_from("<I", a, 20)[0]
        sys.path.insert(0, os.path.join(ROOT, "heddle"))
        import heddle  # noqa: E402  ../heddle/heddle.py, the reader
        check(f"the example's core{' ' + blind[0] if blind else ''} by the SDK's encoder: CORE read back",
              a[:20] == b[:20] and unpacked(a[24:24 + rel], {}) == unpacked(b[24:24 + struct.unpack_from("<I", b, 20)[0]], {})
              and heddle.unpack(a[24 + rel:]) == read(os.path.join(py, "core.img")), "other sections")
    core = read(os.path.join(d, "c", "CORE"))
    check("the example's core has relocations and a grouped member",
          struct.unpack_from("<I", core, 16)[0] >= 12 and core[24 + struct.unpack_from("<I", core, 20)[0]:][:4]
          in (b"HDB2", b"HDX2"), "the member is solid: the image is too small to test its blocks")
    elf, mapfile = linked("deep", ["tests/pack/deep.c"])
    os.makedirs(os.path.join(d, "deep-out"))
    for who, cmd in (("pack/image", [sys.executable, "pack/image"]), ("pack.c", [c["sdk"], "image"])):
        r = subprocess.run([*cmd, elf, mapfile, os.path.join(d, "deep-out")], cwd=ROOT, capture_output=True, text=True)
        check(f"{who} refuses an 8 KB stack frame", r.returncode and "stack frame" in r.stderr and "deep" in r.stderr,
              r.stderr.strip() or "it took it")


def cards():
    """Cards by card.h and card.py, and the ones both refuse."""
    exe = os.path.join(OUT, "card")
    run("gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "tests/pack/card.c", "-o", exe, cwd=ROOT)
    for seed, n, pixels, bad in ((1, 1, 0, 0), (2, 5, 640, 0), (3, 64, 64 * 36, 0), (4, 0, 10, 0),
                                 (5, 65, 10, 0), (6, 9, 100, 1)):
        made = run(exe, str(seed), str(n), str(pixels), *(["bad"] if bad else [])).stdout
        size, = struct.unpack_from("<I", made)
        s = [seed]

        def nxt():
            s[0] = (s[0] * 1103515245 + 12345) & 0xFFFFFFFF
            return s[0] >> 8
        c = [[nxt() & 0xFFFFFF for _ in range(n)] for _ in range(3)]
        px, order = [], []
        for _ in range(pixels):
            px.append(nxt() % n if n else 0)
            order.append(nxt() & 255)
        if bad and pixels:
            px[pixels // 2] = n
        try:
            want = card.section(*c, px, order)
        except ValueError:
            want = b""
        check(f"a card of {n} colours and {pixels} pixels{', one of a colour it lacks' if bad else ''}: "
              f"{'made' if want else 'refused'} alike", made[4:4 + size] == want and size == len(want))


def game(c, made, data, image_dir):
    c = c["xz"]
    if made:
        out = os.path.join(OUT, "game", os.path.basename(data))
        run(c, "-o", out, "--from", made)
        same(f"{data}, of its packer's --made, by pack.c", data, out)
    if image_dir:
        o = os.path.join(OUT, "game", "image")
        os.makedirs(o, exist_ok=True)
        run(c, "image", os.path.join(image_dir, "core.elf"), os.path.join(image_dir, "core.map"), o)
        for n in ("CORE", "core.img", "CORE.parts"):
            same(f"{image_dir}'s {n}, by pack.c", os.path.join(image_dir, n), os.path.join(o, n))


def main():
    args = sys.argv[1:]

    def opt(name):
        if name in args:
            i = args.index(name)
            v = args[i + 1]
            del args[i:i + 2]
            return v
        return None
    made, data, image_dir = opt("--made"), opt("--data"), opt("--image")
    if args or bool(made) != bool(data):
        sys.exit(__doc__)
    os.makedirs(OUT, exist_ok=True)
    print("pack.c, held to the Python:")
    c = build()
    if made or image_dir:
        game(c, made, data, image_dir)
    else:
        example(c)
        streams(c)
        image(c)
        cards()
    if fails:
        sys.exit(f"{len(fails)} failed")
    print("ok")


if __name__ == "__main__":
    main()
