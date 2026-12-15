"""test.py: floplib's model tests. Run from the repository's root:

  python3 tests/test.py

For each model in tests/models/: tools/glb imports it; the bytes are the
same on a second run and from gcc, clang and Windows' clang (the last
built always, and run under Wine with FLOPLIB_WINE=1: Wine's first
setting up of a prefix can take minutes, or spin, so it is asked for;
FLOPLIB_WINEPREFIX names a prefix already set up); the reader, built by gcc and by clang,
walks it to the same lines, and to tests/reference.py's reading of the
.glb: the same nodes (sockets and colliders among them), triangles,
materials (cutout and double-sided among them), textures (a JPEG's
pixels near, not the same), keys and skins, and poses within a hair of
the reference's floats; each texture's pixels are in it once. Then all
of them imported again with one shared texture file (glb -t): each walks
as before, and the file holds each texture once. A model made here, the
skinned one with a clip more whose channels hold their nodes' rest values,
imports with each of those left out, as the reference leaves them out, and
the one channel off its rest kept. The MODL maker (pack/models.c), built
by gcc and by clang, makes render/model.h's blob of a game's models, each
as glb -t makes it; tools/glb/build, which builds the importer for it,
builds it again when a source changes, by its bytes. The clip player
(model/clip.c, by tests/clip.c) loops, holds, ends and fades as clip.h
says, the same from gcc and clang. model/flm.c and model/clip.c build freestanding for Linux and
Windows with nothing undefined. Last, what each model costs: its .glb,
the model, and the model after LZMA as Heddle packs a game's data.

Python here is only the test and its reference: the tool and the reader
are C, and need none.
"""
import json
import lzma
import math
import os
import shutil
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import reference  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "build", "tests")
MODELS = sorted(f[:-4] for f in os.listdir(os.path.join(ROOT, "tests", "models")) if f.endswith(".glb"))
LZMA = [dict(id=lzma.FILTER_LZMA1, preset=9 | lzma.PRESET_EXTREME, lc=3, lp=0, pb=2)]   # Heddle's data profile
fails = []


def run(*cmd, **kw):
    return subprocess.run(cmd, check=True, capture_output=True, **kw)


def fail(msg):
    fails.append(msg)
    print("FAIL", msg)


def build():
    os.makedirs(OUT, exist_ok=True)
    glb, walk = "tools/glb/glb.c", "tests/walk.c"
    for cc in ("gcc", "clang"):
        run(cc, "-O2", "-o", f"{OUT}/glb-{cc}", glb, "-lm", cwd=ROOT)
        run(cc, "-O2", "-Wall", "-Wextra", "-Werror", "-o", f"{OUT}/walk-{cc}", walk, cwd=ROOT)
        run(cc, "-O2", "-Wall", "-Wextra", "-Werror", "-o", f"{OUT}/clip-{cc}", "tests/clip.c", cwd=ROOT)
        run(cc, "-O2", "-Wall", "-Wextra", "-Werror", "-o", f"{OUT}/unpack-{cc}", "tests/unpack.c", cwd=ROOT)
        # the reader alone, freestanding, for both systems: nothing it needs from outside
        for target in ("x86_64-linux-gnu", "x86_64-pc-windows-msvc"):
            if cc == "gcc" and "windows" in target:
                continue
            obj = f"{OUT}/flm-{cc}-{target}.o"
            flags = ["-ffreestanding", "-fno-builtin", "-nostdlib", "-O2", "-Wall", "-Wextra", "-Werror", "-c"]
            for src in ("model/flm.c", "model/clip.c"):
                run(*([cc] + (["--target=" + target] if cc == "clang" else []) + flags + [src, "-o", obj]), cwd=ROOT)
                und = [ln.split()[-1] for ln in run("llvm-nm", "-u", obj).stdout.decode().splitlines()
                       if ln.strip() and not ln.split()[-1].startswith("flm_")]   # the player needs the reader alone
                if und:
                    fail(f"{src} built by {cc} for {target} needs {und}")
    return windows()


def windows():
    """the tool built by clang for Windows, on no C library (tests/win/), to run under Wine if asked"""
    if not shutil.which("lld-link") or not shutil.which("llvm-dlltool"):
        print("skip: Windows' clang build (no lld-link or llvm-dlltool here)")
        return None
    w = f"{OUT}/win"
    os.makedirs(w, exist_ok=True)
    run("llvm-dlltool", "-m", "i386:x86-64", "-d", "tests/win/kernel32.def", "-l", f"{w}/kernel32.lib", cwd=ROOT)
    run("clang", "--target=x86_64-pc-windows-msvc", "-ffreestanding", "-fno-math-errno", "-mno-stack-arg-probe", "-O2",
        "-Itests/win/include",
        "-c", "tests/win/glb-win.c", "-o", f"{w}/glb.o", cwd=ROOT)
    run("lld-link", "/nologo", "/entry:start", "/subsystem:console", "/nodefaultlib", f"{w}/glb.o", f"{w}/kernel32.lib",
        "/stack:16777216", f"/out:{w}/glb.exe", cwd=ROOT)
    if not os.environ.get("FLOPLIB_WINE") or not shutil.which("wine"):
        print("Windows' clang build made, not run (FLOPLIB_WINE=1 runs it under Wine)")
        return None
    try:
        if wine(f"{w}/glb.exe").returncode != 2:
            raise OSError
    except (OSError, subprocess.TimeoutExpired):
        fail("Windows' clang build does not run under Wine here")
        return None
    return f"{w}/glb.exe"


def wine(exe, *args):
    env = dict(os.environ, WINEDEBUG="-all", WINEDLLOVERRIDES="mscoree,mshtml=",
               WINEPREFIX=os.environ.get("FLOPLIB_WINEPREFIX", os.path.join(OUT, "wineprefix")))
    env.pop("DISPLAY", None)
    env.pop("WAYLAND_DISPLAY", None)
    return subprocess.run(["wine", exe] + list(args), env=env, capture_output=True, timeout=600)


def walk_lines(text):
    exact, rest, pose = [], [], []
    for line in text.splitlines():
        (rest if line.startswith("rest ") else pose if line.startswith("pose ") else exact).append(line)
    return exact, rest, pose


def rested():
    """build/tests/rested.glb: the skinned aerial with a clip more, as an exporter that samples every node writes it:
    each node's translation, rotation and scale held at its rest value, one rotation as a cubic spline with flat
    tangents, and one translation held a centimetre off its rest. The importer leaves out each channel that holds its
    node's rest value (FORMAT.md), as the reference does, and keeps the one off it."""
    b = open(os.path.join(ROOT, "tests", "models", "skinned.glb"), "rb").read()
    jl = struct.unpack_from("<I", b, 12)[0]
    j = json.loads(b[20:20 + jl])
    data = bytearray(b[28 + jl:28 + jl + struct.unpack_from("<I", b, 20 + jl)[0]])

    def accessor(kind, values):
        while len(data) % 4:
            data.append(0)
        j["bufferViews"].append({"buffer": 0, "byteOffset": len(data), "byteLength": 4 * len(values)})
        data.extend(struct.pack("<%df" % len(values), *values))
        n = {"SCALAR": 1, "VEC3": 3, "VEC4": 4}[kind]
        a = {"bufferView": len(j["bufferViews"]) - 1, "componentType": 5126, "count": len(values) // n, "type": kind}
        if kind == "SCALAR":
            a["min"], a["max"] = [min(values)], [max(values)]
        j["accessors"].append(a)
        return len(j["accessors"]) - 1

    times = accessor("SCALAR", [0.0, 0.5])
    chans, samplers = [], []
    for k, node in enumerate(j["nodes"]):
        rest = {"translation": node.get("translation", [0, 0, 0]), "rotation": node.get("rotation", [0, 0, 0, 1]),
                "scale": node.get("scale", [1, 1, 1])}
        for path, v in rest.items():
            kind, ip, out = "VEC4" if path == "rotation" else "VEC3", "STEP", list(v) * 2
            if k == 0 and path == "rotation":      # a cubic spline: in-tangent, value, out-tangent a key
                ip, out = "CUBICSPLINE", ([0.0] * 4 + list(v) + [0.0] * 4) * 2
            if k == 1 and path == "translation":   # held off its rest: kept
                out = [v[0], v[1] + 0.01, v[2]] * 2
            samplers.append({"input": times, "output": accessor(kind, out), "interpolation": ip})
            chans.append({"sampler": len(samplers) - 1, "target": {"node": k, "path": path}})
    j["animations"].append({"name": "held", "channels": chans, "samplers": samplers, "extras": {"loop": True}})
    j["buffers"][0]["byteLength"] = len(data)
    js = json.dumps(j, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    out = os.path.join(OUT, "rested.glb")
    with open(out, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(js) + len(data)))
        f.write(struct.pack("<I4s", len(js), b"JSON") + js + struct.pack("<I4s", len(data), b"BIN\0") + bytes(data))
    return out


def write_glb(path, j, data):
    js = json.dumps(j, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    data = bytes(data) + b"\0" * (-len(data) % 4)
    j_len = len(js)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 28 + j_len + len(data)))
        f.write(struct.pack("<I4s", j_len, b"JSON") + js + struct.pack("<I4s", len(data), b"BIN\0") + data)


class Maker:
    """a .glb's JSON and binary being made: accessors of floats or bytes"""
    def __init__(self):
        self.j = {"asset": {"version": "2.0"}, "buffers": [{"byteLength": 0}], "bufferViews": [], "accessors": []}
        self.data = bytearray()

    def acc(self, kind, values, ct=5126):
        while len(self.data) % 4:
            self.data.append(0)
        fmt = {5126: "f", 5121: "B", 5125: "I"}[ct]
        self.j["bufferViews"].append({"buffer": 0, "byteOffset": len(self.data), "byteLength": struct.calcsize(fmt) * len(values)})
        self.data.extend(struct.pack("<%d%s" % (len(values), fmt), *values))
        n = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[kind]
        a = {"bufferView": len(self.j["bufferViews"]) - 1, "componentType": ct, "count": len(values) // n, "type": kind}
        if kind == "VEC3" and ct == 5126:
            a["min"] = [min(values[k::3]) for k in range(3)]
            a["max"] = [max(values[k::3]) for k in range(3)]
        if kind == "SCALAR" and ct == 5126:
            a["min"], a["max"] = [min(values)], [max(values)]
        self.j["accessors"].append(a)
        return len(self.j["accessors"]) - 1

    def save(self, name):
        self.j["buffers"][0]["byteLength"] = len(self.data)
        out = os.path.join(OUT, name + ".glb")
        write_glb(out, self.j, self.data)
        return out


def face_normal(a, b, c):
    e = [b[k] - a[k] for k in range(3)]
    f = [c[k] - a[k] for k in range(3)]
    n = [e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0]]
    ln = sum(v * v for v in n) ** 0.5 or 1.0
    return [v / ln for v in n]


def faceted():
    """build/tests/faceted.glb: as a kit of faceted actors is made, each face's corners given the face's normal: a
    lumpy ball in two materials, coloured and skinned to two joints, with texture coordinates; a smooth one beside it;
    clips keyed at 24 and at 30 frames a second, on no whole frame, linear, stepped and cubic. Version 3 keeps the
    ball flat, its corners once, and the clips' keys as frames where it can."""
    import random
    rnd = random.Random(3)
    g = Maker()
    rings, segs = 7, 11
    pt = {}
    for i in range(rings + 1):
        for k in range(segs):
            th, ph = math.pi * i / rings, 2 * math.pi * k / segs
            r = 0.4 + 0.05 * rnd.random()
            pt[i, k] = [r * math.sin(th) * math.cos(ph), 0.5 + r * math.cos(th), r * math.sin(th) * math.sin(ph)]
    faces = []
    for i in range(rings):
        for k in range(segs):
            a, b, c, d = (i, k), (i + 1, k), (i + 1, (k + 1) % segs), (i, (k + 1) % segs)
            if i > 0:
                faces.append((a, c, b))
            if i < rings - 1:
                faces.append((a, d, c))
    prims = []
    for part in (0, 1):
        P, N, T, C, J, W, idx = [], [], [], [], [], [], []
        for fi, f in enumerate(faces):
            if fi % 2 != part:
                continue
            n = face_normal(*[pt[c] for c in f])
            for c in f:            # each face's corners its own, as an exporter of flat shading writes them
                idx.append(len(P) // 3)
                P += pt[c]
                N += n
                T += [c[1] / segs, c[0] / rings]
                C += [0.2 + 0.6 * c[0] / rings, 0.5, 0.8 - 0.3 * c[1] / segs, 1.0]
                w = c[0] / rings
                J += [0, 1, 0, 0]
                W += [1.0 - w, w, 0.0, 0.0]
        prims.append({"attributes": {"POSITION": g.acc("VEC3", P), "NORMAL": g.acc("VEC3", N), "TEXCOORD_0": g.acc("VEC2", T),
                                     "COLOR_0": g.acc("VEC4", C), "JOINTS_0": g.acc("VEC4", J, 5121), "WEIGHTS_0": g.acc("VEC4", W)},
                      "indices": g.acc("SCALAR", idx, 5125), "material": part})
    # the smooth one: each point once, its normal from the ball's middle
    P, N, idx, num = [], [], [], {}
    for key, p in sorted(pt.items()):
        num[key] = len(P) // 3
        P += [p[0] + 1.5, p[1], p[2]]
        out = [p[0], p[1] - 0.5, p[2]]
        N += [v / (sum(x * x for x in out) ** 0.5 or 1.0) for v in out]
    for f in faces:
        idx += [num[c] for c in f]
    g.j["meshes"] = [{"name": "ball", "primitives": prims},
                     {"name": "smooth", "primitives": [{"attributes": {"POSITION": g.acc("VEC3", P), "NORMAL": g.acc("VEC3", N)},
                                                        "indices": g.acc("SCALAR", idx, 5125), "material": 0}]}]
    g.j["materials"] = [{"name": "warm", "pbrMetallicRoughness": {"baseColorFactor": [0.9, 0.6, 0.4, 1]}},
                        {"name": "cool", "pbrMetallicRoughness": {"baseColorFactor": [0.4, 0.6, 0.9, 1]}}]
    g.j["nodes"] = [{"name": "ball", "mesh": 0, "skin": 0, "children": [1]}, {"name": "hip", "children": [2]},
                    {"name": "head", "translation": [0, 0.5, 0]}, {"name": "smooth", "mesh": 1, "translation": [0, 0, 0.25]}]
    g.j["scenes"], g.j["scene"] = [{"nodes": [0, 3]}], 0
    g.j["skins"] = [{"joints": [1, 2]}]
    anims = []
    for name, fps, n, extra in (("walk", 24, 25, {}), ("spin", 30, 16, {"loop": True}), ("loose", None, 9, {})):
        times = [k / fps for k in range(n)] if fps else sorted(rnd.random() * 2 for _ in range(n))
        tin = g.acc("SCALAR", times)
        rot = []
        for k in range(n):
            a = 0.3 * math.sin(k * 0.7)
            rot += [math.sin(a / 2), 0.0, 0.0, math.cos(a / 2)]
        tr = []
        for k in range(n):
            tr += [0.01 * k, 0.5 + 0.02 * math.sin(k), -0.003 * k * k]
        cub = []
        for k in range(n):
            cub += [0.1, -0.2, 0.0, 0.0, 0.01 * k, 0.0, -0.1, 0.2, 0.05]
        samplers = [{"input": tin, "output": g.acc("VEC4", rot)},
                    {"input": tin, "output": g.acc("VEC3", tr), "interpolation": "STEP" if name == "spin" else "LINEAR"},
                    {"input": tin, "output": g.acc("VEC3", cub), "interpolation": "CUBICSPLINE"}]
        chans = [{"sampler": 0, "target": {"node": 1, "path": "rotation"}}, {"sampler": 1, "target": {"node": 2, "path": "translation"}},
                 {"sampler": 2, "target": {"node": 3, "path": "translation"}}]
        anims.append({"name": name, "samplers": samplers, "channels": chans, "extras": extra})
    g.j["animations"] = anims
    return g.save("faceted")


def second():
    """build/tests/second.glb: textured.glb with its texture coordinates as a second set, the one its material names,
    and other numbers as the first: the same model."""
    g = reference.Glb(os.path.join(ROOT, "tests", "models", "textured.glb"))
    for m in g.j["meshes"]:
        for p in m["primitives"]:
            a, tex = p["attributes"], g.j["materials"][p["material"]]["pbrMetallicRoughness"].get("baseColorTexture")
            if tex:
                tex["texCoord"] = 1
                pos = g.j["accessors"][a["POSITION"]]
                other = {k: pos[k] for k in ("bufferView", "byteOffset", "componentType", "count") if k in pos}
                a["TEXCOORD_1"], a["TEXCOORD_0"] = a["TEXCOORD_0"], len(g.j["accessors"])
                g.j["accessors"].append({**other, "type": "VEC2"})
    out = os.path.join(OUT, "second.glb")
    write_glb(out, g.j, g.bin)
    return out


def wide(name, n, shared):
    """build/tests/NAME.glb: a flat mesh big enough for indices in three planes. shared: a lumpy sheet of n x n
    points, each face its own normal, so version 2's vertices pass 65536 and version 3's corners do not; not shared:
    every face's corners its own (their texture coordinates apart), so both pass it."""
    import random
    rnd = random.Random(n)
    g = Maker()
    P, N, T, idx = [], [], [], []
    h = [[0.02 * rnd.random() for _ in range(n)] for _ in range(n)]
    for y in range(n - 1):
        for x in range(n - 1):
            for tri in (((x, y), (x + 1, y + 1), (x + 1, y)), ((x, y), (x, y + 1), (x + 1, y + 1))):
                ps = [[c[0] / 32, h[c[1]][c[0]], c[1] / 32] for c in tri]
                nn = face_normal(*ps)
                for k, p in enumerate(ps):
                    c = len(P) // 3
                    idx.append(c)
                    P += p
                    N += nn
                    T += [(c % 4000) / 4096, (c // 4000) / 4096] if not shared else [tri[k][0] / n, tri[k][1] / n]
    g.j["meshes"] = [{"name": "sheet", "primitives": [{"attributes": {"POSITION": g.acc("VEC3", P), "NORMAL": g.acc("VEC3", N),
                                                                       "TEXCOORD_0": g.acc("VEC2", T)}, "indices": g.acc("SCALAR", idx, 5125)}]}]
    g.j["nodes"], g.j["scenes"], g.j["scene"] = [{"name": "sheet", "mesh": 0}], [{"nodes": [0]}], 0
    return g.save(name)


def court():
    """build/tests/court.glb: a world as a level is made, unlit, its light baked into its vertices' colours (a bounce in
    red, green and blue, kept to 32 levels, and an occlusion in alpha), each face's corners their own colour: walls of
    blocks on a half-metre grid, each face flat; a floor of tiles on the same grid, in eight colours; a hill whose
    heights are on no grid, each corner a colour of its own. Version 4 keeps the walls' and the floor's axes and the
    hill's across by tables, the walls' colours by a palette of more than 256 and the floor's of fewer, and the hill's
    heights and colours as they are."""
    import random
    rnd = random.Random(5)
    g = Maker()
    level = lambda x: (int(x * 31.999) * 4) / 255.0

    def block(P, N, C, idx, lo, hi, light, k=0):
        for axis in range(3):
            for side in (0, 1):
                quad = []
                for a in (0, 1):
                    for b in (0, 1):
                        c = list(lo)
                        c[axis] = (lo, hi)[side][axis]
                        u, v = (axis + 1) % 3, (axis + 2) % 3
                        c[u], c[v] = (lo, hi)[a][u], (lo, hi)[b][v]
                        quad.append(c)
                n = [0.0, 0.0, 0.0]
                n[axis] = 1.0 if side else -1.0
                order = (0, 1, 3, 0, 3, 2) if side else (0, 3, 1, 0, 2, 3)
                for k in order:
                    c = quad[k]
                    idx.append(len(P) // 3)
                    P += c
                    N += n
                    lit = light(c, axis)
                    C += [level(lit), level((0.5 * lit + 0.3 * k) % 1.0), level(0.3 + 0.2 * side), 1.0 - 0.3 * (c[1] == 0)]
    P, N, C, idx = [], [], [], []
    for i in range(14):
        for k in range(3):
            lo = [0.5 * i, 0.5 * k, 0.0] if i % 2 else [0.0, 0.5 * k, 0.5 * i]
            hi = [lo[0] + 0.5, lo[1] + 0.5, lo[2] + 0.5]
            block(P, N, C, idx, lo, hi, k=k, light=lambda c, ax, i=i: (0.15 * c[0] + 0.11 * c[1] + 0.07 * c[2] + 0.05 * ax + 0.013 * i) % 1.0)
    walls = {"attributes": {"POSITION": g.acc("VEC3", P), "NORMAL": g.acc("VEC3", N), "COLOR_0": g.acc("VEC4", C)},
             "indices": g.acc("SCALAR", idx, 5125), "material": 0}
    P, C, idx = [], [], []
    for i in range(12):
        for k in range(12):
            tint = [(0.2, 0.3, 0.1), (0.4, 0.2, 0.1), (0.1, 0.1, 0.3), (0.3, 0.3, 0.3)][(i // 3 + k // 3) % 4]
            for a, b in ((0, 0), (1, 1), (1, 0), (0, 0), (0, 1), (1, 1)):
                idx.append(len(P) // 3)
                P += [0.5 * (i + a), 0.0, 0.5 * (k + b)]
                C += [level(tint[0]), level(tint[1]), level(tint[2]), 1.0 - 0.25 * ((i + a) % 2)]
    floor = {"attributes": {"POSITION": g.acc("VEC3", P), "COLOR_0": g.acc("VEC4", C)}, "indices": g.acc("SCALAR", idx, 5125),
             "material": 0}
    n, P, N, C, idx = 18, [], [], [], []
    h = [[2.0 * rnd.random() for _ in range(n)] for _ in range(n)]
    for z in range(n):
        for x in range(n):
            P += [8.0 + 0.25 * x, h[z][x], 0.25 * z]
            dx, dz = h[z][min(x + 1, n - 1)] - h[z][max(x - 1, 0)], h[min(z + 1, n - 1)][x] - h[max(z - 1, 0)][x]
            N += face_normal([0, 0, 0], [0, -dz, 0.5], [0.5, -dx, 0])
            C += [rnd.random(), rnd.random(), rnd.random(), 1.0]
    for z in range(n - 1):
        for x in range(n - 1):
            a, b = z * n + x, z * n + x + 1
            idx += [a, a + n, b, b, a + n, b + n]
    hill = {"attributes": {"POSITION": g.acc("VEC3", P), "NORMAL": g.acc("VEC3", N), "COLOR_0": g.acc("VEC4", C)},
            "indices": g.acc("SCALAR", idx, 5125), "material": 0}
    g.j["meshes"] = [{"name": "walls", "primitives": [walls]}, {"name": "floor", "primitives": [floor]},
                     {"name": "hill", "primitives": [hill]}]
    g.j["materials"] = [{"name": "stone", "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1]},
                         "extensions": {"KHR_materials_unlit": {}}}]
    g.j["extensionsUsed"] = ["KHR_materials_unlit"]
    g.j["nodes"] = [{"name": "walls", "mesh": 0}, {"name": "floor", "mesh": 1}, {"name": "hill", "mesh": 2}]
    g.j["scenes"], g.j["scene"] = [{"nodes": [0, 1, 2]}], 0
    return g.save("court")


def check_packed(name, glb, flags=()):
    """versions 3 and 4, as glb writes them, against version 2, as glb -2 writes it: the bytes tests/reference.py's
    pack3 and pack4 make of it, from gcc and clang; and back, by the reader built by gcc and by clang, to the version 2
    file, byte for byte, or, with the roundings (flags -n 2 -k 10), to the bytes the reference's unpack3 makes. And the
    sizes glb says each has.
    Returns the version 2, 3 and 4 files."""
    tag = "".join(flags)
    v2p = f"{OUT}/{name}.v2.flm"
    run(f"{OUT}/glb-gcc", "-q", "-2", glb, v2p, cwd=ROOT)
    v2 = open(os.path.join(ROOT, v2p), "rb").read()
    deg, kb = (2, 10) if flags else (None, None)
    made = {}
    for version, extra in ((3, ["-3"]), (4, [])):
        path = f"{OUT}/{name}.v{version}{tag}.flm"
        for cc in ("gcc", "clang"):
            run(f"{OUT}/glb-{cc}", "-q", *extra, *flags, glb, path + "." + cc, cwd=ROOT)
        made[version] = open(os.path.join(ROOT, path + ".gcc"), "rb").read()
        if made[version] != open(os.path.join(ROOT, path + ".clang"), "rb").read():
            fail(f"{name}{' rounded' if flags else ''}: version {version} from clang differs from gcc's")
    v3, v4 = made[3], made[4]
    if v3 != reference.pack3(v2, deg, kb):
        fail(f"{name}{' rounded' if flags else ''}: version 3 is not tests/reference.py's pack3")
    if v4 != reference.pack4(v3):
        fail(f"{name}{' rounded' if flags else ''}: version 4 is not tests/reference.py's pack4")
    if not flags:                      # what it says of their sizes
        for made_by, body in ((["-2"], v2), (["-3"], v3), ([], v4)):
            said = run(f"{OUT}/glb-gcc", *made_by, glb, v2p + ".said", cwd=ROOT, text=True).stderr
            took = f"{len(v2) - 84} of streams, 84 of header)"
            line = f"{len(v2)} bytes ({took}" if made_by == ["-2"] else f"{len(body)} bytes, from {len(v2)} of version 2 ({took}"
            if line not in said:
                fail(f"{name}: glb {' '.join(made_by)} does not say \"{line}\": {said}")
    want = v2 if not flags else reference.unpack3(v3)
    if reference.unpack(v4) != want:
        fail(f"{name}{' rounded' if flags else ''}: tests/reference.py's unpack4 does not give version 3 back")
    for version in (3, 4):
        path = f"{OUT}/{name}.v{version}{tag}.flm"
        for cc in ("gcc", "clang"):
            run(f"{OUT}/unpack-{cc}", path + ".gcc", path + ".u2", cwd=ROOT)
            if open(os.path.join(ROOT, path + ".u2"), "rb").read() != want:
                fail(f"{name}{' rounded' if flags else ''}: the reader built by {cc} does not unpack version {version} "
                     f"to {'version 2' if not flags else 'the reference'}")
    return v2, v3, v4


def check_damaged(names):
    """each model's version 3 and 4, damaged a thousand ways (bytes changed, the file cut short), unpacked by the
    reader built with the address and undefined-behaviour sanitizers into room no bigger than it asks: refused or
    unpacked, never read or written outside what it was given"""
    exe = f"{OUT}/unpack-san"
    for cc in ("gcc", "clang"):        # whichever has its sanitizers' libraries here
        if not subprocess.run([cc, "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-o", exe,
                               "tests/unpack.c"], cwd=ROOT, capture_output=True).returncode:
            break
    else:
        fail("tests/unpack.c: neither gcc nor clang builds with the address sanitizer here")
        return
    for name in names:
        for version in (3, 4):
            r = subprocess.run([exe, "--damage", "1000", f"{OUT}/{name}.v{version}.flm.gcc"], cwd=ROOT, capture_output=True)
            if r.returncode:
                fail(f"{name}: version {version} damaged: {(r.stderr or r.stdout).decode()[-400:]}")
            else:
                print(f"  {name}: version {version} damaged a thousand ways: {r.stdout.decode().strip()}")


def check_model(name, winexe, glb=None):
    glb = glb or f"tests/models/{name}.glb"
    flm = f"{OUT}/{name}.flm"
    run(f"{OUT}/glb-gcc", "-q", glb, flm, cwd=ROOT)
    first = open(os.path.join(ROOT, flm), "rb").read()
    run(f"{OUT}/glb-gcc", "-q", glb, flm + ".2", cwd=ROOT)
    run(f"{OUT}/glb-clang", "-q", glb, flm + ".clang", cwd=ROOT)
    for other, who in ((flm + ".2", "a second run"), (flm + ".clang", "clang")):
        if open(os.path.join(ROOT, other), "rb").read() != first:
            fail(f"{name}: the bytes from {who} differ from gcc's")
    if winexe:
        r = wine(winexe, "-q", glb, flm + ".win")
        if r.returncode or not os.path.exists(os.path.join(ROOT, flm + ".win")):
            fail(f"{name}: Windows' build failed under Wine: {r.stderr.decode()[-300:]}")
        elif open(os.path.join(ROOT, flm + ".win"), "rb").read() != first:
            fail(f"{name}: the bytes from Windows' clang differ from gcc's")

    texdir = f"{OUT}/{name}.tex"
    os.makedirs(os.path.join(ROOT, texdir), exist_ok=True)
    walks = {cc: run(f"{OUT}/walk-{cc}", flm, texdir, cwd=ROOT).stdout.decode() for cc in ("gcc", "clang")}
    clips = {cc: subprocess.run([f"{OUT}/clip-{cc}", flm], cwd=ROOT, capture_output=True) for cc in ("gcc", "clang")}
    for cc, r in clips.items():
        if r.returncode:
            fail(f"{name}: the clip player built by {cc}: {r.stdout.decode().strip() or r.returncode}")
    if clips["gcc"].stdout != clips["clang"].stdout:
        fail(f"{name}: the clip player plays differently built by clang")
    if walks["gcc"] != walks["clang"]:
        fail(f"{name}: the reader walks differently built by clang")
    exact, rest, pose = walk_lines(walks["gcc"])
    ref, near = reference.lines(os.path.join(ROOT, glb))

    # every line the same, a JPEG texture's but its pixels
    if len(exact) != len(ref):
        fail(f"{name}: {len(exact)} lines walked, {len(ref)} in the reference")
    for k, (a, b) in enumerate(zip(exact, ref)):
        if b is None:
            tex = int(a.split()[1])
            head, px = near["jpeg"][tex]
            if a.rsplit(" palette", 1)[0] != head:
                fail(f"{name}: {a!r} is not {head!r}")
            got = open(os.path.join(ROOT, texdir, f"{tex}.rgba"), "rb").read()
            diff = [abs(got[4 * i + c] - px[i][c]) for i in range(len(px)) for c in range(4)]
            mean, worst = sum(diff) / len(diff), max(diff)
            print(f"  {name}: JPEG texture {tex} against Pillow's decoding: mean {mean:.2f}, worst {worst} of 255")
            if mean > 1.5 or worst > 24:
                fail(f"{name}: JPEG texture {tex} is too far from Pillow's decoding")
        elif a != b:
            fail(f"{name}: line {k}: walked {a!r}, the reference {b!r}")
            break

    # the poses: at rest, then each animation at nine times, near the reference's floats
    trs = [near["trs"][k] for k in range(len(near["trs"]))]
    W = reference.world(trs, near["parent"])
    worst_m = 0
    for line in rest:
        f = line.split()
        k, got = int(f[1]), [int(v) for v in f[2:]]
        want = [W[k][i][c] for i in range(3) for c in range(4)]
        worst_m = max(worst_m, max(abs(a - b) for a, b in zip(got, want)))
    if worst_m > 8:
        fail(f"{name}: a node's matrix at rest is {worst_m} / 65536 from the reference's")
    worst_t = worst_r = 0
    for line in pose:
        f = line.split()
        ai, t, node = int(f[1]), int(f[2]), int(f[3])
        got_t, got_r, got_s = [int(v) for v in f[5:8]], [int(v) for v in f[9:13]], [int(v) for v in f[14:17]]
        want = [list(map(float, x)) for x in near["trs"][node]]
        for cn, pk, ip, keys in near["anims"][ai][1]:
            if cn == node:
                want[pk] = reference.sample(keys, pk, ip, t)
        worst_t = max([worst_t] + [abs(a - b) for a, b in zip(got_t + got_s, want[0] + want[2])])
        worst_r = max([worst_r] + [abs(a - b) for a, b in zip(got_r, want[1])])
    if worst_t > 4 or worst_r > 3:
        fail(f"{name}: a pose is {worst_t:.1f} / 65536 or {worst_r:.1f} / 16384 from the reference's")

    # each texture's pixels once in the model
    seen, want = set(), 0
    for line in exact:
        if line.startswith("texture "):
            f = line.split('"')[-1].split()
            w, h, pal, alpha, px = int(f[0]), int(f[2]), int(f[4]), int(f[6]), f[-1]
            if (w, h, pal, alpha, px) not in seen:
                seen.add((w, h, pal, alpha, px))
                want += 4 * pal + w * h if pal else w * h * (4 if alpha else 3)
    if section(v2_of(first), 18) != want:
        fail(f"{name}: {section(first, 18)} bytes of pixels, not {want}: a texture's are in it twice")

    v2, v3, _ = check_packed(name, glb)
    _, _, r4 = check_packed(name, glb, ("-n", "2", "-k", "10"))
    lz = lambda b: len(lzma.compress(b, format=lzma.FORMAT_RAW, filters=LZMA))
    print(f"  {name}: {len(exact) + len(rest) + len(pose)} lines as the reference's; "
          f"{os.path.getsize(os.path.join(ROOT, glb))} bytes of .glb; after LZMA {lz(v2)} as version 2, {lz(v3)} as 3, "
          f"{lz(first)} as 4, {lz(r4)} rounded")
    return exact, seen


def v2_of(flm):
    return reference.unpack(flm)


def section(flm, k):
    """the length of a model's section k (FORMAT.md)"""
    return int.from_bytes(flm[8 + 4 * k:12 + 4 * k], "little")


def check_shared(walked):
    """every model imported again into one shared texture file: each walks as before, and the file holds each texture once"""
    lib = f"{OUT}/shared.flm"
    if os.path.exists(os.path.join(ROOT, lib)):
        os.remove(os.path.join(ROOT, lib))
    models = alone = 0
    for name in MODELS:
        flm = f"{OUT}/{name}.shared.flm"
        run(f"{OUT}/glb-gcc", "-q", "-t", lib, f"tests/models/{name}.glb", flm, cwd=ROOT)
        exact = walk_lines(run(f"{OUT}/walk-gcc", "-s", lib, flm, cwd=ROOT).stdout.decode())[0]
        if exact != walked[name][0]:
            fail(f"{name}: walked with the shared file, it is not as it was alone")
        models += os.path.getsize(os.path.join(ROOT, flm))
        alone += os.path.getsize(os.path.join(ROOT, f"{OUT}/{name}.flm"))
    every = set().union(*(seen for _, seen in walked.values()))
    data = open(os.path.join(ROOT, lib), "rb").read()
    data = v2_of(data)
    if section(data, 5) // 24 != len(every):
        fail(f"the shared file holds {section(data, 5) // 24} textures, not the {len(every)} there are")
    print(f"  shared: {len(every)} textures once in {len(data)} bytes, beside {models} of models; {alone} alone")


def check_maker():
    """pack/models.c, the MODL maker, built by gcc and by clang and run as a game's packer runs it, in a game of three
    models: the section is render/model.h's blob, the atlas first, then each model by name, each the bytes glb -t
    makes, alike from both"""
    game = os.path.join(OUT, "maker")
    shutil.rmtree(game, ignore_errors=True)
    os.makedirs(os.path.join(game, "content", "models"))
    picks = {"wheel": "kit-wheel", "body": "kit-body", "aerial": "skinned"}
    for name, src in picks.items():
        shutil.copy(os.path.join(ROOT, "tests", "models", src + ".glb"), os.path.join(game, "content", "models", name + ".glb"))
    lib = os.path.join(game, "atlas.flm")
    want = {}
    for name in sorted(picks):         # as the maker imports them: by name, into one shared file
        run(f"{OUT}/glb-gcc", "-q", "-p", "12", "-t", lib, os.path.join(game, "content", "models", name + ".glb"),
            os.path.join(game, name + ".flm"))
        want[name] = open(os.path.join(game, name + ".flm"), "rb").read()
    want["atlas"] = open(lib, "rb").read()
    made = {}
    for cc in ("gcc", "clang"):
        exe = os.path.join(OUT, f"models-{cc}")
        run(cc, "-O2", "-Wall", "-Wextra", "-Werror", "-o", exe, os.path.join(ROOT, "pack", "models.c"))
        made[cc] = run(exe, cwd=game).stdout
    if made["gcc"] != made["clang"]:
        fail("pack/models.c: gcc's and clang's sections differ")
    out = made["gcc"]
    head, body = out.split(b"\n", 1)
    tag, size = head.split()
    n, at, files = int.from_bytes(body[:4], "little"), 4, []
    for _ in range(n):
        size_k = int.from_bytes(body[at:at + 4], "little")
        end = body.index(b"\0", at + 4)
        files.append((body[at + 4:end].decode(), size_k))
        at = end + 1
    names = [f for f, _ in files]
    if tag != b"MODL" or int(size) != len(body) or names != ["atlas", "aerial", "body", "wheel"]:
        fail(f"pack/models.c: a section {tag} of {size} bytes holding {names}")
        return
    for name, size_k in files:
        if body[at:at + size_k] != want[name]:
            fail(f"pack/models.c: {name} is not the bytes glb -t makes")
        at += size_k
    if at != len(body):
        fail("pack/models.c: bytes after the last model")
    print(f"  pack/models.c: MODL of {len(body)} bytes, {', '.join(names)}, as glb -t makes them")


def check_rebuild():
    """tools/glb/build, which builds the importer for pack/models.c and a game's maker: built once, not again while
    its sources are the same, and again when one changes, even to a time older than the importer's, as a pinned copy
    of floplib keeps its commit's times"""
    top, before = os.path.join(OUT, "rebuild"), len(fails)
    shutil.rmtree(top, ignore_errors=True)
    src = os.path.join(top, "glb")
    os.makedirs(src)
    for f in ("glb.c", "stb_image.h", "build"):
        shutil.copy(os.path.join(ROOT, "tools", "glb", f), src)
    exe = os.path.join(top, "tools", "glb")
    old = 1_000_000_000                # a time older than any build: the importer's after each, the source's before

    def built():
        run("sh", os.path.join(src, "build"), exe)
        fresh = os.stat(exe).st_mtime != old
        os.utime(exe, (old, old))
        return fresh

    if not built():
        fail("tools/glb/build: no importer built")
    if built():
        fail("tools/glb/build: the importer built again from the same sources")
    with open(os.path.join(src, "glb.c"), "a") as f:
        f.write("\n/* changed */\n")
    os.utime(os.path.join(src, "glb.c"), (old - 1, old - 1))
    if not built():
        fail("tools/glb/build: glb.c changed, to an older time, and the importer not built again")
    if built():
        fail("tools/glb/build: the importer built again from the same sources")
    shutil.rmtree(top)
    if len(fails) == before:
        print("  tools/glb/build: the importer built again when its source changes, by its bytes, not its time")


def main():
    winexe = build()
    print(f"models: {', '.join(MODELS)}" + ("" if winexe else " (no Windows' clang run)"))
    walked = {name: check_model(name, winexe) for name in MODELS}
    # the clip of held channels: each holding its rest value left out, the one off it kept
    exact = check_model("rested", winexe, os.path.relpath(rested(), ROOT))[0]
    held = [ln for ln in exact if ln.startswith('animation ') and '"held"' in ln]
    if not held or " channels 1 " not in held[0]:
        fail(f"rested: the clip of held channels is {held}, not one channel kept")
    # a kit of faceted actors as made: flat meshes, corners once, keys as frames
    check_model("faceted", winexe, os.path.relpath(faceted(), ROOT))
    v4 = open(os.path.join(OUT, "faceted.flm"), "rb").read()
    meshes = reference._sections(v4, 21, 92)[2]
    fps = [a[13] for a in (reference._sections(v4, 21, 92)[6][16 * i:16 * i + 16] for i in range(3))]
    if [meshes[56 * i + 54] >> 4 for i in range(len(meshes) // 56)] != [1, 0] or fps != [24, 30, 0]:
        fail(f"faceted: flat meshes {[meshes[56 * i + 54] >> 4 for i in range(len(meshes) // 56)]}, not the ball alone; "
             f"frames a second {fps}, not 24, 30 and none")
    # texture coordinates in the set the material names
    check_model("second", winexe, os.path.relpath(second(), ROOT))
    if open(os.path.join(OUT, "second.flm"), "rb").read() != open(os.path.join(OUT, "textured.flm"), "rb").read():
        fail("second: texture coordinates in a second set make another model than in the first")
    # indices in three planes: in both versions, and in version 2 alone
    for name, n, shared in (("wide", 129, False), ("wide-2", 120, True)):
        v2, v3, v4 = check_packed(name, os.path.relpath(wide(name, n, shared), ROOT))
        if (v2[6], v3[6], v4[6]) != (1, 0 if shared else 1, 0 if shared else 1):
            fail(f"{name}: indices in three planes {v2[6]} in version 2, {v3[6]} in version 3, {v4[6]} in version 4")
        print(f"  {name}: {len(v2)} bytes as version 2, {len(v3)} as 3, {len(v4)} as 4, "
              f"three planes in {'version 2' if shared else 'all three'}")
    # a world as a level is made: axes by tables, colours by palettes, wide and narrow
    check_model("court", winexe, os.path.relpath(court(), ROOT))
    v4 = open(os.path.join(OUT, "court.flm"), "rb").read()
    S = reference._sections(v4, 21, 92)
    how = [S[2][56 * i + 55] for i in range(len(S[2]) // 56)]
    nt = sum(bin(h & 7).count("1") for h in how)
    ne = sum(c + 1 for c in S[20][:nt])
    sizes = [x + 1 for x in reference._unplanes(S[20][nt + 2 * ne:nt + 2 * ne + 2 * sum(h >> 3 & 1 for h in how)], 2)]
    if how != [15, 15, 5] or len(sizes) != 2 or not sizes[0] > 256 >= sizes[1]:
        fail(f"court: meshes kept as {how}, palettes of {sizes}: not the walls' and floor's axes and colours by tables "
             f"and palettes, of more than 256 colours and of fewer, the hill's across alone")
    else:
        print(f"  court: tables on {nt} axes, palettes of {sizes[0]} and {sizes[1]} colours")
    check_damaged(("faceted", "court", "animated"))
    check_shared(walked)
    check_maker()
    check_rebuild()
    if fails:
        print(f"{len(fails)} failed")
        sys.exit(1)
    print("all held" + (", Windows' clang included" if winexe else ""))


if __name__ == "__main__":
    main()
