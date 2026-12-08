"""pack/words.py: WORD, who speaks and what they say, for sound/talk.c,
from their sources (--cast, content/words/cast.txt, and --lines,
content/words/lines.txt, by default; the game's files say how each is
written, as below), with a phrase table of every line that Yapper's
compiler makes (yapper/, built into build/tools/yapper), which says them
better than the voice reads them from their letters.

The cast, a speaker a line, '#' a comment:
    WHO PRESET FIELD=VALUE ... | NAME | WHAT THEY ARE | RRGGBB
  a Yapper preset (`yapper voices` lists them) with any of its fields
  changed. The lines, a line each, '#' a comment:
    ID WHO ? TEXT
  ? marks a placeholder (flag 1); WHO is one of the cast.

The compiler runs flite and espeak-ng, which the build needs; nothing of
theirs is in the table's bytes but what they said of these lines.

The section, little-endian:
    u8  speakers, then each:
        the id, the name, what they are: each NUL-ended
        u8  r, g, b       their colour
        their voice, as yapper.h's yap_voice, field by field:
        u16 pitch; u8 range, pace, tract, oq, tilt, breath, flutter, tremor,
        volume; u16 b1; u8 soft, style, pause, radio
    u16 lines, then each:
        the id, NUL-ended; u8 who (a speaker); u8 flags (1: a placeholder,
        marked ?); the text, NUL-ended
    u32 the phrase table's size, then the table (yapper/FORMAT.md)

words.c is the same maker in C, with Yapper's compiler in it, which a game
needs no Python for, and this is its reference, byte for byte
(tests/makers.py): datafile.py runs it in place of pack() when pack.c
packs (C)."""
import os
import struct
import subprocess
import sys
import tempfile

OPTIONS = [("--cast", "content/words/cast.txt"), ("--lines", "content/words/lines.txt")]
C = ["words.c", "../yapper/yapper.c"]
TOOL = "build/tools/yapper"
YAPPER = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "yapper")
SOURCES = ["cli.c", "yapper.c", "compile.c", "pitch.c"]
FIELDS = ["pitch", "range", "pace", "tract", "oq", "tilt", "breath", "flutter", "tremor", "volume", "b1", "soft", "style",
          "pause", "radio"]


def die(msg):
    sys.exit(f"words.py: {msg}")


def yapper():
    src = [os.path.join(YAPPER, f) for f in SOURCES]
    if not os.path.exists(TOOL) or any(os.path.getmtime(TOOL) < os.path.getmtime(s) for s in src):
        os.makedirs(os.path.dirname(TOOL), exist_ok=True)
        subprocess.run(["cc", "-O2", "-o", TOOL, *src, "-lm"], check=True)
    return TOOL


def presets():
    out = subprocess.run([yapper(), "voices"], check=True, capture_output=True, text=True).stdout.split("\n")
    head = out[0].split()
    return {w[0]: dict(zip(head, map(int, w[1:]))) for w in (line.split() for line in out[1:]) if w}


def read_cast(path):
    known, cast = presets(), []
    with open(path, encoding="utf-8") as f:
        for n, raw in enumerate(f, 1):
            line = raw.split("#")[0].strip()
            if not line:
                continue
            try:
                voice, name, role, colour = (p.strip() for p in line.split("|"))
                w = voice.split()
                v = dict(known[w[1]])
                for kv in w[2:]:
                    k, val = kv.split("=")
                    if k not in FIELDS:
                        raise KeyError(k)
                    v[k] = int(val)
                cast.append((w[0], name, role, bytes.fromhex(colour), v))
            except (ValueError, KeyError, IndexError) as e:
                die(f"{path}:{n}: {e}")
    return cast


def read_lines(path, who):
    lines, seen = [], set()
    with open(path, encoding="utf-8") as f:
        for n, raw in enumerate(f, 1):
            if not raw.strip() or raw.lstrip().startswith("#"):
                continue
            w = raw.split(None, 2)
            if len(w) < 3 or w[1] not in who:
                die(f"{path}:{n}: ID WHO ? TEXT, WHO one of {', '.join(who)}")
            text, flags = w[2].strip(), 0
            if text.startswith("?"):
                text, flags = text[1:].strip(), 1
            if w[0] in seen:
                die(f"{path}:{n}: {w[0]} twice")
            seen.add(w[0])
            lines.append((w[0], who.index(w[1]), flags, text))
    return lines


def table(texts):
    with tempfile.TemporaryDirectory() as d:
        src, out = os.path.join(d, "lines.txt"), os.path.join(d, "lines.yph")
        with open(src, "w", encoding="utf-8") as f:
            f.write("\n".join(texts) + "\n")
        subprocess.run([yapper(), "compile", src, "-o", out], check=True, capture_output=True)
        return open(out, "rb").read()


def pack(a):
    if not a.cast:
        return []
    cast = read_cast(a.cast)
    lines = read_lines(a.lines, [c[0] for c in cast])
    out = struct.pack("<B", len(cast))
    for who, name, role, rgb, v in cast:
        out += b"".join(s.encode() + b"\0" for s in (who, name, role)) + rgb
        out += struct.pack("<H9BH4B", v["pitch"], *(v[k] for k in FIELDS[1:10]), v["b1"], *(v[k] for k in FIELDS[11:]))
    out += struct.pack("<H", len(lines))
    for lid, who, flags, text in lines:
        out += lid.encode() + b"\0" + struct.pack("<BB", who, flags) + text.encode() + b"\0"
    t = table([text for _, _, _, text in lines])
    return [("WORD", out + struct.pack("<I", len(t)) + t)]
