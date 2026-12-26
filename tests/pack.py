"""tests/pack.py: floplib's packer in C (pack/pack.c) held to the Python
(pack/pack, datafile.py, image, card.py), the reference, byte for byte.
Run from the repository's root:

  python3 tests/pack.py [--made FILE --data FILE] [--image DIR] [--shells DIR]

pack.c, built by gcc and by clang with every warning an error, as it is
and with liblzma (-DHEDDLE_LIBLZMA), and: the liblzma build's files the
Python's byte for byte, whose LZMA is liblzma's too; the build as it is,
whose streams the LZMA SDK's encoder makes, its files the Python's but for
the streams' bytes, each stream read back to the same section. Every data
file and stream is read back by the game's own loader (base/data.c and
Heddle's decoder, tests/pack/load.c), as a shell links it and as an image
does, never by another decoder: one with a wider window took a stream the
game refuses. Of:
- the example's data file, its .parts and its .index, from its sections by
  each packer (look.c beside look.py), and by pack.c again with no Python
  on PATH;
- sections of every kind of stream (each key a section's TUNE may set, a
  preset of each kind, CORE stored, and with parts), packed by datafile.py,
  which writes them for pack.c's --from (--made), and by pack.c from them;
  and by datafile.py handing them to pack.c (write(c=...)), its index's
  extra keys too; and the settings the game's loader could not read, which
  both refuse in the same words;
- a section of 9 MiB whose noise comes again 9 MiB on, which a window wider
  than the decoder's 8 MiB packed into a file the game refused;
- the example's core linked as an image (tests/pack/table.c), its CORE,
  core.img and CORE.parts by pack/image and by pack.c's image, and --blind
  too; a core whose bss is smaller than the decoder's scratch
  (tests/pack/small.c), its CORE alike by each and loaded by base/image.c
  into just the memory it asks (tests/pack/run.c); and an image with an 8 KB stack frame
  (tests/pack/deep.c), which both refuse; and the finish a sized game takes, with the tilt-shift
  (tests/pack/sized.c), which both pack;
- the example's executables, linked by linux/build and windows/build
  and packed by pack.c (flop-pack linux and windows, pack/exe.c), and by
  linux/pack.py and windows/pack.py, with their .parts; by the SDK's
  encoder, the same but for the stream, which unpacks to the same
  program; and the inputs both refuse, in the same words;
- the example's Windows executable with an icon (--icon), packed by each
  from three masters (a soft-edged square at 320 pixels, all clear, and
  noise): its resources read back as Explorer reads them, each picture
  Pillow's reduction of the master; and the masters both refuse;
- cards made by card.h (tests/pack/card.c) and by card.py, and those both
  refuse;
- a data file with its core's section empty (--empty-core), of a game whose
  core is never built;
- the example built whole (example/build) with no Python on PATH.

A game holds the C to its own files: --made FILE --data FILE packs FILE,
which its packer wrote with --made, by the liblzma build, and compares it
with its data file; --image DIR makes the section of DIR/core.elf and
DIR/core.map and compares it with DIR's CORE, core.img and CORE.parts;
--shells DIR packs a game's executables again from what its builds
linked in DIR (its build directory: DIR/linux/linked.elf and .map,
DIR/windows/linked.exe and .map) and compares them, and their .parts, with
those in DIR.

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
EFFECTS = ("sound/sfx.c", "sound/place.c", "base/fix.c")   # the example's sound, compiled with its core
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(ROOT, "pack"))
import card  # noqa: E402  pack/card.py
import datafile  # noqa: E402  pack/datafile.py
import icon  # noqa: E402  pack/icon.py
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
    # windows.h defines these as macros, so a tool a release builds there can name nothing by them.
    for tool in ("pack/pack.c", "tools/glb/glb.c", "tools/fx/fx.c"):
        r = subprocess.run(["gcc", "-std=c11", "-fsyntax-only", "-Dsmall=char", "-Dnear=", "-Dfar=", tool],
                           cwd=ROOT, capture_output=True, text=True)
        check(f"{tool} uses no name windows.h takes", not r.returncode, r.stderr.strip())
    for kind, extra in (("shell", []), ("image", ["-DHEDDLE_CHECKED"])):
        exe = LOAD[kind] = os.path.join(OUT, f"load-{kind}")
        r = subprocess.run(["gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", *extra, "tests/pack/load.c",
                            "base/data.c", "heddle/unpack.c", "heddle/unsplit.c", "-o", exe],
                           cwd=ROOT, capture_output=True, text=True)
        check(f"the game's loader builds as {'an image' if extra else 'a shell'} links it", not r.returncode,
              r.stderr.strip())
    return made


LOAD = {}   # the game's loader, tests/pack/load.c, by how it is built: shell, image


def by_loader(what, args, stdin=None):
    """What each build of the game's loader gives for args, the same from
    both, or None if both refuse it."""
    got = [subprocess.run([LOAD[k], *args], input=stdin, capture_output=True) for k in ("shell", "image")]
    if got[0].returncode != got[1].returncode or got[0].returncode > 1 or got[0].stdout != got[1].stdout:
        check(f"{what}: both builds of the game's loader read it alike", False,
              " / ".join(g.stderr.decode().strip() or f"exit {g.returncode}" for g in got))
        return None
    return None if got[0].returncode else got[0].stdout


def loaded(path):
    """The sections of the data file at path as the game loads them,
    [(tag, bytes)] (CORE and CARD empty: the shells'), or None if refused."""
    out = by_loader(path, [path])
    if out is None:
        return None
    sections, at = [], 0
    while at < len(out):
        nl = out.index(b"\n", at)
        tag, size = out[at:nl].split()
        sections.append((tag.decode(), out[nl + 1:nl + 1 + int(size)]))
        at = nl + 1 + int(size)
    return sections


def expected(sections):
    """What loaded() gives of a file of sections, [(tag, raw bytes)]."""
    return [(tag, b"" if tag in ("CORE", "CARD") else raw) for tag, raw in sections]


def unpacked(what, stream, size):
    """A raw stream of size bytes read back whole by the game's decoder,
    as image.c reads the core's relocations: its bytes, or None."""
    return by_loader(what, ["-", str(size)], stream)


def alike(what, a, b):
    """a, a file of the build as it is, is b's, the Python's, but for its
    streams' bytes: the same sections, the game's loader reading each
    stream of a back to b's, and the same stored bytes."""
    x, y = datafile.read(a), datafile.read(b)
    ok = len(x) == len(y) and all(tag == tag2 and raw == raw2 and (s == s2 or tag != "CORE")
                                  for (tag, raw, s), (tag2, raw2, s2) in zip(x, y))
    ok = ok and loaded(a) == loaded(b) is not None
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
    check("the example's data file, read by the game's loader", loaded(os.path.join(into, "EXAMPLE.DAT.py")),
          "it refuses it")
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


def empty_core(c):
    """The data file with its core's section empty (--empty-core) by each
    packer, of a game whose core is never built: neither asks for it, the
    loader finds the section, by which games tell a whole file, and nothing
    goes to where what ships does."""
    game = os.path.join(OUT, "empty")
    shutil.rmtree(game, ignore_errors=True)
    os.makedirs(game)
    for name, text in (("manifest.h", '#define GAME_DATA "EMPTY.DAT"\n#define GAME_SECTIONS "sections"\n'
                        '#define GAME_CORE "no/such/core"\n'),
                       ("sections", "one\ncore\ntwo\n"),
                       *((f"{n}.c", f'#include <stdio.h>\nint main(void) {{ return printf("{n.upper()}_ 5\\n{n}{n[:2]}") < 0; }}\n')
                         for n in ("one", "two")),
                       *((f"{n}.py", f'def pack(a):\n    return [("{n.upper()}_", b"{n}{n[:2]}")]\n') for n in ("one", "two"))):
        with open(os.path.join(game, name), "w") as f:
            f.write(text)
    run(sys.executable, os.path.join(ROOT, "pack", "pack"), "--empty-core", "dev/EMPTY.DAT", cwd=game)
    names = ["dev/EMPTY.DAT", "dev/EMPTY.DAT.parts", "dev/EMPTY.DAT.index"]
    for n in names:
        os.replace(os.path.join(game, n), os.path.join(game, n + ".py"))
    run(c["xz"], "--empty-core", "dev/EMPTY.DAT", cwd=game)
    for n in names:
        same(f"an empty core, {n[13:] or 'the file'}, by each packer", os.path.join(game, n + ".py"),
             os.path.join(game, n))
    check("an empty core, read by the game's loader",
          loaded(os.path.join(game, names[0])) == [("ONE_", b"oneon"), ("CORE", b""), ("TWO_", b"twotw")], "other sections")
    check("--empty-core leaves what ships alone", not os.path.exists(os.path.join(game, "build")), "it made build/")


def streams(c):
    """Every kind of stream: datafile.py's file, and pack.c's of what --made
    wrote; and datafile.py's handing them to pack.c."""
    rng = random.Random(7)
    words = [bytes(rng.choice(b"abcdefgh ") for _ in range(rng.randrange(2, 9))) for _ in range(200)]

    def prose(n):
        return b" ".join(rng.choice(words) for _ in range(n))
    sections = [("ZERO", b""), ("TEXT", prose(3000)), ("RAND", rng.randbytes(5000)),
                ("NICE", prose(2000)), ("DEEP", prose(2000)), ("DICT", prose(4000)), ("LCPB", prose(2000)),
                ("MFHC", prose(2000)), ("FAST", prose(2000)), ("PRE6", prose(2000)), ("CORE", rng.randbytes(300)),
                ("PRE0", prose(2000)), ("PRE3", prose(2000)), ("PRE4", prose(2000)), ("PR3E", prose(2000)),
                ("PR5E", prose(2000)), ("WIDE", prose(2000)), ("TEXT", prose(100))]
    extreme = lzma.PRESET_EXTREME
    tunes = {"NICE": {"nice_len": 27}, "DEEP": {"nice_len": 12, "depth": 6}, "DICT": {"dict_size": 1 << 16},
             "LCPB": {"lc": 3, "lp": 0, "pb": 2}, "MFHC": {"mf": lzma.MF_HC4},
             "FAST": {"mode": lzma.MODE_FAST, "mf": lzma.MF_HC3, "nice_len": 16}, "PRE6": {"preset": 6},
             "CORE": None, "PRE0": {"preset": 0}, "PRE3": {"preset": 3}, "PRE4": {"preset": 4},
             "PR3E": {"preset": 3 | extreme}, "PR5E": {"preset": 5 | extreme}, "WIDE": {"dict_size": 1 << 23}}
    under = {"CORE": [("100", "first.c\n"), ("200", " the second one.c ")]}
    out = os.path.join(OUT, "streams", "S.DAT")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    datafile.write(out, sections, under, tunes=tunes)
    datafile.write_made(out + ".made", sections, tunes, under)
    for n in ("", ".parts", ".index"):
        os.replace(out + n, out + n + ".py")
    run(c["xz"], "-o", out, "--from", out + ".made")
    for n in ("", ".parts", ".index"):
        same(f"every kind of stream: the file{n}", out + n + ".py", out + n)
    check("every kind of stream, read by the game's loader", loaded(out + ".py") == expected(sections),
          "not the sections packed")
    run(c["sdk"], "-o", out, "--from", out + ".made")
    alike("every kind of stream, by the SDK's encoder", out, out + ".py")
    extra = {"lines": ["ab", "cd"]}
    py = datafile.write(out, sections, under, True, tunes, extra)
    for n in ("", ".parts", ".index"):
        os.replace(out + n, out + n + ".py")
    cc = datafile.write(out, sections, under, True, tunes, extra, c=c["xz"])
    for n in ("", ".parts", ".index"):
        same(f"every kind of stream, handed to pack.c: the file{n}", out + n + ".py", out + n)
    check("every kind of stream, handed to pack.c: the report", py[1] == cc[1], f"{py[1]} against {cc[1]}")


def far(c):
    """The input a window wider than the decoder's packed into a file the
    game refused: 4 KiB of noise, 9 MiB of zeros and the noise again, whose
    match is 9 MiB back. Each packer's file, read back whole by the game's
    loader."""
    noise = random.Random(5).randbytes(4096)
    sections = [("AWAY", noise + bytes(9 << 20) + noise)]
    out = os.path.join(OUT, "far", "F.DAT")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    datafile.write(out, sections)
    datafile.write_made(out + ".made", sections, {})
    os.replace(out, out + ".py")
    run(c["xz"], "-o", out, "--from", out + ".made")
    same("a match 9 MiB back: the file, by each packer", out + ".py", out)
    run(c["sdk"], "-o", out + ".sdk", "--from", out + ".made")
    for who, f in (("the Python", out + ".py"), ("the SDK's encoder", out + ".sdk")):
        check(f"a match 9 MiB back, by {who} ({os.path.getsize(f)} bytes), read by the game's loader",
              loaded(f) == expected(sections), "it refuses it")


def refused(c):
    """What the game's loader could not read: refused by datafile.py and by
    pack.c, in the same words."""
    out = os.path.join(OUT, "refused", "R.DAT")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    for tag, tune in (("TEXT", {"dict_size": (1 << 23) + 1}), ("TEXT", {"lc": 0}), ("TEXT", {"lc": 2, "lp": 1}),
                      ("TEXT", {"pb": 0}), ("KEPT", None), ("CORE", {})):
        sections, tunes = [(tag, b"bytes the game would not read")], {tag: tune}
        try:
            datafile.write(out, sections, tunes=tunes)
            py = "it took it"
        except SystemExit as e:
            py = str(e)
        datafile.write_made(out + ".made", sections, tunes)
        r = subprocess.run([c["sdk"], "-o", out, "--from", out + ".made"], capture_output=True, text=True)
        check(f"section {tag} {'stored' if tune is None else tune or 'not stored'}: refused alike by each packer",
              r.returncode == 1 and py.startswith("floplib pack: section") and r.stderr.strip() == py,
              f"{py!r} against {r.stderr.strip()!r}")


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

    example_core = ("example/core.c", "base/rt.c", "base/data.c", "heddle/unpack.c", "tests/pack/table.c", *EFFECTS)

    def linked(name, srcs, more=()):   # more: sources built as a sized game's (GAME_MAX_W), tilting
        o = os.path.join(d, name)
        os.makedirs(o, exist_ok=True)
        objs = []
        for src in [*srcs, *more]:
            obj = os.path.join(o, os.path.basename(src)[:-2] + ".o")
            sized = ["-DGAME_MAX_W=1920", "-DGAME_MAX_H=1080", "-DRD_TILT=1", "-I", "tests", "-I", "."] if src in more else []
            run("gcc", *flags, *sized, "-c", src, "-o", obj, cwd=ROOT)
            objs.append(obj)
        elf, mapfile = os.path.join(o, "core.elf"), os.path.join(o, "core.map")
        run(*link, f"-Wl,-Map,{mapfile}", "-o", elf, *objs, cwd=ROOT)
        return elf, mapfile

    elf, mapfile = linked("core", [*example_core, bulk(d)])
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
        nrel, rel = struct.unpack_from("<II", a, 16)
        sys.path.insert(0, os.path.join(ROOT, "heddle"))
        import heddle  # noqa: E402  ../heddle/heddle.py, the reader
        check(f"the example's core{' ' + blind[0] if blind else ''} by the SDK's encoder: CORE read back",
              a[:20] == b[:20] and unpacked("the SDK's relocations", a[24:24 + rel], 4 * nrel)
              == unpacked("the Python's relocations", b[24:24 + struct.unpack_from("<I", b, 20)[0]], 4 * nrel) is not None
              and heddle.unpack(a[24 + rel:]) == read(os.path.join(py, "core.img")), "other sections")
    core = read(os.path.join(d, "c", "CORE"))
    check("the example's core has relocations and a grouped member",
          struct.unpack_from("<I", core, 16)[0] >= 12 and core[24 + struct.unpack_from("<I", core, 20)[0]:][:4]
          in (b"HDB2", b"HDX2"), "the member is solid: the image is too small to test its blocks")
    # A core whose bss is smaller than the decoder's scratch: the section
    # asks for the pages it needs past it, and the loader takes it so.
    elf, mapfile = linked("small", ["tests/pack/small.c", "tests/pack/table.c"])
    syms = dict(reversed(l.split()[::2]) for l in run("nm", elf, cwd=ROOT).stdout.decode().splitlines())
    bss = int(syms["__bss_end"], 16) - -(-int(syms["__end"], 16) // 4096) * 4096
    runner = os.path.join(OUT, "run")
    r = subprocess.run(["gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-DHEDDLE_CHECKED", "-include",
                        "example/manifest.h", "tests/pack/run.c", "base/image.c", "heddle/unpack.c",
                        "heddle/unsplit.c", "-o", runner], cwd=ROOT, capture_output=True, text=True)
    check("tests/pack/run.c builds with base/image.c", not r.returncode, r.stderr.strip())
    got = []
    for who, cmd in (("pack/image", [sys.executable, "pack/image"]), ("pack.c", [c["xz"], "image"])):
        o = os.path.join(d, "small-" + who.replace("/", "-"))
        os.makedirs(o)
        r = subprocess.run([*cmd, elf, mapfile, o], cwd=ROOT, capture_output=True, text=True)
        core = read(os.path.join(o, "CORE")) if not r.returncode else bytes(40)
        total, relbytes = struct.unpack_from("<I", core, 0)[0], struct.unpack_from("<I", core, 20)[0]
        scratch = struct.unpack_from("<I", core, 24 + relbytes + 8)[0]                   # the member's
        room = total - (-(-struct.unpack_from("<I", core, 24 + relbytes + 4)[0] // 4096) * 4096)
        check(f"{who} packs a core whose bss is smaller than the decoder's scratch",
              not r.returncode and bss < scratch <= room, r.stderr.strip() or
              f"its bss {bss:,}, the scratch {scratch:,}, the section's bss {room:,}")
        ran = subprocess.run([runner, os.path.join(o, "CORE")], capture_output=True, text=True)
        check(f"{who}'s image of that core loads and runs, in just the memory it asks",
              not ran.returncode and ran.stdout.split()[:1] == [str(total)], ran.stderr.strip() or f"exit {ran.returncode}")
        got.append(core)
    check("that core's CORE, alike by each packer", got[0] == got[1], "they differ")
    elf, mapfile = linked("deep", [*example_core, "tests/pack/deep.c"])
    os.makedirs(os.path.join(d, "deep-out"))
    for who, cmd in (("pack/image", [sys.executable, "pack/image"]), ("pack.c", [c["sdk"], "image"])):
        r = subprocess.run([*cmd, elf, mapfile, os.path.join(d, "deep-out")], cwd=ROOT, capture_output=True, text=True)
        check(f"{who} refuses an 8 KB stack frame", r.returncode and "stack frame" in r.stderr and "deep" in r.stderr,
              r.stderr.strip() or "it took it")
    elf, mapfile = linked("sized", example_core, ("render/frame.c", "render/view.c", "tests/pack/sized.c"))
    os.makedirs(os.path.join(d, "sized-out"))
    for who, cmd in (("pack/image", [sys.executable, "pack/image"]), ("pack.c", [c["sdk"], "image"])):
        r = subprocess.run([*cmd, elf, mapfile, os.path.join(d, "sized-out")], cwd=ROOT, capture_output=True, text=True)
        check(f"{who} packs a sized game's finish, tilting (RD_TILT)", not r.returncode, r.stderr.strip())


def fnv(data, h=0x811C9DC5):
    for b in data:
        h = (h ^ b) * 16777619 & 0xFFFFFFFF
    return h


def shells(c):
    """The example's shells, linked by linux/build and windows/build and
    packed by pack.c (flop-pack linux and windows, pack/exe.c) and by
    linux/pack.py and windows/pack.py; the inputs both refuse."""
    sys.path.insert(0, os.path.join(ROOT, "heddle"))
    import heddle  # noqa: E402  ../heddle/heddle.py, the reader
    d = os.path.join(OUT, "shells")
    shutil.rmtree(d, ignore_errors=True)
    flags = ["-std=c11", "-Os", "-ffreestanding", "-nostdlib", "-fno-stack-protector",
             "-fno-asynchronous-unwind-tables", "-ffunction-sections", "-fdata-sections", "-Wall", "-Wextra",
             "-Werror", "-include", "example/manifest.h"]
    for system, cc in (("linux", ["gcc", "-fno-pic"]), ("windows", ["clang", "--target=x86_64-pc-windows-msvc"])):
        objs = []
        os.makedirs(os.path.join(d, "core-" + system))
        for src in ("example/core.c", "base/rt.c", "base/data.c", *EFFECTS):
            objs.append(os.path.join(d, "core-" + system, os.path.basename(src)[:-2] + ".o"))
            run(*cc, *flags, "-c", src, "-o", objs[-1], cwd=ROOT)
        run(f"{system}/build", "--core", " ".join(objs), "example/manifest.h", d, cwd=ROOT,
            env={**os.environ, "FLOP_PACK": c["xz"]})
    for system, exe, linked in (("linux", "EXAMPLE.COM", "linked.elf"), ("windows", "EXAMPLE.EXE", "linked.exe")):
        ins = [os.path.join(d, system, linked), os.path.join(d, system, "linked.map")]
        py, sdk = os.path.join(d, "py-" + exe), os.path.join(d, "sdk-" + exe)
        run(sys.executable, f"{system}/pack.py", *ins, py, cwd=ROOT)
        run(c["sdk"], system, *ins, sdk, cwd=ROOT)
        built = os.path.join(d, exe)
        same(f"the example's {exe}, by {system}/build on pack.c, and by {system}/pack.py", py, built)
        lines = [open(f + ".parts").read().split("\n")[1:] for f in (py, built, sdk)]
        check(f"the example's {exe}.parts, by each packer", lines[0] == lines[1], "they differ")
        # The SDK's: the same parts but for the stream's bytes, which unpack
        # to the same program, and the stub's words of it right.
        def layout(f):
            """(headers, stub, stream) of a packed file's parts: the
            headers' line, the stub's lines up to the stream's."""
            rows = [x.split() for x in open(f + ".parts").read().split("\n")[1:] if x and not x.startswith("  ")]
            sizes = [int(r[0].replace(",", "")) for r in rows]
            k = [r[1] for r in rows].index("packed")
            extra = 8 if system == "linux" else 0       # the hash and the scratch's size, before the stream
            return sizes[0], sum(sizes[1:k]) - extra, extra, sizes[k]
        (h, n, extra, m), (h2, n2, _, m2) = layout(sdk), layout(py)
        a, b = read(sdk), read(py)
        sa, sb = a[h + n + extra:h + n + extra + m], b[h2 + n2 + extra:h2 + n2 + extra + m2]
        scratch = struct.unpack_from("<I", sa, 8)[0]
        if system == "linux":
            words = struct.pack("<II", fnv(struct.pack("<I", scratch) + sa), scratch) == a[h + n:h + n + 8]
        else:
            words = struct.pack("<II", m, fnv(sa)) in a[h:h + n]
        same_parts = [x for x in lines[2] if "packed" not in x and "padding  alignment" not in x[:30]] == \
            [x for x in lines[0] if "packed" not in x and "padding  alignment" not in x[:30]]
        check(f"the example's {exe} by the SDK's encoder: the Python's but for its stream",
              (h, n) == (h2, n2) and same_parts and words and heddle.unpack(sa) == heddle.unpack(sb),
              "it is not")
    # What both refuse, in the same words.
    bad = os.path.join(d, "bad")
    os.makedirs(bad)
    cut = os.path.join(bad, "cut.elf")
    with open(cut, "wb") as f:
        f.write(read(os.path.join(d, "linux", "linked.elf"))[:4096])
    empty = os.path.join(bad, "empty.map")
    open(empty, "w").close()
    lmap, wmap = os.path.join(d, "linux", "linked.map"), os.path.join(d, "windows", "linked.map")
    for system, src, mapfile, why in (
            ("linux", lmap, lmap, "not an x86-64 ELF executable"),
            ("linux", os.path.join(d, "linux", "linux.elf"), lmap, "not one pack was written for"),
            ("linux", cut, lmap, "no section headers"),
            ("windows", os.path.join(d, "linux", "linked.elf"), wmap, "is not an x86-64 PE file"),
            ("windows", os.path.join(d, "windows", "EXAMPLE.EXE"), wmap, "not .stub"),
            ("windows", os.path.join(d, "windows", "linked.exe"), empty, "not one symbol `packed`")):
        out = os.path.join(bad, "out")
        said = []
        for cmd in ([sys.executable, f"{system}/pack.py"], [c["sdk"], system]):
            r = subprocess.run([*cmd, src, mapfile, out], cwd=ROOT, capture_output=True, text=True)
            said.append((r.returncode != 0, r.stderr.strip()))
        check(f"{system}/pack.py and pack.c refuse {os.path.basename(src)} with {os.path.basename(mapfile)}, alike",
              said[0] == said[1] and said[0][0] and why in said[0][1], f"{said[0]} against {said[1]}")


def resources(path):
    """The icon a packed executable gives Explorer: [(side, PNG)] as its
    RT_GROUP_ICON 1 lists its RT_ICONs, each found through data directory
    2 and checked to lie in .stub, in the file."""
    f = read(path)
    pe = struct.unpack_from("<I", f, 0x3C)[0]
    nsec, optsize = struct.unpack_from("<H12xH", f, pe + 6)
    opt = pe + 24
    rva, size = struct.unpack_from("<II", f, opt + 112 + 16)
    o = opt + optsize + 40 * (nsec - 1)
    name, (vsize, va, raw, ptr) = f[o:o + 8].rstrip(b"\0"), struct.unpack_from("<IIII", f, o + 8)
    assert name == b".stub" and va <= rva and rva + size <= va + min(vsize, raw), "not in .stub"

    def at(r):
        assert va <= r < va + raw, f"rva {r:#x} outside .stub"
        return ptr + r - va

    def entries(r):
        named, ids = struct.unpack_from("<HH", f, at(r) + 12)
        assert not named
        return [struct.unpack_from("<II", f, at(r) + 16 + 8 * i) for i in range(ids)]

    def leaf(off):
        (lang, e), = entries(rva + (off & 0x7FFFFFFF))
        d, n = struct.unpack_from("<II", f, at(rva + e))
        return f[at(d):at(d) + n]
    kinds = dict(entries(rva))
    pics = {k: leaf(v) for k, v in entries(rva + (kinds[3] & 0x7FFFFFFF))}
    (gid, g), = entries(rva + (kinds[14] & 0x7FFFFFFF))
    group = leaf(g)
    out = []
    for i in range(struct.unpack_from("<H", group, 4)[0]):
        w, h, _, _, planes, bits, n, k = struct.unpack_from("<BBBBHHIH", group, 6 + 14 * i)
        assert w == h and planes == 1 and bits == 32 and len(pics[k]) == n
        out.append((w or 256, pics[k]))
    return out


def exe_icon(c):
    """The example's WINDOWS.EXE with an icon: by windows/pack.py and by
    pack.c, alike; read back as Explorer reads it; and the masters both
    refuse."""
    try:
        from PIL import Image
    except ImportError:
        Image = None
    import io
    d = os.path.join(OUT, "shells")
    ins = [os.path.join(d, "windows", "linked.exe"), os.path.join(d, "windows", "linked.map")]
    o = os.path.join(OUT, "icon")
    shutil.rmtree(o, ignore_errors=True)
    os.makedirs(o)
    rnd = random.Random(5)

    def square(side):
        px = bytearray()
        for y in range(side):
            for x in range(side):
                e = max(abs(x - side / 2 + 0.5), abs(y - side / 2 + 0.5)) - side * 0.4
                a = 255 if e < 0 else 0 if e > 6 else int(255 * (1 - e / 6))
                px += bytes(((x * 3) & 255, (y * 5) & 255, rnd.randrange(64), a))
        return px
    masters = {"square": (320, square(320)), "clear": (256, bytes(256 * 256 * 4)),
               "noise": (256, bytes(rnd.randrange(256) for _ in range(256 * 256 * 4)))}
    for what, (side, px) in masters.items():
        master = os.path.join(o, f"{what}.png")
        with open(master, "wb") as f:
            f.write(icon.png(px, side))
        py, xz = os.path.join(o, f"py-{what}.exe"), os.path.join(o, f"xz-{what}.exe")
        run(sys.executable, "windows/pack.py", *ins, py, "--icon", master, cwd=ROOT)
        run(c["xz"], "windows", *ins, xz, "--icon", master, cwd=ROOT)
        same(f"the example's EXAMPLE.EXE with the icon of a {what} master, by windows/pack.py and pack.c", py, xz)
        check(f"its .parts, alike", read(py + ".parts").split(b"\n")[1:] == read(xz + ".parts").split(b"\n")[1:],
              "they differ")
        try:
            got = resources(xz)
        except (AssertionError, KeyError, ValueError, struct.error) as e:
            check(f"its resources, read as Explorer reads them", False, repr(e))
            continue
        check(f"its RT_GROUP_ICON lists {', '.join(str(s) for s in icon.EXE_SIDES)} pixels",
              [s for s, _ in got] == list(icon.EXE_SIDES), repr([s for s, _ in got]))
        if Image:
            im = Image.open(master).convert("RGBa")
            for s, p in got:
                want = im.resize((s, s), Image.Resampling.BOX).convert("RGBA").tobytes()
                pic = Image.open(io.BytesIO(p))
                check(f"its {s} pixel picture, a PNG of the master as Pillow reduces it",
                      pic.format == "PNG" and pic.size == (s, s) and pic.convert("RGBA").tobytes() == want,
                      "it differs")
    # a 16 drawn by hand beside the master, its pixels opaque or clear, kept as drawn
    px = b"".join(bytes((rnd.randrange(256), rnd.randrange(256), rnd.randrange(256), 255)) if rnd.randrange(5) else bytes(4)
                  for _ in range(256))
    master, own = os.path.join(o, "square.png"), os.path.join(o, "square-16.png")
    with open(own, "wb") as f:
        f.write(icon.png(px, 16))
    before = resources(os.path.join(o, "xz-square.exe"))
    py, xz = os.path.join(o, "py-own.exe"), os.path.join(o, "xz-own.exe")
    run(sys.executable, "windows/pack.py", *ins, py, "--icon", master, cwd=ROOT)
    run(c["xz"], "windows", *ins, xz, "--icon", master, cwd=ROOT)
    same("the example's EXAMPLE.EXE with a 16 pixel icon drawn by hand, by windows/pack.py and pack.c", py, xz)
    got = resources(xz)
    check("its 16 pixel picture is the one drawn, its others the master's",
          got[0] == (16, icon.png(px, 16)) and got[1:] == before[1:], "they differ")
    wrong = os.path.join(o, "wrong.png")
    shutil.copy(master, wrong)
    shutil.copy(master, wrong[:-4] + "-16.png")
    small = os.path.join(o, "small.png")
    with open(small, "wb") as f:
        f.write(icon.png(bytes(128 * 128 * 4), 128))
    for what, master, why in (("a master of 128 pixels", small, "smaller than 256 pixels"),
                              ("a hand-drawn 16 of 320 pixels", wrong, "its side 16"),
                              ("no master", os.path.join(o, "none.png"), "cannot read"),
                              ("not a PNG", ins[1], "not a PNG")):
        said = []
        for cmd in ([sys.executable, "windows/pack.py"], [c["sdk"], "windows"]):
            r = subprocess.run([*cmd, *ins, os.path.join(o, "out.exe"), "--icon", master], cwd=ROOT,
                               capture_output=True, text=True)
            said.append((r.returncode != 0, r.stderr.strip()))
        check(f"windows/pack.py and pack.c refuse {what} for the icon, alike",
              said[0] == said[1] and said[0][0] and why in said[0][1], f"{said[0]} against {said[1]}")


def no_python():
    """The example built whole, its shells and its data file, with no
    Python on PATH: every program on PATH but Python's, the packer built
    by the build itself."""
    bare, bin_ = os.path.join(OUT, "bare-path"), os.path.join(OUT, "bare-bin")
    for p in (bare, bin_):
        shutil.rmtree(p, ignore_errors=True)
        os.makedirs(p)
    for directory in os.environ.get("PATH", "").split(os.pathsep):
        if not os.path.isdir(directory):
            continue
        for name in os.listdir(directory):
            path, link = os.path.join(directory, name), os.path.join(bare, name)
            if "python" in name.lower() or os.path.lexists(link):
                continue
            if os.path.isfile(path) and os.access(path, os.X_OK):
                os.symlink(path, link)
    env = {"PATH": bare, "HOME": os.environ.get("HOME", "/"), "FLOPLIB_BIN": bin_}
    r = subprocess.run(["sh", "example/build"], cwd=ROOT, capture_output=True, text=True, env=env)
    found = [p for p in os.listdir(bare) if "python" in p.lower()]
    check("the example built whole with no Python on PATH", not r.returncode and not found,
          (r.stdout + r.stderr).strip()[-2000:] or f"python on PATH: {found}")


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


def game_shells(c, d):
    """A game's shipped executables, in its build directory d, packed again
    from what its linux/build and windows/build linked there, by the
    liblzma build, and held to it: each file whose .parts says
    linux/pack or windows/pack wrote it."""
    o = os.path.join(OUT, "game", "shells")
    os.makedirs(o, exist_ok=True)
    found = 0
    for name in sorted(os.listdir(d)):
        if not name.endswith(".parts"):
            continue
        with open(os.path.join(d, name)) as f:
            first = f.readline()
            given = f.read()
        for system, linked in (("linux", "linked.elf"), ("windows", "linked.exe")):
            if first.rstrip().endswith(f"written by floplib/{system}/pack"):
                exe = name[:-len(".parts")]
                # An icon, windows/build's: the game's master, from its root.
                master = ["--icon", os.path.join(d, "..", "content", "art", "icon.png")] \
                    if " data     icon\n" in given else []
                run(c["xz"], system, os.path.join(d, system, linked), os.path.join(d, system, "linked.map"),
                    os.path.join(o, exe), *master)
                same(f"{d}'s {exe}, by pack.c", os.path.join(d, exe), os.path.join(o, exe))
                tails = [open(os.path.join(x, name)).read().split("\n", 1)[1] for x in (d, o)]
                check(f"{d}'s {name}, by pack.c", tails[0] == tails[1], "they differ")
                found += 1
    check(f"{d} has packed executables", found, "none: no .parts written by linux/pack or windows/pack")


def main():
    args = sys.argv[1:]

    def opt(name):
        if name in args:
            i = args.index(name)
            v = args[i + 1]
            del args[i:i + 2]
            return v
        return None
    made, data, image_dir, shells_dir = opt("--made"), opt("--data"), opt("--image"), opt("--shells")
    if args or bool(made) != bool(data):
        sys.exit(__doc__)
    os.makedirs(OUT, exist_ok=True)
    print("pack.c, held to the Python:")
    c = build()
    if made or image_dir or shells_dir:
        game(c, made, data, image_dir)
        if shells_dir:
            game_shells(c, shells_dir)
    else:
        example(c)
        empty_core(c)
        streams(c)
        far(c)
        refused(c)
        image(c)
        shells(c)
        exe_icon(c)
        cards()
        no_python()
    if fails:
        sys.exit(f"{len(fails)} failed")
    print("ok")


if __name__ == "__main__":
    main()
