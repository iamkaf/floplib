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
as glb -t makes it. The clip player
(model/clip.c, by tests/clip.c) loops, holds, ends and fades as clip.h
says, the same from gcc and clang. model/flm.c and model/clip.c build freestanding for Linux and
Windows with nothing undefined. Last, what each model costs: its .glb,
the model, and the model after LZMA as Heddle packs a game's data.

Python here is only the test and its reference: the tool and the reader
are C, and need none.
"""
import json
import lzma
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
    if section(first, 18) != want:
        fail(f"{name}: {section(first, 18)} bytes of pixels, not {want}: a texture's are in it twice")

    packed = len(lzma.compress(first, format=lzma.FORMAT_RAW, filters=LZMA))
    print(f"  {name}: {len(exact) + len(rest) + len(pose)} lines as the reference's; "
          f"{os.path.getsize(os.path.join(ROOT, glb))} bytes of .glb, {len(first)} of model, {packed} after LZMA")
    return exact, seen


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


def main():
    winexe = build()
    print(f"models: {', '.join(MODELS)}" + ("" if winexe else " (no Windows' clang run)"))
    walked = {name: check_model(name, winexe) for name in MODELS}
    # the clip of held channels: each holding its rest value left out, the one off it kept
    exact = check_model("rested", winexe, os.path.relpath(rested(), ROOT))[0]
    held = [ln for ln in exact if ln.startswith('animation ') and '"held"' in ln]
    if not held or " channels 1 " not in held[0]:
        fail(f"rested: the clip of held channels is {held}, not one channel kept")
    check_shared(walked)
    check_maker()
    if fails:
        print(f"{len(fails)} failed")
        sys.exit(1)
    print("all held" + (", Windows' clang included" if winexe else ""))


if __name__ == "__main__":
    main()
