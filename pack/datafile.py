"""pack/datafile.py: a game's one data file, made from the sections the game
lists, and read back. pack/pack runs it for a game with nothing of its own
to add; a game's own packer calls main() with what it adds (game, below).
It is the reference floplib's packer in C (pack.c, which needs no Python)
is held to, byte for byte (tests/pack.py): this takes a game's sections as
Python modules, pack.c as programs. Or this makes the sections and pack.c
packs them (main(c=True), packer()): the file is then pack.c's, whose
streams the LZMA SDK's encoder makes, as Heddle's C packer makes them,
where this module's are liblzma's; --python packs them here even so.

The file, all little-endian:
    0       checksum  FNV-1a over bytes 4 to the end, from SEED
    4       n         the number of sections, at most 32
    8       n times:  tag (4 letters), unpacked size, packed size (u32 each)
    8+12n   the sections' streams, back to back in the same order, each
            raw LZMA1, lc=3 lp=0 pb=2, except a section a module stores
            whole (CORE, pack/core.py)

Every stream is one the game's own loader reads: base/data.c and card.c
give it to Heddle's decoder (../heddle/unpack.c), which takes lc/lp/pb
3/0/2 and a match no further back than its window, 8 MiB (heddle.WINDOW,
read from heddle.h, where the decoder reads it). So a stream's window is
cut to that, whatever its preset's, and the packers refuse what the loader
could not read (loadable()): another lc/lp/pb, a dict_size past the
window, a section other than CORE stored whole, or CORE not.

One stream per section: one stream per kind of data packs better than one
of them all, and a section can be dropped or added alone. SEED is the
format's version: a file of another version fails the checksum.
base/data.c checks it before any stream reaches the decoder, and finds a
section by its tag for a core; base/image.c and base/card.c read CORE and
CARD for a shell.

The game's sections are a file of its own, its manifest's GAME_SECTIONS:
one line a module, whose name is the line's first word, the rest a note,
'#' a comment. A module is found beside that file, else here in pack/
(core.py, the core's image). In the file's order, each module's pack(a)
returns its sections, [(tag, bytes)], none when the file being built does
not ask for them. What else a module may have:

    OPTIONS     [(flag, default, *how)]: its command-line options. The
                default is what the shipped file takes, which a callable
                gives when called; how holds "always" for an option that
                takes its default even with -o, "many" for one that takes
                several values
    begin(a)    run once in this process before any pack(a), in order
    parts(a)    {tag: [(bytes, label)]}: what a section is made of, for
                FILE.parts
    TUNE        {tag: LZMA1 options}: how its sections pack, against
                stream()'s, or None for a section stored whole
    index(a, sections)  {key: value} to add to FILE.index
    C           [source, ...]: the same maker in C, of these files beside
                the module, which pack.c packs by (main(c=True)) and
                --python does not ask for: the sections are then its
                program's, built once (maker()) and run from the game's
                root with --manifest and each of OPTIONS, an option not
                given as an empty value. floplib's tunes and words have
                theirs (tunes.c, words.c), which the module is the
                reference of, byte for byte (tests/makers.py).

With no arguments the packer packs what ships: every option at its
default, into BUILD/GAME_DATA. With -o FILE it packs only what the options
name, and what is "always": how a game's tests make files of their own.
--sans-core and --add-core make what ships in two halves, all but the
core's image and then that added, every other section the same bytes.
--empty-core makes what ships but its core never built: its section is
there, by which a game tells a whole file, with nothing in it.

--made FILE writes the sections too, as pack.c's makers write theirs (a
line, TAG SIZE and stored or how its stream differs, and under=N for a
section with parts, then its bytes and those N bytes of its parts), for
pack.c's --from: how a game whose makers are Python holds the C to this.

Beside the file go FILE.parts, a line a section, its packed bytes and its
tag, for a size report, and FILE.index, the sha256 of the file and a hash
of each section's bytes, by which a build store can keep what used only
some of them.

Standard library only, and ../heddle's heddle.py for the decoder's window."""
import argparse
import hashlib
import importlib.util
import json
import lzma
import os
import re
import struct
import sys
import types

sys.dont_write_bytecode = True  # no __pycache__ beside the modules

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "heddle"))
import heddle  # noqa: E402  ../heddle/heddle.py: WINDOW and liblzma's PRESET_DICT
SEED = 0x1d30373c       # the format's version: also base/data.c's, image.c's and card.c's
MAX_SECTIONS = 32
LINE = re.compile(r'#define\s+GAME_([A-Z]+)\s+"([^"\\]*)"')


def fnv(data, h=2166136261):
    for b in data:
        h = (h ^ b) * 16777619 & 0xFFFFFFFF
    return h


def manifest(path):
    """{KEY: value} of each line #define GAME_KEY "value" of a manifest."""
    with open(path, encoding="utf-8") as f:
        return dict(m.groups() for m in map(LINE.match, f) if m)


def stream(raw, **tune):
    """A section's stream: LZMA1 at its strongest, but for nice_len 32,
    not the preset's 273: the encoder looks for shorter matches, the
    decoder is the same, and the file is smaller; and for the window, the
    preset's but no wider than the decoder's (heddle.WINDOW), where
    preset 9's is 64 MiB. tune: the module's TUNE for the section's tag."""
    preset = tune.get("preset", 9 | lzma.PRESET_EXTREME)
    return lzma.compress(raw, format=lzma.FORMAT_RAW, filters=[{
        "id": lzma.FILTER_LZMA1, "preset": preset, "dict_size": min(heddle.PRESET_DICT[preset & 0x1F], heddle.WINDOW),
        "lc": 3, "lp": 0, "pb": 2, "nice_len": 32, **tune}])


def loadable(tag, tune):
    """Exits unless a section of tag, packed by tune (its TUNE, None when
    stored), is one the game's loader reads (the format, above); pack.c
    refuses the same, in the same words."""
    if (tune is None) != (tag == "CORE"):
        sys.exit(f"floplib pack: section {tag}: " + ("only CORE is stored whole: the game's loader unpacks the rest"
                                                     if tune is None else "CORE is stored whole: the shells read it so"))
    tune = tune or {}
    if tune.get("dict_size", 0) > heddle.WINDOW:
        sys.exit(f"floplib pack: section {tag}: dict_size {tune['dict_size']} is past the game's decoder's "
                 f"window, {heddle.WINDOW}")
    if (tune.get("lc", 3), tune.get("lp", 0), tune.get("pb", 2)) != (3, 0, 2):
        sys.exit(f"floplib pack: section {tag}: lc/lp/pb {tune.get('lc', 3)}/{tune.get('lp', 0)}/{tune.get('pb', 2)}, "
                 f"where the game's decoder reads 3/0/2")


def read(path):
    """[(tag, unpacked size, packed stream)] of a data file, checked whole."""
    with open(path, "rb") as f:
        return listed(f.read(), path)


def listed(d, path="the data file"):
    """read(), of a data file's bytes d."""
    if len(d) < 8 or struct.unpack_from("<I", d)[0] != fnv(d[4:], SEED):
        raise ValueError(f"{path} fails its checksum")
    n, = struct.unpack_from("<I", d, 4)
    out, at = [], 8 + 12 * n
    for k in range(n):
        tag, raw, packed = d[8 + 12 * k:12 + 12 * k].decode(), *struct.unpack_from("<II", d, 12 + 12 * k)
        out.append((tag, raw, d[at:at + packed]))
        at += packed
    if at != len(d):
        raise ValueError(f"{path} is not whole")
    return out


def assemble(entries):
    """The file of [(tag, unpacked size, stream)], and its directory's bytes."""
    if len(entries) > MAX_SECTIONS:
        sys.exit(f"floplib pack: more than {MAX_SECTIONS} sections")
    head = struct.pack("<I", len(entries))
    for tag, raw_len, s in entries:
        head += tag.encode() + struct.pack("<II", raw_len, len(s))
    body = head + b"".join(s for _, _, s in entries)
    return struct.pack("<I", fnv(body, SEED)) + body, head


def made(sections, tunes, under=None):
    """The sections, [(tag, raw bytes)], as one of pack.c's makers writes
    them: a line, TAG SIZE, then stored or KEY=VALUE for each of the tag's
    TUNE, and under=N for a tag with parts (under, {tag: [(bytes,
    label)]}), then the bytes, then N bytes of its parts, "BYTES LABEL" a
    line."""
    out, under = [], under or {}
    for tag, raw in sections:
        tune = tunes.get(tag, {})
        how = " stored" if tune is None else "".join(f" {k}={int(v)}" for k, v in tune.items())
        parts = "".join(f"{n} {label.strip()}\n" for n, label in under[tag]).encode() if tag in under else b""
        if tag in under:
            how += f" under={len(parts)}"
        out.append(f"{tag} {len(raw)}{how}\n".encode() + raw + parts)
    return b"".join(out)


def write_made(path, sections, tunes, under=None):
    """made()'s bytes, to path."""
    with open(path, "wb") as f:
        f.write(made(sections, tunes, under))


def packer():
    """floplib's packer in C, pack.c, built for this machine once and kept
    beside Heddle's (member.py's BIN, by a hash of the compiler and its
    files); or $FLOP_PACK, one built elsewhere, as the liblzma build
    (-DHEDDLE_LIBLZMA), whose streams are this module's byte for byte."""
    if os.environ.get("FLOP_PACK"):
        return os.environ["FLOP_PACK"]
    import member
    return member.split.built(member.BIN, "flop-pack", [os.path.join(HERE, "pack.c"), os.path.join(HERE, "heddle.c")])


def maker(sources):
    """A maker in C of sources, built for this machine once and kept beside
    the packer (member.BIN) by a hash of the compiler and every file the
    sources include by a quoted name, so every checkout on the machine
    runs the same one; with C's maths, which is a library of its own (-lm)
    but on Windows. $CC, else gcc; clang on Windows."""
    import hashlib
    import subprocess
    import tempfile
    from member import BIN
    cc = os.environ.get("CC") or ("clang" if os.name == "nt" else "gcc")
    msvc = os.path.splitext(os.path.basename(cc))[0].lower() == "cl"
    key, seen = hashlib.sha256(cc.encode()), []
    todo = [os.path.abspath(s) for s in sources]
    while todo:
        path = todo.pop(0)
        if path in seen:
            continue
        seen.append(path)
        with open(path, "rb") as f:
            text = f.read()
        key.update(len(text).to_bytes(8, "little") + text)
        for name in re.findall(rb'^\s*#\s*include\s+"([^"]+)"', text, re.M):
            p = os.path.abspath(os.path.join(os.path.dirname(path), name.decode()))
            if os.path.isfile(p):
                todo.append(p)
    exe = ".exe" if os.name == "nt" else ""
    name = os.path.splitext(os.path.basename(sources[0]))[0]
    tool = os.path.join(BIN, f"{name}-{key.hexdigest()[:16]}{exe}")
    if os.path.isfile(tool):
        return tool
    os.makedirs(BIN, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BIN) as tmp:
        made = os.path.join(tmp, name + exe)
        cmd = ([cc, "/nologo", "/O2", *sources, f"/Fo{tmp}\\", f"/Fe{made}"] if msvc
               else [cc, "-std=c11", "-O2", "-o", made, *sources] + ([] if os.name == "nt" else ["-lm"]))
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            sys.exit(f"floplib pack: {' '.join(cmd)} failed:\n{r.stdout}{r.stderr}")
        try:
            os.replace(made, tool)      # whole or not at all, whoever else builds it
        except OSError:                 # Windows: another made it and runs it now
            if not os.path.isfile(tool):
                raise
    return tool


def taken(data, what):
    """[(tag, raw bytes)] of a maker's output, as pack.c's take() reads it."""
    out, at = [], 0
    while at < len(data):
        end = data.find(b"\n", at)
        w = data[at:end].split() if end >= 0 else []
        if len(w) < 2 or len(w[0]) != 4 or not w[1].isdigit():
            sys.exit(f"floplib pack: {what}: a section's line is TAG SIZE")
        at, size = end + 1, int(w[1])
        if at + size > len(data):
            sys.exit(f"floplib pack: {what}: section {w[0].decode()} is shorter than its {size} bytes")
        out.append((w[0].decode(), data[at:at + size]))
        at += size
    return out


def made_by_c(m, a):
    """Module m's sections, made by its maker in C (m.C), as the docstring
    says."""
    import subprocess
    here = os.path.dirname(os.path.abspath(m.__file__))
    args = ["--manifest", a.manifest]
    for flag, *_ in getattr(m, "OPTIONS", []):
        args += [flag, getattr(a, flag[2:].replace("-", "_")) or ""]
    r = subprocess.run([maker([os.path.join(here, s) for s in m.C]), *args], capture_output=True)
    sys.stderr.write(r.stderr.decode(errors="replace"))
    if r.returncode:
        sys.exit(f"floplib pack: {m.__name__}'s maker in C failed")
    return taken(r.stdout, m.__name__)


def write_c(c, out, sections, under, weigh, tunes, extra):
    """write(), by pack.c, c: the sections handed to it on its standard
    input, and extra added to out.index after."""
    import subprocess
    r = subprocess.run([c, "--from", "-", "-o", out, *(["-v"] if weigh else [])], capture_output=True,
                       input=made(sections, tunes, under))
    if r.returncode:
        sys.exit(r.stderr.decode(errors="replace").strip() or f"floplib pack: {c} failed")
    if extra:
        with open(out + ".index") as f:
            index = json.load(f)
        with open(out + ".index", "w") as f:
            json.dump({**index, **extra}, f, separators=(",", ":"))
    with open(out, "rb") as f:
        data = f.read()
    return data, r.stdout.decode().replace("\r\n", "\n").splitlines()[1:]


def parts_lines(out, head, sections, streams, under):
    lines = [f"# {out}, written by floplib's pack", f"{4 + len(head)} format checksum and directory"]
    for (tag, _), s in zip(sections, streams):
        if tag in under:        # the core's image: its objects under it, by their unpacked bytes
            lines.append(f"{len(s)} packed {tag}")
            lines += [f"  {n} core {label.strip()}" for n, label in under[tag]]
        else:
            lines.append(f"{len(s)} data {tag}")
    return lines


def write(out, sections, under=None, weigh=False, tunes=None, extra=None, c=None):
    """sections: [(tag, raw bytes)]. Writes out, out.parts and out.index;
    returns the file's bytes and lines that say what each section cost.
    under: {tag: [(bytes, label)]}, the parts of a section. weigh: the
    report weighs the sections against one stream of them all. tunes:
    {tag: TUNE}. extra: what to add to out.index. c: pack.c (packer()),
    which packs them, if given."""
    if len(sections) > MAX_SECTIONS:
        sys.exit(f"floplib pack: more than {MAX_SECTIONS} sections")
    under, tunes = under or {}, tunes or {}
    for tag, _ in sections:
        loadable(tag, tunes.get(tag, {}))
    if c:
        return write_c(c, out, sections, under, weigh, tunes, extra)

    def one(section):
        tag, raw = section
        tune = tunes.get(tag, {})
        return raw if tune is None else stream(raw, **tune)
    # Each stream, and the one stream the report weighs them against, side by
    # side: lzma lets go of the interpreter while it packs.
    import concurrent.futures
    with concurrent.futures.ThreadPoolExecutor(max_workers=len(sections) + 1) as pool:
        whole = pool.submit(stream, b"".join(raw for _, raw in sections)) if weigh else None
        streams = list(pool.map(one, sections))
    data, head = assemble([(tag, len(raw), s) for (tag, raw), s in zip(sections, streams)])
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    with open(out, "wb") as f:
        f.write(data)
    with open(out + ".parts", "w") as f:
        f.write("\n".join(parts_lines(out, head, sections, streams, under)) + "\n")
    index = {"sha256": hashlib.sha256(data).hexdigest(),
             "sections": {tag: hashlib.sha256(raw).hexdigest()[:24] for tag, raw in sections}, **(extra or {})}
    with open(out + ".index", "w") as f:
        json.dump(index, f, separators=(",", ":"))
    report = [f"  {tag} {len(raw):>7} raw {len(s):>7} packed" for (tag, raw), s in zip(sections, streams)]
    if whole:
        report.append(f"  (as one stream, the sections would pack to {len(whole.result())} bytes, "
                      f"against {sum(map(len, streams))})")
    return data, report


def add_core(sans, out, core_sections, under):
    """out as write() would make it of sans's sections and core_sections,
    which come after them (the core's image is the last section): sans's
    streams, lengths, hashes and parts taken as they are, so every section
    but the core's is the same bytes in both files, by construction.
    core_sections are stored whole. Returns out's bytes."""
    try:
        entries = read(sans)
    except ValueError:
        sys.exit(f"floplib pack: {sans} is not whole: pack it again")
    n = len(entries)
    entries += [(tag, len(raw), raw) for tag, raw in core_sections]
    data, head = assemble(entries)
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    with open(out, "wb") as f:
        f.write(data)
    with open(sans + ".parts") as f:
        parts = f.read().splitlines()[2:]              # its sections' lines, as write() wrote them
    parts = parts_lines(out, head, [], [], {}) + parts
    parts += parts_lines(out, head, core_sections, [s for _, _, s in entries[n:]], under)[2:]
    with open(out + ".parts", "w") as f:
        f.write("\n".join(parts) + "\n")
    with open(sans + ".index") as f:
        index = json.load(f)
    index["sha256"] = hashlib.sha256(data).hexdigest()
    for tag, raw in core_sections:
        index["sections"][tag] = hashlib.sha256(raw).hexdigest()[:24]
    index = {"sha256": index.pop("sha256"), "sections": index.pop("sections"), **index}
    with open(out + ".index", "w") as f:
        json.dump(index, f, separators=(",", ":"))
    return data


def modules(sections):
    """The modules the file sections names, in order: each found beside it,
    else in pack/."""
    with open(sections) as f:
        names = [line.split()[0] for line in f if line.strip() and not line.startswith("#")]
    beside = os.path.dirname(os.path.abspath(sections))
    if beside in sys.path:
        sys.path.remove(beside)
    sys.path.insert(0, beside)          # a game's own module before one of the same name here
    if HERE not in sys.path:
        sys.path.append(HERE)
    mods = []
    for n in names:
        try:
            mods.append(importlib.import_module(n))
        except ModuleNotFoundError as e:
            if e.name != n:
                raise
            sys.exit(f"floplib pack: {sections} names {n}, which is neither beside it nor in {HERE}")
    return mods


def own(name):
    """pack/NAME.py, as floplib_NAME: for a game's module of the same name
    that builds on it."""
    if f"floplib_{name}" not in sys.modules:
        spec = importlib.util.spec_from_file_location(f"floplib_{name}", os.path.join(HERE, name + ".py"))
        m = importlib.util.module_from_spec(spec)
        sys.modules[f"floplib_{name}"] = m
        spec.loader.exec_module(m)
    return sys.modules[f"floplib_{name}"]


def main(manifest_path="manifest.h", game=None, apart=None, prog="floplib pack", build="build", argv=None,
         c=False):
    """The packer's command line (the docstring). game: what the game adds
    of its own, a module with any of OPTIONS, begin(a) and index(a,
    sections), as a section's module has them, ahead of all of them.
    apart: a function that runs a list of functions of nothing and returns
    their results in order, in processes of their own if it likes; one
    after another if not given. build: where what ships goes. c: pack.c
    packs the sections (packer()), unless --python is given."""
    argv = sys.argv[1:] if argv is None else argv
    pre = argparse.ArgumentParser(add_help=False)
    pre.add_argument("--manifest", default=manifest_path)
    pre.add_argument("--into", default=build)
    pre.add_argument("--made")
    pre.add_argument("--python", action="store_true")
    known, rest = pre.parse_known_args(argv)
    game_def = manifest(known.manifest)
    root = os.path.dirname(os.path.abspath(known.manifest))
    mods = modules(os.path.join(root, game_def["SECTIONS"]))
    hooks = ([game] if game else []) + mods
    ap = argparse.ArgumentParser(prog=prog)
    ap.add_argument("--manifest", default=manifest_path, help="the game's manifest.h")
    ap.add_argument("--into", default=build, help="where what ships goes")
    ap.add_argument("-o", dest="out")
    ap.add_argument("-v", action="store_true", help="say what each section costs")
    ap.add_argument("--made", metavar="FILE", help="the sections too, as pack.c's makers write them, "
                    "for its --from")
    ap.add_argument("--python", action="store_true", help="pack the sections here, not by pack.c")
    ap.add_argument("--sans-core", metavar="FILE", help="what ships but the core's image, to FILE")
    ap.add_argument("--empty-core", metavar="FILE", help="what ships, its core not built and its section "
                    "empty, to FILE: for a program with its core linked in (dev/play)")
    ap.add_argument("--add-core", metavar="FILE", help="what ships, of FILE (--sans-core's) and the core's "
                    "image: every other section the same bytes as FILE's")
    ship = {}
    for m in hooks:
        for flag, default, *how in getattr(m, "OPTIONS", []):
            ap.add_argument(flag, nargs="+" if "many" in how else None,
                            default=default if "always" in how else None)
            ship[flag[2:].replace("-", "_")] = default
    a = ap.parse_args(argv)
    a.prog, a.defs = prog, game_def
    if not a.out:
        given = [x for x in rest if x != "-v"]
        apart_core = a.sans_core or a.add_core or a.empty_core
        if apart_core and len(given) != 2:
            sys.exit(f"{prog}: --sans-core, --add-core and --empty-core take no other option")
        if given and not apart_core:
            sys.exit(f"{prog}: options need -o")
        a.out = os.path.join(a.into, game_def["DATA"])
        for k, v in ship.items():
            setattr(a, k, v() if callable(v) else v)
    if a.add_core:              # the core's image, built already, onto the rest as --sans-core packed it
        core = [m for m in mods if m.__name__ == "core"]
        made = core[0].built(a)
        data = add_core(a.add_core, a.out, made, core[0].parts(a) if hasattr(core[0], "parts") else {})
        print(f"{a.out}: {len(data)} bytes, of {a.add_core} and the core's image")
        return
    if a.sans_core:
        mods = [m for m in mods if m.__name__ != "core"]
        hooks = ([game] if game else []) + mods
        a.out = a.sans_core
    if a.empty_core:
        mods = [m if m.__name__ != "core" else
                types.SimpleNamespace(__name__="core", TUNE=m.TUNE, pack=lambda a: [("CORE", b"")]) for m in mods]
        hooks = ([game] if game else []) + mods
        a.out = a.empty_core
    a.report = []
    for m in hooks:
        if hasattr(m, "begin"):
            m.begin(a)

    def one(m):
        n = len(a.report)
        return (made_by_c(m, a) if c and not a.python and hasattr(m, "C") else m.pack(a)), a.report[n:]
    sections = []
    run = apart or (lambda calls: [f() for f in calls])
    for made, said in run([lambda m=m: one(m) for m in mods]):
        sections += made
        a.report += said
    under, tunes, extra = {}, {}, {}
    for m in hooks:
        if hasattr(m, "parts"):
            under.update(m.parts(a))
        tunes.update(getattr(m, "TUNE", {}))
        if hasattr(m, "index"):
            extra.update(m.index(a, sections))
    data, report = write(a.out, sections, under, a.v, tunes, extra, c and not a.python and packer())
    if a.made:
        write_made(a.made, sections, tunes, under)
    print(f"{a.out}: {len(data)} bytes, {sum(len(r) for _, r in sections)} unpacked")
    if a.v:
        print("\n".join(report + a.report))
