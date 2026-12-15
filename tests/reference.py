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

    def uv_set(p):                     # the set the part's base-colour texture names, else the first
        tex = g.get("materials")[p["material"]].get("pbrMetallicRoughness", {}).get("baseColorTexture", {}) if "material" in p else {}
        name = "TEXCOORD_%d" % tex.get("texCoord", 0)
        return name if name in p["attributes"] else "TEXCOORD_0"

    for mi, m in enumerate(meshes):
        prims = [p for p in m["primitives"] if 4 <= p.get("mode", 4) <= 6 and "POSITION" in p["attributes"]]
        has = 0
        qp, qt = [[2**63, -2**63] for _ in range(3)], [[2**63, -2**63] for _ in range(2)]
        for p in prims:
            a = p["attributes"]
            has |= (1 if "NORMAL" in a else 0) | (2 if uv_set(p) in a else 0) | (4 if "COLOR_0" in a else 0) | \
                   (8 if "JOINTS_0" in a and "WEIGHTS_0" in a else 0)
            for e in g.accessor(a["POSITION"])[0]:
                for k in range(3):
                    v = rnd(e[k] * 65536.0)
                    qp[k] = [min(qp[k][0], v), max(qp[k][1], v)]
            if uv_set(p) in a:
                for e in g.accessor(a[uv_set(p)])[0]:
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
            T = g.accessor(a[uv_set(p)])[0] if uv_set(p) in a else None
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



# ---------------------------------------------------------------- version 3: version 2, smaller

def _u16(b, o):
    return b[o] | b[o + 1] << 8


def _u32(b, o):
    return _u16(b, o) | _u16(b, o + 2) << 16


def _le(v, n):
    return (v & ((1 << 8 * n) - 1)).to_bytes(n, "little")


def _planes(words, n):
    """n-byte numbers in planes: every number's byte 0, then every byte 1 ..."""
    return b"".join(bytes((w >> 8 * k) & 255 for w in words) for k in range(n))


def _unplanes(b, n):
    m = len(b) // n
    return [sum(b[k * m + i] << 8 * k for k in range(n)) for i in range(m)]


def _sections(f, n, head):
    lens = [_u32(f, 8 + 4 * i) for i in range(n)]
    out, at = [], head
    for ln in lens:
        out.append(f[at:at + ln])
        at += ln
    assert at == len(f), "a model's sections do not fill it"
    return out


def derive(a, b, c):
    """a face's normal from its corners' u16 positions (FORMAT.md): the cross product, made small enough to square in
    64 bits, its length by the integer square root, each axis rounded to Q7"""
    e = [b[k] - a[k] for k in range(3)]
    f = [c[k] - a[k] for k in range(3)]
    x = [e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0]]
    while max(abs(v) for v in x) >= 1 << 30:
        x = [v >> 1 for v in x]
    ln = math.isqrt(sum(v * v for v in x))
    if not ln:
        return (0, 0, 0)
    return tuple(max(-127, min(127, (254 * v + ln) // (2 * ln))) for v in x)


def cosine(deg):
    """cos of deg degrees by its series in doubles, + - * / alone, as glb.c sums it"""
    x = deg * (3.141592653589793 / 180.0)
    term = s = 1.0
    for n in range(1, 13):
        term = term * (-(x * x)) / float((2 * n - 1) * (2 * n))
        s = s + term
    return s


def near(a, b, cos):
    """two Q7 normals within the angle whose cosine is cos"""
    dot = sum(p * q for p, q in zip(a, b))
    aa, bb = sum(p * p for p in a), sum(q * q for q in b)
    return dot > 0 and float(dot) >= cos * math.sqrt(float(aa) * float(bb))


def zigzag(d):
    d = (d + 2**31) % 2**32 - 2**31
    return ((d << 1) ^ (d >> 31)) & 0xffffffff


def frames(t, fps):
    """a frame's time, Q16 seconds: f / fps rounded"""
    return (t * 131072 + fps) // (2 * fps)


def pack3(v2, deg=None, kbits=None):
    """a version 2 model, as glb -2 writes it, in version 3 (FORMAT.md): what glb writes, byte for byte. deg: a flat
    face's normal is worked out, not given, within deg degrees (glb -n); kbits: translations kept to 1 / 2^kbits m
    (glb -k). Neither: version 2 comes back the same, byte for byte."""
    assert v2[:4] == b"FLMD" and _u16(v2, 4) == 2
    wide2 = _u16(v2, 6) & 1
    S = _sections(v2, 19, 84)
    NV, NN, NT, NC, NS = len(S[10]) // 6, len(S[11]) // 3, len(S[12]) // 4, len(S[13]) // 4, len(S[14]) // 8
    NI = len(S[15]) // (3 if wide2 else 2)
    pos = [tuple(S[10][k * NV + v] for k in range(6)) for v in range(NV)]
    nrm = [tuple(S[11][k * NN + v] for k in range(3)) for v in range(NN)]
    uv = [tuple(S[12][k * NT + v] for k in range(4)) for v in range(NT)]
    col = [tuple(S[13][k * NC + v] for k in range(4)) for v in range(NC)]
    skv = [tuple(S[14][k * NS + v] for k in range(8)) for v in range(NS)]
    codes = [S[15][i] | S[15][NI + i] << 8 | (S[15][2 * NI + i] << 16 if wide2 else 0) for i in range(NI)]
    cos = cosine(deg) if deg is not None else None
    sgn = lambda n: tuple(v - 256 if v > 127 else v for v in n)
    STREAMS = ((2, "uv", uv, 1), (4, "col", col, 2), (8, "skv", skv, 3))

    out = {k: [] for k in ("pos", "nrm", "uv", "col", "skv", "idx")}
    meshes, parts, gaps, given = bytearray(), bytearray(S[3]), [], []
    face = after = 0                   # every flat face counted, and the one after the last given
    wide3 = False
    for mi in range(len(S[2]) // 56):
        r = S[2][56 * mi:56 * mi + 56]
        p0, np_, vf, vc = _u16(r, 4), _u16(r, 6), _u32(r, 8), _u32(r, 12)
        first = [_u32(r, 16 + 4 * k) for k in range(4)]
        has = r[54]
        tris = []                      # each part's triangles, as vertex numbers
        for p in range(p0, p0 + np_):
            pr = S[3][16 * p:16 * p + 16]
            hw, tl = _u32(pr, 12), []
            for i in range(_u32(pr, 4), _u32(pr, 4) + _u32(pr, 8)):
                tl.append(hw - codes[i])
                hw += codes[i] == 0
            tris.append([tl[k:k + 3] for k in range(0, len(tl), 3)])
        flat = has & 1 and any(tris) and all(nrm[first[0] + t[0]] == nrm[first[0] + t[1]] == nrm[first[0] + t[2]]
                                              for tl in tris for t in tl)
        rec = bytearray(r)
        rec[8:12] = _le(len(out["pos"]), 4)
        for bit, key, _, k in STREAMS:
            if has & bit:
                rec[16 + 4 * k:20 + 4 * k] = _le(len(out[key]), 4)
        if flat:
            def corner(v):
                return (pos[vf + v],) + tuple(src[first[k] + v] for bit, _, src, k in STREAMS if has & bit)
            cid, made = {}, set()
            for pk, tl in enumerate(tris):
                parts[16 * (p0 + pk) + 12:16 * (p0 + pk) + 16] = _le(len(cid), 4)
                for t in tl:
                    for v in t:        # each corner once, numbered as first used, coded as indices are
                        c = corner(v)
                        if c in cid:
                            out["idx"].append(len(cid) - cid[c])
                            continue
                        cid[c] = len(cid)
                        out["idx"].append(0)
                        out["pos"].append(c[0])
                        k = 1
                        for bit, key, _, _ in STREAMS:
                            if has & bit:
                                out[key].append(c[k])
                                k += 1
                    stored = sgn(nrm[first[0] + t[0]])
                    q = [[S[10][k * NV + vf + v] | S[10][(k + 1) * NV + vf + v] << 8 for k in (0, 2, 4)] for v in t]
                    d = derive(*q)
                    if (d != stored if cos is None else not near(d, stored, cos)) or face - after == 65535:
                        gaps.append(face - after)
                        given.append(tuple((stored[k] - d[k]) & 255 for k in range(3)))   # its step from the one worked out
                        after, used = face + 1, stored
                    else:
                        used = d
                    face += 1
                    made.update((cid[corner(v)], used) for v in t)
            rec[12:16] = _le(len(cid), 4)
            rec[16:20] = _le(len(made), 4)
            rec[54] = has | 16
            wide3 |= len(cid) > 65536
        else:
            out["pos"] += pos[vf:vf + vc]
            if has & 1:
                rec[16:20] = _le(len(out["nrm"]), 4)
                out["nrm"] += nrm[first[0]:first[0] + vc]
            for bit, key, src, k in STREAMS:
                if has & bit:
                    out[key] += src[first[k]:first[k] + vc]
            for p in range(p0, p0 + np_):
                pr = S[3][16 * p:16 * p + 16]
                out["idx"] += codes[_u32(pr, 4):_u32(pr, 4) + _u32(pr, 8)]
            wide3 |= vc > 65536
        meshes += rec

    # the keys: times as frames where they are whole ones, values as steps, translations rounded if asked
    anims, chans, times, values = bytearray(), bytearray(), [], []
    for ai in range(len(S[6]) // 16):
        a = S[6][16 * ai:16 * ai + 16]
        c0, nch = _u16(a, 4), _u16(a, 6)
        chs = []
        for c in range(c0, c0 + nch):
            r = S[7][16 * c:16 * c + 16]
            nk, per = _u32(r, 8), (4 if r[2] == 1 else 3) * (3 if r[3] == 2 else 1)
            t = [_u32(S[16], 4 * (_u32(r, 4) + k)) for k in range(nk)]
            v = [_u32(S[17], _u32(r, 12) + 4 * e) for e in range(nk * per)]
            chs.append((r, t, v, per))
        allt = [x for _, t, _, _ in chs for x in t]
        fps = next((f for f in range(1, 256) if all(frames((x * f + 32768) // 65536, f) == x for x in allt)), 0) if allt else 0
        anims += a[:12] + _le(_u32(a, 12) | fps << 8, 4)
        for r, t, v, per in chs:
            sh = max(0, 16 - kbits) if kbits is not None and r[2] == 0 else 0
            assert len(t) < 1 << 24
            chans += r[:4] + _le(len(t), 3) + bytes([sh])
            prev = 0
            for x in t:
                f = (x * fps + 32768) // 65536 if fps else x
                times.append(f - prev)
                prev = f
            last = [0] * per
            for k in range(len(t)):
                for e in range(per):
                    x = v[k * per + e]
                    x = x - 2**32 if x >= 2**31 else x
                    if sh:
                        x = max(-(2**31) >> sh, min((2**31 - 1) >> sh, (x + (1 << sh >> 1)) >> sh))
                    values.append(zigzag(x - last[e]))
                    last[e] = x

    sec = [S[0], S[1], bytes(meshes), bytes(parts), S[4], S[5], bytes(anims), bytes(chans), S[8], S[9],
           b"".join(bytes(p[k] for p in out["pos"]) for k in range(6)),
           b"".join(bytes(n[k] for n in out["nrm"]) for k in range(3)),
           b"".join(bytes(x[k] for x in out["uv"]) for k in range(4)),
           b"".join(bytes(x[k] for x in out["col"]) for k in range(4)),
           b"".join(bytes(x[k] for x in out["skv"]) for k in range(8)),
           _planes(out["idx"], 3 if wide3 else 2), _planes(times, 4), _planes(values, 4), S[18],
           _planes(gaps, 2) + b"".join(bytes(n[k] for n in given) for k in range(3))]
    return b"FLMD" + _le(3, 2) + _le(int(wide3), 2) + b"".join(_le(len(s), 4) for s in sec) + b"".join(sec)



def unpack3(v3):
    """a version 3 model in version 2, as model/flm.c's flm_unpack makes it"""
    assert v3[:4] == b"FLMD" and _u16(v3, 4) == 3
    wide3 = _u16(v3, 6) & 1
    S = _sections(v3, 20, 88)
    NV, NN, NT, NC, NS = len(S[10]) // 6, len(S[11]) // 3, len(S[12]) // 4, len(S[13]) // 4, len(S[14]) // 8
    NI = len(S[15]) // (3 if wide3 else 2)
    codes = _unplanes(S[15], 3 if wide3 else 2)
    ng = len(S[19]) // 5
    gaps = _unplanes(S[19][:2 * ng], 2)
    given = [tuple(S[19][2 * ng + k * ng + i] for k in range(3)) for i in range(ng)]
    get = lambda sec, n, total, v: tuple(sec[k * total + v] for k in range(n))
    STREAMS = ((2, "uv", S[12], NT, 4, 1), (4, "col", S[13], NC, 4, 2), (8, "skv", S[14], NS, 8, 3))

    out = {k: [] for k in ("pos", "nrm", "uv", "col", "skv", "idx")}
    meshes, parts = bytearray(), bytearray(S[3])
    face, g, nextface = 0, 0, gaps[0] if ng else -1
    wide2 = False
    for mi in range(len(S[2]) // 56):
        r = S[2][56 * mi:56 * mi + 56]
        p0, np_, vf, vc, has = _u16(r, 4), _u16(r, 6), _u32(r, 8), _u32(r, 12), r[54]
        first = [_u32(r, 16 + 4 * k) for k in range(4)]
        rec = bytearray(r)
        rec[8:12] = _le(len(out["pos"]), 4)
        rec[54] = has & 15
        for bit, key, _, _, _, k in STREAMS:
            if has & bit:
                rec[16 + 4 * k:20 + 4 * k] = _le(len(out[key]), 4)
        if has & 1:
            rec[16:20] = _le(len(out["nrm"]), 4)
        if has & 16:
            made = {}
            for p in range(p0, p0 + np_):
                pr = S[3][16 * p:16 * p + 16]
                parts[16 * p + 12:16 * p + 16] = _le(len(made), 4)
                chw, at = _u32(pr, 12), _u32(pr, 4)
                for i in range(at, at + _u32(pr, 8), 3):
                    t = []
                    for k in range(3):
                        t.append(chw - codes[i + k])
                        chw += codes[i + k] == 0
                    n = derive(*[[S[10][k * NV + vf + c] | S[10][(k + 1) * NV + vf + c] << 8 for k in (0, 2, 4)] for c in t])
                    if face == nextface:   # a face given its normal: the step from the one worked out
                        n = tuple(((n[k] + given[g][k] + 128) & 255) - 128 for k in range(3))
                        g += 1
                        nextface = face + 1 + gaps[g] if g < ng else -1
                    face += 1
                    for c in t:
                        if (c, n) in made:
                            out["idx"].append(len(made) - made[(c, n)])
                            continue
                        made[(c, n)] = len(made)
                        out["idx"].append(0)
                        out["pos"].append(get(S[10], 6, NV, vf + c))
                        out["nrm"].append(tuple(x & 255 for x in n))
                        for bit, key, sec, total, nb, k in STREAMS:
                            if has & bit:
                                out[key].append(get(sec, nb, total, first[k] + c))
            assert len(made) == first[0]
            rec[12:16] = _le(len(made), 4)
            vc = len(made)
        else:
            out["pos"] += [get(S[10], 6, NV, vf + v) for v in range(vc)]
            if has & 1:
                out["nrm"] += [get(S[11], 3, NN, first[0] + v) for v in range(vc)]
            for bit, key, sec, total, nb, k in STREAMS:
                if has & bit:
                    out[key] += [get(sec, nb, total, first[k] + v) for v in range(vc)]
            for p in range(p0, p0 + np_):
                pr = S[3][16 * p:16 * p + 16]
                out["idx"] += codes[_u32(pr, 4):_u32(pr, 4) + _u32(pr, 8)]
        wide2 |= vc > 65536
        meshes += rec

    anims, chans, times, values = bytearray(), bytearray(), [], []
    T, V = _unplanes(S[16], 4), _unplanes(S[17], 4)
    for ai in range(len(S[6]) // 16):
        a = S[6][16 * ai:16 * ai + 16]
        fps = a[13]
        anims += a[:12] + _le(a[12] & 1, 4)
        for c in range(_u16(a, 4), _u16(a, 4) + _u16(a, 6)):
            r = S[7][8 * c:8 * c + 8]
            nk, sh, per = r[4] | r[5] << 8 | r[6] << 16, r[7], (4 if r[2] == 1 else 3) * (3 if r[3] == 2 else 1)
            chans += r[:4] + _le(len(times), 4) + _le(nk, 4) + _le(4 * len(values), 4)
            f = 0
            for k in range(nk):
                f = (f + T[len(times)]) & 0xffffffff
                times.append(frames(f, fps) & 0xffffffff if fps else f)
            last = [0] * per
            for k in range(nk):
                for e in range(per):
                    z = V[len(values)]
                    last[e] = (last[e] + ((z >> 1) ^ -(z & 1))) & 0xffffffff
                    values.append((last[e] << sh) & 0xffffffff)
    sec = [S[0], S[1], bytes(meshes), bytes(parts), S[4], S[5], bytes(anims), bytes(chans), S[8], S[9],
           b"".join(bytes(p[k] for p in out["pos"]) for k in range(6)),
           b"".join(bytes(n[k] for n in out["nrm"]) for k in range(3)),
           b"".join(bytes(x[k] for x in out["uv"]) for k in range(4)),
           b"".join(bytes(x[k] for x in out["col"]) for k in range(4)),
           b"".join(bytes(x[k] for x in out["skv"]) for k in range(8)),
           _planes(out["idx"], 3 if wide2 else 2), b"".join(_le(t, 4) for t in times),
           b"".join(_le(v, 4) for v in values), S[18]]
    return b"FLMD" + _le(2, 2) + _le(int(wide2), 2) + b"".join(_le(len(x), 4) for x in sec) + b"".join(sec)


# ---------------------------------------------------------------- version 4: version 3, smaller again

def _zz8(d):
    """a step mod 256 as a signed byte, zigzagged"""
    d = ((d + 128) & 255) - 128
    return 2 * d if d >= 0 else -2 * d - 1


def pack4(v3):
    """a version 3 model in version 4 (FORMAT.md), as glb writes it: each axis of a mesh's positions with at most 256
    values by a table of them, each mesh's colours with at most half as many colours as vertices by a palette, and
    the records' running counts left for the reader to work out"""
    assert v3[:4] == b"FLMD" and _u16(v3, 4) == 3
    wide = _u16(v3, 6) & 1
    S = _sections(v3, 20, 88)
    NV, NC = len(S[10]) // 6, len(S[13]) // 4
    meshes, parts = bytearray(), bytearray(S[3])
    low, high = [[], [], []], [[], [], []]         # the positions' planes: each axis's index steps or low bytes, and high bytes
    counts, steps, sizes, palettes = [], [], [], []
    first, green, blue, wider, alpha = [], [], [], [], []
    vat = cat = 0
    for mi in range(len(S[2]) // 56):
        r = bytearray(S[2][56 * mi:56 * mi + 56])
        p0, np_, vc, has = _u16(r, 4), _u16(r, 6), _u32(r, 12), r[54]
        for p in range(p0, p0 + np_):
            parts[16 * p + 4:16 * p + 8] = bytes(4)
            parts[16 * p + 12:16 * p + 16] = bytes(4)
        how = 0
        for k in range(3):
            q = [S[10][2 * k * NV + vat + i] | S[10][(2 * k + 1) * NV + vat + i] << 8 for i in range(vc)]
            table = sorted(set(q))
            if not vc or len(table) > 256:
                low[k] += [x & 255 for x in q]
                high[k] += [x >> 8 for x in q]
                continue
            how |= 1 << k
            counts.append(len(table) - 1)
            steps += [x - y for x, y in zip(table, [0] + table)]
            place, last = {x: i for i, x in enumerate(table)}, 0
            for x in q:
                low[k].append(_zz8(place[x] - last))
                last = place[x]
        vat += vc
        if has & 4:
            col = [tuple(S[13][c * NC + cat + i] for c in range(4)) for i in range(vc)]
            palette = sorted(set(c[:3] for c in col))
            if vc and 2 * len(palette) <= vc and len(palette) <= 65536:
                how |= 8
                sizes.append(len(palette) - 1)
                palettes += palette
                place = {x: i for i, x in enumerate(palette)}
                first += [place[c[:3]] & 255 for c in col]
                if len(palette) > 256:
                    wider += [place[c[:3]] >> 8 for c in col]
            else:
                first += [c[0] for c in col]
                green += [c[1] for c in col]
                blue += [c[2] for c in col]
            alpha += [c[3] for c in col]
            cat += vc
        r[4:6], r[8:12], r[20:32] = bytes(2), bytes(4), bytes(12)
        if not has & 16:
            r[16:20] = bytes(4)
        r[55] = how
        meshes += r
    sec = list(S) + [bytes(counts) + _planes(steps, 2) + _planes(sizes, 2) +
                     b"".join(bytes(c[k] for c in palettes) for k in range(3))]
    sec[2], sec[3] = bytes(meshes), bytes(parts)
    sec[10] = b"".join(bytes(low[k]) + bytes(high[k]) for k in range(3))
    sec[13] = bytes(first + green + blue + wider + alpha)
    return b"FLMD" + _le(4, 2) + _le(wide, 2) + b"".join(_le(len(s), 4) for s in sec) + b"".join(sec)


def unpack4(v4):
    """a version 4 model in version 3; unpack3 then makes version 2 of it, as model/flm.c's flm_unpack does at once"""
    assert v4[:4] == b"FLMD" and _u16(v4, 4) == 4
    wide = _u16(v4, 6) & 1
    S = _sections(v4, 21, 92)
    M = [S[2][56 * i:56 * i + 56] for i in range(len(S[2]) // 56)]
    codes = _unplanes(S[15], 3 if wide else 2)
    NV = sum(_u32(r, 12) for r in M)
    NC = sum(_u32(r, 12) for r in M if r[54] & 4)
    nt = sum(r[55] >> k & 1 for r in M for k in range(3))
    npal = sum(1 for r in M if r[54] & 4 and r[55] & 8)
    tb = S[20]
    counts = [c + 1 for c in tb[:nt]]
    ne = sum(counts)
    steps = _unplanes(tb[nt:nt + 2 * ne], 2)
    at = nt + 2 * ne
    sizes = [c + 1 for c in _unplanes(tb[at:at + 2 * npal], 2)]
    at += 2 * npal
    nq = sum(sizes)
    palettes = [tuple(tb[at + k * nq + i] for k in range(3)) for i in range(nq)]
    assert at + 3 * nq == len(tb), "a version 4 model's tables do not fill their section"

    q, at, ti, ei = [[], [], []], 0, 0, 0
    for k in range(3):                 # the positions, axis by axis
        nh = sum(_u32(r, 12) for r in M if not r[55] >> k & 1)
        low, high, la, ha = S[10][at:at + NV], S[10][at + NV:at + NV + nh], 0, 0
        at += NV + nh
        for mi, r in enumerate(M):
            vc = _u32(r, 12)
            if r[55] >> k & 1:
                ti = sum(r2[55] >> kk & 1 for r2 in M[:mi] for kk in range(3)) + sum(r[55] >> kk & 1 for kk in range(k))
                e0 = sum(counts[:ti])
                table, v = [], 0
                for e in range(counts[ti]):
                    v = (v + steps[e0 + e]) & 0xffff
                    table.append(v)
                j = 0
                for i in range(vc):
                    z = low[la + i]
                    j = (j + ((z >> 1) ^ -(z & 1))) & 255
                    q[k].append(table[j])
            else:
                q[k] += [low[la + i] | high[ha + i] << 8 for i in range(vc)]
                ha += vc
            la += vc
    assert at == len(S[10]), "a version 4 model's positions do not fill their section"

    c = S[13]                          # the colours, by palette or as they are
    nraw = sum(_u32(r, 12) for r in M if r[54] & 4 and not r[55] & 8)
    big, pi = [], 0
    for r in M:
        if r[54] & 4 and r[55] & 8:
            big.append(sizes[pi] > 256)
            pi += 1
    nwide = sum(_u32(r, 12) for r, b in zip([r for r in M if r[54] & 4 and r[55] & 8], big) if b)
    first, green, blue = c[:NC], c[NC:NC + nraw], c[NC + nraw:NC + 2 * nraw]
    wider, alpha = c[NC + 2 * nraw:NC + 2 * nraw + nwide], c[NC + 2 * nraw + nwide:]
    assert len(alpha) == NC, "a version 4 model's colours do not fill their section"
    rgb, a0, a1, aw, pi, qe = [], 0, 0, 0, 0, 0
    for r in M:
        if not r[54] & 4:
            continue
        vc = _u32(r, 12)
        if r[55] & 8:
            n = sizes[pi]
            for i in range(vc):
                rgb.append(palettes[qe + (first[a0 + i] | (wider[aw + i] << 8 if n > 256 else 0))])
            aw += vc if n > 256 else 0
            qe, pi = qe + n, pi + 1
        else:
            rgb += [(first[a0 + i], green[a1 + i], blue[a1 + i]) for i in range(vc)]
            a1 += vc
        a0 += vc

    meshes, parts = bytearray(), bytearray(S[3])   # the records' running counts
    pat = iat = 0
    run = [0] * 5
    for r in M:
        r = bytearray(r)
        has, vc, np_ = r[54], _u32(r, 12), _u16(r, 6)
        r[4:6], r[8:12] = _le(pat, 2), _le(run[0], 4)
        run[0] += vc
        for k in range(1, 5):
            if k == 1 and has & 16:
                continue               # a flat mesh's: its vertices in version 2
            r[12 + 4 * k:16 + 4 * k] = _le(run[k], 4) if has >> (k - 1) & 1 else b"\xff" * 4
            run[k] += vc if has >> (k - 1) & 1 else 0
        seen = 0
        for p in range(pat, pat + np_):
            n = _u32(parts, 16 * p + 8)
            parts[16 * p + 4:16 * p + 8], parts[16 * p + 12:16 * p + 16] = _le(iat, 4), _le(seen, 4)
            seen += codes[iat:iat + n].count(0)
            iat += n
        pat += np_
        r[55] = 0
        meshes += r
    sec = list(S[:20])
    sec[2], sec[3] = bytes(meshes), bytes(parts)
    sec[10] = b"".join(bytes((x >> 8 * h) & 255 for x in q[k]) for k in range(3) for h in range(2))
    sec[13] = b"".join(bytes(x[k] for x in rgb) for k in range(3)) + alpha
    return b"FLMD" + _le(3, 2) + _le(wide, 2) + b"".join(_le(len(s), 4) for s in sec) + b"".join(sec)


def unpack(flm):
    """any model in version 2, as model/flm.c unpacks it"""
    if flm[4] == 4:
        flm = unpack4(flm)
    return unpack3(flm) if flm[4] == 3 else flm


if __name__ == "__main__":
    for line in lines(sys.argv[1])[0]:
        print(line if line is not None else "(a JPEG texture: held near)")
