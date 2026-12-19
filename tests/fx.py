"""tests/fx.py: the reference tools/fx/fx.c is held to: an effects file
(format particle-effects, version 1) checked, and made into the rows FORMAT.md
says ("Effects").

    rows([(name, text)], only) -> bytes, kinds' names, effects' names
    names(effects' names)      -> the header of their numbers

text is a file's bytes. Bad, with what is wrong, where a file is not what
the format says. And run by itself it is the test (tests/fx runs it):

    python3 tests/fx.py COMPILER [COMPILER ...]

each a build of tools/fx/fx.c, held to this on tests/effects/, on files
made at random, on those damaged a byte or a value at a time, and on what
each must refuse, with the line it says."""
import copy
import json
import os
import random
import re
import subprocess
import sys

SHAPES = ["ball", "glow", "streak", "shard", "ribbon"]
GROW = ["linear", "early", "late"]
NAME = re.compile(r"[a-z][a-z0-9_]{0,63}")
MOST = 255                             # kinds, effects, and emitters in one, a row can number


class Bad(Exception):
    pass


def whole(v, lo, hi, what):
    if type(v) is not int or not lo <= v <= hi:
        raise Bad(f"{what}: {v!r} is not a whole number {lo} .. {hi}")
    return v


def span(v, n, lo, hi, what, rising=False):
    if type(v) is not list or len(v) != n:
        raise Bad(f"{what}: {v!r} is not {n} numbers")
    for x in v:
        whole(x, lo, hi, what)
    if rising and v[0] > v[1]:
        raise Bad(f"{what}: {v!r} has its least last")


def known(row, fields, needs, what):
    if type(row) is not dict:
        raise Bad(f"{what}: not an object")
    for k in row:
        if k not in fields:
            raise Bad(f"{what}: no field {k!r}")
    for k in needs:
        if k not in row:
            raise Bad(f"{what}: no {k}")


def one_of(v, these, what):
    if type(v) is not str or v not in these:
        raise Bad(f"{what}: no {v!r}")


def named(d, what):
    if type(d) is not dict:
        raise Bad(f"{what}: not an object")
    for n in d:
        if not NAME.fullmatch(n):
            raise Bad(f"{what}: {n!r} is no name")


def once(pairs):
    d = {}
    for k, v in pairs:
        if k in d:
            raise Bad(f"{k!r} is there twice")
        d[k] = v
    return d


def kind(name, k, kinds):
    """k checked; the kinds it gives birth to"""
    w = f"kind {name}"
    known(k, "shape colors life radius grow vary fade rise drag wind stretch motion becomes leaves".split(),
          ("shape", "colors", "life", "radius"), w)
    one_of(k["shape"], SHAPES, w + " shape")
    if type(k["colors"]) is not list or not 2 <= len(k["colors"]) <= 4:
        raise Bad(f"{w} colors: not 2 to 4")
    for c in k["colors"]:
        if c != "tint" and not (type(c) is str and re.fullmatch("[0-9a-fA-F]{6}", c)):
            raise Bad(f"{w} colors: no color {c!r}")
    span(k["life"], 2, 1, 3600, w + " life", True)
    span(k["radius"], 2, 0, 10000, w + " radius")
    one_of(k.get("grow", "linear"), GROW, w + " grow")
    one_of(k.get("motion", "world"), ("world", "own"), w + " motion")
    for f, lo, hi in (("vary", 0, 500), ("fade", 0, 1000), ("rise", -30000, 30000), ("drag", 0, 1000), ("wind", 0, 1000),
                      ("stretch", 1, 30)):
        if f in k:
            whole(k[f], lo, hi, f"{w} {f}")
    to = []
    if "becomes" in k:
        one_of(k["becomes"], kinds, w + " becomes")
        if type(kinds[k["becomes"]]) is dict and kinds[k["becomes"]].get("shape") == "ribbon":
            raise Bad(f"{w} becomes: a ribbon")
        to.append(k["becomes"])
    if "leaves" in k:
        known(k["leaves"], ["kind", "every"], ["kind", "every"], w + " leaves")
        one_of(k["leaves"]["kind"], kinds, w + " leaves kind")
        whole(k["leaves"]["every"], 1, 600, w + " leaves every")
        to.append(k["leaves"]["kind"])
    return to


def emitter(w, a, loop, kinds):
    known(a, "kind at for every count offset area dir spread speed inherit space".split(), ["kind"], w)
    one_of(a["kind"], kinds, w + " kind")
    for f, lo, hi in (("at", 0, 3600), ("for", 0, 3600), ("every", 1, 600), ("count", 1, 200), ("spread", 0, 180),
                      ("inherit", 0, 1000)):
        if f in a:
            whole(a[f], lo, hi, f"{w} {f}")
    for f, n, lo, hi, up in (("offset", 3, -10000, 10000, 0), ("area", 3, 0, 10000, 0), ("dir", 3, -1000, 1000, 0),
                             ("speed", 2, 0, 50000, 1)):
        if f in a:
            span(a[f], n, lo, hi, f"{w} {f}", up)
    one_of(a.get("space", "world"), ("world", "local"), w + " space")
    if a.get("dir") == [0, 0, 0]:
        raise Bad(f"{w} dir: no way at all")
    if kinds[a["kind"]]["shape"] == "ribbon" and a.get("count", 1) != 1:
        raise Bad(f"{w} count: a ribbon's is 1")
    if loop and a.get("at", 0) >= loop:
        raise Bad(f"{w} at: not before the loop's end")
    if loop and a.get("at", 0) + a.get("for", 0) > loop:
        raise Bad(f"{w} for: past the loop's end")


def check(t):
    """the kinds each kind gives birth to"""
    top = ["format", "version", "kinds", "effects"]
    known(t, top, top, "the file")
    if t["format"] != "particle-effects":
        raise Bad("format: not particle-effects")
    if type(t["version"]) is not int or t["version"] != 1:
        raise Bad("version: not 1")
    kinds, effects = t["kinds"], t["effects"]
    named(kinds, "kinds")
    named(effects, "effects")
    to = {n: kind(n, k, kinds) for n, k in kinds.items()}
    for n in kinds:                    # a ring: n reached from itself
        seen, todo = set(), list(to[n])
        while todo:
            m = todo.pop()
            if m == n:
                raise Bad(f"kind {n}: gives birth to itself")
            if m not in seen:
                seen.add(m)
                todo += to[m]
    for n, e in effects.items():
        w = f"effect {n}"
        known(e, ["emit", "loop", "seed"], ["emit"], w)
        loop = whole(e.get("loop", 0), 0, 3600, w + " loop")
        whole(e.get("seed", 1), 0, 65535, w + " seed")
        if type(e["emit"]) is not list or not e["emit"]:
            raise Bad(f"{w} emit: no emitters")
        if len(e["emit"]) > MOST:
            raise Bad(f"{w} emit: over {MOST} emitters")
        for i, a in enumerate(e["emit"]):
            emitter(f"{w} emitter {i}", a, loop, kinds)
    return to


def num(v):
    o = bytearray()
    while v > 127:
        o.append(v & 127 | 128)
        v >>= 7
    return bytes(o + bytes([v]))


def snum(v):
    return num(v << 1 if v >= 0 else (-v << 1) - 1)


def kind_row(k, at):
    tint = sum(1 << i for i, c in enumerate(k["colors"]) if c == "tint")
    mask, body = 0, b""
    for bit, f, default, how in ((1, "vary", 0, num), (2, "fade", 0, num), (4, "rise", 0, snum), (8, "drag", 0, num),
                                 (16, "wind", 0, num), (32, "stretch", 3, num)):
        if k.get(f, default) != default:
            mask |= bit
            body += how(k[f])
    if "becomes" in k:
        mask |= 64
        body += bytes([at[k["becomes"]]])
    if "leaves" in k:
        mask |= 128
        body += bytes([at[k["leaves"]["kind"]]]) + num(k["leaves"]["every"])
    if tint:
        mask |= 256
        body += bytes([tint])
    if k.get("motion") == "own":
        mask |= 512
    o = bytes([SHAPES.index(k["shape"]) | len(k["colors"]) - 1 << 3 | GROW.index(k.get("grow", "linear")) << 5]) + num(mask)
    for c in k["colors"]:
        o += bytes(3) if c == "tint" else bytes.fromhex(c)
    return o + num(k["life"][0]) + num(k["life"][1] - k["life"][0]) + num(k["radius"][0]) + num(k["radius"][1]) + body


def emitter_row(a, at):
    mask, body = 0, b""
    for bit, f, default in ((1, "at", 0), (2, "for", 0), (4, "every", 1), (8, "count", 1)):
        if a.get(f, default) != default:
            mask |= bit
            body += num(a[f])
    for bit, f, default in ((16, "offset", [0, 0, 0]), (32, "area", [0, 0, 0]), (64, "dir", [0, 1000, 0])):
        if a.get(f, default) != default:
            mask |= bit
            body += b"".join(snum(x) for x in a[f])
    if a.get("spread", 0):
        mask |= 128
        body += num(a["spread"])
    if a.get("speed", [0, 0]) != [0, 0]:
        mask |= 256
        body += num(a["speed"][0]) + num(a["speed"][1])
    if a.get("inherit", 0):
        mask |= 512
        body += num(a["inherit"])
    if a.get("space") == "local":
        mask |= 1024
    return bytes([at[a["kind"]]]) + num(mask) + body


def rows(files, only=()):
    """each file checked by itself; the kinds its effects reach, in its order, then every effect"""
    kinds, effects, kind_rows, effect_rows = [], [], b"", b""
    for path, text in files:
        try:
            t = json.loads(text.decode("utf-8"), object_pairs_hook=once)
        except (ValueError, RecursionError) as e:
            raise Bad(f"{path}: {e}") from None
        to = check(t)
        for n in t["effects"]:
            if n in effects:
                raise Bad(f"{path}: effect {n} is in two files")
        mine = list(t["effects"])
        effects += mine
        mine = [n for n in mine if not only or n in only]
        reached, todo = set(), [a["kind"] for n in mine for a in t["effects"][n]["emit"]]
        while todo:
            k = todo.pop()
            if k not in reached:
                reached.add(k)
                todo += to[k]
        at = {}
        for k in t["kinds"]:
            if k in reached:
                at[k] = len(kinds)
                kinds.append(k)
        if len(kinds) > MOST:
            raise Bad(f"over {MOST} kinds")
        kind_rows += b"".join(kind_row(t["kinds"][k], at) for k in at)
        for n in mine:
            e = t["effects"][n]
            effect_rows += num(e.get("loop", 0)) + num(e.get("seed", 1)) + bytes([len(e["emit"])])
            effect_rows += b"".join(emitter_row(a, at) for a in e["emit"])
    if set(only) - set(effects):
        raise Bad(f"no effect {sorted(set(only) - set(effects))}")
    effects = [n for n in effects if not only or n in only]
    if len(effects) > MOST:
        raise Bad(f"over {MOST} effects")
    return bytes([len(kinds), len(effects)]) + kind_rows + effect_rows, kinds, effects


def names(effects):
    return "".join(f"#define EFFECT_{n.upper()} {i}\n" for i, n in enumerate(effects)).encode()


# ---------------------------------------------------------------- the test

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(os.path.dirname(HERE), "build", "fx")
fails = []


def fail(msg):
    fails.append(msg)
    print("FAIL tests/fx.py:", msg, file=sys.stderr)


def put(name, text):
    path = os.path.join(OUT, name)
    with open(path, "wb") as f:
        f.write(text)
    return path


def ours(files, only=()):
    """what the reference makes of them: (rows, names), or None where it refuses"""
    try:
        b, _, effects = rows(files, only)
        return b, names(effects)
    except Bad:
        return None


def theirs(cc, files, only=()):
    """the same of a build of fx.c, and what it said"""
    out, head = os.path.join(OUT, "made.rows"), os.path.join(OUT, "made.h")
    for f in (out, head):
        if os.path.exists(f):
            os.remove(f)
    r = subprocess.run([cc, "-q", *(x for n in only for x in ("-e", n)), "-n", head, *files, out], capture_output=True)
    said = r.stderr.decode("utf-8", "replace")
    if r.returncode not in (0, 1) or (r.returncode == 1) != bool(said):
        fail(f"{cc} {files}: ended {r.returncode}: {said[:2000]}")
    if r.returncode:
        if os.path.exists(out) or os.path.exists(head):
            fail(f"{cc} {files}: refused, and wrote")
        return None, said
    with open(out, "rb") as f, open(head, "rb") as h:
        return (f.read(), h.read()), said


def alike(compilers, what, texts, only=()):
    """every compiler makes the reference's bytes of the texts, or refuses as it does; what the first said"""
    files = [(put(f"in{i}.fx.json", t), t) for i, t in enumerate(texts)]
    want, first = ours(files, only), None
    for cc in compilers:
        got, said = theirs(cc, [p for p, _ in files], only)
        first = said if first is None else first
        if got != want:
            for i, t in enumerate(texts):
                put(f"fail{i}.fx.json", t)
            fail(f"{what}: {cc} {'refused: ' + said.strip() if got is None else 'made it'}, "
                 f"and the reference {'refused' if want is None else 'made it' if got is None else 'made other bytes'}"
                 f" (kept in {OUT}/fail*.fx.json)")
    return want, first


def some(r, lo, hi):
    """a number of the range, its ends and the small ones oftener"""
    return r.choice([lo, hi, r.randint(lo, hi), r.randint(lo, hi), max(lo, min(hi, r.randint(-3, 130)))])


def at_random(r):
    """a file that is right"""
    kinds, effects = {}, {}
    word = [f"{r.choice('abcxyz')}{i}_" for i in range(r.randint(1, 9))]
    for i, n in enumerate(word):
        k = {"shape": r.choice(SHAPES), "colors": [r.choice(["tint", f"{r.getrandbits(24):06X}", f"{r.getrandbits(24):06x}"])
                                                   for _ in range(r.randint(2, 4))],
             "life": sorted([some(r, 1, 3600), some(r, 1, 3600)]), "radius": [some(r, 0, 10000), some(r, 0, 10000)]}
        for f, lo, hi in (("vary", 0, 500), ("fade", 0, 1000), ("rise", -30000, 30000), ("drag", 0, 1000), ("wind", 0, 1000),
                          ("stretch", 1, 30)):
            if r.random() < .4:
                k[f] = some(r, lo, hi)
        if r.random() < .4:
            k["grow"] = r.choice(GROW)
        if r.random() < .4:
            k["motion"] = r.choice(["world", "own"])
        before = [m for m in word[:i] if kinds[m]["shape"] != "ribbon"]
        if before and r.random() < .5:
            k["becomes"] = r.choice(before)
        if i and r.random() < .5:
            k["leaves"] = {"kind": r.choice(word[:i]), "every": some(r, 1, 600)}
        kinds[n] = dict(r.sample(list(k.items()), len(k)))
    for i in range(r.randint(0, 5)):
        e = {"emit": []}
        if r.random() < .5:
            e["loop"] = some(r, 0, 3600)
        if r.random() < .5:
            e["seed"] = some(r, 0, 65535)
        end = e.get("loop", 0)
        for _ in range(r.randint(1, 10)):
            a = {"kind": r.choice(word)}
            if r.random() < .5:
                a["at"] = some(r, 0, end - 1 if end else 3600)
            if r.random() < .5:
                a["for"] = some(r, 0, end - a.get("at", 0) if end else 3600)
            for f, lo, hi in (("every", 1, 600), ("count", 1, 200), ("spread", 0, 180), ("inherit", 0, 1000)):
                if r.random() < .4 and (f != "count" or kinds[a["kind"]]["shape"] != "ribbon"):
                    a[f] = some(r, lo, hi)
            for f, lo, hi in (("offset", -10000, 10000), ("area", 0, 10000), ("dir", -1000, 1000)):
                if r.random() < .4:
                    a[f] = [some(r, lo, hi) for _ in "xyz"]
            if a.get("dir") == [0, 0, 0]:
                a["dir"] = [0, 1000, 0]
            if r.random() < .6:
                a["speed"] = sorted([some(r, 0, 50000), some(r, 0, 50000)])
            if r.random() < .4:
                a["space"] = r.choice(["world", "local"])
            e["emit"].append(a)
        effects[f"{r.choice('pqr')}{i}"] = e
    return {"format": "particle-effects", "version": 1, "kinds": kinds, "effects": effects}


def places(v, at=()):
    """every value in v, by the way to it"""
    yield at
    for k, x in v.items() if type(v) is dict else enumerate(v) if type(v) is list else ():
        yield from places(x, at + (k,))


def damaged(r, t):
    """t with one value another, or gone, or one more"""
    t = copy.deepcopy(t)
    way = r.choice([p for p in places(t) if p])
    v = t
    for k in way[:-1]:
        v = v[k]
    do = r.randrange(4)
    if do == 0:
        del v[way[-1]]
    elif do == 1 and type(v) is dict:
        v[r.choice(["glow", "at", "for", "kind", "every", "loop", "leaves", "rise", "A", "a" * 65])] = r.choice([1, "a", [], {}])
    else:
        x = v[way[-1]]
        v[way[-1]] = r.choice([x + r.choice([-1, 1, 5000, -70000]) if type(x) is int else x, 0, -1, 1.0, 1e3, True, None, "", "tint",
                               "ribbon", [], {}, [x], [x, x], 10 ** 30, "a0_", "123456", "12345g", float("nan")])
    return t


def said_where(compilers):
    """one wrong thing at a time, in a file of a line a value: what the compiler says of it names its line"""
    with open(os.path.join(HERE, "effects", "rules.fx.json"), "rb") as f:
        base = json.loads(f.read())

    wrong = [
        ("a field the kind has not", ["kinds", "seven"], {"glow": 1}, "glow"),
        ("a field the emitter has not", ["effects", "half", "emit", 0], {"rate": 1}, "rate"),
        ("a field the effect has not", ["effects", "half"], {"speed": 1}, "speed"),
        ("a field the file has not", [], {"note": 1}, "note"),
        ("another format", [], {"format": "effects"}, "format"),
        ("a later version", [], {"version": 2}, "version"),
        ("a fraction", ["kinds", "seven"], {"rise": 1.5}, "rise"),
        ("true for a number", ["kinds", "seven"], {"drag": True}, "drag"),
        ("a motion there is not", ["kinds", "dash"], {"motion": "local"}, "motion"),
        ("a range backwards", ["kinds", "seven"], {"life": [9, 7]}, "life"),
        ("a number out of range", ["kinds", "seven"], {"fade": 1001}, "fade"),
        ("one color", ["kinds", "seven"], {"colors": ["FFFFFF"]}, "colors"),
        ("a color with its #", ["kinds", "seven"], {"colors": ["#FFFFF", "000000"]}, "#FFFFF"),
        ("a ring", ["kinds", "second"], {"becomes": "first"}, "gives birth to itself"),
        ("a ring through leaves", ["kinds", "strip"], {"leaves": {"kind": "parent", "every": 3}}, "gives birth to itself"),
        ("becomes a ribbon", ["kinds", "seven"], {"becomes": "strip"}, "becomes"),
        ("becomes what is not there", ["kinds", "seven"], {"becomes": "none"}, "becomes"),
        ("a name with a capital", ["kinds"], {"Seven": base["kinds"]["seven"]}, "Seven"),
        ("no such kind", ["effects", "half", "emit", 0], {"kind": "none"}, "kind"),
        ("a ribbon's count", ["effects", "strips", "emit", 0], {"count": 2}, "count"),
        ("past the loop", ["effects", "half", "emit", 0], {"at": 1}, "for"),
        ("a burst at the loop's end", ["effects", "strips", "emit", 0], {"at": 20, "for": 0}, "at"),
        ("no way", ["effects", "half", "emit", 0], {"dir": [0, 0, 0]}, "dir"),
        ("no emitters", ["effects", "half"], {"emit": []}, "emit"),
        ("no life", ["kinds", "seven"], {"life": None}, "life"),
        ("no kinds", [], {"kinds": None}, "kinds"),
    ]
    for what, way, to, word in wrong:
        t = copy.deepcopy(base)
        v = t
        for k in way:
            v = v[k]
        for f, x in to.items():
            if x is None:
                del v[f]
            else:
                v[f] = x
        lines = json.dumps(t, indent=1).split("\n")
        want, said = alike(compilers, what, ["\n".join(lines).encode()])
        if want is not None:
            fail(f"{what} was let through")
            continue
        m = re.match(r"fx: .*in0\.fx\.json:(\d+): (.*)", said)
        if not m or word not in m[2] or ("itself" not in word and any(k not in m[2] for k in way[1:2])):
            fail(f"{what}: said {said!r}, not where, or not {word}")
        elif None not in to.values() and "itself" not in word and word not in lines[int(m[1]) - 1]:
            fail(f"{what}: said line {m[1]}, which is {lines[int(m[1]) - 1]!r}")
    return len(wrong)


def main():
    compilers = [os.path.abspath(p) for p in sys.argv[1:]]
    os.makedirs(OUT, exist_ok=True)
    r = random.Random(1)
    own = {}
    for f in sorted(os.listdir(os.path.join(HERE, "effects"))):
        with open(os.path.join(HERE, "effects", f), "rb") as h:
            own[f] = h.read()
        want, said = alike(compilers, f, [own[f]])
        if want is None:
            fail(f"{f}: refused: {said}")
        else:
            put(f.replace(".fx.json", ".want"), want[0])   # tests/fx holds what tools/fx/build builds to them
    every = list(own.values())
    two = alike(compilers, "every file in one", every)[0]
    if two is None or two[0][1] != sum(len(json.loads(t)["effects"]) for t in every):
        fail("files put together lost an effect")
    if alike(compilers, "one effect in two files", [every[0], every[0]])[0]:
        fail("an effect in two files was let through")
    one = list(json.loads(every[-1])["effects"])[-1]
    if not alike(compilers, "one effect alone", every, [one])[0] or alike(compilers, "an effect not there", every, ["none"])[0]:
        fail("-e did not pick")
    many = {"format": "particle-effects", "version": 1, "kinds": {"k": json.loads(own["rules.fx.json"])["kinds"]["seven"]}, "effects": {}}
    for n, emitters in ((255, 1), (256, 1), (1, 255), (1, 256)):
        many["effects"] = {f"e{i}": {"emit": [{"kind": "k"}] * emitters} for i in range(n)}
        if (alike(compilers, f"{n} effects of {emitters}", [json.dumps(many).encode()])[0] is None) != (256 in (n, emitters)):
            fail(f"{n} effects of {emitters} emitters")
    many["kinds"] = {f"k{i}": many["kinds"]["k"] for i in range(256)}
    many["effects"] = {f"e{i}": {"emit": [{"kind": f"k{i + j * 128}"} for j in range(2)]} for i in range(128)}
    if alike(compilers, "256 kinds", [json.dumps(many).encode()])[0]:
        fail("256 kinds were let through")
    for text in (b"", b"{", b"[]", b"1", b"\xef\xbb\xbf" + every[0], every[0] + b"x", every[0] + b" \n\t\r", every[0].replace(b"1", b"01", 1),
                 every[0].replace(b'"kinds"', b'"\\u006b\\u0069nds"', 1), every[0].replace(b'"kinds"', b'"kinds\\u0000"', 1),
                 every[0].replace(b'"kinds"', b'"k\xffinds"', 1), every[0].replace(b'"kinds"', b'"k\xc3\xa9nds"', 1),
                 every[0].replace(b'"kinds"', b'"k\\ud83d\\ude00"', 1), every[0].replace(b'"kinds"', b'"k\\ud83d"', 1),
                 every[0].replace(b'"version":', b'"version":1,"version":', 1), every[0].replace(b"1", b"-0", 1),
                 b"[" * 100000, b'{"a":' * 100000, b'"' + b"a" * 100000):
        alike(compilers, repr(text[:60]), [text])
    made = took = 0
    for i in range(150):
        t = at_random(r)
        text = json.dumps(t, indent=r.choice([None, 1]), ensure_ascii=r.random() < .5).encode()
        if not alike(compilers, f"file {i} at random", [text])[0]:
            fail(f"file {i} at random was refused")
        for _ in range(4):
            took += alike(compilers, f"file {i} damaged", [json.dumps(damaged(r, t)).encode()])[0] is not None
            b = bytearray(text)
            for _ in range(r.choice([1, 1, 2])):
                at = r.randrange(len(b))
                b[at:at + r.randint(0, 2)] = r.choice([b"", bytes([r.randrange(256)]), b'"', b",", b"0", b"\\", b"}", b"-", b"1e3", b".0"])
            took += alike(compilers, f"file {i} with a byte wrong", [bytes(b)])[0] is not None
            made += 2
    where = said_where(compilers)
    if fails:
        sys.exit(1)
    print(f"fx: {len(own)} files and 150 at random made as the reference makes them, {made - took} of {made} damaged ones refused "
          f"as it refuses them, {where} wrong things each said with its line")


if __name__ == "__main__":
    main()
