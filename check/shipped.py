#!/usr/bin/env python3
"""check/shipped.py: looks through what a game ships for words that must not
be in it, such as a working title, a codename or a path of the machine that
built it.

    floplib/check/shipped.py WORDS PATH...

WORDS is the game's file of them: a line each, a regular expression (as
Python writes them, in any case of letters), '#' a comment. A line that
starts with "but " is a text that may be there although a word is in it, a
library's name in its notice, say.

A PATH is a floppy's image (locket/), any file of a game's, or a folder of
them, such as a web build. Each is opened as far down as the player's
machine opens it: the files on the floppy, the program inside an executable
that unpacks itself, the core's image and every section of the data file,
and the module and the data file inside a page; a picture's own notes too.
What a game packs in a way of its own (a picture, a recording, words kept
as numbers) is looked at as it is, so its source is still the place to
look. A text file is held to the words whole. In any other only what reads
as text is, a whole string or eight signs in a row that are mostly letters,
in one byte a letter or two: three letters turn up by chance in packed bytes.

Prints each word found, with where and what is around it, and exits 1; or
says what it looked through. Standard library only.
"""
import base64
import os
import re
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
for _d in ("heddle", "pack"):
    sys.path.insert(0, os.path.join(HERE, "..", _d))
import datafile  # noqa: E402  ../pack/datafile.py
import heddle  # noqa: E402  ../heddle/heddle.py

MEMBER = re.compile(rb"HDL1|HDS2|HDB2|HDX2")
INSIDE = re.compile(rb'<script type="application/[^"]*" id="([^"]*)">([A-Za-z0-9+/=\s]+)</script>')
LINKED = re.compile(rb"data:([\w/+.-]+);base64,([A-Za-z0-9+/=]+)")
PACKED = re.compile(rb"[A-Za-z0-9+/=]{200,}")       # base64 in a page
PLAIN = re.compile(rb"[\x20-\x7e\t\n\r]{8,}|(?<=\0)[\x20-\x7e]{2,7}(?=\0)")
WIDE = re.compile(rb"(?:[\x20-\x7e]\0){8,}|(?<=\0\0)(?:[\x20-\x7e]\0){2,7}(?=\0\0)")


def floppy(d):
    """[(name, bytes)] of the files in a FAT12 image's root."""
    size, per, reserved, fats, entries, _, _, each = struct.unpack_from("<HBHBHHBH", d, 11)
    fat, root = reserved * size, (reserved + fats * each) * size
    data = root + entries * 32

    def after(c):
        return struct.unpack_from("<H", d, fat + c * 3 // 2)[0] >> (4 if c & 1 else 0) & 0xFFF

    out = []
    for at in range(root, data, 32):
        if not d[at]:
            break
        if d[at] == 0xE5 or d[at + 11] & 0x18:     # deleted, a label or a folder
            continue
        c, left = struct.unpack_from("<HI", d, at + 26)
        body = b""
        while 2 <= c < 0xFF0:
            body += d[data + (c - 2) * per * size:][:per * size]
            c = after(c)
        name = d[at:at + 8].decode("latin-1").rstrip(), d[at + 8:at + 11].decode("latin-1").rstrip()
        out.append((".".join(filter(None, name)), body[:left]))
    return out


def member(d):
    """The program in the Heddle member d starts with, whatever follows it."""
    magic, _, need = struct.unpack_from("<4sII", d)
    if magic in (b"HDL1", b"HDS2"):
        z = heddle.lzma.LZMADecompressor(format=heddle.lzma.FORMAT_RAW, filters=[heddle.LZMA])
        z.decompress(d[16:])
        end = len(d) - len(z.unused_data)
    else:
        end = 16
        while need:
            packed, raw = struct.unpack_from("<II", d, end + 1)
            if not raw or raw > need:
                raise ValueError("not a member")
            end, need = end + 9 + packed, need - raw
    return heddle.unpack(d[:end])


def picture(d):
    """[(name, bytes)] of a PNG's chunks but its pixels, those packed too."""
    at, out = 8, []
    while at + 8 <= len(d):
        n, kind = struct.unpack_from(">I4s", d, at)
        body = d[at + 8:at + 8 + n]
        if kind != b"IDAT":
            out.append((kind.decode("latin-1"), body))
        for z in re.finditer(b"\x78", body if kind in (b"zTXt", b"iTXt", b"iCCP") else b""):
            try:
                out.append((f"{kind.decode()}, unpacked", zlib.decompress(body[z.start():])))
                break
            except zlib.error:
                pass
        at += 12 + n
    return out


def opened(d):
    """What d holds, [(name, bytes)], opened once, and the bytes of its own
    that are left to look at."""
    if len(d) >= 512 and d[510:512] == b"\x55\xaa" and d[54:59] == b"FAT12":
        return floppy(d), d[:512]
    if d[:8] == b"\x89PNG\r\n\x1a\n":
        return picture(d), b""
    program = d[:4] == b"\x7fELF" or d[:2] == b"MZ"
    core = len(d) > 24 and MEMBER.match(d, 24 + struct.unpack_from("<I", d, 20)[0])
    if program or core:
        for m in MEMBER.finditer(d):
            try:
                return [("the program", member(d[m.start():]))], d if program else b""
            except (ValueError, struct.error, heddle.lzma.LZMAError):
                pass                            # the decoder's own letters
        return [], d
    try:
        entries = datafile.listed(d)
    except ValueError:
        pass
    else:
        return [(tag, s if tag == "CORE" else heddle.expand(s, size, heddle.LZMA)) for tag, size, s in entries], b""
    if d.lstrip()[:1] == b"<":
        return [(name.decode(), base64.b64decode(b)) for name, b in INSIDE.findall(d) + LINKED.findall(d)], PACKED.sub(b" ", d)
    return [], d


def texts(d):
    """What reads as text in d."""
    if b"\0" not in d:
        try:
            return [d.decode()]
        except UnicodeDecodeError:
            pass
    runs = [t.decode() for t in PLAIN.findall(d)] + [t[::2].decode() for t in WIDE.findall(d)]
    return [t for t in runs if sum(c.isalnum() or c.isspace() for c in t) >= 0.7 * len(t)]


def words(path):
    """The words, and what may be there although a word is in it."""
    lines = [line.strip() for line in open(path, encoding="utf-8")]
    lines = [line for line in lines if line and not line.startswith("#")]
    may = [line[4:].strip() for line in lines if line.startswith("but ")]
    never = [line for line in lines if not line.startswith("but ")]
    if not never:
        sys.exit(f"check/shipped: no words in {path}")
    return [re.compile(w, re.I) for w in never], re.compile("|".join(may) or r"(?!)", re.I)


def look(name, d, never, may, found):
    """Each word in d, at every depth, into found; how many things it opened."""
    parts, own = opened(d)
    for text in texts(own):
        text = may.sub(" ", text)
        for w in never:
            for m in w.finditer(text):
                around = " ".join(text[max(0, m.start() - 40):m.end() + 40].split())
                found.append(f"{name}: {m[0]!r} in \"{around}\"")
    return 1 + sum(look(f"{name}, {n}", b, never, may, found) for n, b in parts)


def main():
    if len(sys.argv) < 3:
        sys.exit("usage: check/shipped.py WORDS PATH...")
    never, may = words(sys.argv[1])
    found, seen = [], 0
    for path in sys.argv[2:]:
        files = [os.path.join(d, f) for d, _, fs in os.walk(path) for f in sorted(fs)] if os.path.isdir(path) else [path]
        if not files:
            sys.exit(f"check/shipped: nothing in {path}")
        for f in files:
            with open(f, "rb") as h:
                seen += look(f, h.read(), never, may, found)
    for line in found:
        print(f"FAIL shipped: {line}")
    if found:
        sys.exit(1)
    print(f"ok shipped: {seen} files and parts of {' and '.join(sys.argv[2:])}, none with a word of {sys.argv[1]}")


if __name__ == "__main__":
    main()
