"""tests/makers.py: floplib's makers in C (pack/tunes.c, pack/words.c,
pack/sounds.c, pack/icon.c) held to the Python (pack/tunes.py,
pack/words.py, pack/sounds.py, pack/icon.py), the reference, byte for byte. Run from the repository's root:

  python3 tests/makers.py [--game DIR ...]

Each maker, built by gcc and by clang with every warning an error, makes,
alike from both and alike with the Python's section:
- TUNE of tests/tunes/tunes.txt at the example's rate and four others, and
  of texts made at random from every word the text has (comments, sharps
  and flats, bars, repeats, each line's end, Unicode's white space, the
  ways Python writes a number), each at a rate of its own; and refuses
  what the Python refuses, among them texts of each fault it names;
- WORD of tests/words/, as it is and with each of Python's line ends,
  which runs Yapper's compiler, so flite and espeak-ng are needed; and
  refuses the casts and lines the Python refuses;
- SNDS of WAVs of every kind it takes (mono and stereo, at any rate it
  allows, WAVE_FORMAT_EXTENSIBLE, chunks it skips, odd chunks, one frame,
  full scale, noise), in mu-law and in ADPCM, and of texts made at random
  from every word it knows; and refuses the texts and WAVs the Python
  refuses;
- ICON of masters made at random, of every side's ratio and every PNG
  filter, their alpha of every kind, alike with Pillow's own reduction
  where Pillow is installed; and refuses the masters the Python refuses;
  and base/icon.h, built by gcc and by clang, finds each picture in it,
  and none in a section cut short;
- nothing of an empty --tunes, --cast, --sounds or --icon, as the Python's pack()
  makes nothing when it is not asked for.

--game DIR holds them to a game's own: DIR/manifest.h, its music
(DIR/content/music/tunes.txt), its cast and lines (DIR/content/words/),
its recordings (DIR/content/sounds/sounds.txt) and its icon
(DIR/content/art/icon.png), whichever it has.

Python here is only the test and its reference: the makers are C, and
need none."""
import math
import os
import random
import subprocess
import sys
import types

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "build", "tests", "makers")
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(ROOT, "pack"))
import icon  # noqa: E402  pack/icon.py
import sounds  # noqa: E402  pack/sounds.py
import struct  # noqa: E402
import tunes  # noqa: E402  pack/tunes.py
import words  # noqa: E402  pack/words.py
import zlib  # noqa: E402
fails = []
SPACES = [" ", "  ", "\t", "  ", "　", "   "]


def check(what, ok, why=""):
    if not ok:
        print(f"  FAIL {what}: {why}")
        fails.append(what)
    return ok


def build():
    """{cc: {maker: program}}, each built with every warning an error."""
    made = {}
    for cc in ("gcc", "clang"):
        made[cc] = {}
        for name, sources in (("tunes", ["pack/tunes.c"]), ("words", ["pack/words.c", "yapper/yapper.c"]),
                              ("sounds", ["pack/sounds.c"]), ("icon", ["pack/icon.c"]),
                              ("find", ["tests/icon.c"])):
            exe = os.path.join(OUT, f"{name}-{cc}")
            r = subprocess.run([cc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", *sources, "-o", exe, "-lm"],
                               cwd=ROOT, capture_output=True, text=True)
            if not check(f"{name}.c built by {cc}", r.returncode == 0, r.stderr):
                sys.exit(1)
            made[cc][name] = exe
    return made


def python(module, **args):
    """The module's section as a maker writes it, or None if it refuses."""
    try:
        return b"".join(f"{tag} {len(b)}\n".encode() + b for tag, b in module.pack(types.SimpleNamespace(**args)))
    except (SystemExit, Exception):
        return None


def c(prog, *args):
    r = subprocess.run([prog, *args], capture_output=True)
    return r.stdout if r.returncode == 0 else None


def alike(what, module, made, name, refuse=False, **args):
    """The Python's and each compiler's C's output of args, the same."""
    want = python(module, **args)
    flags = [x for k, v in args.items() for x in (f"--{k}", v)]
    for cc, progs in made.items():
        got = c(progs[name], *flags)
        if not check(f"{what} ({cc})", got == want, "the C refuses it" if got is None else
                     "the Python refuses it" if want is None else f"{len(got)} bytes against {len(want)}"):
            return False
    return check(what, (want is None) == refuse, "refused" if want is None else "made")


def write(path, text, newline="\n"):
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(text.replace("\n", newline))
    return path


def rate(r):
    return write(os.path.join(OUT, f"rate-{r}.h"), f"#define GAME_NAME \"x\"\n  #define  GAME_RATE {r}\n")


# ---- TUNE ----

def number(rnd, lo, hi, whole=False):
    """A number from lo to hi, written as Python takes it, in any of its ways."""
    v = rnd.uniform(lo, hi)
    if whole or rnd.random() < 0.3:
        s = str(int(round(v)))
        if len(s) > 3 and rnd.random() < 0.3:
            s = s[:-3] + "_" + s[-3:]
        return s
    return rnd.choice([f"{v:.3f}", f"{v:.1f}", f"{v:e}", f"{v}", f"{v:.2f}".rstrip("0")])


def note(rnd):
    return rnd.choice("abcdefg") + rnd.choice(["", "", "#", "b"]) + str(rnd.randint(0, 8))


def text(rnd):
    """A text of tunes.py's words, at random, every word it knows."""
    keys = {"wave": lambda: rnd.choice(tunes.WAVES), "gain": lambda: number(rnd, 0, 2),
            "attack": lambda: number(rnd, 0, 500), "decay": lambda: number(rnd, 0, 2000),
            "sustain": lambda: number(rnd, 0, 1), "release": lambda: number(rnd, 1, 2000),
            "ratio": lambda: number(rnd, 0.5, 8), "index": lambda: number(rnd, 0, 6),
            "detune": lambda: number(rnd, -20, 20), "lo": lambda: number(rnd, 50, 8000),
            "hi": lambda: number(rnd, 50, 12000), "vibrato": lambda: number(rnd, 0, 40),
            "vrate": lambda: number(rnd, 0.5, 9)}
    sp = lambda: rnd.choice(SPACES)                     # noqa: E731
    lines, names = [f"# a text at random{sp()}# and its comment"], []
    for i in range(rnd.randint(1, 6)):
        names.append(f"i{i}")
        w = rnd.sample(sorted(keys), rnd.randint(0, len(keys)))
        if "index" in w and "ratio" not in w:
            w.append("ratio")
        lines.append(sp().join([rnd.choice(["instrument", " instrument"]), names[-1]] +
                               [f"{k}={keys[k]()}" for k in w]) + rnd.choice(["", f"{sp()}# a note"]))
    for p in range(rnd.randint(1, 4)):
        head = {"bpm": number(rnd, 40, 200), "steps": number(rnd, 1, 8, True),
                "echo": f"{number(rnd, 20, 600)},{number(rnd, 20, 600)}", "feedback": number(rnd, 0, 0.9),
                "wet": number(rnd, 0, 1), "damp": number(rnd, 200, 9000)}
        lines.append(sp().join(["piece", f"p{p}"] + [f"{k}={v}" for k, v in head.items() if rnd.random() < 0.7]))
        for _ in range(rnd.randint(1, 4)):
            opts = {"gain": number(rnd, 0, 1.5), "pan": number(rnd, -1.2, 1.2), "layer": str(rnd.randint(0, 7))}
            lines.append(sp().join(["channel", rnd.choice(names)] +
                                   [f"{k}={v}" for k, v in opts.items() if rnd.random() < 0.6]))
            for _ in range(rnd.randint(1, 3)):
                steps = [rnd.choice([note(rnd), note(rnd), "-", ".", "|"]) for _ in range(rnd.randint(1, 20))]
                if not [s for s in steps if s != "|"]:
                    steps.append("c4")
                tail = rnd.choice(["", "", f"x{rnd.randint(1, 4)}"])
                lines.append("  " + sp().join(steps + ([tail] if tail else [])) +
                             rnd.choice(["", f"{sp()}#comment", f"{sp()}# f#4 in a comment"]))
            if rnd.random() < 0.2:
                lines.append("")
    return "\n".join(lines) + rnd.choice(["", "\n"])


BAD_TUNES = {
    "a key it does not know": "instrument a wave=sine colour=red\npiece p\nchannel a\n c4\n",
    "a wave it does not know": "instrument a wave=organ\npiece p\nchannel a\n c4\n",
    "an index with no ratio": "instrument a index=1\npiece p\nchannel a\n c4\n",
    "an index of 2 pi": "instrument a ratio=1 index=6.3\npiece p\nchannel a\n c4\n",
    "a word with no value": "instrument a gain\npiece p\nchannel a\n c4\n",
    "a number that is none": "instrument a gain=loud\npiece p\nchannel a\n c4\n",
    "a hexadecimal number": "instrument a gain=0x1\npiece p\nchannel a\n c4\n",
    "an instrument twice": "instrument a\ninstrument a\npiece p\nchannel a\n c4\n",
    "an instrument with no name": "instrument\npiece p\nchannel a\n c4\n",
    "a piece with no name": "instrument a\npiece\nchannel a\n c4\n",
    "steps before a channel": "instrument a\npiece p\n c4\n",
    "a channel of no instrument": "instrument a\npiece p\nchannel b\n c4\n",
    "a channel before a piece": "instrument a\nchannel a\n c4\n",
    "a layer of 8": "instrument a\npiece p\nchannel a layer=8\n c4\n",
    "a note past MIDI": "instrument a\npiece p\nchannel a\n a9\n",
    "a note that is none": "instrument a\npiece p\nchannel a\n h4\n",
    "a repeat not last": "instrument a\npiece p\nchannel a\n c4 x2 d4\n",
    "one echo": "instrument a\npiece p echo=300\nchannel a\n c4\n",
    "three echoes": "instrument a\npiece p echo=300,200,100\nchannel a\n c4\n",
    "an echo of 0": "instrument a\npiece p echo=0,200\nchannel a\n c4\n",
    "an echo too long": "instrument a\npiece p echo=900,200\nchannel a\n c4\n",
    "a piece with no channels": "instrument a\npiece p\n",
    "a channel with no steps": "instrument a\npiece p\nchannel a\n",
    "17 instruments": "".join(f"instrument i{i}\n" for i in range(17)) + "piece p\nchannel i0\n c4\n",
    "17 pieces": "instrument a\n" + "".join(f"piece p{i}\nchannel a\n c4\n" for i in range(17)),
    "9 channels": "instrument a\npiece p\n" + "channel a\n c4\n" * 9,
    "a channel of 65536 steps": "instrument a\npiece p\nchannel a\n" + " c4" * 256 + " x256\n",
    "a text that is not UTF-8": b"instrument a\xff\npiece p\nchannel a\n c4\n",
}


def check_tunes(made):
    count = 0
    for r in (48000, 44100, 22050, 11025, 8000):
        count += alike(f"tests/tunes/tunes.txt at {r}", tunes, made, "tunes",
                       tunes=os.path.join(ROOT, "tests/tunes/tunes.txt"), manifest=rate(r))
    rnd, made_some = random.Random(1), 0
    for i in range(300):
        path = write(os.path.join(OUT, f"random-{i % 8}.txt"), text(rnd), rnd.choice(["\n", "\r\n", "\r"]))
        r = rnd.choice([8000, 11025, 22050, 32000, 44100, 48000])
        want = python(tunes, tunes=path, manifest=rate(r))
        made_some += want is not None
        count += alike(f"a text at random (seed 1, number {i}, at {r})", tunes, made, "tunes",
                       refuse=want is None, tunes=path, manifest=rate(r))
    check("most texts at random are music", made_some >= 200, f"{made_some} of 300")
    for what, t in BAD_TUNES.items():
        path = os.path.join(OUT, "bad.txt")
        with open(path, "wb") as f:
            f.write(t if isinstance(t, bytes) else t.encode())
        count += alike(f"refused: {what}", tunes, made, "tunes", refuse=True, tunes=path, manifest=rate(48000))
    count += alike("a manifest with no GAME_RATE", tunes, made, "tunes", refuse=True,
                   tunes=os.path.join(ROOT, "tests/tunes/tunes.txt"), manifest=os.path.join(ROOT, "tests/makers.py"))
    count += alike("nothing of no text", tunes, made, "tunes", tunes="", manifest=rate(48000))
    print(f"  ok   TUNE: {count} texts alike from the Python, gcc and clang, "
          f"{made_some} of 300 at random music and the rest refused by all three")


# ---- WORD ----

CAST = os.path.join(ROOT, "tests/words/cast.txt")
LINES = os.path.join(ROOT, "tests/words/lines.txt")

BAD_CAST = {
    "a speaker of three parts": "a man | A | a man\n",
    "a speaker of five parts": "a man | A | a man | 102030 | more\n",
    "a preset it does not know": "a wizard | A | a man | 102030\n",
    "no preset": "a | A | a man | 102030\n",
    "a field it does not know": "a man colour=3 | A | a man | 102030\n",
    "a field with no value": "a man pitch | A | a man | 102030\n",
    "a field's value twice": "a man pitch=1=2 | A | a man | 102030\n",
    "a field's value past its byte": "a man pace=256 | A | a man | 102030\n",
    "a field's value under 0": "a man pace=-1 | A | a man | 102030\n",
    "a field's value that is none": "a man pace=fast | A | a man | 102030\n",
    "a colour that is not hex": "a man | A | a man | 1020zz\n",
    "a colour of an odd number of digits": "a man | A | a man | 10203\n",
}
BAD_LINES = {
    "a line of no text": "hi a\n",
    "a line of no one in the cast": "hi b Hello.\n",
    "an id twice": "hi a Hello.\nhi a Hello again.\n",
}


def check_words(made):
    count = alike("tests/words/", words, made, "words", cast=CAST, lines=LINES)
    with open(LINES, encoding="utf-8") as f:
        lines = f.read()
    for end, name in (("\r\n", "CRLF"), ("\r", "CR")):
        count += alike(f"tests/words/ with {name} line ends", words, made, "words", cast=CAST,
                       lines=write(os.path.join(OUT, f"lines-{name}.txt"), lines, end))
    one = write(os.path.join(OUT, "one.txt"), "hi a Hello.\n")
    for what, t in BAD_CAST.items():
        count += alike(f"refused: {what}", words, made, "words", refuse=True,
                       cast=write(os.path.join(OUT, "bad-cast.txt"), t), lines=one)
    good = write(os.path.join(OUT, "cast.txt"), "a man | A | a man | 102030\n")
    for what, t in BAD_LINES.items():
        count += alike(f"refused: {what}", words, made, "words", refuse=True, cast=good,
                       lines=write(os.path.join(OUT, "bad-lines.txt"), t))
    count += alike("nothing of no cast", words, made, "words", cast="", lines=LINES)
    print(f"  ok   WORD: {count} casts and lines alike from the Python, gcc and clang")


# ---- SNDS ----

def wavfile(name, rate, frames, ch=1, tag=1, bits=16, extra=b"", odd=False, data=True, seed=0, loud=1.0):
    """A WAV in OUT: a sine and some noise, or what its arguments break."""
    rnd = random.Random(seed)
    v = [max(-32768, min(32767, int(loud * (12000 * math.sin(i * 0.07 * (k + 1)) + rnd.randint(-3000, 3000)))))
         for i in range(frames) for k in range(ch)]
    pcm = struct.pack(f"<{len(v)}h", *v)
    fmt = struct.pack("<HHIIHH", tag, ch, rate, rate * ch * 2, ch * 2, bits)
    if tag == 0xFFFE:
        fmt += struct.pack("<HHI", 22, bits, 0) + b"\x01\x00\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71"
    body = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt
    if odd:
        body += b"LIST" + struct.pack("<I", 3) + b"abc\0"
    body += extra
    if data:
        body += b"data" + struct.pack("<I", len(pcm)) + pcm
    path = os.path.join(OUT, name)
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", len(body)) + body)
    return name


def wavs():
    return [wavfile("mono22.wav", 22050, 4000), wavfile("stereo48.wav", 48000, 3001, ch=2, seed=1),
            wavfile("ext.wav", 32000, 999, ch=2, tag=0xFFFE, seed=2), wavfile("odd.wav", 11025, 500, odd=True, seed=3),
            wavfile("one.wav", 8000, 1, seed=4), wavfile("two.wav", 96000, 2, seed=5),
            wavfile("full.wav", 22050, 3000, loud=4.0, seed=6), wavfile("quiet.wav", 4000, 700, loud=0.001, seed=7)]


def sounds_text(rnd, files):
    sp = lambda: rnd.choice(SPACES)                     # noqa: E731
    lines = [f"# sounds at random{sp()}# and a comment"]
    for i in range(rnd.randint(1, 8)):
        w = [f"s{i}", rnd.choice(files), rnd.choice(["mulaw", "adpcm", "opus"])]
        for k in rnd.sample(["class", "vol", "pri", "near", "vary", "room", "loop", "kbps", "pick"], rnd.randint(0, 9)):
            if k == "pick":
                if w[2] == "opus" and rnd.random() < 0.3 or rnd.random() < 0.03:
                    w.append("pick=" + rnd.choice(["kbps"] * 4 + sounds.PICKS + ["flat"] * (rnd.random() < 0.1)))
            elif k == "class":
                w.append("class=" + rnd.choice(sounds.CLASSES))
            elif k == "kbps":
                if w[2] == "opus" or rnd.random() < 0.05:
                    w.append(f"kbps={rnd.randint(6, 255) if rnd.random() < 0.95 else rnd.choice([5, 256])}")
            else:
                n = str(rnd.randint(0, sounds.MOST[k]))
                w.append(f"{k}={rnd.choice([n, '+' + n, n.zfill(len(n) + 1)])}")
        lines.append(sp().join(w) + rnd.choice(["", f"{sp()}# a note", "#"]))
        if rnd.random() < 0.2:
            lines.append(rnd.choice(["", sp(), "# only a comment"]))
    return "\n".join(lines) + rnd.choice(["", "\n"])


def check_sounds(made):
    files = wavs()
    bad_wavs = {"a WAV of 8-bit samples": wavfile("b8.wav", 22050, 100, bits=8),
                "a WAV of three channels": wavfile("b3.wav", 22050, 100, ch=3),
                "a WAV of floats": wavfile("bf.wav", 22050, 100, tag=3),
                "a WAV at 3,999 Hz": wavfile("blo.wav", 3999, 100), "a WAV at 96,001 Hz": wavfile("bhi.wav", 96001, 100),
                "a WAV of no samples": wavfile("bnone.wav", 22050, 100, data=False),
                "a WAV of no frames": wavfile("bzero.wav", 22050, 0),
                "a WAV whose chunk runs past its end": wavfile("bpast.wav", 22050, 100, extra=b"junk\xff\xff\x00\x00ab"),
                "a file that is not a WAV": write(os.path.join(OUT, "bnot.wav"), "not a wav"),
                "a file that is not there": "missing.wav"}
    count = 0
    good = write(os.path.join(OUT, "sounds.txt"), "".join(
        f"{os.path.splitext(f)[0]}-{c} {f} {c} class={sounds.CLASSES[i % len(sounds.CLASSES)]} vol={i * 999} pri={i * 30} near={i} "
        f"vary={i * 3} room={i * 20} loop={i & 1}\n" for i, f in enumerate(files) for c in ("mulaw", "adpcm")))
    count += alike("tests' WAVs, each in mu-law and ADPCM", sounds, made, "sounds", sounds=good)
    for end, name in (("\r\n", "CRLF"), ("\r", "CR")):
        with open(good, encoding="utf-8") as f:
            text = f.read()
        count += alike(f"tests' WAVs with {name} line ends", sounds, made, "sounds",
                       sounds=write(os.path.join(OUT, f"sounds-{name}.txt"), text, end))
    sub = os.path.join(OUT, "sub")
    os.makedirs(sub, exist_ok=True)
    count += alike("a WAV from the text's folder", sounds, made, "sounds",
                   sounds=write(os.path.join(sub, "s.txt"), "a ../mono22.wav mulaw\n"))
    count += alike("tests' WAVs in Opus, at every kbps, looping and not", sounds, made, "sounds", sounds=write(
        os.path.join(OUT, "sounds-opus.txt"), "".join(f"{os.path.splitext(f)[0]} {f} opus kbps={6 + i * 31} loop={i & 1}\n"
                                                      for i, f in enumerate(files))))
    count += alike("tests' WAVs in Opus, picked to match Opus at every kbps, and ADPCM and mu-law, looping and not", sounds,
                   made, "sounds", sounds=write(os.path.join(OUT, "sounds-pick.txt"), "".join(
                       f"{os.path.splitext(f)[0]} {f} opus pick=kbps kbps={6 + i * 31} loop={i & 1}\n"
                       f"{os.path.splitext(f)[0]}-adpcm {f} opus pick=adpcm loop={i >> 1 & 1}\n"
                       for i, f in enumerate(files) if f not in ("one.wav", "two.wav")) + "hush quiet.wav opus pick=mulaw\n"))
    for f, frames in (("layer-a.wav", 9600), ("layer-b.wav", 4800), ("layer-mix.wav", 9600), ("cue.wav", 7000)):
        wavfile(f, 48000, frames, seed=frames)
    sheet = "master=layer-mix.wav\nsample_rate=48000\nloop_out_exclusive=true\nfile start loop_in loop_out length\n"
    rows = "layer-mix.wav 0 0 9600 9600\nlayer-a.wav 0 0 9600 9600\nlayer-b.wav 0 960 4800 4800\n"
    write(os.path.join(OUT, "piece.txt"), sheet + rows)
    write(os.path.join(sub, "cue.txt"), "# a cue\nmaster=../cue.wav\nsample_rate=48000\nloop_out_exclusive=true\n"
          "file start loop_in loop_out length\n../cue.wav 100 -1 -1 6000\n")
    write(os.path.join(OUT, "trail.txt"), sheet.replace("layer-mix", "layer-a") + "layer-a.wav 480 960 9000 9600\n")
    count += alike("loop sheets: a piece of layers, a cue and a loop with a lead-in", sounds, made, "sounds", sounds=write(
        os.path.join(OUT, "sounds-sheets.txt"), "piece piece.txt opus class=music vol=900 kbps=24/12\n"
        "cue sub/cue.txt opus kbps=20\nlead trail.txt opus\nshot mono22.wav opus class=gun kbps=64\n"))
    tine = os.path.join(ROOT, "tests", "music.tine")
    with open(tine, "rb") as f:
        bank = f.read()
    for path in (os.path.join(sub, "music.tine"), os.path.join(OUT, "other.tine")):
        with open(path, "wb") as f:
            f.write(bank)
    count += alike("Tine: a bank's pieces sharing it, another bank alike, and a bank from the text's folder", sounds, made,
                   "sounds", sounds=write(os.path.join(OUT, "sounds-tine.txt"),
                                          f"loop {tine} tine piece=0 loop=1 class=music vol=3000\nshot mono22.wav mulaw\n"
                                          f"once {tine} tine piece=1\nsame other.tine tine\nnear sub/music.tine tine piece=1 pri=9\n"))
    bad_banks = {"a Tine bank of version 2": bank[:10] + b"\x02" + bank[11:], "a Tine bank cut short": bank[:12],
                 "a Tine bank of another magic": b"TUNE" + bank[4:], "a Tine bank of 25 planes": bank[:4] + b"\x19" + bank[5:],
                 "a Tine bank whose header is 3 wide": bank[:5] + b"\x03" + bank[6:],
                 "a Tine piece of no frames": bank[:30] + bytes(4) + bank[34:]}   # its header's values are 4 wide: piece 0's length the sixth
    for what, b in bad_banks.items():
        with open(os.path.join(OUT, "bad.tine"), "wb") as f:
            f.write(b)
        count += alike(f"refused: {what}", sounds, made, "sounds", refuse=True,
                       sounds=write(os.path.join(OUT, "bad-tine.txt"), "a bad.tine tine\n"))
    rnd, made_some = random.Random(2), 0
    for i in range(60):
        path = write(os.path.join(OUT, f"sounds-random-{i % 4}.txt"), sounds_text(rnd, files), rnd.choice(["\n", "\r\n"]))
        want = python(sounds, sounds=path)
        made_some += want is not None
        count += alike(f"sounds at random (seed 2, number {i})", sounds, made, "sounds", refuse=want is None, sounds=path)
    check("most sounds at random are made", made_some >= 50, f"{made_some} of 60")
    bad = {"a key it does not know": "a mono22.wav mulaw colour=red\n", "a key twice": "a mono22.wav mulaw vol=1 vol=2\n",
           "a class twice": "a mono22.wav mulaw class=far class=ui\n", "a class it does not know": "a mono22.wav mulaw class=loud\n",
           "a codec it does not know": "a mono22.wav flac\n", "no codec": "a mono22.wav\n",
           "kbps= on mu-law": "a mono22.wav mulaw kbps=32\n", "pick= on mu-law": "a mono22.wav mulaw pick=kbps\n",
           "a pick it does not know": "a mono22.wav opus pick=flat\n", "a pick twice": "a mono22.wav opus pick=kbps pick=kbps\n",
           "pick=mulaw with kbps=": "a mono22.wav opus pick=mulaw kbps=32\n",
           "pick= on a sheet": "a piece.txt opus pick=kbps\n",
           "noise picked to match mu-law, which no Opus does": "a mono22.wav opus pick=mulaw\n",
           "a frame picked to match ADPCM, which keeps it exactly": "a one.wav opus pick=adpcm\n", "a kbps of 5": "a mono22.wav opus kbps=5\n",
           "a kbps of 256": "a mono22.wav opus kbps=256\n", "two kbps for one sound": "a mono22.wav opus kbps=20/30\n",
           "a kbps of nothing": "a mono22.wav opus kbps=\n", "three kbps for two layers": "a piece.txt opus kbps=8/9/10\n",
           "a sheet in mu-law": "a piece.txt mulaw\n", "loop= on a sheet": "a piece.txt opus loop=1\n",
           "a layer named as another sound": "layer-b one.wav mulaw\na piece.txt opus\n",
           "a name twice": "a mono22.wav mulaw\na one.wav adpcm\n", "a vol past 65535": "a mono22.wav mulaw vol=65536\n",
           "a pri past 255": "a mono22.wav mulaw pri=256\n", "a vary past 100": "a mono22.wav mulaw vary=101\n",
           "a loop of 2": "a mono22.wav mulaw loop=2\n", "a value under 0": "a mono22.wav mulaw near=-1\n",
           "a value that is no number": "a mono22.wav mulaw vol=loud\n", "a value of nothing": "a mono22.wav mulaw vol=\n",
           "a word with no value": "a mono22.wav mulaw loop\n", "a value of two": "a mono22.wav mulaw vol=1=2\n",
           "a decimal value": "a mono22.wav mulaw vol=1.5\n", "a hexadecimal value": "a mono22.wav mulaw vol=0x10\n",
           "1025 sounds": "".join(f"s{i} one.wav mulaw\n" for i in range(1025)),
           "a text that is not UTF-8": b"a\xff mono22.wav mulaw\n",
           "piece= on mu-law": "a mono22.wav mulaw piece=0\n", "kbps= on Tine": f"a {os.path.join(ROOT, 'tests', 'music.tine')} tine kbps=20\n",
           "pick= on Tine": f"a {os.path.join(ROOT, 'tests', 'music.tine')} tine pick=kbps\n",
           "a piece past the bank's": f"a {os.path.join(ROOT, 'tests', 'music.tine')} tine piece=2\n",
           "a piece past 65535": f"a {os.path.join(ROOT, 'tests', 'music.tine')} tine piece=65536\n",
           "a bank that is not there": "a gone.tine tine\n"}
    bad.update({what: f"a {f} mulaw\n" for what, f in bad_wavs.items()})
    bad_sheets = {"a sheet at 44,100 Hz": sheet.replace("48000", "44100") + rows,
                  "a sheet whose loop outs are inclusive": sheet.replace("=true", "=false") + rows,
                  "a sheet with no master": sheet.replace("master=layer-mix.wav\n", "") + rows,
                  "a sheet with no rows": sheet, "a row before the heading": rows + sheet,
                  "a sheet key it does not know": "tempo=120\n" + sheet + rows,
                  "a row of four": sheet + "layer-a.wav 0 0 9600\n", "a row that is no number": sheet + "layer-a.wav 0 0 x 9600\n",
                  "a loop out past the WAV": sheet + "layer-a.wav 0 0 9601 9601\n",
                  "a loop in at its loop out": sheet + "layer-a.wav 0 9600 9600 9600\n",
                  "a start past its loop in": sheet + "layer-a.wav 961 960 9600 9600\n",
                  "a once with a loop out": sheet + "layer-a.wav 0 -1 9600 9600\n",
                  "a once past the WAV": sheet + "layer-a.wav 0 -1 -1 9601\n",
                  "a layer at 22,050 Hz": sheet + "mono22.wav 0 0 4000 4000\n",
                  "a layer that is not there": sheet + "gone.wav 0 0 10 10\n",
                  "seventeen layers": sheet + "".join(f"layer-{c}.wav 0 0 100 100\n" for c in "ab" * 9)}
    for what, text in bad_sheets.items():
        write(os.path.join(OUT, "bad-sheet.txt"), text)
        bad[what] = "a bad-sheet.txt opus\n"
    for what, text in bad.items():
        path = os.path.join(OUT, "bad-sounds.txt")
        with open(path, "wb") as f:
            f.write(text if isinstance(text, bytes) else text.encode())
        count += alike(f"refused: {what}", sounds, made, "sounds", refuse=True, sounds=path)
    count += alike("nothing of no text", sounds, made, "sounds", sounds="")
    print(f"  ok   SNDS: {count} texts alike from the Python, gcc and clang, "
          f"{made_some} of 60 at random made and the rest refused by all three")


def png(path, side, px, high=None, depth=8, kind=6, laced=0, rnd=None):
    """A PNG of side * high RGBA pixels px, each row under a filter chosen
    by rnd (0 when None), its header saying depth, kind and laced."""
    high = high or side
    stride, rows, prev = side * 4, bytearray(), bytes(side * 4)
    for y in range(high):
        line, f = px[y * stride:(y + 1) * stride], rnd.randrange(5) if rnd else 0
        out = bytearray([f])
        for i in range(stride):
            a, b, c = line[i - 4] if i >= 4 else 0, prev[i], prev[i - 4] if i >= 4 else 0
            p = a + b - c
            pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
            guess = (0, a, b, (a + b) // 2, a if pa <= pb and pa <= pc else b if pb <= pc else c)[f]
            out.append((line[i] - guess) & 255)
        rows += out
        prev = line

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", side, high, depth, kind, 0, 0, laced))
                + chunk(b"IDAT", zlib.compress(bytes(rows))) + chunk(b"IEND", b""))
    return path


def master(rnd, side):
    """side * side RGBA pixels: a rounded square, its edge's alpha soft,
    on clear, with noise in its colours, as an icon is."""
    px = bytearray()
    for y in range(side):
        for x in range(side):
            d = max(abs(x - side / 2 + 0.5), abs(y - side / 2 + 0.5)) - side * 0.4
            a = 255 if d < 0 else 0 if d > 6 else int(255 * (1 - d / 6))
            a = rnd.choice([a, a, a, rnd.randrange(256)])
            px += bytes((rnd.randrange(256), (x * 7) & 255, (y * 5) & 255, a))
    return px


def check_icon(made):
    rnd, count = random.Random(3), 0
    try:
        from PIL import Image
    except ImportError:
        Image = None
    for i, side in enumerate((64, 128, 192, 320, 256)):
        path = png(os.path.join(OUT, f"icon-{side}.png"), side, master(rnd, side), rnd=rnd)
        if not alike(f"a master of {side} pixels", icon, made, "icon", icon=path):
            continue
        count += 1
        got = c(made["gcc"]["icon"], "--icon", path).split(b"\n", 1)[1]
        if Image:
            want, im = b"", Image.open(path).convert("RGBa")
            for s in icon.SIDES:
                p = im.resize((s, s), Image.Resampling.BOX).convert("RGBA").tobytes()
                want += struct.pack("<I", s) + b"".join(bytes((p[j + 2], p[j + 1], p[j], p[j + 3]))
                                                        for j in range(0, len(p), 4))
            check(f"a master of {side} pixels as Pillow reduces it", got == want, "its pixels differ")
        sec = os.path.join(OUT, "icon.sec")
        with open(sec, "wb") as f:
            f.write(got)
        for cc, progs in made.items():
            found = c(progs["find"], sec)
            check(f"base/icon.h finds 64 and 32 pixels and no 16 ({cc})", found == b"4 16392 -1\n", repr(found))
            with open(sec, "wb") as f:
                f.write(got[:-1])
            found = c(progs["find"], sec)
            check(f"base/icon.h, a section cut short ({cc})", found == b"4 -1 -1\n", repr(found))
            with open(sec, "wb") as f:
                f.write(got)
    bad = {
        "RGB": dict(kind=2), "16-bit": dict(depth=16), "interlaced": dict(laced=1), "grey": dict(kind=0),
    }
    px = master(rnd, 64)
    for what, how in bad.items():
        count += alike(f"refused: a master {what}", icon, made, "icon", refuse=True,
                       icon=png(os.path.join(OUT, "bad-icon.png"), 64, px, **how))
    count += alike("refused: a master not square", icon, made, "icon", refuse=True,
                   icon=png(os.path.join(OUT, "bad-icon.png"), 64, px[:64 * 32 * 4], high=32))
    count += alike("refused: a master of 96 pixels", icon, made, "icon", refuse=True,
                   icon=png(os.path.join(OUT, "bad-icon.png"), 96, master(rnd, 96)))
    count += alike("refused: not a PNG", icon, made, "icon", refuse=True,
                   icon=write(os.path.join(OUT, "bad-icon.png"), "not a picture\n"))
    count += alike("refused: no file", icon, made, "icon", refuse=True, icon=os.path.join(OUT, "no-icon.png"))
    count += alike("nothing of no master", icon, made, "icon", icon="")
    print(f"  ok   ICON: {count} masters alike from the Python, gcc and clang"
          f"{', and with Pillow' if Image else ' (no Pillow here to hold them to)'}; base/icon.h finds what they make")


def check_game(made, root):
    manifest, music = os.path.join(root, "manifest.h"), os.path.join(root, "content/music/tunes.txt")
    cast, lines = os.path.join(root, "content/words/cast.txt"), os.path.join(root, "content/words/lines.txt")
    recs = os.path.join(root, "content/sounds/sounds.txt")
    if os.path.isfile(recs):
        if alike(f"{recs}", sounds, made, "sounds", sounds=recs):
            print(f"  ok   {recs}: SNDS alike")
    if os.path.isfile(music):
        if alike(f"{music}", tunes, made, "tunes", tunes=music, manifest=manifest):
            print(f"  ok   {music}: TUNE alike")
    if os.path.isfile(cast):
        if alike(f"{cast} and lines.txt", words, made, "words", cast=cast, lines=lines):
            print(f"  ok   {cast} and lines.txt: WORD alike")
    art = os.path.join(root, "content/art/icon.png")
    if os.path.isfile(art):
        if alike(f"{art}", icon, made, "icon", icon=art):
            print(f"  ok   {art}: ICON alike")


def main():
    games = []
    args = sys.argv[1:]
    while args:
        if args[0] == "--game" and len(args) > 1:
            games.append(os.path.abspath(args[1]))
            args = args[2:]
        else:
            sys.exit(__doc__)
    os.makedirs(OUT, exist_ok=True)
    made = build()
    print("  ok   tunes.c, words.c, sounds.c, icon.c and tests/icon.c built by gcc and clang")
    check_tunes(made)
    check_words(made)
    check_sounds(made)
    check_icon(made)
    for g in games:
        check_game(made, g)
    if fails:
        sys.exit(f"tests/makers.py: {len(fails)} failed")
    print("tests/makers.py: the makers in C make the Python's bytes")


if __name__ == "__main__":
    main()
