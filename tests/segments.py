"""tests/segments.py OUT: the stands tests/parts.c rings a pitch with, as
.glb files in OUT, each a slice of a ring of three tiers round glTF's
origin (y up), its tiers' materials "Seat A", "Seat B" and "Seat A":

- quarter.glb: a quarter of the ring, from -45 to 45 degrees round +z, in
  six columns. Its corners lie on 1/16 m, so the importer keeps them
  exactly, and its two edges are mirror images: four of it, turned by
  quarter turns, meet corner on corner, to the unit.
- slice.glb: a 24th, from -7.5 to 7.5 degrees, in one column. Turned by
  other angles, its edges and its neighbours' meet only nearly.
- overlap.glb: slice.glb with each tier 1 cm longer at both edges, along
  its own plane, so that it runs on behind its neighbour's.
- strip.glb: a flat square a metre across, facing up, its middle at the
  origin, in three bands across: a floor that tests/parts.c stretches
  into a strip hundreds of metres long. Its vertices' colours (COLOR_0)
  are greys, a light baked in: 1, 0.75 and 0.5, a band each.

Python's own; nothing but the test reads them."""

import json
import math
import os
import struct
import sys

TIERS = 3


def glb(path, corners, cols, greys=None):
    """corners[t][k]: tier edge t (0 .. TIERS), column edge k (0 .. cols), (x, y, z); greys[t], each
    tier's vertices' colour, or none."""
    pos, nrm, idx, col = [], [], [], []
    for t in range(TIERS):
        for c in range(cols):
            a, b = corners[t][c], corners[t][c + 1]
            d, e = corners[t + 1][c], corners[t + 1][c + 1]
            u = [b[i] - a[i] for i in range(3)]
            v = [d[i] - a[i] for i in range(3)]
            n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
            if n[0] * a[0] + n[2] * a[2] > 0:      # toward the pitch, the ring's middle
                n = [-x for x in n]
            ln = math.sqrt(sum(x * x for x in n))
            n = [x / ln for x in n]
            base = len(pos)
            pos += [a, b, d, e]
            nrm += [n] * 4
            col += [greys[t] if greys else 1.0] * 4
            idx.append((t % 2, [base, base + 1, base + 2, base + 1, base + 3, base + 2]))
    prims, ib = [], b""
    vb = b"".join(struct.pack("<3f", *p) for p in pos) + b"".join(struct.pack("<3f", *n) for n in nrm)
    views = [
        {"buffer": 0, "byteOffset": 0, "byteLength": 12 * len(pos)},
        {"buffer": 0, "byteOffset": 12 * len(pos), "byteLength": 12 * len(pos)},
    ]
    accessors = [
        {"bufferView": 0, "componentType": 5126, "count": len(pos), "type": "VEC3",
         "min": [min(p[i] for p in pos) for i in range(3)], "max": [max(p[i] for p in pos) for i in range(3)]},
        {"bufferView": 1, "componentType": 5126, "count": len(pos), "type": "VEC3"},
    ]
    attributes = {"POSITION": 0, "NORMAL": 1}
    if greys:
        views.append({"buffer": 0, "byteOffset": len(vb), "byteLength": 12 * len(pos)})
        accessors.append({"bufferView": 2, "componentType": 5126, "count": len(pos), "type": "VEC3"})
        attributes["COLOR_0"] = 2
        vb += b"".join(struct.pack("<3f", g, g, g) for g in col)
    for m in (0, 1):
        ids = [i for mat, q in idx if mat == m for i in q]
        views.append({"buffer": 0, "byteOffset": len(vb) + len(ib), "byteLength": 2 * len(ids)})
        accessors.append({"bufferView": len(views) - 1, "componentType": 5123, "count": len(ids), "type": "SCALAR"})
        ib += struct.pack("<%dH" % len(ids), *ids)
        prims.append({"attributes": attributes, "indices": len(accessors) - 1, "material": m})
    data = vb + ib
    data += b"\0" * (-len(data) % 4)
    doc = {
        "asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}],
        "nodes": [{"name": "stand", "mesh": 0}],
        "meshes": [{"name": "stand", "primitives": prims}],
        "materials": [{"name": "Seat A", "pbrMetallicRoughness": {"baseColorFactor": [0.8, 0.8, 0.85, 1]}},
                      {"name": "Seat B", "pbrMetallicRoughness": {"baseColorFactor": [0.3, 0.3, 0.35, 1]}}],
        "accessors": accessors, "bufferViews": views, "buffers": [{"byteLength": len(data)}],
    }
    js = json.dumps(doc).encode()
    js += b" " * (-len(js) % 4)
    out = struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(data))
    out += struct.pack("<II", len(js), 0x4E4F534A) + js + struct.pack("<II", len(data), 0x004E4942) + data
    with open(path, "wb") as f:
        f.write(out)


def tier(t):
    return 20 + 5 * t, 3 * t                   # its edge's radius and height, m


def quarter():
    cols, rows = 6, []
    for t in range(TIERS + 1):
        r, y = tier(t)
        a = round(r * math.sqrt(0.5) * 16) / 16  # on 1/16 m, the same both edges
        row = []
        for k in range(cols + 1):
            if k in (0, cols):
                row.append(((-a if k == 0 else a), y, a))
            else:
                ang = math.radians(-45 + 90 * k / cols)
                row.append((round(r * math.sin(ang) * 16) / 16, y, round(r * math.cos(ang) * 16) / 16))
        rows.append(row)
    return rows, cols


def slice_(more):
    rows = []
    for t in range(TIERS + 1):
        r, y = tier(t)
        h = math.radians(7.5)
        a, b = (-r * math.sin(h), y, r * math.cos(h)), (r * math.sin(h), y, r * math.cos(h))
        w = 2 * r * math.sin(h)
        f = more / w                           # each edge on along the chord, more m
        rows.append([(a[0] - (b[0] - a[0]) * f, y, a[2]), (b[0] + (b[0] - a[0]) * f, y, b[2])])
    return rows, 1


def strip():
    return [[(-0.5, 0, 0.5 - t / TIERS), (0.5, 0, 0.5 - t / TIERS)] for t in range(TIERS + 1)], 1, [1.0, 0.75, 0.5]


if __name__ == "__main__":
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    glb(os.path.join(out, "quarter.glb"), *quarter())
    glb(os.path.join(out, "slice.glb"), *slice_(0))
    glb(os.path.join(out, "overlap.glb"), *slice_(0.01))
    glb(os.path.join(out, "strip.glb"), *strip())
