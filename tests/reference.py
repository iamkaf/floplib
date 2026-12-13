"""reference.py: what tools/glb and the reader must give for a .glb, worked
out here from the .glb alone, in Python, as the test's reference.

It reads the glTF with Python's own json (whose numbers are correctly
rounded, as glb.c's are), does FORMAT.md's sums in the same IEEE doubles,
and writes the lines tests/walk.c prints, for every line but the poses,
which it gives as floats for the test to hold the reader's integers near.
PNG and JPEG are decoded by Pillow: a PNG's pixels must be the same; a
JPEG's are only near, as two decoders round their transforms differently.

  python3 tests/reference.py MODEL.glb      the lines, to compare by eye
"""
import json
import math
import struct
import sys
import io

POS_SH, UV_SH = 6, 4


def rnd(x):
    return math.floor(x + 0.5)


def clamp32(v):
    return max(-2**31, min(2**31 - 1, v))


def root5(x):
    y = 1.0
    for _ in range(60):
        y2 = y * y
        y = (4.0 * y + x / (y2 * y2)) / 5.0
    return y


def lin(c):
    if c <= 0.04045:
        return c / 12.92
    x = (c + 0.055) / 1.055
    return x * x * root5(x * x)


MID = [lin((i + 0.5) / 255.0) for i in range(255)]


def srgb(v):
    lo, hi = 0, 255
    while lo < hi:
        m = (lo + hi) // 2
        if v > MID[m]:
            lo = m + 1
        else:
            hi = m
    return lo


def unit8(v):
    return max(0, min(255, rnd(v * 255.0)))


class Glb:
    def __init__(self, path):
        b = open(path, "rb").read()
        assert b[:4] == b"glTF"
        jl = struct.unpack_from("<I", b, 12)[0]
        self.j = json.loads(b[20:20 + jl])
        self.bin = b[28 + jl:28 + jl + struct.unpack_from("<I", b, 20 + jl)[0]] if len(b) > 28 + jl else b""

    def get(self, key):
        return self.j.get(key, [])

    def view(self, i):
        v = self.j["bufferViews"][i]
        assert v.get("buffer", 0) == 0
        off = v.get("byteOffset", 0)
        return self.bin[off:off + v["byteLength"]], v.get("byteStride", 0)

    def accessor(self, i):
        """each element's components as glTF means them (floats, or integers scaled if normalized), and raw"""
        a = self.j["accessors"][i]
        ct, n = a["componentType"], {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[a["type"]]
        fmt = {5120: "b", 5121: "B", 5122: "h", 5123: "H", 5125: "I", 5126: "f"}[ct]
        size = struct.calcsize(fmt)
        data, stride = self.view(a["bufferView"])
        stride = stride or size * n
        off = a.get("byteOffset", 0)
        assert "sparse" not in a, "the test models have no sparse accessors"
        raw = [struct.unpack_from("<%d%s" % (n, fmt), data, off + k * stride) for k in range(a["count"])]
        norm = a.get("normalized", False)

        def f(v):
            if ct == 5126 or not norm:
                return float(v)
            return {5120: lambda: max(v / 127.0, -1.0), 5121: lambda: v / 255.0,
                    5122: lambda: max(v / 32767.0, -1.0), 5123: lambda: v / 65535.0}[ct]()
        return [tuple(f(c) for c in e) for e in raw], raw


def q_fix(lo, hi, base):
    if lo > hi:
        lo = hi = 0
    rng, sh = hi - lo, base
    while (rng + ((1 << sh) >> 1)) >> sh > 65535:
        sh += 1
    return lo, sh


def node_order(g):
    nodes = g.get("nodes")
    newof, parent, order = [-1] * len(nodes), [], []
    child = set(c for n in nodes for c in n.get("children", []))

    def visit(n, p):
        newof[n] = len(order)
        order.append(n)
        parent.append(p)
        for c in nodes[n].get("children", []):
            visit(c, newof[n])
    scenes = g.get("scenes")
    for n in (scenes[g.j.get("scene", 0)].get("nodes", []) if scenes else []):
        visit(n, -1)
    for n in range(len(nodes)):
        if newof[n] < 0 and n not in child:
            visit(n, -1)
    return order, newof, parent


def mat_quat(m):
    tr = m[0][0] + m[1][1] + m[2][2]
    if tr > 0:
        s = math.sqrt(tr + 1.0) * 2.0
        return [(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, 0.25 * s]
    if m[0][0] > m[1][1] and m[0][0] > m[2][2]:
        s = math.sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]) * 2.0
        return [0.25 * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s]
    if m[1][1] > m[2][2]:
        s = math.sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]) * 2.0
        return [(m[0][1] + m[1][0]) / s, 0.25 * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s]
    s = math.sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]) * 2.0
    return [(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25 * s, (m[1][0] - m[0][1]) / s]


def trs_of(n):
    if len(n.get("matrix", [])) == 16:
        mx = n["matrix"]
        t = [mx[12 + c] for c in range(3)]
        s = [math.sqrt(mx[4 * c] * mx[4 * c] + mx[4 * c + 1] * mx[4 * c + 1] + mx[4 * c + 2] * mx[4 * c + 2]) for c in range(3)]
        det = (mx[0] * (mx[5] * mx[10] - mx[9] * mx[6]) - mx[4] * (mx[1] * mx[10] - mx[9] * mx[2]) +
               mx[8] * (mx[1] * mx[6] - mx[5] * mx[2]))
        if det < 0:
            s[0] = -s[0]
        m = [[mx[4 * c + i] / s[c] if s[c] != 0 else float(i == c) for c in range(3)] for i in range(3)]
        r = mat_quat(m)
    else:
        t = [float(v) for v in n.get("translation", [0, 0, 0])]
        r = [float(v) for v in n.get("rotation", [0, 0, 0, 1])]
        s = [float(v) for v in n.get("scale", [1, 1, 1])]
    l = math.sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2] + r[3] * r[3])
    if l > 0:
        r = [c / l for c in r]
    return ([clamp32(rnd(v * 65536.0)) for v in t], [max(-16384, min(16384, rnd(v * 16384.0))) for v in r],
            [clamp32(rnd(v * 65536.0)) for v in s])


def textures(g):
    """the textures in the order the materials first use them: (glTF texture, image)"""
    out, seen = [], {}
    for m in g.get("materials"):
        bt = m.get("pbrMetallicRoughness", {}).get("baseColorTexture")
        if bt is not None and bt["index"] not in seen:
            seen[bt["index"]] = len(out)
            out.append(bt["index"])
    return out, seen


BOX_TRI = [4, 6, 2, 4, 2, 0, 1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4, 6, 7, 3, 6, 3, 2, 2, 3, 1, 2, 1, 0, 4, 5, 7, 4, 7, 6]


def shapes(g):
    return g.j.get("extensions", {}).get("OMI_physics_shape", {}).get("shapes", [])


def box_meshes(g):
    """each box shape's mesh number, after the glTF's meshes"""
    out, nm = {}, len(g.get("meshes"))
    for i, sh in enumerate(shapes(g)):
        if sh.get("type") == "box":
            out[i] = nm
            nm += 1
    return out


def collider(g, n, boxof):
    """a node's mesh, collider and motion, as glb.c's collider() makes them"""
    b = n.get("extensions", {}).get("OMI_physics_body")
    mesh = n.get("mesh", -1)
    if b is None:
        return mesh, 0, 0
    motion = {"static": 1, "kinematic": 2, "dynamic": 3}.get(b.get("motion", {}).get("type"), 0)
    c = b.get("collider")
    if c is None and "trigger" in b:
        c, motion = b["trigger"], motion | 4
    if c is None:
        return mesh, 0, motion
    if mesh >= 0:
        return mesh, 0, 0
    sh = shapes(g)[c["shape"]]
    ty = sh.get("type")
    if ty in ("convex", "trimesh"):
        return sh[ty]["mesh"], 1 if ty == "convex" else 2, motion
    if ty == "box":
        return boxof[c["shape"]], 3, motion
    return mesh, 0, 0


def decode(g, ti):
    from PIL import Image
    img = g.j["images"][g.j["textures"][ti]["source"]]
    data, _ = g.view(img["bufferView"])
    im = Image.open(io.BytesIO(data))
    fmt = im.format
    im = im.convert("RGBA")
    return im.width, im.height, list(im.getdata()), fmt, img.get("name", "")


def texture_lines(g, near):
    """each texture's line, those alike once, in the order the materials first use them; and each glTF texture's number"""
    texlist, _ = textures(g)
    samplers = g.get("samplers")
    lines_, keys, texof = [], [], {}
    for ti in texlist:
        w, h, px, fmt, name = decode(g, ti)
        cols = []
        for c in px:
            if c not in cols:
                cols.append(c)
                if len(cols) > 256:
                    break
        alpha = int(any(c[3] != 255 for c in px))
        smp = samplers[g.j["textures"][ti]["sampler"]] if "sampler" in g.j["textures"][ti] else {}
        wrap = lambda v: {33071: 1, 33648: 2}.get(v, 0)
        words = [c[3] << 24 | c[0] << 16 | c[1] << 8 | c[2] for c in px]
        line = 'texture %d "%s" %d x %d palette %d alpha %d wrap %d %d filter %d pixels %08x' % (
            len(lines_), name, w, h, len(cols) if len(cols) <= 256 else 0, alpha, wrap(smp.get("wrapS", 10497)),
            wrap(smp.get("wrapT", 10497)), {9728: 1, 9729: 2}.get(smp.get("magFilter"), 0), fnv(words))
        key = line.split(" ", 2)[2] if fmt != "JPEG" else (line.split(" ", 2)[2].rsplit(" palette", 1)[0], tuple(px))
        if key in keys:
            texof[ti] = keys.index(key)
            continue
        texof[ti] = len(lines_)
        keys.append(key)
        if fmt == "JPEG":              # near, not the same: the test holds the pixels near, the rest exact
            near["jpeg"][len(lines_)] = (line.rsplit(" palette", 1)[0], px)
            line = None
        lines_.append(line)
    return lines_, texof


def fnv(words):
    h = 2166136261
    for w in words:
        for b in struct.pack("<I", w):
            h = ((h ^ b) * 16777619) & 0xffffffff
    return h


def lines(path):
    """the walk's lines, but rest and pose; and, apart, what the test holds near: JPEG pixels, poses"""
    g = Glb(path)
    out, near = [], {"jpeg": {}, "trs": {}, "anims": []}
    order, newof, parent = node_order(g)
    nodes, meshes = g.get("nodes"), g.get("meshes")
    boxof = box_meshes(g)
    texlines, texof = texture_lines(g, near)
    nparts = sum(sum(1 for p in m["primitives"] if 4 <= p.get("mode", 4) <= 6 and "POSITION" in p["attributes"]) for m in meshes)
    nparts += len(boxof)
    out.append(None)                   # the header, once the channels kept are counted (below)

    names = []
    for k, o in enumerate(order):
        n = nodes[o]
        t, r, s = trs_of(n)
        near["trs"][k] = (t, r, s)
        names.append(n.get("name", ""))
        mesh, kind, motion = collider(g, n, boxof)
        out.append('node %d "%s" parent %d mesh %d skin %d collider %d motion %d t %d %d %d r %d %d %d %d s %d %d %d' % (
            k, n.get("name", ""), parent[k], mesh, n.get("skin", -1), kind, motion, *t, *r, *s))
    near["parent"] = parent

    for mi, m in enumerate(meshes):
        prims = [p for p in m["primitives"] if 4 <= p.get("mode", 4) <= 6 and "POSITION" in p["attributes"]]
        has = 0
        qp, qt = [[2**63, -2**63] for _ in range(3)], [[2**63, -2**63] for _ in range(2)]
        for p in prims:
            a = p["attributes"]
            has |= (1 if "NORMAL" in a else 0) | (2 if "TEXCOORD_0" in a else 0) | (4 if "COLOR_0" in a else 0) | \
                   (8 if "JOINTS_0" in a and "WEIGHTS_0" in a else 0)
            for e in g.accessor(a["POSITION"])[0]:
                for k in range(3):
                    v = rnd(e[k] * 65536.0)
                    qp[k] = [min(qp[k][0], v), max(qp[k][1], v)]
            if "TEXCOORD_0" in a:
                for e in g.accessor(a["TEXCOORD_0"])[0]:
                    for k in range(2):
                        v = rnd(e[k] * 65536.0)
                        qt[k] = [min(qt[k][0], v), max(qt[k][1], v)]
        qp = [q_fix(lo, hi, POS_SH) for lo, hi in qp]
        qt = [q_fix(lo, hi, UV_SH) for lo, hi in qt]
        psh, tsh = max(s for _, s in qp), max(s for _, s in qt)

        def qv(v, lo, sh):
            q = (v - lo + ((1 << sh) >> 1)) >> sh
            return lo + (q << sh)
        body, nverts = [], set()
        for p in prims:
            a = p["attributes"]
            P = g.accessor(a["POSITION"])[0]
            N = g.accessor(a["NORMAL"])[0] if "NORMAL" in a else None
            T = g.accessor(a["TEXCOORD_0"])[0] if "TEXCOORD_0" in a else None
            C = g.accessor(a["COLOR_0"])[0] if "COLOR_0" in a else None
            J = g.accessor(a["JOINTS_0"])[1] if has & 8 and "JOINTS_0" in a else None
            W = g.accessor(a["WEIGHTS_0"])[0] if has & 8 and "WEIGHTS_0" in a else None
            idx = [e[0] for e in g.accessor(p["indices"])[1]] if "indices" in p else list(range(len(P)))
            mode = p.get("mode", 4)
            ntri = len(idx) // 3 if mode == 4 else max(0, len(idx) - 2)

            def vert(i):
                s = " %d %d %d" % tuple(qv(rnd(P[i][k] * 65536.0), qp[k][0], psh) for k in range(3))
                if has & 1:
                    n = [0, 0, 0]
                    if N:
                        x, y, z = N[i]
                        l = math.sqrt(x * x + y * y + z * z)
                        if l > 0:
                            n = [max(-127, min(127, rnd(N[i][k] / l * 127.0))) for k in range(3)]
                    s += " n %d %d %d" % tuple(n)
                if has & 2:
                    s += " t %d %d" % tuple(qv(rnd(T[i][k] * 65536.0), qt[k][0], tsh) if T else 0 for k in range(2))
                if has & 4:
                    c = [srgb(C[i][k]) for k in range(3)] + [unit8(C[i][3]) if len(C[i]) == 4 else 255] if C else [255] * 4
                    s += " c %d %d %d %d" % tuple(c)
                if has & 8:
                    j, w = (list(J[i]), [unit8(v) for v in W[i]]) if J else ([0] * 4, [0] * 4)
                    if sum(w):
                        big = 0
                        for k in range(4):
                            if w[k] > w[big]:
                                big = k
                        w[big] += 255 - sum(w)
                    s += " j %d %d %d %d w %d %d %d %d" % (*j, *w)
                return s
            tris = []
            for t in range(ntri):
                if mode == 4:
                    c = (3 * t, 3 * t + 1, 3 * t + 2)
                elif mode == 5:
                    c = (t, t + 1 + t % 2, t + 2 - t % 2)
                else:
                    c = (t + 1, t + 2, 0)
                v = [vert(idx[k]) for k in c]
                if v[0] == v[1] or v[1] == v[2] or v[0] == v[2]:
                    continue
                nverts.update(v)
                tris.append("tri" + "".join(" |" + x for x in v))
            body.append("part mesh %d material %d triangles %d" % (mi, p.get("material", -1), len(tris)))
            body += tris
        out.append('mesh %d "%s" parts %d vertices %d has %d' % (mi, m.get("name", ""), len(prims), len(nverts), has))
        out += body

    for si, mi in sorted(boxof.items(), key=lambda e: e[1]):
        size = [float(v) for v in shapes(g)[si].get("box", {}).get("size", [1, 1, 1])]
        q = [q_fix(rnd(-v / 2.0 * 65536.0), rnd(v / 2.0 * 65536.0), POS_SH) for v in size]
        sh = max(e[1] for e in q)
        his = [rnd(v / 2.0 * 65536.0) for v in size]

        def corner(c):
            return " %d %d %d" % tuple(q[k][0] + ((((his[k] if c >> k & 1 else q[k][0]) - q[k][0] + ((1 << sh) >> 1)) >> sh) << sh)
                                       for k in range(3))
        out.append('mesh %d "box" parts 1 vertices 8 has 0' % mi)
        out.append("part mesh %d material -1 triangles 12" % mi)
        out += ["tri" + "".join(" |" + corner(c) for c in BOX_TRI[3 * t:3 * t + 3]) for t in range(12)]

    for i, m in enumerate(g.get("materials")):
        pbr = m.get("pbrMetallicRoughness", {})
        base = [float(v) for v in pbr.get("baseColorFactor", [1, 1, 1, 1])]
        ext = m.get("extensions", {})
        st = float(ext.get("KHR_materials_emissive_strength", {}).get("emissiveStrength", 1.0))
        em = [float(v) * st for v in m.get("emissiveFactor", [0, 0, 0])]
        am = {"MASK": 1, "BLEND": 2}.get(m.get("alphaMode"), 0)
        bt = pbr.get("baseColorTexture")
        out.append('material %d "%s" base %d %d %d %d emissive %d %d %d alpha %d cutoff %d metallic %d roughness %d flags %d texture %d' % (
            i, m.get("name", ""), *[srgb(v) for v in base[:3]], unit8(base[3]), *[srgb(min(v, 1.0)) for v in em], am,
            unit8(float(m.get("alphaCutoff", 0.5))), unit8(float(pbr.get("metallicFactor", 1.0))),
            unit8(float(pbr.get("roughnessFactor", 1.0))), int(m.get("doubleSided", False)) | (2 if "KHR_materials_unlit" in ext else 0),
            texof[bt["index"]] if bt else -1))

    out += texlines

    for ai, a in enumerate(g.get("animations")):
        chs, length = [], 0
        for c in a["channels"]:
            tg, sm = c["target"], a["samplers"][c["sampler"]]
            if tg.get("path") not in ("translation", "rotation", "scale") or "node" not in tg:
                continue
            pk = ("translation", "rotation", "scale").index(tg["path"])
            ip = {"STEP": 0, "CUBICSPLINE": 2}.get(sm.get("interpolation"), 1)
            times = [min(max(rnd(e[0] * 65536.0), 0), 2**32 - 1) for e in g.accessor(sm["input"])[0]]
            vals = [[clamp32(rnd(v * (16384.0 if pk == 1 else 65536.0))) for v in e] for e in g.accessor(sm["output"])[0]]
            length = max([length] + times)
            per = 3 if ip == 2 else 1
            keys = [(times[k], sum(vals[k * per:(k + 1) * per], [])) for k in range(len(times))]
            rest = list(near["trs"][newof[tg["node"]]][pk])
            if all(v == (rest if per == 1 or k % 3 == 1 else [0] * len(rest)) for k, v in enumerate(vals[:len(times) * per])):
                continue               # it holds its node's rest value: it moves nothing, and is left out
            chs.append((newof[tg["node"]], pk, ip, keys))
        out.append('animation %d "%s" channels %d length %d loop %d' % (ai, a.get("name", ""), len(chs), length,
                                                                     int(a.get("extras", {}).get("loop") is True)))
        for node, pk, ip, keys in chs:
            out.append("channel node %d path %d interp %d keys %d" % (node, pk, ip, len(keys)))
            out += ["key %d " % t + " ".join(str(v) for v in vs) for t, vs in keys]
        near["anims"].append((length, chs))
    out[0] = "model nodes %d meshes %d parts %d materials %d textures %d animations %d channels %d skins %d" % (
        len(nodes), len(meshes) + len(boxof), nparts, len(g.get("materials")), len(texlines), len(g.get("animations")),
        sum(len(chs) for _, chs in near["anims"]), len(g.get("skins")))

    for si, s in enumerate(g.get("skins")):
        out.append('skin %d "%s" skeleton %d joints %d' % (si, s.get("name", ""), newof[s["skeleton"]] if "skeleton" in s else -1,
                                                          len(s["joints"])))
        ib = g.accessor(s["inverseBindMatrices"])[0] if "inverseBindMatrices" in s else None
        for k, jn in enumerate(s["joints"]):
            m = [clamp32(rnd(ib[k][c * 4 + r] * 65536.0)) if ib else (65536 if r == c else 0) for r in range(3) for c in range(4)]
            out.append("joint %d " % newof[jn] + " ".join(str(v) for v in m))
    return out, near


# ---------------------------------------------------------------- the poses, in floats

def sample(keys, pk, ip, t):
    """a channel's value at t (Q16 s) from its quantized keys, in floats: what the reader approximates"""
    nc = 4 if pk == 1 else 3
    k = 0
    for i, (kt, _) in enumerate(keys):
        if kt <= t:
            k = i
    t0, v0 = keys[k]
    val = (lambda v: v[nc:2 * nc]) if ip == 2 else (lambda v: v[:nc])
    if t <= t0 or k + 1 >= len(keys) or ip == 0:
        out = [float(x) for x in val(v0)]
    else:
        t1, v1 = keys[k + 1]
        f = (t - t0) / (t1 - t0)
        if ip == 1:
            b = v1[:nc]
            if pk == 1 and sum(a * c for a, c in zip(v0[:nc], b)) < 0:
                b = [-x for x in b]
            out = [a + (c - a) * f for a, c in zip(v0[:nc], b)]
        else:
            d = (t1 - t0) / 65536.0
            h00, h10, h01, h11 = 2 * f**3 - 3 * f**2 + 1, f**3 - 2 * f**2 + f, -2 * f**3 + 3 * f**2, f**3 - f**2
            out = [h00 * v0[nc + e] + h10 * v0[2 * nc + e] * d + h01 * v1[nc + e] + h11 * v1[e] * d for e in range(nc)]
    if pk == 1:
        l = math.sqrt(sum(x * x for x in out))
        out = [x / l * 16384 for x in out] if l else [0, 0, 0, 16384]
    return out


def matrix(t, r, s):
    x, y, z, w = (v / 16384 for v in r)
    R = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
    return [[R[i][c] * s[c] / 65536 * 65536 for c in range(3)] + [t[i]] for i in range(3)]


def world(trs, parent):
    out = []
    for k, (t, r, s) in enumerate(trs):
        m = matrix(t, r, s)
        if parent[k] >= 0:
            p = out[parent[k]]
            m = [[sum(p[i][j] * m[j][c] for j in range(3)) / 65536 + (p[i][3] if c == 3 else 0) for c in range(4)] for i in range(3)]
        out.append(m)
    return out


if __name__ == "__main__":
    for line in lines(sys.argv[1])[0]:
        print(line if line is not None else "(a JPEG texture: held near)")
