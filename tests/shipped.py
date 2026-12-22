"""tests/shipped.py: check/shipped.py finds a word wherever a game can hold
it, and not where it isn't. After example/build, from the repository's root:

  python3 tests/shipped.py

A floppy is made (locket/) of the example's own executables, a data file
whose core and section hold a word each, and credits; and a page of the
same data file, with a picture whose note is packed. Each word is found at
its depth, one that is only part of a longer word or allowed is not, and
none is found in half a million bytes made at random.
"""
import base64
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import zlib

sys.dont_write_bytecode = True
sys.path[:0] = ["pack", "heddle"]
import datafile  # noqa: E402  pack/datafile.py
import heddle  # noqa: E402  heddle/heddle.py

O = "build/shipped"


def write(name, data):
    os.makedirs(os.path.dirname(f"{O}/{name}"), exist_ok=True)
    with open(f"{O}/{name}", "wb") as f:
        f.write(data)


def run(words, *paths):
    write("words.txt", words.encode())
    r = subprocess.run([sys.executable, "check/shipped.py", f"{O}/words.txt", *(f"{O}/{p}" for p in paths)],
                       capture_output=True, text=True)
    if r.stderr:
        sys.exit(f"FAIL shipped: {r.stderr}")
    return r.returncode, r.stdout


def main():
    shutil.rmtree(O, ignore_errors=True)
    noise = random.Random(1).randbytes(500000)
    image = (bytes(512) + b"\0by Corewright\0" + bytes(4096))
    core = struct.pack("<6I", len(image), 0, 0, 12, 0, 0) + heddle.pack(image, (0, 512))
    section = noise[:3000] + b"\0Ed\0" + noise[3000:6000] + "\0by Widewright\0".encode("utf-16le")
    data, _ = datafile.assemble([("CORE", len(core), core), ("WORD", len(section), datafile.stream(section))])
    for f in ("EXAMPLE.COM", "EXAMPLE.EXE"):
        write(f"disk/{f}", open(f"build/example/{f}", "rb").read())
    write("disk/GAME.DAT", data)
    write("disk/CREDITS.TXT", b"A game.\nMade by Penwright.\nWith thanks to Edwina and Ed-Lib.\n")
    subprocess.run(["cc", "-O1", "-o", f"{O}/locket", "locket/main.c", "locket/locket.c"], check=True)
    subprocess.run([f"{O}/locket", "make", f"{O}/disk", "-o", f"{O}/GAME.IMG"], check=True, stdout=subprocess.DEVNULL)

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    png = b"\x89PNG\r\n\x1a\n" + chunk(b"zTXt", b"Author\0\0" + zlib.compress(b"Paintwright")) + chunk(b"IEND", b"")
    write("web/index.html", b'<!DOCTYPE html>\n<!--\nPagewright\n-->\n<link rel="icon" href="data:image/png;base64,'
          + base64.b64encode(png) + b'">\n<script type="application/octet-stream" id="data">'
          + base64.b64encode(data) + b"</script>\n")
    write("noise.bin", noise)

    fails = []
    for word, paths, where in (
            (r"\bfloplib example\b", ["GAME.IMG"], ["EXAMPLE.COM, the program", "EXAMPLE.EXE, the program"]),
            ("corewright", ["GAME.IMG", "web"], ["GAME.DAT, CORE, the program", "data, CORE, the program"]),
            ("widewright", ["GAME.IMG", "web"], ["GAME.DAT, WORD", "data, WORD"]),
            ("\\bed\\b\nbut ed-lib", ["GAME.IMG"], ["GAME.DAT, WORD"]),
            ("penwright", ["GAME.IMG"], ["CREDITS.TXT"]),
            ("paintwright", ["web"], ["zTXt, unpacked"]),
            ("pagewright", ["web"], ["web/index.html"]),
            ("nowright", ["GAME.IMG", "web"], []),
            (r"\bed\b", ["noise.bin"], [])):
        code, said = run(f"# a comment\n{word}\n", *paths)
        got = list(dict.fromkeys(re.findall(r"^FAIL shipped: (.*?): '", said, re.M)))
        ok = code == bool(where) and len(got) == len(where) and all(g.endswith(w) for g, w in zip(got, where))
        if not ok:
            fails.append(f"{word!r} in {', '.join(paths)}: expected {where}, got exit {code} and\n{said}")
    for f in fails:
        print(f"FAIL shipped: {f}")
    if fails:
        return 1
    print("ok   shipped: a word found in a floppy's programs, core, sections and text, in a page and a picture's note; none by chance")
    return 0


if __name__ == "__main__":
    sys.exit(main())
