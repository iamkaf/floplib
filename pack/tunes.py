"""pack/tunes.py: TUNE, a game's music for sound/synth.c, from a text the
game writes (--tunes, content/music/tunes.txt by default). Every time,
rate and pitch is worked out here for the game's GAME_RATE (its manifest),
so the core only adds and multiplies; sound/synth.c says the bytes.

The text, '#' a comment where it begins a word, a word=value list after
each keyword:

    instrument NAME wave=sine|triangle|square|saw|noise gain=G
               attack=MS decay=MS sustain=S release=MS
               ratio=R index=B detune=CENTS lo=HZ hi=HZ vibrato=CENTS vrate=HZ
        gain       its loudness, 1 as the oscillator is (default 1)
        attack     milliseconds to rise to full (default 5)
        decay      milliseconds to fall 60 dB toward the sustain (0: at once)
        sustain    the level held while the note is, 0 to 1 (default 1)
        release    milliseconds to fall 60 dB once let go (default 200)
        ratio, index   a second sine at ratio times the note's pitch bends
                   its phase by index radians at full envelope: a bell,
                   an electric piano, a struck bar (default none)
        detune     a second oscillator so many cents above (default none)
        lo, hi     a low-pass, its corner at lo Hz with no envelope and hi
                   at full: a pluck opens and closes (default open)
        vibrato, vrate  so many cents either way, so many times a second

    piece NAME bpm=N steps=N echo=MS,MS feedback=F wet=W damp=HZ
        steps      steps a beat (default 4): a step is the text's one note
        echo       the echo's delays, left then right (default 300,450 ms)
        feedback   how much of it goes round again, 0 to 1 (default 0.3)
        wet        how much of it is heard (default 0.25)
        damp       the low-pass in its loop (default 3000 Hz)

    channel INSTRUMENT gain=G pan=P layer=L
        layer      0 (the default) always heard; 1 to 7 heard as the game
                   says (sound/synth.h's sy_layers): a piece's calm and its
                   fight as one, in step
        then its steps, on the lines after it, a word a step: a note (c4,
        f#3, bb5; c4 is MIDI's 60), '-' the note before held on, '.' a
        rest; '|' is a bar line and counts for nothing. A line ending in
        xN is said N times. The channel loops at its own length.

The section, little-endian, is sound/synth.c's header comment.

tunes.c is the same maker in C, which a game needs no Python for, and
this is its reference, byte for byte (tests/makers.py): datafile.py runs
it in place of pack() when pack.c packs (C)."""
import math
import re
import struct
import sys

OPTIONS = [("--tunes", "content/music/tunes.txt")]
C = ["tunes.c"]
WAVES = ["sine", "triangle", "square", "saw", "noise"]
NOTES = {"c": 0, "d": 2, "e": 4, "f": 5, "g": 7, "a": 9, "b": 11}
CHANNELS, PIECES, INSTRUMENTS, ECHO = 8, 16, 16, 32768


def die(msg):
    sys.exit(f"tunes.py: {msg}")


def rate_of(manifest):
    with open(manifest, encoding="utf-8") as f:
        for line in f:
            m = re.match(r"\s*#define\s+GAME_RATE\s+(\d+)", line)
            if m:
                return int(m.group(1))
    die(f"{manifest} has no GAME_RATE")


def words(rest, where):
    out = {}
    for w in rest:
        if "=" not in w:
            die(f"{where}: {w} is not KEY=VALUE")
        k, v = w.split("=", 1)
        out[k] = v
    return out


def note(tok, where):
    m = re.fullmatch(r"([a-g])([#b]?)(-?\d)", tok)
    if not m:
        die(f"{where}: {tok} is not a note, '-' or '.'")
    n = 12 * (int(m.group(3)) + 1) + NOTES[m.group(1)] + {"#": 1, "b": -1, "": 0}[m.group(2)]
    if not 0 <= n <= 127:
        die(f"{where}: {tok} is out of MIDI's range")
    return n + 2


def q(v, bits, top):
    return max(0, min(top, int(round(v * (1 << bits)))))


def corner(hz, rate):
    return 65535 if hz is None else q(1 - math.exp(-2 * math.pi * float(hz) / rate), 16, 65535)


def fall(ms, rate):
    """A multiplier a sample, Q30, that falls 60 dB in ms."""
    ms = float(ms)
    return 0 if ms <= 0 else q(10 ** (-3 / (ms * rate / 1000)), 30, (1 << 30) - 1)


def instrument(w, rate, where):
    known = {"wave", "gain", "attack", "decay", "sustain", "release", "ratio", "index", "detune", "lo", "hi", "vibrato",
             "vrate"}
    for k in w:
        if k not in known:
            die(f"{where}: no {k}")
    wave = w.get("wave", "sine")
    if wave not in WAVES:
        die(f"{where}: wave is one of {', '.join(WAVES)}")
    attack = float(w.get("attack", 5))
    sustain = float(w.get("sustain", 1))
    lo = w.get("lo", w.get("hi"))
    hi = w.get("hi", lo)
    index = float(w.get("index", 0))
    if index and "ratio" not in w:
        die(f"{where}: index wants a ratio")
    if index / (2 * math.pi) >= 1:
        die(f"{where}: index is under 2 pi")
    vib = float(w.get("vibrato", 0))
    return struct.pack("<BBH4I3I2H2H2I", WAVES.index(wave), 0, q(float(w.get("gain", 1)), 12, 65535),
                       max(1, min(1 << 24, int(round((1 << 24) / max(1, attack * rate / 1000))))),
                       fall(w.get("decay", 0), rate) if float(w.get("decay", 0)) > 0 else 0,
                       q(sustain, 24, 1 << 24) if float(w.get("decay", 0)) > 0 else 1 << 24,
                       fall(w.get("release", 200), rate),
                       q(float(w.get("ratio", 0)), 16, 0xffffffff), q(index / (2 * math.pi), 32, 0xffffffff),
                       q(2 ** (float(w["detune"]) / 1200), 16, 0xffffffff) if "detune" in w else 0,
                       corner(lo, rate), corner(hi, rate), q(2 ** (vib / 1200) - 1, 16, 65535) if vib else 0, 0,
                       q(float(w.get("vrate", 5)) / rate, 32, 0xffffffff) if vib else 0, 0)


def read(path, rate):
    insts, names, pieces = [], [], []
    chan = None
    with open(path, encoding="utf-8") as f:
        for n, raw in enumerate(f, 1):
            where = f"{path}:{n}"
            line = re.sub(r"(^|\s)#.*", "", raw).split()   # a comment; f#4 is a note
            if not line:
                continue
            key, rest = line[0], line[1:]
            if key == "instrument":
                if not rest or rest[0] in names:
                    die(f"{where}: instrument NAME, a name not used before")
                names.append(rest[0])
                insts.append(instrument(words(rest[1:], where), rate, where))
            elif key == "piece":
                w = words(rest[1:], where) if rest else die(f"{where}: piece NAME")
                for k in w:
                    if k not in ("bpm", "steps", "echo", "feedback", "wet", "damp"):
                        die(f"{where}: no {k}")
                echo = [float(v) for v in w.get("echo", "300,450").split(",")]
                left, right = (int(round(ms * rate / 1000)) for ms in echo)
                if len(echo) != 2 or not 0 < left < ECHO or not 0 < right < ECHO:
                    die(f"{where}: echo is two delays of 1 to {ECHO * 1000 // rate} ms")
                step = int(round(rate * 60 / (float(w.get("bpm", 90)) * float(w.get("steps", 4)))))
                pieces.append([rest[0], struct.pack("<I5H", step, left, right, q(float(w.get("feedback", 0.3)), 16, 65535),
                                                    q(float(w.get("wet", 0.25)), 16, 65535), corner(w.get("damp", 3000), rate)), []])
                chan = None
            elif key == "channel":
                if not pieces or not rest or rest[0] not in names:
                    die(f"{where}: channel INSTRUMENT, after a piece, of an instrument above")
                w = words(rest[1:], where)
                for k in w:
                    if k not in ("gain", "pan", "layer"):
                        die(f"{where}: no {k}")
                if not 0 <= int(w.get("layer", 0)) <= 7:
                    die(f"{where}: layer is 0 to 7")
                chan = [names.index(rest[0]), max(-127, min(127, int(round(float(w.get("pan", 0)) * 127)))),
                        q(float(w.get("gain", 1)), 12, 65535), int(w.get("layer", 0)), []]
                pieces[-1][2].append(chan)
            else:
                if chan is None:
                    die(f"{where}: steps before a channel")
                times = 1
                if re.fullmatch(r"x\d+", line[-1]):
                    times, line = int(line[-1][1:]), line[:-1]
                steps = [0 if t == "-" else 1 if t == "." else note(t, where) for t in line if t != "|"]
                chan[4] += steps * times
    if len(insts) > INSTRUMENTS or len(pieces) > PIECES:
        die(f"{path}: at most {INSTRUMENTS} instruments and {PIECES} pieces")
    return insts, pieces


def pack(a):
    if not a.tunes:
        return []
    rate = rate_of(getattr(a, "manifest", "manifest.h"))
    insts, pieces = read(a.tunes, rate)
    out = struct.pack("<I", rate)
    out += struct.pack("<12I", *(q(440 * 2 ** ((n - 69) / 12) / rate, 32, 0xffffffff) for n in range(120, 132)))
    out += struct.pack("<B", len(insts)) + b"".join(insts) + struct.pack("<B", len(pieces))
    for name, head, chans in pieces:
        if not chans or len(chans) > CHANNELS:
            die(f"{a.tunes}: piece {name} has 1 to {CHANNELS} channels")
        out += name.encode() + b"\0" + head + struct.pack("<B", len(chans))
        for inst, pan, gain, layer, steps in chans:
            if not steps or len(steps) > 65535:
                die(f"{a.tunes}: a channel of {name} has 1 to 65535 steps")
            out += struct.pack("<BbHBBH", inst, pan, gain, layer, 0, len(steps)) + bytes(steps)
    return [("TUNE", out)]


if __name__ == "__main__":                 # a look at a text's numbers: tunes.py TEXT [RATE]
    i, p = read(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 48000)
    print(f"{len(i)} instruments, {len(p)} pieces: " + ", ".join(f"{n} ({len(c)} channels)" for n, _, c in p))
