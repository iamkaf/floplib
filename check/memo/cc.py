#!/usr/bin/env python3
"""check/memo/cc.py: a compiler command, with each C file's object kept.

    check/memo/cc [--into DIR] COMPILER ARGS ...
    check/memo/cc --many PROGRAM :: PROGRAM ...  (--many @FILE: its words, one a line)

check/memo/cc, the command, hands it to a server of this code kept warm
for the worktree (serve(), below), by a client in C (check/memo/client.c):
no interpreter starts for a compile, and the server remembers each file's
hash, by its stat, from one compile to the next. A traced step's cc
(FLOP_TRACED) runs here, in the step, where the tracer sees what it
reads.

Takes the command the compiler would, and gives the same result: with -c,
the objects (with --into, DIR/<name>.o for each file, as the build scripts
name them); without, the program linked from them. Each C file is compiled
alone, side by side, and its object is kept in the store
(check/memo/memo.py) under the sha256 of:

    the compiler: its --version, and the files it runs (the driver, and
                  for gcc cc1 and as), by their stat
    the arguments it is compiled with, but -D, -U and -I, whose effect is
                  in the preprocessed text; and the file's path as given
    the file preprocessed (COMPILER ARGS -E): every byte of every header
                  it includes, and from where

so a header that changes recompiles exactly the files that include it, a
file whose preprocessed text is the same is not recompiled, and a file
none of whose sources and headers changed (by their sha256, against what
one of its last preprocessings, in any worktree, read: the direct mode, as
ccache has it) is not even preprocessed again, and every worktree on the
machine shares the objects; one unused for two weeks goes. What the compiler printed is
kept with the object and printed again. The link always runs; it is fast.
A program with an object that defines __wrap_ and the first of the names
the game's check module gives as DATA_WRAPS (its harnesses, which say
what of the data file they read) is linked with each of them wrapped, so
it can say what of the data it used (check/memo/memo.py's parts).
Standard library only."""
import concurrent.futures
import functools
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time

sys.dont_write_bytecode = True
import memo  # noqa: E402

# Compilers start from threads (--many, a build's files side by side), and
# a child made by vfork waits on locks it shares with the parent: when a
# parent died meanwhile, its children hung for good (forty of them were
# found, an hour old). fork gives each its own copy.
subprocess._USE_VFORK = False
SERVED = False      # in a worker of serve(): hashes kept by stat across compiles

LINK_ONLY = ("-l", "-L", "-Wl,", "-fuse-ld=")
LINK_FLAGS = {"-s", "-no-pie", "-pie", "-nostdlib", "-nostartfiles", "-static", "-shared", "-rdynamic"}
CACHE = os.path.join(memo.STORE, "cc")


def which(prog, path=None):
    if "/" in prog or (memo.port.WINDOWS and "\\" in prog):
        return os.path.realpath(prog)
    path = path or os.environ.get("PATH", memo.PATH)
    if path == memo.PATH:       # the PATH a step's key holds: the system's own (check/port.py's real_env)
        path = memo.port.real_env({"PATH": path})["PATH"]
    found = shutil.which(prog, path=path)
    if not found:
        sys.exit(f"check/memo/cc: no {prog}")
    return os.path.realpath(found)


_identities = {}
_identity_lock = threading.Lock()


def identity(compiler, path=None):
    """The words that name this compiler, its version and its programs
    (once a process)."""
    with _identity_lock:        # --many's programs ask side by side
        if (compiler, path) not in _identities:
            _identities[(compiler, path)] = _identity(compiler, path)
        return _identities[(compiler, path)]


def _identity(compiler, path=None):
    exe = which(compiler, path)
    progs = [exe]
    st = os.stat(exe)
    tag = hashlib.sha256(f"{exe} {memo.stat_key(st)}".encode()).hexdigest()[:24]
    path = os.path.join(CACHE, "id", tag + ".json")
    try:
        with open(path) as f:
            known = json.load(f)
    except (OSError, ValueError):
        cenv = memo.port.compiler_env(exe)     # an MSYS2 gcc's DLLs (Windows); else None
        version = subprocess.run([exe, "--version"], capture_output=True, text=True, env=cenv).stdout
        more = []
        if "clang" not in version:
            for p in ("cc1", "as"):
                name = subprocess.run([exe, f"-print-prog-name={p}"], capture_output=True,
                                      text=True, env=cenv).stdout.strip()
                name = memo.port.from_msys(name, memo.port.msys_root(exe))   # MSYS2's /usr/lib/...
                more.append(which(name) if name else p)
        known = {"version": version, "progs": more}
        os.makedirs(os.path.dirname(path), exist_ok=True)
        tmp = f"{path}.{os.getpid()}.{threading.get_ident()}"
        with open(tmp, "w") as f:
            f.write(json.dumps(known))
        memo.port.replace(tmp, path)
    progs += known["progs"]
    # Stat each one every time: a traced step sees them, and an update shows.
    stats = [f"{p} {memo.stat_key(os.stat(p))}" for p in progs]
    return known["version"] + "\n".join(stats)


def split(args):
    """(sources, the compile arguments, the link's arguments with a slot
    for each source, -o's value, compile only)."""
    sources, comp, link, out, only = [], [], [], None, False
    i = 0
    while i < len(args):
        a = args[i]
        if a == "-o" and i + 1 < len(args):
            out = args[i + 1]
            link += [a, out]
            i += 2
            continue
        if a == "-c":
            only = True
        elif a.endswith(".c") and not a.startswith("-"):
            sources.append(a)
            link.append(len(sources) - 1)
        elif a in LINK_FLAGS or a.startswith(LINK_ONLY) or a.endswith((".o", ".a")):
            link.append(a)
        elif a == "-T" and i + 1 < len(args):
            link += [a, args[i + 1]]
            i += 2
            continue
        else:
            comp.append(a)
            link.append(a)
        i += 1
    return sources, comp, link, out, only


MANIFEST = os.path.join(CACHE, "manifest")
ENTRIES = 16        # preprocessings a manifest remembers


def compiling(comp):
    """The arguments that act on a preprocessed file: all but -D, -U and
    -I, whose whole effect is in the preprocessed text the key holds, so
    builds that differ only in a define share every object it leaves
    alone (LINUX.COM's core and the dev build's, the harnesses with and
    without a define of the game's own)."""
    return [a for a in comp if not a.startswith(("-D", "-U", "-I"))]


def manifest_path(ident, comp, src):
    """Where the last preprocessings of src by this compiler with these
    arguments are remembered, ENTRIES of them, in any worktree: each its key,
    and every file it read, by content. Several, since thirty branches' trees
    differ in a header here and there: one entry for all of them was
    rewritten by each in turn, so that none ever hit."""
    h = hashlib.sha256(json.dumps(["header-search", ident, comp, src]).encode()).hexdigest()
    return os.path.join(MANIFEST, h[:2], h + ".json")


def manifest(ident, comp, src, root):
    """The entries of src's manifest that may serve the worktree root: not
    one that read another worktree's own files by their full path."""
    try:
        with open(manifest_path(ident, comp, src)) as f:
            entries = json.load(f)["entries"]
    except (OSError, ValueError, KeyError, TypeError):
        return []
    return [e for e in entries if e.get("root") == root or
            not any(p.startswith(e.get("root", "/") + "/") for p in (*e["deps"], *e["absent"]))]


def remember(ident, comp, src, root, key, deps, absent):
    """A preprocessing, first in src's manifest."""
    path = manifest_path(ident, comp, src)
    try:
        with open(path) as f:
            was = json.load(f)["entries"]
    except (OSError, ValueError, KeyError, TypeError):
        was = []
    entries = [{"key": key, "deps": deps, "root": root, "absent": absent}] + [e for e in was if e.get("deps") != deps]
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = f"{path}.{os.getpid()}.{threading.get_ident()}"
    with open(tmp, "w") as f:
        f.write(json.dumps({"entries": entries[:ENTRIES]}))
    try:
        memo.port.replace(tmp, path)   # Windows: another reads it meanwhile
    except PermissionError:
        # Held past replace()'s tries (Windows: other compiles reading it,
        # the virus scanner): the manifest only saves a preprocessing, so
        # this one is not remembered and the compile goes on.
        os.remove(tmp)


def shas(paths, pids=None, cwd=None):
    """{path: sha256} of the files, by sha256sum, a process of its own whose
    id joins pids, so a traced step counts its reads as the compiler's;
    a file that is not there is left out. Served, here, each by its stat."""
    if not paths:
        return {}
    if SERVED:
        where = cwd or os.getcwd()
        return {p: h for p in paths if (h := file_hash(os.path.join(where, p)))}
    if memo.port.WINDOWS and pids is None:
        # Windows has no server: untraced (a build), here, each file by its
        # stat (memo.file_sha, remembered in the store across processes).
        # A sha256sum for each of --many's sixty programs, each over the
        # same few hundred headers, was half a warm build's 35 s; and
        # then a stat of each, again for each program (136,000 of 3,095
        # files, 4 s of a build with nothing to do): once a process, as
        # _hashed keeps them below, since a build's files hold still. One
        # thread at a time: --many's programs start together, and each
        # stat'ed every file before any had kept one.
        where, got = cwd or os.getcwd(), {}
        root = memo.port.slashed(os.path.realpath(where))
        with _hashed_lock:
            for p in paths:
                sha = _hashed.get((root, p))
                if sha is None:
                    try:
                        sha = _hashed[(root, p)] = memo.file_sha(os.path.join(where, p))
                    except OSError:
                        continue
                got[p] = sha
        return got
    root = memo.port.slashed(os.path.realpath(cwd or os.getcwd()))
    have = {p: _hashed[(root, p)] for p in paths if (root, p) in _hashed}
    paths = [p for p in paths if p not in have]
    if not paths:
        return have
    out = ""
    for some in batches(paths):
        p = subprocess.Popen(["sha256sum", "--", *some], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                             text=True, cwd=cwd)
        if pids is not None:
            pids.append(p.pid)
        out += p.communicate()[0]
    got = dict(have)
    for line in out.splitlines():
        # "SHA  PATH", or "SHA *PATH" (binary mode: Git Bash's sha256sum on Windows)
        sha, path = line[:64], line[64:].lstrip(" ").removeprefix("*")
        got[path] = sha
        _hashed[(root, path)] = sha   # a file's bytes do not change within one build
    return got


def batches(paths):
    """paths in one command line; on Windows, in as many as keep each under
    its 32,767 characters."""
    if not memo.port.WINDOWS:
        yield paths
        return
    some, n = [], 0
    for p in paths:
        if some and n + len(p) + 3 > 30000:
            yield some
            some, n = [], 0
        some.append(p)
        n += len(p) + 3
    if some:
        yield some


_hashed = {}       # (worktree, path): sha256, for the life of this process (--many)
_hashed_lock = threading.Lock()
_known = {}        # served: full path: (its stat, sha256), from compile to compile
_learned = {}      # what this worker added to it, which goes back to the server
_now = {}          # a worker's: full path: sha256, for its one command


def file_hash(full):
    """The sha256 of a file, served: again only when its stat moved. One
    changed in the last two seconds is not remembered, since a write in the
    same tick of the clock would keep its stat."""
    if full in _now:            # once a compile command: a build's files hold still meanwhile
        return _now[full]
    try:
        st = os.stat(full)
    except OSError:
        return None
    k = memo.stat_key(st)
    was = _known.get(full)
    if was and was[0] == k:
        _now[full] = was[1]
        return was[1]
    try:
        with open(full, "rb") as f:
            sha = hashlib.file_digest(f, "sha256").hexdigest()
    except OSError:
        return None
    if time.time() - st.st_mtime > 2:
        _known[full] = _learned[full] = (k, sha)
    _now[full] = sha
    return sha


def read_by(text, msys=None):
    """The files a preprocessed text says it read (its line markers); an
    MSYS2 compiler's own (msys: its root) as Windows spells them."""
    return sorted({memo.port.from_msys(m.decode(errors="replace"), msys) for m in MARKER.findall(text)})


MARKER = re.compile(rb'^# \d+ "([^"<][^"]*)"', re.M)   # read_by's: a line marker, its file


# -dI writes the expanded spelling of each include, even when a guard skips
# its contents. -v supplies the driver's actual quote and angle search paths.
DIRECTIVE = re.compile(rb'^#(?:\s*\d+ "([^"]+)"|include(_next)? (["<])([^">]+)[">])', re.M)


@functools.cache
def candidate_exists(cwd, path):
    # One compile command per worker. The many sources of a build share
    # both their system include paths and their missing local headers.
    return os.path.exists(os.path.join(cwd, path))


def absent_headers(text, diagnostics, cwd, msys=None):
    quote, angle, search = [], [], None
    win = functools.partial(memo.port.from_msys, root=msys)   # an MSYS2 compiler's paths, as Windows spells them
    absent = set()
    for line in os.fsdecode(diagnostics).splitlines():
        if line == '#include "..." search starts here:':
            search = quote
        elif line == '#include <...> search starts here:':
            search = angle
        elif line == "End of search list.":
            break
        elif line.startswith('ignoring nonexistent directory "'):
            absent.add(win(line.split('"')[1]))   # a new -I directory may shadow any header
        elif search is not None and line.startswith(" "):
            search.append(win(line.strip()))
    else:
        return None     # unknown driver output: only the preprocessed cache is safe
    parent = ""
    for marker, after, delimiter, name in DIRECTIVE.findall(text):
        if marker:
            parent = os.path.dirname(win(os.fsdecode(marker)))
            continue
        dirs = ([parent, *quote] if delimiter == b'"' else []) + angle
        for directory in dirs:
            candidate = os.path.join(directory, os.fsdecode(name))
            if os.path.isfile(os.path.join(cwd, candidate)):
                if after:     # include_next starts later in this same search list
                    continue
                break
            absent.add(candidate)
    return sorted(absent)


def compile_one(exe, ident, comp, src, pids=None, env=None, cwd=None, known=None, look=False):
    """(object path in the store, what the compiler said, ok). pids: a list
    the compilers' process ids are added to (a traced step's report).
    Direct, without preprocessing, when every file the last preprocessing
    of src read is as it was (known: their sha256s, from shas())."""
    env = memo.port.compiler_env(exe, env, comp)     # an MSYS2 compiler's DLLs (Windows); else as given
    root, key = memo.port.slashed(os.path.realpath(cwd or os.getcwd())), None
    entries = manifest(ident, comp, src, root)
    if known is None:
        known = shas(sorted({p for e in entries for p in e["deps"]}), pids, cwd)
    for e in entries:
        if all(known.get(p) == sha for p, sha in e["deps"].items()) and not any(
                candidate_exists(root, p) for p in e["absent"]):
            key = e["key"]
            break
    if key is None and look:
        return None             # only looking: it must be preprocessed
    if key is None:
        pre = subprocess.Popen([exe] + comp + ["-E", "-dI", "-v", src], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env,
                               cwd=cwd)
        if pids is not None:
            pids.append(pre.pid)
        out, err = pre.communicate()
        if pre.returncode:
            return None, err.decode(errors="replace"), False
        msys = memo.port.msys_root(exe)
        h = hashlib.sha256()
        for part in (ident, json.dumps(compiling(comp)), src):
            h.update(part.encode())
            h.update(b"\0")
        h.update(out)
        key = h.hexdigest()
        deps = read_by(out, msys)
        got = shas(deps, pids, cwd)
        if len(got) == len(deps):
            absent = absent_headers(out, err, root, msys)
            # GCC does not emit a -dI directive for a forced include, or
            # the includes scanned only for macros. Keep preprocessing those.
            if absent is not None and not any(a.startswith(("-include", "-imacros")) for a in comp):
                remember(ident, comp, src, root, key, got, absent)
    obj = os.path.join(CACHE, key[:2], key + ".o")
    if os.path.exists(obj):
        try:
            os.utime(obj)       # used: memo.prune() keeps it
            os.utime(obj[:-2] + ".err")
            with open(obj[:-2] + ".err") as f:
                return obj, f.read(), True
        except OSError:
            pass                # pruned meanwhile: compile it again
    if look:
        return None
    os.makedirs(os.path.dirname(obj), exist_ok=True)
    # Harnesses built side by side share their objects: the first to need
    # one compiles it, and the rest wait for it rather than compile it too.
    with os.fdopen(os.open(obj[:-2] + ".lock", os.O_RDWR | os.O_CREAT, 0o666), "r+") as lock:
        if not take_lock(lock):
            return compile_now(exe, comp, src, obj, pids, env, cwd)     # main's own, not behind a branch's
        try:
            if os.path.exists(obj):
                try:
                    with open(obj[:-2] + ".err") as f:
                        return obj, f.read(), True
                except OSError:
                    pass
            return compile_now(exe, comp, src, obj, pids, env, cwd)
        finally:
            say_holder(lock, "")


def mains():
    """Whether this compile is main's own work (the game's share's mains(),
    check/share.py, by the client's environment, which a served worker has)."""
    mains_ = getattr(memo.share, "mains", None)
    return bool(mains_ and mains_())


def say_holder(lock, who):
    try:
        lock.seek(0)
        lock.truncate()
        lock.write(who)
        lock.flush()
    except OSError:
        pass


def take_lock(lock):
    """An object's lock, taken to compile it; False when it is held and this
    is main's own work and the holder is not: then main compiles the object
    itself, beside the other (the same bytes, put in place whole by each).
    The store is the machine's, so the first to need an object may be a
    branch's check that merged main as main's check began: its compile runs
    at a branch's weight, in the work slice main's check holds to a few
    processors (the share's first()), and main's check stood behind it,
    nothing of its own runnable, for the seconds that took.
    The holder says who it is in the lock's file, and unsays it."""
    port = memo.port   # check/port.py: a lock on Linux and Windows alike
    try:
        port.flock(lock, port.LOCK_EX | port.LOCK_NB)
    except BlockingIOError:
        if mains():
            try:
                lock.seek(0)
                held_by = lock.read(8)
            except OSError:
                held_by = ""
            if not held_by.startswith("main"):
                return False
        port.flock(lock, port.LOCK_EX)
    say_holder(lock, "main\n" if mains() else "branch\n")
    return True


def look(exe, ident, comp, src, known):
    """src's object if the store holds it, else None; once a process
    (--many's harnesses share the core's files)."""
    k = (exe, ident, tuple(comp), src, os.getcwd())
    if k not in _looked:
        with _look_locks.setdefault(k, threading.Lock()):     # --many's threads: one looks, the rest wait for it
            if k not in _looked:
                r = compile_one(exe, ident, comp, src, known=known, look=True)
                if not r:
                    return None
                _looked[k] = r
    return _looked[k]


_looked, _look_locks = {}, {}
_once, _once_lock = {}, threading.Lock()


def once(key, make):
    """make()'s result for key, made once a process: --many's harnesses
    share the core's files, and each was looked up once a harness. A
    failure is not kept."""
    with _once_lock:
        got = _once.get(key)
        if got is None:
            got = _once[key] = concurrent.futures.Future()
            mine = True
        else:
            mine = False
    if not mine:
        return got.result()
    r = make()
    if not r[2]:
        with _once_lock:
            _once.pop(key, None)
    got.set_result(r)
    return r


def compile_now(exe, comp, src, obj, pids, env, cwd):
    tmp = f"{obj}.{os.getpid()}.{threading.get_ident()}"
    p = subprocess.Popen([exe] + comp + ["-c", src, "-o", tmp], stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE, text=True, env=env, cwd=cwd)
    if pids is not None:
        pids.append(p.pid)
    _, err = p.communicate()
    if p.returncode:
        if os.path.exists(tmp):
            os.remove(tmp)
        return None, err, False
    with open(tmp + ".err", "w") as f:      # whole, then in place: two may compile one object (take_lock)
        f.write(err)
    memo.port.replace(tmp + ".err", obj[:-2] + ".err")
    memo.port.replace(tmp, obj)    # Windows: refused while a link reads the one there
    return obj, err, True


def covers(args, only, exe=None):
    """Whether a program linked from these arguments gets its functions in
    sections of their own and check/memo/cover.c (check/memo/ran.py): a
    program run on the machine, linked here; never one linked without the
    C library, which is what ships (compiled -ffreestanding is no bar: the
    harnesses compile the core as LINUX.COM does, to share its objects,
    and link the C library); and never one linked with objects given ready-made
    (.o, .a: a shipped executable's core), whose functions no
    source here names, so the code a run entered there would be no part of
    its key, and a change to them alone would leave its step kept. Such a
    program is an input by its bytes. On Windows, only a program of MSYS2's
    gcc (Cygwin's: a game's harnesses there), which cover.c
    knows; every other there is an input by its bytes."""
    if memo.port.WINDOWS and not memo.port.msys_root(exe):
        return False
    return not only and not any(a in ("-nostdlib", "-nostartfiles", "-static", "-s",
                                      "-shared", "-r") or a.endswith((".o", ".a")) for a in args)


# Each function in a section of its own, and each datum. Not the data on
# Windows: gcc for a PE puts each zeroed datum in a .data$ section, bytes in
# the file (79 MB harnesses), so there a datum is followed by its object's
# whole .data, .bss or .rdata, which a change to any of it changes.
SECTIONS = ["-ffunction-sections"] if memo.port.WINDOWS else ["-ffunction-sections", "-fdata-sections"]
COVER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "cover.c")


def cover_object(exe, ident, env=None):
    """check/memo/cover.c compiled by this compiler: (object, what it said, ok)."""
    slice_ = getattr(memo.share, "NAME", None)     # where a harness run by hand moves itself (cover.c)
    # As its bytes, never a string in quotes: Windows' programs and an
    # MSYS2 one read a quote in a command line differently, and MSYS2's gcc
    # took -DX=\"...\" and all after it for one argument ("no input files").
    name = [f"-DFLOP_SLICE_CHARS={','.join(str(b) for b in slice_.encode())}"] if slice_ else []
    return compile_one(exe, ident, ["-O2", "-w"] + SECTIONS + name,
                       os.path.relpath(COVER, memo.ROOT), None, env, memo.ROOT)


def link_word(ident, link, cover, out):
    """What names a program's link, all but its objects: the compiler, the
    arguments (each source a slot), cover.c's object."""
    words = [a if isinstance(a, str) else f"#{a}" for a in link]
    return hashlib.sha256(json.dumps([ident, words, os.path.basename(cover or "")]).encode()).hexdigest()[:32]


def wrapped(objs):
    """The names a program is linked with --wrap= for."""
    return list(WRAPS) if WRAPS and any(wraps(o) for o in objs) else []


def main(args=None):
    """One program, as cc's arguments; or with --many, several, separated
    by "::", built side by side in this one process: a build's harnesses
    share its interpreter, its compilers' identities and the hashes of the
    headers they all include."""
    args = sys.argv[1:] if args is None else args
    if args[:1] == ["--serve"]:
        return serve(args[1])
    if args[:1] != ["--many"]:
        return build(args)
    if len(args) == 2 and args[1].startswith("@"):     # --many @FILE: its words, one a line
        with open(args[1][1:]) as f:
            args = args[:1] + [w for w in f.read().split("\n") if w]
    progs, cur = [], []
    for a in args[1:] + ["::"]:
        if a == "::":
            if cur:
                progs.append(cur)
            cur = []
        else:
            cur.append(a)
    with concurrent.futures.ThreadPoolExecutor(max_workers=len(progs) or 1) as pool:
        codes = list(pool.map(build, progs))
    return max(codes) if codes else 0


def build(args):
    into = None
    if args[:1] == ["--into"]:
        into, args = args[1], args[2:]
    if not args:
        sys.exit(__doc__.split("\n\n")[1])
    compiler, args = args[0], args[1:]
    sources, comp, link, out, only = split(args)
    if not sources:     # nothing to compile: the compiler as it is
        return subprocess.run([compiler] + args, env=memo.port.compiler_env(which(compiler), None, args)).returncode
    exe = which(compiler)
    ident = identity(compiler)
    cover = covers(args, only, exe)
    if cover:
        comp = comp + [f for f in SECTIONS if f not in comp]
        link = [a for a in link] + [f for f in SECTIONS if f not in link]
    report = {} if os.environ.get("FLOP_READS") and cover else None
    # Every file the last preprocessing of each source read, hashed at once
    # by one process: a source none of whose files changed is not
    # preprocessed again (compile_one).
    deps, hashers = set(), [] if report is not None else None
    root = memo.port.slashed(os.path.realpath(os.getcwd()))
    for s in sources if not SERVED or report is not None else ():
        for e in manifest(ident, comp, s, root):
            deps.update(e["deps"])
    # Served, each file's hash is kept by its stat, and a source --many's
    # programs share is looked up once (once()): each source asks for its own.
    known = None if SERVED and report is None else shas(sorted(deps), hashers)
    # What the store holds, looked up in order, on this thread; only what
    # must be preprocessed or compiled goes to the threads, side by side.
    held = {} if report is not None else {s: r for s in sources if (r := look(exe, ident, comp, s, known))}
    with concurrent.futures.ThreadPoolExecutor(max_workers=min(os.cpu_count() or 4,
                                                               len(sources) - len(held)) or 1) as pool:
        def one(s):
            if s in held:
                return held[s]
            pids = list(hashers) if report is not None else None
            if pids is None:    # untraced: one lookup a file for all of --many's programs
                return once((exe, ident, tuple(comp), s, os.getcwd()),
                            lambda: compile_one(exe, ident, comp, s, known=known))
            r = compile_one(exe, ident, comp, s, pids, known=known)
            if pids is not None:
                report[s] = pids
            return r
        done = list(pool.map(one, sources))
    ok = True
    for (obj, said, good) in done:
        sys.stderr.write(said)
        ok &= good
    if not ok:
        return 1
    objs = [obj for obj, _, _ in done]
    if only:
        if into:
            names = [os.path.join(into, os.path.basename(s)[:-2] + ".o") for s in sources]
        elif out and len(sources) == 1:
            names = [out]
        elif out:
            sys.exit("check/memo/cc: -c and -o with more than one file")
        else:
            names = [os.path.basename(s)[:-2] + ".o" for s in sources]
        for obj, name in zip(objs, names):
            if os.path.exists(name):
                os.remove(name)     # never write through a link into the store
            memo.copy(obj, name)
        return 0
    cmd = [compiler] + [objs[a] if isinstance(a, int) else a for a in link]
    wrap = wrapped(objs)
    if wrap:
        cmd.append("-Wl," + ",".join(f"--wrap={w}" for w in wrap))
    if not cover and memo.port.WINDOWS and not only:
        return link_once(cmd, exe, ident, link, sources, objs, out, wrap)
    if not cover:
        for side in (".code", ".cover"):   # a recipe of an earlier, covered link: it describes this program no more
            try:
                os.remove((out or "a.out") + side)
            except OSError:
                pass
        return subprocess.run(cmd, env=memo.port.compiler_env(exe, None, cmd)).returncode
    cobj, said, good = cover_object(exe, ident)
    sys.stderr.write(said)
    if not good:
        return 1
    target = program_file(out or "a.out")
    if report is None and linked(target, sources, objs, link_word(ident, link, cobj, out), wrap,
                                 link_files(link)):
        return 0                    # the program on disk is this very link: its objects, its arguments
    import tempfile
    fd, mapfile = tempfile.mkstemp(prefix="cc-", suffix=".map")
    os.close(fd)
    try:
        cmd = cmd + [cobj, f"-Wl,-Map={mapfile}"]
        code = subprocess.run(cmd, env=memo.port.compiler_env(exe, None, cmd)).returncode
        if code:
            return code
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import ran
        base = ran.image_base(target) if memo.port.WINDOWS else 0
        side = {"sha256": memo.file_sha(os.path.abspath(target)), "compiler": compiler, "comp": comp,
                "objs": [[s, o] for s, o in zip(sources, objs)], "link": link_word(ident, link, cobj, out),
                "wrap": wrap, "files": link_files(link), "ranges": ran.read_map(mapfile, objs, base)}
    finally:
        os.remove(mapfile)
    with open(target + ".code.tmp", "w") as f:
        f.write(json.dumps(side, separators=(",", ":")))   # dumps: json.dump encodes in Python, ten times slower
    os.replace(target + ".code.tmp", target + ".code")
    with open(target + ".cover.tmp", "w") as f:     # where cover.c stops: our functions only
        f.write("".join(f"{r[0]:x}\n" for r in side["ranges"]))
    os.replace(target + ".cover.tmp", target + ".cover")
    if report is not None:
        with open(os.path.join(os.environ["FLOP_READS"], f"cc{os.getpid()}-{id(report)}"), "w") as f:
            f.write(json.dumps({"out": memo.port.slashed(os.path.abspath(target)),
                                "cwd": memo.port.slashed(os.getcwd()), "pids": report,
                       "link": [a if isinstance(a, str) else f"#{a}" for a in link]}))
    return 0


def program_file(target):
    """The file a link of target makes: target; on Windows target.exe when
    it has no extension, as gcc there names it (and cover.c and the tracer
    then name the program)."""
    if memo.port.WINDOWS and not os.path.splitext(os.path.basename(target))[1]:
        return target + ".exe"
    return target


def link_once(cmd, exe, ident, link, sources, objs, out, wrap):
    """Windows: a link that runs only when the program would differ, as a
    covered one does on Linux (linked()), by a recipe of its own beside it
    (target.made: its objects, its arguments, the files it read and the
    program's sha256): there is no coverage there, and every build relinked
    every harness, sixty programs of 2 MB, each scanned by Defender after,
    most of a warm build's minute. A gcc for Windows writes the program as
    TARGET.exe when TARGET has no extension: the recipe names the file made."""
    target = out or "a.out"
    word = link_word(ident, link, None, out)
    files = link_files(link)
    pairs = [[s, o] for s, o in zip(sources, objs)]

    def made():
        for name in (target, target + ".exe"):
            if os.path.isfile(name):
                return name
        return None
    try:
        if os.environ.get("FLOP_TRACED"):
            # Inside a traced step (a subject), never: an old output that
            # decided what a step does would be an input of it, and the
            # step unkept once the recipe changed (memo.read_log). Linux's
            # linked() is not asked there either. The check's build is untraced.
            raise OSError
        with open(target + ".made") as f:
            side = json.load(f)
        have = made()
        if (have and side.get("link") == word and side.get("wrap") == wrap and side.get("files") == files
                and side.get("objs") == pairs and side.get("file") == have
                and side.get("sha256") == memo.file_sha(os.path.abspath(have))):
            return 0
    except (OSError, ValueError):
        pass
    try:
        os.remove(target + ".made")
    except OSError:
        pass
    code = subprocess.run(cmd, env=memo.port.compiler_env(exe, None, cmd)).returncode
    have = made()
    if code or not have:
        return code
    # Written in place, not renamed over: the store's tracer counts a file a
    # step opens to write as what it made, and a rename as nothing, which
    # left the recipe it read first "changed while the step ran", unkept.
    with open(target + ".made", "w") as f:
        f.write(json.dumps({"link": word, "wrap": wrap, "files": files, "objs": pairs, "file": have,
                            "sha256": memo.file_sha(os.path.abspath(have))}))
    return 0


def link_files(link):
    """{path: sha256} of every file the link reads besides its sources'
    objects: the objects, archives and linker scripts given ready-made
    (a shipped executable's core objects, which a harness may be linked
    with). Their paths stay when their bytes change."""
    out, i = {}, 0
    while i < len(link):
        a = link[i]
        path = link[i + 1] if a == "-T" and i + 1 < len(link) else a
        i += 2 if a == "-T" else 1
        if isinstance(path, str) and not path.startswith("-") and os.path.isfile(path):
            out[path] = memo.file_sha(os.path.abspath(path))
    return out


def linked(target, sources, objs, word, wrap, files):
    """Whether target is already what this link would make: its recipe
    (target.code, written by the link that made it) names the same objects,
    the same arguments (word) and wraps, the same bytes in every file the
    link reads besides them (files: an object given ready-made keeps its
    path when it changes, and a link skipped on its path alone kept a stale
    program, which a check then compared), and the program is the one it
    describes, by its sha256. A build with nothing to compile then links
    nothing: a kept test build relinked its twenty harnesses every time."""
    try:
        with open(target + ".code") as f:
            side = json.load(f)
        return (side.get("link") == word and side.get("wrap") == wrap and side.get("files") == files
                and side.get("objs") == [[s, o] for s, o in zip(sources, objs)]
                and os.path.exists(target + ".cover")
                and side.get("sha256") == memo.file_sha(os.path.abspath(target)))
    except (OSError, ValueError):
        return False


def wraps(obj):
    """Whether an object asks to see the core's reads of the data: it
    defines __wrap_ and the first of DATA_WRAPS. Once a process: an object
    in the store never changes."""
    if obj not in _wraps:
        with _wraps_lock:       # --many's programs share most objects: each read once
            if obj not in _wraps:
                with open(obj, "rb") as f:
                    _wraps[obj] = b"__wrap_" + WRAPS[0].encode() in f.read()
    return _wraps[obj]


_wraps, _wraps_lock = {}, threading.Lock()
# The core's functions that read the data file, which a harness that says
# what of it it read wraps (the game's check module's DATA_WRAPS).
WRAPS = tuple(memo.flopgame.hook("DATA_WRAPS", ()))


# ---------------------------------------------------------------- the server

IDLE = 600          # seconds without a compile, and the server goes


def serve(name):
    """check/memo/cc's server, on the abstract socket name (check/memo/
    client.c names it by this code's files and the store, and starts it in
    the game's slice, FLOP_SLICE): for each compile, a worker forked from this warm process,
    with the client's standard files, directory and environment, in the
    client's own cgroup, so it runs at the weight of whatever asked for it.
    Forked, so each is as the command was; one thread here, so the fork is
    safe. A worker sends back the hashes it learned. It goes after IDLE
    seconds without a compile."""
    import select
    import socket
    import struct
    global SERVED
    SERVED = True
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    try:
        s.bind("\0" + name)
    except OSError:
        return 0                # another serves it
    s.listen(128)
    os.chdir("/")               # stands in no worktree, which may be removed
    kids, last = {}, time.monotonic()   # a worker's pipe: what it sent so far
    while True:
        ready, _, _ = select.select([s, *kids], [], [], 30)
        while True:             # reap the workers
            try:
                if os.waitpid(-1, os.WNOHANG)[0] == 0:
                    break
            except ChildProcessError:
                break
        for r in ready:
            if r is s:
                last = time.monotonic()
                try:
                    conn, _ = s.accept()
                except OSError:
                    continue
                rd = take(conn, s, kids, socket, struct)
                if rd is not None:
                    kids[rd] = []
                continue
            chunk = os.read(r, 1 << 16)
            if chunk:
                kids[r].append(chunk)
                continue
            os.close(r)
            try:
                for full, k, sha in json.loads(b"".join(kids.pop(r)) or b"[]"):
                    _known[full] = (k, sha)
            except (ValueError, TypeError):
                pass
        if not kids and time.monotonic() - last > IDLE:
            return 0


def take(conn, s, kids, socket, struct):
    """A client's request, handed to a worker: the worker's pipe, or None.
    Only from this user: an abstract socket is open to all."""
    fds = []
    try:
        pid, uid, _ = struct.unpack("3i", conn.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED,
                                                          struct.calcsize("3i")))
        if uid != os.getuid():
            raise OSError("another user")
        conn.settimeout(10)
        msg, fds, _, _ = socket.recv_fds(conn, 1 << 16, 3)
        while len(msg) < 4 or len(msg) < 4 + struct.unpack("<I", msg[:4])[0]:
            more = conn.recv(1 << 16)
            if not more:
                raise OSError("cut short")
            msg += more
        if len(fds) != 3:
            raise OSError("no standard files")
        conn.settimeout(None)
    except OSError:
        for fd in fds:
            os.close(fd)
        conn.close()
        return None
    rd, wr = os.pipe()
    child = os.fork()
    if child == 0:
        code = 1
        try:
            os.close(rd)
            s.close()
            for k in kids:
                os.close(k)
            code = work(conn, fds, msg[4:], pid, wr, socket, struct)
        except BaseException:
            import traceback
            traceback.print_exc()
        finally:
            os._exit(code)
    os.close(wr)
    conn.close()
    for fd in fds:
        os.close(fd)
    return rd


def work(conn, fds, payload, peer, wr, socket, struct):
    """One compile, in a worker: as the command would have run it."""
    import signal
    os.setpgid(0, 0)            # its compilers with it, to go with it
    try:                        # into the client's cgroup: its weight, its turn
        with open(f"/proc/{peer}/cgroup") as f:
            group = f.read().split("::", 1)[1].strip()
        with open(f"/sys/fs/cgroup{group}/cgroup.procs", "w") as f:
            f.write(str(os.getpid()))
    except (OSError, IndexError):
        pass
    for i, fd in enumerate(fds):
        os.dup2(fd, i)
        os.close(fd)
    parts = [os.fsdecode(p) for p in payload.split(b"\0")]
    cwd, n = parts[0], int(parts[1])
    args = parts[2:2 + n]
    env = dict(e.split("=", 1) for e in parts[2 + n:] if "=" in e)
    os.chdir(cwd)
    os.environ.clear()
    os.environ.update(env)
    done = threading.Event()

    def watch():                # the client gone (killed, timed out): so is this compile
        try:
            conn.recv(1)
        except OSError:
            pass
        if not done.is_set():
            os.killpg(0, signal.SIGKILL)
    threading.Thread(target=watch, daemon=True).start()
    try:
        code = main(args)
    except SystemExit as e:
        code = e.code if isinstance(e.code, int) else (1 if e.code else 0)
        if e.code and not isinstance(e.code, int):
            print(e.code, file=sys.stderr)
    sys.stdout.flush()
    sys.stderr.flush()
    code = 128 - code if code < 0 else min(code, 255)
    done.set()
    try:
        conn.sendall(struct.pack("<i", code))
    except OSError:
        pass
    with os.fdopen(wr, "wb") as f:
        f.write(json.dumps([[full, k, sha] for full, (k, sha) in _learned.items()]).encode())
    return 0


if __name__ == "__main__":
    sys.exit(main())
