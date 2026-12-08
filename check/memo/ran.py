"""check/memo/ran.py: what a program's run used of its code, and whether
that code is still the same.

A program check/memo/cc links is compiled with each function and each datum
in a section of its own (-ffunction-sections -fdata-sections), with
check/memo/cover.c linked in, and leaves beside itself PROGRAM.code: the
recipe (the compiler, its arguments, each source and its object in the
store) and where each function landed (the linker's map). Run inside a
traced step, cover.c stops on the first entry of each function and says
which it was (FLOP_READS/x<pid>). So a step that ran the program keeps
as its input not every byte of the program but the functions it entered,
each by its closure:

    the function's own bytes and relocations, every datum it refers to,
    and every datum those refer to in turn, by their bytes and
    relocations; a function it refers to, by name only (if it ran, it is
    in the list itself)

plus what every run has, entered or not (the link: compiler, arguments,
cover.c; the constructors and destructors' closures). A change to a
function no run of the step entered, or to data none of them can reach,
leaves the step's input as it was: the step is kept. Anything else reruns.

What this assumes, which the full check (which keeps nothing) proves: a
run does not depend on where in memory its code and data lie, only on
what they are. Standard library only."""

import bisect
import hashlib
import json
import os
import struct

SHF_ALLOC, SHF_EXECINSTR = 0x2, 0x4
SHT_PROGBITS, SHT_SYMTAB, SHT_RELA, SHT_NOBITS = 1, 2, 4, 8
SHT_INIT_ARRAY, SHT_FINI_ARRAY, SHT_PREINIT_ARRAY = 14, 15, 16
STT_SECTION, STT_FUNC = 3, 2
SHN_UNDEF, SHN_ABS, SHN_COMMON = 0, 0xfff1, 0xfff2
# x86-64 relocations relative to where they are: the field's address is
# 4 bytes before the next instruction, which the addend takes away.
PCREL = {2, 4, 9, 24, 41, 42}   # PC32, PLT32, GOTPCREL, PC64, GOTPCRELX, REX_GOTPCRELX


_summaries = {}


def summary(obj):
    """summary_of(obj), once a process: an object in the store is named by
    what made it, so what it says never changes."""
    got = _summaries.get(obj)
    if got is None:
        got = _summaries[obj] = summary_of(obj)
    return got


def summary_of(obj):
    """An object file as the closures need it, kept beside it (OBJ.sum):
    {"secs": [[name, type, flags, size, sha]], "syms": [[name, bind, type,
    shndx, value]], "rel": {section index: [[offset, type, sym, addend]]}}.
    Only what is loaded counts: sections without SHF_ALLOC (debugging,
    notes, the unwinding tables' relocations aside) are left out."""
    path = obj[:-2] + ".sum" if obj.endswith(".o") else obj + ".sum"
    try:
        with open(path) as f:
            return json.load(f)
    except (OSError, ValueError):
        pass
    with open(obj, "rb") as f:
        b = f.read()
    if b[:2] == b"\x64\x86":
        out = coff_summary(obj, b)
    else:
        out = elf_summary(obj, b)
    tmp = f"{path}.{os.getpid()}"
    try:
        with open(tmp, "w") as f:
            json.dump(out, f, separators=(",", ":"))
        os.replace(tmp, path)
    except OSError:
        pass
    return out


# A COFF object (Windows' harnesses, MSYS2's gcc: a game's harnesses there),
# said as an ELF one is, so the closures read both alike: a section's
# characteristics as ELF's type and flags, its symbols as ELF's (a section
# numbered from 1, as COFF numbers them, with an empty one before it; an
# auxiliary record a symbol of no name, so a relocation's index is the
# same), and a relocation's type as 1000 and COFF's, with its addend, which
# COFF keeps in the section's bytes: for each kind, the target's offset in
# what it names (S + A).
COFF_CODE, COFF_EXEC, COFF_BSS = 0x20, 0x20000000, 0x80
COFF_GONE = 0x800 | 0x200 | 0x02000000     # LNK_REMOVE, LNK_INFO, MEM_DISCARDABLE
COFF_WIDE = {1: 8, 2: 4, 3: 4, 4: 4, 5: 4, 6: 4, 7: 4, 8: 4, 9: 4, 0xA: 2, 0xB: 4}   # bytes of the addend, by type
COFF_TYPE = 1000


def coff_summary(obj, b):
    nsec, = struct.unpack_from("<H", b, 2)
    symoff, nsym = struct.unpack_from("<II", b, 8)
    opt, = struct.unpack_from("<H", b, 16)
    strtab = symoff + nsym * 18

    def name_of(raw):
        if raw[:4] == b"\0\0\0\0":
            off, = struct.unpack_from("<I", raw, 4)
            return b[strtab + off:b.index(b"\0", strtab + off)].decode("utf-8", "surrogateescape")
        return raw.rstrip(b"\0").decode("utf-8", "surrogateescape")
    secs, rel, raws = [["", 0, 0, 0, hashlib.sha256(b"").hexdigest()[:32]]], {}, []
    for i in range(nsec):
        h = 20 + opt + i * 40
        raw = b[h:h + 8]
        if raw[:1] == b"/" and raw[1:].rstrip(b"\0").isdigit():       # a long name: in the string table
            off = int(raw[1:].rstrip(b"\0"))
            name = b[strtab + off:b.index(b"\0", strtab + off)].decode("utf-8", "surrogateescape")
        else:
            name = raw.rstrip(b"\0").decode("utf-8", "surrogateescape")
        size, dataoff, reloff, _, nrel, _, ch = struct.unpack_from("<IIIIHHI", b, h + 16)
        bss = bool(ch & COFF_BSS)
        data = b"" if bss else b[dataoff:dataoff + size]
        flags = (0 if ch & COFF_GONE or name.startswith(".debug") else SHF_ALLOC) | \
            (SHF_EXECINSTR if ch & (COFF_CODE | COFF_EXEC) else 0)
        secs.append([name, SHT_NOBITS if bss else SHT_PROGBITS, flags, size, hashlib.sha256(data).hexdigest()[:32]])
        raws.append((reloff, nrel, data))
    for i, (reloff, nrel, data) in enumerate(raws, 1):
        if not nrel or not secs[i][2] & SHF_ALLOC:
            continue
        out = []
        for k in range(nrel):
            off, sym, typ = struct.unpack_from("<IIH", b, reloff + k * 10)
            wide = COFF_WIDE.get(typ, 0)
            addend = int.from_bytes(data[off:off + wide], "little", signed=wide == 4) if wide else 0
            out.append([off, COFF_TYPE + typ, sym, addend])
        rel[str(i)] = out
    syms, k = [], 0
    while k < nsym:
        y = symoff + k * 18
        value, = struct.unpack_from("<I", b, y + 8)
        sec, typ, cls, aux = struct.unpack_from("<hHBB", b, y + 12)
        name = name_of(b[y:y + 8])
        if cls == 105:          # a weak external: where its default lands
            tag, = struct.unpack_from("<I", b, y + 18)
            dy = symoff + tag * 18
            dsec, = struct.unpack_from("<h", b, dy + 12)
            dvalue, = struct.unpack_from("<I", b, dy + 8)
            syms.append([name, 2, 2 if typ & 0x20 else 0, dsec if dsec > 0 else 0, dvalue])
        elif sec == -1:
            syms.append([name, 1 if cls == 2 else 0, 0, SHN_ABS, value])
        elif sec <= 0:
            bind = 1 if cls == 2 else 0
            syms.append([name, bind, 0, SHN_COMMON if cls == 2 and value and sec == 0 else
                         (SHN_UNDEF if sec == 0 else SHN_ABS), value])
        else:
            section = cls == 3 and aux and value == 0 and name == secs[sec][0]
            syms.append([name, 1 if cls == 2 else 0, STT_SECTION if section else (STT_FUNC if typ & 0x20 else 0),
                         sec, value])
        for _ in range(aux):
            syms.append(["", 0, 0, SHN_ABS, 0])
        k += 1 + aux
    return {"secs": secs, "syms": syms, "rel": rel}


def elf_summary(obj, b):
    if b[:4] != b"\x7fELF" or b[4] != 2:
        raise ValueError(f"{obj}: not a 64-bit ELF object")
    shoff, = struct.unpack_from("<Q", b, 0x28)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", b, 0x3A)
    raw = [struct.unpack_from("<IIQQQQIIQQ", b, shoff + i * shentsize) for i in range(shnum)]
    stroff = raw[shstrndx][4]

    def cstr(off):
        return b[off:b.index(b"\0", off)].decode("utf-8", "surrogateescape")
    secs = []
    for name, typ, flags, _, off, size, *_ in raw:
        data = b"" if typ == SHT_NOBITS else b[off:off + size]
        secs.append([cstr(stroff + name), typ, flags, size, hashlib.sha256(data).hexdigest()[:32]])
    syms, rel = [], {}
    for name, typ, flags, _, off, size, link, info, _, entsize in raw:
        if typ == SHT_SYMTAB:
            strbase = raw[link][4]
            for i in range(size // 24):
                n, inf, _, shndx, value, _ = struct.unpack_from("<IBBHQQ", b, off + i * 24)
                syms.append([cstr(strbase + n), inf >> 4, inf & 0xF, shndx, value])
    for name, typ, flags, _, off, size, link, info, _, entsize in raw:
        if typ == SHT_RELA and info < len(secs) and secs[info][2] & SHF_ALLOC:
            rel[str(info)] = [[o, i & 0xFFFFFFFF, i >> 32, a] for o, i, a in
                              (struct.unpack_from("<QQq", b, off + k * 24) for k in range(size // 24))]
    return {"secs": secs, "syms": syms, "rel": rel}


class Program:
    """The objects of one program, linked as cc links them: [(source, object
    path)], and the symbols --wrap renames."""

    def __init__(self, objs, wrap=()):
        self.srcs = [s for s, _ in objs]
        self.objs = [summary(o) for _, o in objs]
        self.wrap = set(wrap)
        self.globals = {}
        for oi, o in enumerate(self.objs):
            for si, (name, bind, typ, shndx, value) in enumerate(o["syms"]):
                if shndx != SHN_UNDEF and bind in (1, 2) and name:     # global, weak
                    have = self.globals.get(name)
                    if have is None or (bind == 1 and self.objs[have[0]]["syms"][have[1]][1] == 2):
                        self.globals[name] = (oi, si)
        self.ids = []           # a name for each section, the same in the next build
        for oi, o in enumerate(self.objs):
            seen, ids = {}, []
            for name, *_ in o["secs"]:
                n = seen[name] = seen.get(name, -1) + 1
                ids.append(f"{self.srcs[oi]}:{name}" + (f"#{n}" if n else ""))
            self.ids.append(ids)
        self.by_id = {}         # section id, and its "#n" twins under the bare id: [(object, section)],
        first = set()           # of a source's first object only
        for oi, ids in enumerate(self.ids):
            if self.srcs[oi] in first:
                continue
            first.add(self.srcs[oi])
            for si, i in enumerate(ids):
                self.by_id.setdefault(i, []).append((oi, si))
                if "#" in i:
                    self.by_id.setdefault(i.rpartition("#")[0], []).append((oi, si))
        self.starts = []        # per object: {section: the function that begins it}
        for o in self.objs:
            st = {}
            for name, bind, typ, shndx, value in o["syms"]:
                if typ == STT_FUNC and value == 0 and ".cold" not in name:
                    st[shndx] = name
            self.starts.append(st)
        self._local, self._closure, self._always, self._lines = {}, {}, None, {}

    def sections(self, sid):
        """[(object index, section index)] of a section id: every section of
        that name in that object (a name is rarely there twice), or []."""
        return self.by_id.get(sid, [])

    def resolve(self, oi, si):
        """Where a symbol of object oi lands: ("sec", object, section,
        symbol name or "", value) or ("ext", name)."""
        name, bind, typ, shndx, value = self.objs[oi]["syms"][si]
        if shndx == SHN_UNDEF:
            if name in self.wrap:
                name = "__wrap_" + name
            elif name.startswith("__real_") and name[7:] in self.wrap:
                name = name[7:]
            g = self.globals.get(name)
            if not g:
                return ("ext", name)
            return self.resolve(*g)
        if shndx == SHN_ABS:
            return ("ext", f"abs {name} {value}")
        if shndx == SHN_COMMON:
            return ("ext", f"common {name} {value}")
        return ("sec", oi, shndx, "" if typ == STT_SECTION else name, value)

    def local(self, oi, si):
        """One section's own part of a closure: its words, and the sections
        it reaches that the closure must take in (functions are named, not
        followed: whether they ran is the run's to say)."""
        k = (oi, si)
        if k in self._local:
            return self._local[k]
        name, typ, flags, size, sha = self.objs[oi]["secs"][si]
        words, follow = [f"{self.ids[oi][si]} {typ} {flags} {size} {sha}"], []
        for off, rtype, sym, addend in self.objs[oi]["rel"].get(str(si), []):
            t = self.resolve(oi, sym)
            if t[0] == "ext":
                words.append(f"{off} {rtype} ext {t[1]} {addend}")
                continue
            _, oj, sj, sname, value = t
            tflags = self.objs[oj]["secs"][sj][2]
            at = value + addend + (4 if rtype in PCREL else 0)
            fn = self.starts[oj].get(sj)
            if tflags & SHF_EXECINSTR and fn is not None and at == 0 and (not sname or sname == fn):
                words.append(f"{off} {rtype} fn {self.ids[oj][sj]} {addend}")
                continue
            words.append(f"{off} {rtype} sec {self.ids[oj][sj]} {sname} {value} {addend}")
            follow.append((oj, sj))
        self._local[k] = ("\n".join(words), follow)
        return self._local[k]

    def closure(self, oi, si):
        """The hash of section si of object oi and all it reaches."""
        got = self._closure.get((oi, si))
        if got is not None:
            return got
        seen, todo, parts = {(oi, si)}, [(oi, si)], []
        while todo:
            words, follow = self.local(*todo.pop())
            parts.append(words)
            for f in follow:
                if f not in seen:
                    seen.add(f)
                    todo.append(f)
        got = self._closure[(oi, si)] = \
            hashlib.sha256("\n\n".join(sorted(parts)).encode("utf-8", "surrogateescape")).hexdigest()[:32]
        return got

    def always(self):
        """What every run has, entered or not: the closures of the
        constructors' and destructors' tables, followed into the functions
        they name too (they run before cover.c can see them, or after)."""
        if self._always is not None:
            return self._always
        parts = []
        for oi, o in enumerate(self.objs):
            for si, (name, typ, flags, size, sha) in enumerate(o["secs"]):
                if typ in (SHT_INIT_ARRAY, SHT_FINI_ARRAY, SHT_PREINIT_ARRAY) or \
                        name.startswith((".ctors", ".dtors", ".init_array", ".fini_array")):
                    seen, todo = {(oi, si)}, [(oi, si)]
                    while todo:
                        k = todo.pop()
                        parts.append(self.local(*k)[0])
                        nxt = list(self.local(*k)[1])
                        for off, rtype, sym, addend in self.objs[k[0]]["rel"].get(str(k[1]), []):
                            t = self.resolve(k[0], sym)
                            if t[0] == "sec":
                                nxt.append((t[1], t[2]))
                        for f in nxt:
                            if f not in seen:
                                seen.add(f)
                                todo.append(f)
        self._always = hashlib.sha256("\n\n".join(sorted(parts)).encode()).hexdigest()[:32]
        return self._always

    def value(self, fns, link):
        """The input's value: the link, what always runs, and the closure
        of each function entered (section ids), or "?" when one is gone."""
        h = hashlib.sha256(f"{link}\n{self.always()}\n".encode())
        lines = self._lines
        for sid in sorted(set(fns)):
            line = lines.get(sid)
            if line is None:
                at = self.sections(sid)
                if not at:
                    return "-"
                line = lines[sid] = f"{sid} {' '.join(self.closure(*k) for k in at)}\n".encode()
            h.update(line)
        return "C" + h.hexdigest()[:32]


def read_map(path, objs, base=0):
    """From a GNU ld map: [[start, size, object index, section name]] of
    each code section of objs (store paths), by start. On Windows, start
    from the image's base (cover.c's addresses there): binutils' map less
    base, the program's; lld's (Windows' harnesses, a game's harnesses there)
    as it says them."""
    index = {o: i for i, o in enumerate(objs)}
    out, pending, mapped = [], None, False
    with open(path, errors="replace") as f:
        if f.readline().split()[:2] == ["Address", "Size"]:
            return read_lld_map(f, index)
        for line in f:
            if not mapped:      # before it, the sections discarded, all at 0
                mapped = line.startswith("Linker script and memory map")
                continue
            if pending is not None:
                w = line.split()
                if len(w) >= 3 and w[0].startswith("0x"):
                    add(out, index, pending, w)
                pending = None
                continue
            if not line.startswith(" .text"):
                continue
            w = line.split()
            if len(w) == 1:
                pending = w[0]
            elif len(w) >= 4 and w[1].startswith("0x"):
                add(out, index, w[0], w[1:])
    out.sort()
    return [[r[0] - base, *r[1:]] for r in out] if base else out


def read_lld_map(f, index):
    """The rest of lld's map for a PE (its /lldmap): an input section a line,
    "RVA SIZE ALIGN OBJECT:(SECTION)", the RVA from the image's base."""
    out = []
    for line in f:
        w = line.split(None, 3)
        if len(w) < 4 or not w[3].rstrip().endswith(")"):
            continue
        obj, _, name = w[3].rstrip().rpartition(":(")
        name = name[:-1]
        if not name.startswith(".text") or obj not in index:
            continue
        try:
            start, size = int(w[0], 16), int(w[1], 16)
        except ValueError:
            continue
        if size and start:
            out.append([start, size, index[obj], name])
    out.sort()
    return out


def image_base(program):
    """A PE program's preferred base (its optional header's ImageBase)."""
    with open(program, "rb") as f:
        head = f.read(4096)
    pe, = struct.unpack_from("<I", head, 0x3C)
    return struct.unpack_from("<Q", head, pe + 24 + 24)[0]


def add(out, index, name, w):
    start, size, obj = int(w[0], 16), int(w[1], 16), " ".join(w[2:])
    if size and start and obj in index:
        out.append([start, size, index[obj], name])


def entered(sidecar, addrs):
    """The sections (ids) the addresses a run said fall in, by the map of
    the program's sidecar; addresses outside every object of ours (the C
    library's start, say) are no part of it."""
    ranges = sidecar["ranges"]
    starts = [r[0] for r in ranges]
    srcs = [s for s, _ in sidecar["objs"]]
    out = set()
    for a in addrs:
        i = bisect.bisect_right(starts, a) - 1
        if i >= 0 and a < ranges[i][0] + ranges[i][1]:
            out.add(f"{srcs[ranges[i][2]]}:{ranges[i][3]}")
    return sorted(out)
