"""pack/sounds.py: SNDS, a game's recordings for sound/sfx.c, from WAVs a
text names (--sounds, content/sounds/sounds.txt by default). Each is kept
mono, at the rate it was made at, in 8-bit mu-law (G.711) or 4-bit IMA
ADPCM; sound/sfx.c's header comment says the section's bytes.

The text, '#' to the end of a line a comment, a sound a line:

    NAME FILE CODEC key=value ...
        NAME       how the game finds it (sfx_find)
        FILE       a WAV of 16-bit samples, mono or stereo (its two sides
                   averaged), at the rate it should be kept at: 22,050 Hz
                   keeps a gun's top and a casing's shimmer, at full scale;
                   a path from the text's folder
        CODEC      mulaw (a byte a sample) for anything with a sharp
                   attack: IMA ADPCM's step lags a sudden edge and smears
                   it; adpcm (half that) where its noise stays 30 dB under
                   the sound: voices, roars, a heartbeat
        class=C    the sound standard's class (tools/loud/standard.txt):
                   near, far, ui, bed, wind, music, voice, gun, foley
                   (default near)
        vol=N      its level, /4096, set by the meter (default 4096)
        pri=N      0 to 255: a sound never takes a higher one's voice
                   (default 128)
        near=M     metres: as loud as it is within this (default 0: never
                   placed, the player's own)
        vary=P     its pitch spread, percent either way, drawn at each
                   start (default 0)
        room=N     its send to the room, /256 (default 0)
        loop=1     it loops (default 0: once)

ADPCM starts at the step index, of the 89, that follows the sound's first
256 samples best. sounds.c is the same maker in C, which a game needs no
Python for, and this is its reference, byte for byte (tests/makers.py)."""
import os
import struct
import sys

OPTIONS = [("--sounds", "content/sounds/sounds.txt")]
C = ["sounds.c"]
CLASSES = ["near", "far", "ui", "bed", "wind", "music", "voice", "gun", "foley"]
MOST = {"vol": 65535, "pri": 255, "near": 65535, "vary": 100, "room": 255, "loop": 1}
DEFAULT = {"vol": 4096, "pri": 128, "near": 0, "vary": 0, "room": 0, "loop": 0}
SOUNDS, FRAMES = 1024, 1 << 24
STEPS = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88,
         97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
         724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660,
         4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818,
         18500, 20350, 22385, 24623, 27086, 29794, 32767]
MOVES = [-1, -1, -1, -1, 2, 4, 6, 8]


def die(msg):
    sys.exit(f"sounds.py: {msg}")


def wav(path):
    """The WAV at path: its rate and its samples, mono."""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError:
        die(f"cannot read {path}")
    if len(data) < 12 or data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        die(f"{path} is not a WAV")
    fmt = pcm = None
    at = 12
    while at + 8 <= len(data):
        cid, size = data[at:at + 4], struct.unpack_from("<I", data, at + 4)[0]
        if at + 8 + size > len(data):
            die(f"{path}: a chunk runs past its end")
        if cid == b"fmt " and fmt is None:
            fmt = data[at + 8:at + 8 + size]
        elif cid == b"data" and pcm is None:
            pcm = data[at + 8:at + 8 + size]
        at += 8 + size + (size & 1)
    if fmt is None or pcm is None or len(fmt) < 16:
        die(f"{path}: no format or no samples")
    tag, ch, rate = struct.unpack_from("<HHI", fmt)
    bits = struct.unpack_from("<H", fmt, 14)[0]
    if tag == 0xFFFE:
        tag = 1 if len(fmt) >= 26 and fmt[24:26] == b"\x01\x00" else 0
    if tag != 1 or ch not in (1, 2) or bits != 16:
        die(f"{path}: not 16-bit samples, mono or stereo")
    if not 4000 <= rate <= 96000:
        die(f"{path}: a rate of {rate}, not 4,000 to 96,000 Hz")
    frames = len(pcm) // (2 * ch)
    if not 1 <= frames <= FRAMES:
        die(f"{path}: {frames} frames, not 1 to {FRAMES}")
    v = struct.unpack_from(f"<{frames * ch}h", pcm)
    return rate, list(v) if ch == 1 else [(v[2 * i] + v[2 * i + 1]) >> 1 for i in range(frames)]


def mulaw(x):
    out = bytearray(len(x))
    for i, v in enumerate(x):
        sign = 0x80 if v < 0 else 0
        v = min(-v if v < 0 else v, 32635) + 0x84
        e = 0
        while e < 7 and v >> (e + 8):
            e += 1
        out[i] = ~(sign | e << 4 | (v >> (e + 3)) & 0x0F) & 0xFF
    return bytes(out)


def ima(v, pred, index):
    """Sample v as a nibble from pred and index: the nibble, and the decoder's next pred and index."""
    step, diff, nib = STEPS[index], v - pred, 0
    if diff < 0:
        nib, diff = 8, -diff
    vp = step >> 3
    if diff >= step:
        nib, diff, vp = nib | 4, diff - step, vp + step
    step >>= 1
    if diff >= step:
        nib, diff, vp = nib | 2, diff - step, vp + step
    step >>= 1
    if diff >= step:
        nib, vp = nib | 1, vp + step
    pred = max(-32768, min(32767, pred - vp if nib & 8 else pred + vp))
    return nib, pred, max(0, min(88, index + MOVES[nib & 7]))


def adpcm(x):
    best = None
    for start in range(89):             # the step index that follows its first 256 samples best
        pred, index, err = x[0], start, 0
        for v in x[1:257]:
            _, pred, index = ima(v, pred, index)
            err += (v - pred) * (v - pred)
        if best is None or err < best[0]:
            best = (err, start)
    pred, index, nibs = x[0], best[1], []
    for v in x[1:]:
        nib, pred, index = ima(v, pred, index)
        nibs.append(nib)
    if len(nibs) & 1:
        nibs.append(0)
    return struct.pack("<hBB", x[0], best[1], 0) + bytes(nibs[i] | nibs[i + 1] << 4 for i in range(0, len(nibs), 2))


def number(v, key, where):
    try:
        n = int(v)
    except ValueError:
        n = -1
    if not 0 <= n <= MOST[key]:
        die(f"{where}: {key} is 0 to {MOST[key]}")
    return n


def read(path):
    sounds, names = [], set()
    with open(path, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            where = f"{path}:{n}"
            w = line.split("#")[0].split()
            if not w:
                continue
            if len(w) < 3 or w[2] not in ("mulaw", "adpcm"):
                die(f"{where}: NAME FILE mulaw|adpcm key=value ...")
            if w[0] in names:
                die(f"{where}: {w[0]} twice")
            names.add(w[0])
            o, seen = dict(DEFAULT, cls=0), set()
            for kv in w[3:]:
                k, eq, v = kv.partition("=")
                if not eq or k in seen or (k != "class" and k not in MOST):
                    die(f"{where}: {kv} is not one of class= vol= pri= near= vary= room= loop=, each once")
                seen.add(k)
                if k == "class":
                    if v not in CLASSES:
                        die(f"{where}: class is one of {', '.join(CLASSES)}")
                    o["cls"] = CLASSES.index(v)
                else:
                    o[k] = number(v, k, where)
            rate, x = wav(os.path.join(os.path.dirname(path), w[1]))
            sounds.append((w[0], rate, len(x), w[2] == "adpcm", o, adpcm(x) if w[2] == "adpcm" else mulaw(x)))
    if len(sounds) > SOUNDS:
        die(f"{path}: at most {SOUNDS} sounds")
    return sounds


def pack(a):
    if not a.sounds:
        return []
    sounds = read(a.sounds)
    names = b"".join(s[0].encode() + b"\0" for s in sounds)
    at = 2 + 24 * len(sounds) + len(names)
    out = struct.pack("<H", len(sounds))
    for name, rate, frames, codec, o, data in sounds:
        out += struct.pack("<IIIHHBBBBBBH", at, frames, rate, o["vol"], o["near"], codec, o["loop"], o["cls"],
                           o["pri"], o["vary"], o["room"], 0)
        at += len(data)
    return [("SNDS", out + names + b"".join(s[5] for s in sounds))]


if __name__ == "__main__":                 # a look at a text's sounds: sounds.py TEXT
    for name, rate, frames, codec, o, data in read(sys.argv[1]):
        print(f"{name}: {frames / rate:.2f} s at {rate} Hz, {'adpcm' if codec else 'mulaw'}, {len(data)} bytes")
