"""pack/sounds.py: SNDS, a game's recordings for sound/sfx.c and its music
for sound/music.c, from WAVs a text names (--sounds,
content/sounds/sounds.txt by default). Each is kept mono: in 8-bit mu-law
(G.711) or 4-bit IMA ADPCM at the rate it was made at, or in Opus at 48 kHz;
or a piece of a Tine bank, kept as it is; sound/sfx.c's header comment
says the section's bytes.

The text, '#' to the end of a line a comment, a sound a line:

    NAME FILE CODEC key=value ...
        NAME       how the game finds it (sfx_find)
        FILE       a WAV of 16-bit samples, mono or stereo (its two sides
                   averaged), at the rate it should be kept at: 22,050 Hz
                   keeps a gun's top and a casing's shimmer, at full scale;
                   a path from the text's folder. Or, for Opus, a loop
                   sheet (a .txt, below): a piece of music, its layers.
                   Or, for Tine, a bank (FORMAT.md in iamkaf/tine): music
                   as a score, which sound/tine.c renders as the game runs
        CODEC      opus (pack/opus.h: resampled to 48 kHz and coded by
                   CELT at kbps=), a quarter of mu-law's bytes or less,
                   whose short blocks keep a sharp attack, for most
                   things; mulaw (a byte a sample) for a short click or
                   step, kept cleaner than Opus under 96 kbps, where it
                   costs no more on the disk once the section is packed;
                   adpcm (half that) where its noise stays 30 dB under the
                   sound, though IMA ADPCM's step lags a sudden edge;
                   tine, a piece of a bank (piece=), kept as it is: every
                   line naming the bank shares one copy of it
        class=C    the sound standard's class (tools/loud/standard.txt):
                   near, far, ui, bed, wind, music, voice, gun, foley, score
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
        kbps=N     Opus's rate, 6 to 255 kbps (default 32); for a sheet,
                   one for every layer or one a layer, split by / (26/18/20)
        pick=P     Opus at the rates that keep it as accurate as P, in the
                   fewest bytes, by pack/pick.h's meter of masked error:
                   kbps, Opus at kbps= (never more bytes than it); mulaw
                   or adpcm, that codec at the WAV's rate (no kbps=), and
                   refused where no Opus to 128 kbps is as accurate (keep
                   that sound in its codec). Not for a sheet. Each sound
                   is coded some dozens of times, so it packs slower
        piece=N    Tine's: the bank's piece, from 0 (default 0); its
                   length is the bank's, and it loops if loop=1 says so

A loop sheet, as a music desk hands a piece over: key=value lines, a
heading, and a row a layer, every number a frame at 48 kHz:

    master=court.wav
    sample_rate=48000
    loop_out_exclusive=true
    file start loop_in loop_out length
    court.wav 0 0 1920000 1920000
    court-base.wav 0 0 1920000 1920000
    court-drums.wav 0 0 240000 240000

Each row is a WAV beside the sheet, at 48 kHz, played from start, round
from loop_in to loop_out (exclusive), or once to length if both are -1.
The master is a mix of the rest, for reference: when the sheet has other
rows, it is left out. The first layer takes NAME, and each other its
file's name without .wav; the first's entry says how many follow it.

ADPCM starts at the step index, of the 89, that follows the sound's first
256 samples best. sounds.c is the same maker in C, which a game needs no
Python for, and this is its reference, byte for byte (tests/makers.py)."""
import os
import struct
import subprocess
import sys

OPTIONS = [("--sounds", "content/sounds/sounds.txt")]
C = ["sounds.c"]
PICKS = ["kbps", "mulaw", "adpcm"]
CLASSES = ["near", "far", "ui", "bed", "wind", "music", "voice", "gun", "foley", "score"]
MOST = {"vol": 65535, "pri": 255, "near": 65535, "vary": 100, "room": 255, "loop": 1}
DEFAULT = {"vol": 4096, "pri": 128, "near": 0, "vary": 0, "room": 0, "loop": 0}
SOUNDS, FRAMES, LAYERS, KBPS = 1024, 1 << 24, 16, 32
CODECS = ("mulaw", "adpcm", "opus", "tine")
TOOL = "build/tools/opusenc"
PACK = os.path.dirname(os.path.abspath(__file__))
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


def adpcm_start(x):
    best = None
    for start in range(89):             # the step index that follows its first 256 samples best
        pred, index, err = x[0], start, 0
        for v in x[1:257]:
            _, pred, index = ima(v, pred, index)
            err += (v - pred) * (v - pred)
        if best is None or err < best[0]:
            best = (err, start)
    return best[1]


def adpcm(x):
    start = adpcm_start(x)
    pred, index, nibs = x[0], start, []
    for v in x[1:]:
        nib, pred, index = ima(v, pred, index)
        nibs.append(nib)
    if len(nibs) & 1:
        nibs.append(0)
    return struct.pack("<hBB", x[0], start, 0) + bytes(nibs[i] | nibs[i + 1] << 4 for i in range(0, len(nibs), 2))


def opusenc():
    """pack/opusenc.c, built once: pack/opus.h and pick.h, which code Opus for sounds.c too."""
    src = os.path.join(PACK, "opusenc.c")
    deps = [src, os.path.join(PACK, "opus.h"), os.path.join(PACK, "pick.h"), os.path.join(PACK, "maker.h")]
    if not os.path.exists(TOOL) or any(os.path.getmtime(TOOL) < os.path.getmtime(d) for d in deps):
        os.makedirs(os.path.dirname(TOOL), exist_ok=True)
        subprocess.run(["cc", "-O2", "-o", TOOL, src], check=True)
    return TOOL


def at48(n, rate):
    return (n * 48000 + rate // 2) // rate


def heard(pick, x):
    """x as a game plays it back in mu-law or ADPCM (sound/sfx.c's frame())."""
    if pick == "mulaw":
        out = []
        for u in mulaw(x):
            u ^= 0xFF
            t = ((u & 0x0F) << 3) + 0x84 << ((u & 0x70) >> 4)
            out.append(0x84 - t if u & 0x80 else t - 0x84)
        return out
    pred, index, out = x[0], adpcm_start(x), [x[0]]
    for v in x[1:]:
        _, pred, index = ima(v, pred, index)
        out.append(pred)
    return out


def opus(x, rate, loop, kbps, pick=None, where=None, name=None):
    """x at rate, looping from frame loop (None: once), as an Opus stream: its bytes, frames and loop at 48 kHz;
    picked to keep it as accurate as pick (pack/pick.h) if pick is not None."""
    args = [opusenc(), str(rate), str(kbps), str(-1 if loop is None else loop)]
    pcm = struct.pack(f"<{len(x)}h", *x)
    if pick == "kbps":
        args.append("kbps")
    elif pick is not None:
        args.append("like")
        pcm += struct.pack(f"<{len(x)}h", *heard(pick, x))
    r = subprocess.run(args, input=pcm, capture_output=True)
    if r.returncode and pick not in (None, "kbps") and b"as accurate as like" in r.stderr:
        die(f"{where}: no Opus to 128 kbps keeps {name} as accurate as {pick} does")
    r.check_returncode()
    out = r.stdout
    return out, at48(len(x), rate), 0 if loop is None else at48(loop, rate)


def sheet(path):
    """A loop sheet's rows to play: (file, start, loop in, loop out, length), the master left out beside others."""
    master, rate, head, rows = None, None, False, []
    with open(path, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            where = f"{path}:{n}"
            w = line.split("#")[0].split()
            if not w:
                continue
            if len(w) == 1 and "=" in w[0]:
                k, _, v = w[0].partition("=")
                if k == "master":
                    master = v
                elif k == "sample_rate":
                    try:
                        rate = int(v)
                    except ValueError:
                        die(f"{where}: sample_rate is a number")
                elif k == "loop_out_exclusive":
                    if v != "true":
                        die(f"{where}: loop outs must be exclusive")
                else:
                    die(f"{where}: {k}= is not master=, sample_rate= or loop_out_exclusive=")
                continue
            if len(w) == 5 and not head and w[0] == "file":
                head = True
                continue
            if len(w) != 5 or not head or len(rows) >= LAYERS + 1:
                die(f"{where}: a row is FILE START LOOP_IN LOOP_OUT LENGTH, after their heading, {LAYERS + 1} at most")
            v = []
            for x in w[1:]:
                try:
                    v.append(int(x))
                except ValueError:
                    v.append(None)
                if v[-1] is None or not -1 <= v[-1] <= FRAMES:
                    die(f"{where}: {x} is not a frame")
            rows.append((w[0], *v))
    if master is None or rate != 48000 or not rows:
        die(f"{path}: a sheet names its master, a sample_rate of 48000 and its rows")
    if len(rows) > 1:
        rows = [r for r in rows if r[0] != master]
    if not 1 <= len(rows) <= LAYERS:
        die(f"{path}: 1 to {LAYERS} layers")
    return rows


def tine(path, piece, where):
    """A Tine bank at path: its bytes, and piece's length, from the header's first plane:
    "TINE", the planes' count (26), then the first plane (u8 width, u32 count, its values),
    whose values start version 1, templates, pieces, patches, edges, then each piece's length."""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError:
        die(f"cannot read {path}")
    if len(data) < 10 or data[:5] != b"TINE\x1a" or data[5] not in (1, 2, 4, 8):
        die(f"{path} is not a Tine bank")
    w, count = data[5], struct.unpack_from("<I", data, 6)[0]
    v = [int.from_bytes(data[10 + w * i:10 + w * i + w], "little", signed=True)
         for i in range(min(count, (len(data) - 10) // w, 5))]
    if len(v) < 5 or v[0] != 1:
        die(f"{path} is not a Tine bank of version 1")
    if not 0 <= piece < v[2] or 5 + piece >= count or 10 + w * (6 + piece) > len(data):
        die(f"{where}: {path} has no piece {piece}")
    frames = int.from_bytes(data[10 + w * (5 + piece):10 + w * (6 + piece)], "little", signed=True)
    if not 1 <= frames <= FRAMES:
        die(f"{path}: piece {piece} is {frames} frames, not 1 to {FRAMES}")
    if len(data) > 0xffffffff - 4:
        die(f"{path}: too long")
    return struct.pack("<I", len(data)) + data, frames


def stem(file):
    b = file.replace("\\", "/").split("/")[-1]
    return b[:-4] if len(b) > 4 and b.endswith(".wav") else b


def beside(path, file):
    """os.path.join(os.path.dirname(path), file), as sounds.c has it: / or \\ divides, and a drive's colon roots."""
    cut = max(path.rfind("/"), path.rfind("\\"))
    if cut < 0 or file[:1] in ("/", "\\") or file[1:2] == ":":
        return file
    return path[:cut + 1] + file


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

    def add(name, where):
        if name in names:
            die(f"{where}: {name} twice")
        if len(sounds) >= SOUNDS:
            die(f"{path}: at most {SOUNDS} sounds")
        names.add(name)

    with open(path, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            where = f"{path}:{n}"
            w = line.split("#")[0].split()
            if not w:
                continue
            if len(w) < 3 or w[2] not in CODECS:
                die(f"{where}: NAME FILE mulaw|adpcm|opus|tine key=value ...")
            codec = CODECS.index(w[2])
            o, seen, kbps, pick = dict(DEFAULT, cls=0, piece=0), set(), None, None
            for kv in w[3:]:
                k, eq, v = kv.partition("=")
                if not eq or k in seen or (k not in ("class", "kbps", "pick", "piece") and k not in MOST):
                    die(f"{where}: {kv} is not one of class= vol= pri= near= vary= room= loop= kbps= pick= piece=, each once")
                seen.add(k)
                if k == "class":
                    if v not in CLASSES:
                        die(f"{where}: class is one of {', '.join(CLASSES)}")
                    o["cls"] = CLASSES.index(v)
                elif k == "kbps":
                    kbps = v
                elif k == "pick":
                    if v not in PICKS:
                        die(f"{where}: pick is kbps, mulaw or adpcm")
                    pick = v
                elif k == "piece":
                    try:
                        o["piece"] = int(v)
                    except ValueError:
                        o["piece"] = -1
                    if not 0 <= o["piece"] <= 65535:
                        die(f"{where}: piece is 0 to 65535")
                else:
                    o[k] = number(v, k, where)
            if kbps is not None and codec != 2:
                die(f"{where}: kbps= is Opus's")
            if pick is not None and codec != 2:
                die(f"{where}: pick= is Opus's")
            if "piece" in seen and codec != 3:
                die(f"{where}: piece= is Tine's")
            if codec == 3:
                add(w[0], where)
                data, frames = tine(beside(path, w[1]), o["piece"], where)
                sounds.append((w[0], 48000, frames, codec, o, data, 0, 0))
                continue
            is_sheet = len(w[1]) > 4 and w[1].endswith(".txt")
            if pick is not None and (is_sheet or (pick != "kbps" and kbps is not None)):
                die(f"{where}: pick= is not a sheet's, and pick=mulaw or adpcm takes no kbps=")
            if is_sheet:
                if codec != 2 or "loop" in seen:
                    die(f"{where}: a sheet is Opus, and loops as it says (no loop=)")
                rows = sheet(beside(path, w[1]))
            layers = len(rows) if is_sheet else 1
            rates = []
            for r in ([] if kbps is None else kbps.split("/")):
                try:
                    x = int(r)
                except ValueError:
                    x = 0
                if len(rates) >= layers or not 6 <= x <= 255:
                    die(f"{where}: kbps is 6 to 255, or one a layer split by /")
                rates.append(x)
            if len(rates) > 1 and len(rates) != layers:
                die(f"{where}: kbps is 6 to 255, or one a layer split by /")
            rates += [rates[0] if rates else KBPS] * (layers - len(rates))
            for k in range(layers):
                name = stem(rows[k][0]) if k else w[0]
                add(name, where)
                lo = dict(o)
                if is_sheet:
                    file, st, lin, lout, length = rows[k]
                    rate, x = wav(beside(beside(path, w[1]), file))
                    loops = lin >= 0
                    if rate != 48000 or not (st <= lin < lout <= len(x) if loops else
                                             lin == -1 and lout == -1 and st < length <= len(x)):
                        die(f"{w[1]}: {file}: its start, loop and length are not within its {len(x)} frames at 48000 Hz")
                    x, loop = x[st:lout if loops else length], lin - st if loops else None
                    lo["loop"] = int(loops)
                else:
                    rate, x = wav(beside(path, w[1]))
                    loop = 0 if o["loop"] else None
                if codec == 2:
                    data, frames, loop48 = opus(x, rate, loop, rates[k], pick, where, name)
                    sounds.append((name, 48000, frames, codec, lo, data, layers - 1 if k == 0 else 0, loop48))
                else:
                    data = adpcm(x) if codec else mulaw(x)
                    sounds.append((name, rate, len(x), codec, lo, data, 0, 0))
    return sounds


def pack(a):
    if not a.sounds:
        return []
    sounds = read(a.sounds)
    names = b"".join(s[0].encode() + b"\0" for s in sounds)
    at = 2 + 28 * len(sounds) + len(names)
    out, kept, shared = struct.pack("<H", len(sounds)), [], {}
    for name, rate, frames, codec, o, data, layers, loop in sounds:
        off = shared.get(data) if codec == 3 else None   # a bank's pieces share its one copy
        if off is None:
            off = at
            kept.append(data)
            at += len(data)
            if codec == 3:
                shared[data] = off
        out += struct.pack("<IIIHHBBBBBBHI", off, frames, rate, o["vol"], o["near"], codec, o["loop"] | layers << 4,
                           o["cls"], o["pri"], o["vary"], o["room"], o.get("piece", 0) if codec == 3 else 0, loop)
    return [("SNDS", out + names + b"".join(kept))]


if __name__ == "__main__":                 # a look at a text's sounds: sounds.py TEXT
    for name, rate, frames, codec, o, data, layers, loop in read(sys.argv[1]):
        print(f"{name}: {frames / rate:.2f} s at {rate} Hz, {CODECS[codec]}, {len(data)} bytes")
