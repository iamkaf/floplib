#!/usr/bin/env python3
"""check/memo/memo.py: keep what a step did, by the files it read.

A step is a command run from the repo root: a build script, a subject of
the check. The game and its tools are deterministic, so what a step does is
a function of exactly what it reads. check/memo/trace runs it and writes
down every path it looked at; a step that ends with 0 is kept as an entry:

    inputs   each path it looked at before it wrote it, and what was there
             (a file's sha256, a directory's names, a link's target, or
             nothing at all)
    outputs  what it left at each path it wrote under the repo, the files'
             bytes in the blob store
    said     what it printed

Next time, the step is looked up: an entry whose every input is as it was
is the step's result, so its outputs are put back and what it said is said
again, and the step does not run. One input that differs, and it runs.
Only a step that passed is kept; a failure always runs again.

Everything lives in one store for the whole machine, shared by every
worktree of every game ($FLOP_STORE, else ~/.cache/floplib/store): paths under the repo are
kept from its root, so one worktree's entry serves another's. A step run
inside a traced step (FLOP_TRACED) is looked up the same way, and on a
hit shows its inputs to the tracer outside it, so the outer step records
them; on a miss it just runs.

On Windows (check/port.py) a path is spelt as on Linux, with "/" (C:/...),
so an entry's paths and keys are the same whichever system made them: a
step's key holds the PATH it is given here, and port.real_env() gives it
the system's own; trace-windows.c records what check/memo/trace.c
does, in the same log. Standard library only."""

import glob
import hashlib
import json
import os
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
CHECK = os.path.dirname(HERE)  # floplib's check/
if CHECK not in sys.path:
    sys.path.insert(1, CHECK)
sys.dont_write_bytecode = True  # no __pycache__ in the tree, which a step would read and write
import flopgame  # noqa: E402  check/flopgame.py: the game's root, its manifest and its hooks
import port  # noqa: E402  check/port.py: what Linux and Windows do differently
share = flopgame.share()        # the machine's share the game's work runs in (check/share.py): a step runs in its turn
HERE = port.slashed(HERE)
ROOT = flopgame.ROOT
MACHINE = port.slashed(os.path.join(os.environ.get("XDG_CACHE_HOME") or os.path.expanduser("~/.cache"), "floplib", "store"))
STORE = port.slashed(os.environ.get("FLOP_STORE") or MACHINE)
KEEP = 160          # entries kept per step, across every worktree: older ones go (at 64 every quick
                    # subject sat at the cap with twenty lanes, and a lane's own entries went)
ENTRY_DAYS = 3      # an entry no lookup has used this long goes (prune)
OBJECT_DAYS = 14    # a compiled object unused this long goes (check/memo/cc)
CAP = float(os.environ.get("FLOP_STORE_GB") or 10) * 1e9   # the store's size, kept: least recently used goes
                    # (16 GB until 18 Nov, when kaffe's /home ran out: 10 holds every worktree's compiled core)
# floplib's programs, which its packer builds once and keeps by a hash of
# their sources (game/floplib/pack/member.py): the store's own, in all but place.
FLOPLIB = port.slashed(os.environ.get("FLOPLIB_BIN") or os.path.join(
    os.environ.get("XDG_CACHE_HOME") or os.path.expanduser("~/.cache"), "floplib", "bin"))
SKIP = tuple(dict.fromkeys(("/proc/", "/sys/", "/dev/", STORE.rstrip("/") + "/", FLOPLIB.rstrip("/") + "/",
                            port.slashed(os.path.realpath(STORE)).rstrip("/") + "/")))   # the store may be a link
# Read by a step but no part of what it does: Python's cache of a module it
# also reads the source of; what the game says no step can depend on (its
# check module's IGNORE_UNDER: say, pictures git ignores, which no step
# that a check runs from a clean copy can read); and the store's and the
# share's own code, which a step inside a step runs: they decide whether
# and when a step runs, never what it does, and a check from an empty
# store, which keeps nothing, is their check. (Were they inputs, any
# change to them would run every step again in every worktree.)
def _from_root(path):
    path = port.slashed(os.path.abspath(path))
    return path[len(ROOT) + 1:] if path.startswith(ROOT + "/") else path


IGNORE_UNDER = tuple(flopgame.hook("IGNORE_UNDER", ()))
IGNORE_FILES = tuple(dict.fromkeys((_from_root(os.path.join(HERE, "memo.py")), _from_root(share.__file__),
                                    _from_root(os.path.join(CHECK, "flopgame.py")),
                                    *flopgame.hook("IGNORE_FILES", ()))))
# What a step sees of the environment, besides what its caller gives it.
# Every name here is part of the step's key; nothing else gets through.
PATH = "/usr/bin:/bin"
# Given to every step as it starts, and no part of its key: no session bus
# for anything it runs (the game's share, check/share.py), the user's kept for busctl.
NO_BUS = {"DBUS_SESSION_BUS_ADDRESS": "disabled:",
          "FLOP_USER_BUS": os.environ.get("FLOP_USER_BUS", "")}
PASS = ("HOME", "LANG", "LC_ALL", "LC_CTYPE", "TMPDIR", "FLOP_STORE")


def git_dir():
    """The repository's common git directory, which every worktree shares,
    or "" outside one: found by reading, as git finds it (ROOT's .git or
    the nearest above it, a clean copy's; a worktree's names its own
    directory, whose commondir names this one), and never by asking git. A
    step that asks (git rev-parse --git-common-dir) reads its worktree's
    HEAD on the way, which every commit and every checkout rewrites, and
    its .git file, which no two worktrees share: the pack did, for where
    its portraits and fits are kept, and so was kept nowhere and ran again
    after every landing, every subject of main's check waiting behind it
    (2.3 s on a quiet machine, 5 to 18 with twenty lanes; 20 Nov). A step
    inside a step takes the word it was given."""
    if "FLOP_GIT" in os.environ:
        return os.environ["FLOP_GIT"]
    d = ROOT
    while True:
        p = os.path.join(d, ".git")
        if os.path.isdir(p):
            return p
        try:
            with open(p) as f:
                own = os.path.normpath(os.path.join(d, f.read().split("gitdir:", 1)[1].strip()))
            try:
                with open(os.path.join(own, "commondir")) as f:
                    return os.path.normpath(os.path.join(own, f.read().strip()))
            except OSError:
                return own
        except (OSError, IndexError):
            pass
        if os.path.dirname(d) == d:
            return ""
        d = os.path.dirname(d)


# Given to every step as it starts too, and no part of its key: where the
# repository's git directory is (git_dir), for what a step keeps there by
# its own hash of what made it (a packer's store of what it drew). It says
# where a kept result lies, never what the step makes. And git without the
# machine's own hooks (a core.hooksPath, a shell and a git at every
# commit, ref moved and checkout: 150 ms a commit, 45 a ref, 12 and 5
# without): a step that makes a repository of its own and commits in it
# tests the game's tools, never the machine's hooks. One of Pinion's paid
# it in half its processor.
GIVEN = dict(NO_BUS, FLOP_GIT=git_dir(),
             GIT_CONFIG_COUNT="1", GIT_CONFIG_KEY_0="core.hooksPath", GIT_CONFIG_VALUE_0=os.devnull)
# And which game it is, where the caller named it (check/flopgame.py), and
# the share's slice and code, which the store's compiler client keeps its
# server by (check/memo/client.c): where a step runs, never what it does.
GIVEN.update({k: os.environ[k] for k in ("FLOP_ROOT", "FLOP_MANIFEST") if os.environ.get(k)})
if getattr(share, "NAME", None):
    GIVEN.setdefault("FLOP_SLICE", os.environ.get("FLOP_SLICE") or share.NAME)
if getattr(share, "__file__", None) and os.path.dirname(os.path.abspath(share.__file__)) != CHECK:
    GIVEN["FLOP_SHARE_FILE"] = os.environ["FLOP_SHARE_FILE"] = os.path.abspath(share.__file__)
FICLONE = 0x40049409  # btrfs and xfs: a copy that shares the blocks


def env(**extra):
    """The environment a step runs in: PATH fixed, a few names passed
    through, and the caller's."""
    e = {"PATH": PATH}
    e.update({k: os.environ[k] for k in PASS if k in os.environ})
    e.update({k: str(v) for k, v in extra.items() if v is not None})
    return e


# ---------------------------------------------------------------- the store

_local = threading.local()


def db():
    """The store's database: one connection a thread."""
    c = getattr(_local, "db", None)
    if c is None:
        os.makedirs(STORE, exist_ok=True)
        c = _local.db = sqlite3.connect(os.path.join(STORE, "memo.sqlite"), timeout=60,
                                        isolation_level=None)
        c.execute("PRAGMA journal_mode=WAL")
        c.execute("PRAGMA synchronous=NORMAL")
        c.executescript("""
            CREATE TABLE IF NOT EXISTS hashes (path TEXT PRIMARY KEY, stat TEXT, sha TEXT);
            CREATE TABLE IF NOT EXISTS entries (id INTEGER PRIMARY KEY, key TEXT, name TEXT,
                made REAL, used REAL, secs REAL, inputs TEXT, outputs TEXT, said TEXT);
            CREATE INDEX IF NOT EXISTS entries_key ON entries (key, used);
            CREATE TABLE IF NOT EXISTS hits (root TEXT, key TEXT, id INTEGER,
                PRIMARY KEY (root, key));
            CREATE TABLE IF NOT EXISTS kept (ref TEXT PRIMARY KEY, body TEXT);
        """)
        have = [r[1] for r in c.execute("PRAGMA table_info(entries)")]
        for col in ("cpu", "work"):
            if col not in have:
                try:
                    c.execute(f"ALTER TABLE entries ADD COLUMN {col} REAL")
                except sqlite3.OperationalError:
                    pass    # another process added it first
    return c


def blob_path(sha):
    return os.path.join(STORE, "blobs", sha[:2], sha)


def put_blob(path, sha):
    dst = blob_path(sha)
    if os.path.exists(dst):
        return
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    fd, tmp = tempfile.mkstemp(dir=os.path.dirname(dst))
    os.close(fd)
    copy(path, tmp)
    if not port.WINDOWS:        # read-only on Windows is a file nothing may remove
        os.chmod(tmp, 0o444)
    os.replace(tmp, dst)


def copy(src, dst):
    """dst gets src's bytes: sharing the blocks where the disk can."""
    if port.WINDOWS:
        # The system's copy, eight times Python's on Glass: a warm check's
        # builds copy some 300 objects (76 MB for wasm32's alone) out of
        # the store. Its time is now's, as a write's would be, not src's.
        import _winapi
        _winapi.CopyFile2(src, dst, 0)
        os.utime(dst)
        return
    with open(src, "rb") as s, open(dst, "wb") as d:
        if not port.WINDOWS:
            import fcntl
            try:
                fcntl.ioctl(d.fileno(), FICLONE, s.fileno())
                return
            except OSError:
                pass
        while chunk := s.read(1 << 20):
            d.write(chunk)


def stat_key(st):
    return f"{st.st_dev}:{st.st_ino}:{st.st_size}:{st.st_mtime_ns}:{st.st_ctime_ns}"


_sha = {}


def file_sha(path, st=None):
    """The sha256 of the file at path, remembered by its stat, so a file
    is read once until it changes."""
    st = st or os.stat(path)
    k = stat_key(st)
    if _sha.get(path, (None,))[0] == k:
        return _sha[path][1]
    row = db().execute("SELECT stat, sha FROM hashes WHERE path = ?", (path,)).fetchone()
    if row and row[0] == k:
        sha = row[1]
    else:
        h = hashlib.sha256()
        with open(path, "rb") as f:
            while chunk := f.read(1 << 20):
                h.update(chunk)
        sha = h.hexdigest()
        # A file changed in the same tick as its stat was taken could be
        # remembered wrong: only remember one that is a second old.
        if time.time_ns() - st.st_mtime_ns > 1_000_000_000:
            db().execute("INSERT OR REPLACE INTO hashes VALUES (?, ?, ?)", (path, k, sha))
    _sha[path] = (k, sha)
    return sha


def listing(path, touched=()):
    """A directory's names, but those the step itself had touched, as one
    hash: what the step found there, whatever it made or took away. "." in
    touched: the step made the directory itself, so none is no names."""
    try:
        names = os.listdir(path)
    except OSError:
        if "." not in touched:
            return "-"
        names = []
    return names_hash(n for n in names if n not in touched and not ours_ignored(path, n))


def names_hash(names):
    return hashlib.sha256("/".join(sorted(names)).encode("utf-8", "surrogateescape")).hexdigest()[:32]


def look(kind, path, was="", touched=()):
    """What is at path now, as an input records it: as was, a file kept by
    its size alone, records it."""
    if kind == "d":
        return listing(path, touched)
    try:
        st = os.lstat(path) if kind == "l" else os.stat(path)
    except OSError:
        return "-"
    if was.startswith("f"):
        import stat as S
        return f"f{st.st_size}" if S.S_ISREG(st.st_mode) else shape(kind, path, st)
    return shape(kind, path, st)


def shape(kind, path, st):
    import stat as S
    if S.S_ISDIR(st.st_mode):
        return "D"
    if S.S_ISLNK(st.st_mode):
        return "L" + os.readlink(path)
    if S.S_ISREG(st.st_mode):
        return "F" + file_sha(path, st)
    return f"O{S.S_IFMT(st.st_mode):o}"


# What a lookup found at each input, shared by every step this process looks
# up, so twenty subjects that read the same thousand files stat them once.
# forget() empties it whenever this process changes the tree.
_now = {}


def forget():
    _now.clear()
    _held.clear()
    _compiled.clear()


def to_store(path):
    """A path as an entry keeps it: from the repo's root when it is under it."""
    if path == ROOT or path.startswith(ROOT + "/"):
        return "@" + path[len(ROOT):]
    return path


def from_store(path):
    return ROOT + path[1:] if path.startswith("@") else path


# ---------------------------------------------------------------- the tracer

def tracer():
    """check/memo/trace, built into the store once for each version of its source.
    Windows: trace-windows.c, as the tracer and the DLL it puts into each
    process (tracer_windows)."""
    if port.WINDOWS:
        return tracer_windows()
    src = os.path.join(HERE, "trace.c")
    with open(src, "rb") as f:
        sha = hashlib.sha256(f.read()).hexdigest()[:16]
    exe = os.path.join(STORE, "bin", f"trace-{sha}")
    if not os.path.exists(exe):
        os.makedirs(os.path.dirname(exe), exist_ok=True)
        import threading
        tmp = f"{exe}.{os.getpid()}.{threading.get_ident()}"   # steps of one process build it side by side
        subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-o", tmp, src],
                       check=True)
        os.replace(tmp, exe)
    return exe


def tracer_windows():
    """STORE/bin/trace-SHA.exe and trace-SHA.dll beside it, from
    trace-windows.c, by the first C compiler of port.c_compiler(): gcc or
    clang (glass-toolchain's, or any on PATH)."""
    src = os.path.join(HERE, "trace-windows.c")
    with open(src, "rb") as f:
        sha = hashlib.sha256(f.read()).hexdigest()[:16]
    exe = os.path.join(STORE, "bin", f"trace-{sha}.exe")
    if os.path.exists(exe):
        return exe
    cc_ = port.c_compiler()
    if not cc_:
        raise RuntimeError("memo: no C compiler to build the tracer (gcc or clang on PATH, or in "
                           f"{port.TOOLCHAIN}): check/memo/trace-windows.c")
    os.makedirs(os.path.dirname(exe), exist_ok=True)
    tmp = f"{exe[:-4]}.{os.getpid()}.{threading.get_ident()}"
    flags = ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror"]
    e = dict(os.environ, PATH=port.system_path())
    subprocess.run([cc_, *flags, "-shared", "-DFLOP_DLL", "-o", tmp + ".dll", src], check=True, env=e)
    subprocess.run([cc_, *flags, "-o", tmp + ".exe", src, "-lshell32"], check=True, env=e)
    os.replace(tmp + ".dll", exe[:-4] + ".dll")     # the DLL first: the tracer's being there says both are
    os.replace(tmp + ".exe", exe)
    for leftover in glob.glob(tmp + ".*"):           # clang's .lib and .exp beside a DLL
        os.remove(leftover)
    return exe


def traced():
    return bool(os.environ.get("FLOP_TRACED"))


# ---------------------------------------------------------------- a step

class Step:
    """One step: name says what it is, argv and env how it runs. Its key is
    all three; the environment is exactly env (see env())."""

    def __init__(self, name, argv, env, fresh=False):
        self.name, self.argv, self.env, self.fresh = name, list(argv), dict(env), fresh
        self.key = hashlib.sha256(json.dumps([name, self.argv, sorted(self.env.items())])
                                  .encode()).hexdigest()
        self.entry = None       # (id, secs, outputs, said) of the entry that holds
        self.why = None         # why it must run, when it must
        self.log = None
        self.reads = None       # where each process says what of a data file it used
        self.last = None        # how long the newest entry's run took
        self.eid = None         # the entry it stands on, kept or made by this run (keep, record)
        self.work = None        # the instructions its run took (record), billions: see log_work

    def lookup(self, after=None):
        """True when an entry's inputs are all as they are now. after: what
        a step before this one would put back, {path: what is there}, as
        kept() gives it, to look up a step without running those first."""
        after = after or {}
        if self.fresh:
            self.why = "asked to run"
            return False
        c = db()
        ids = [r[0] for r in c.execute("SELECT id FROM entries WHERE key = ? ORDER BY used DESC",
                                       (self.key,))]
        if not ids:
            self.why = "never ran like this"
            return False
        # The entry that held here last is looked at first: with twenty
        # lanes on the store, the newest is most likely another's.
        hit = c.execute("SELECT id FROM hits WHERE root = ? AND key = ?", (ROOT, self.key)).fetchone()
        if hit and hit[0] in ids:
            ids.remove(hit[0])
            ids.insert(0, hit[0])
        self.last = c.execute("SELECT secs FROM entries WHERE id = ?", (ids[0],)).fetchone()[0]
        for i, eid in enumerate(ids):
            row = c.execute("SELECT secs, inputs, outputs, said FROM entries WHERE id = ?", (eid,)).fetchone()
            if not row:
                continue        # pruned by another process since
            secs, inputs, outputs, said = row
            differ = []
            for kind, path, was, *touched in json.loads(inputs):
                if ignored(path):
                    continue
                if kind == "c":     # the code a step's runs of a program used (Code)
                    k = (kind, path, was, touched[0])
                    is_ = _now.get(k)       # lookups run side by side, and forget() clears it
                    if is_ is None:
                        is_ = _now[k] = code_value(path, touched[0], was, after)
                    if is_ != was:
                        differ.append(path)
                        if i:
                            break
                    continue
                if kind == "p":     # the parts of a data file the step used
                    k = (kind, path, json.dumps(touched[0], sort_keys=True))
                    if path in after:
                        is_ = parts_after(path, touched[0], after)
                    else:
                        is_ = _now.get(k)
                        if is_ is None:
                            is_ = _now[k] = parts_value(from_store(path), touched[0])
                    if is_ != was:
                        differ.append(path)
                        if i:
                            break
                    continue
                if was == "R":      # a regular file there, whatever its bytes (read_log)
                    p = from_store(path)
                    is_ = "R" if os.path.isfile(p) and not (kind == "l" and os.path.islink(p)) else "-"
                    if is_ != was:
                        differ.append(path)
                        if i:
                            break
                    continue
                touched = set(touched[0]) if touched else ()
                k = (kind, path, was[:1] == "f", tuple(sorted(touched)))
                if path in after and kind != "d" and was[:1] != "f":
                    is_ = after[path]
                else:
                    is_ = _now.get(k)
                    if is_ is None:
                        is_ = _now[k] = look(kind, from_store(path), was, touched)
                if is_ != was:
                    differ.append(path)
                    if i:       # only the newest entry says everything that moved
                        break
            if not differ:
                outs = json.loads(outputs)
                if any(o[1] == "file" and not os.path.exists(blob_path(o[2])) for o in outs):
                    continue    # its bytes were pruned: it cannot be put back
                self.entry = (eid, secs, outs, said)
                if i:
                    c.execute("INSERT OR REPLACE INTO hits VALUES (?, ?, ?)", (ROOT, self.key, eid))
                return True
            if i == 0:
                self.why = differ
        return False

    def kept(self):
        """What the entry that holds would put back: {path: what is there}."""
        shapes = {"gone": lambda o: "-", "dir": lambda o: "D", "file": lambda o: "F" + o[2],
                  "link": lambda o: "L" + o[2]}
        return {o[0]: shapes[o[1]](o) for o in self.entry[2]}

    def entry_inputs(self):
        """The inputs of the entry that holds."""
        row = db().execute("SELECT inputs FROM entries WHERE id = ?", (self.entry[0],)).fetchone()
        return json.loads(row[0])

    def why_words(self, most=3):
        if isinstance(self.why, str):
            return self.why
        names = list(dict.fromkeys(p[2:] if p.startswith("@/") else p for p in self.why))
        more = f" and {len(names) - most} more" if len(names) > most else ""
        return "changed: " + ", ".join(names[:most]) + more

    def keep(self):
        """Put back what the entry's run left, and return what it said."""
        eid, secs, outputs, said = self.entry
        self.eid = eid          # the entry this step stands on: what it read (a landing asks it of main)
        if traced():
            show_inputs(eid)    # before put_back, which writes
        if put_back(outputs):
            forget()
        db().execute("UPDATE entries SET used = ? WHERE id = ?", (time.time(), eid))
        return said

    def cost(self):
        """(seconds, processor seconds, billions of instructions) the run of
        the entry that holds took; processor or instructions None for an
        entry kept before they were counted."""
        row = db().execute("SELECT secs, cpu, work FROM entries WHERE id = ?", (self.entry[0],)).fetchone()
        return tuple(row) if row else (None, None, None)

    def usual(self, most=12):
        """(processor seconds, processors at once) of its runs, from its
        newest measured entries in any worktree: the median of the first;
        of the second (processor seconds over seconds on the clock) the
        most, since a busy machine stretches the clock and never the work,
        so the run that shows the most is nearest what it keeps busy.
        (None, None) for a step never measured."""
        return self._usual(db(), most)

    def usual_elsewhere(self, most=12):
        """usual(), from the machine's own store when this one is another
        (FLOP_STORE: a check from an empty store, which the full check
        times): what the step cost there, to order it by, never to keep it.
        (None, None) when that store has never measured it, or is this one."""
        if os.path.realpath(STORE) == os.path.realpath(MACHINE):
            return None, None
        # Its key there: the same step with no FLOP_STORE named.
        there = {k: v for k, v in self.env.items() if k != "FLOP_STORE"}
        key = hashlib.sha256(json.dumps([self.name, self.argv, sorted(there.items())]).encode()).hexdigest()
        try:
            c = sqlite3.connect(f"file:{os.path.join(MACHINE, 'memo.sqlite')}?mode=ro", uri=True, timeout=5)
            try:
                return self._usual(c, most, key)
            finally:
                c.close()
        except sqlite3.Error:
            return None, None

    def usual_work(self, most=12):
        """Billions of instructions its runs took, the median of its newest
        measured entries in the machine's own store, under its key there
        (no FLOP_STORE named, as usual_elsewhere): the work, which a busy
        machine does not stretch. None when never measured."""
        there = {k: v for k, v in self.env.items() if k != "FLOP_STORE"}
        key = hashlib.sha256(json.dumps([self.name, self.argv, sorted(there.items())]).encode()).hexdigest()
        try:
            c = sqlite3.connect(f"file:{os.path.join(MACHINE, 'memo.sqlite')}?mode=ro", uri=True, timeout=5)
            try:
                rows = c.execute("SELECT work FROM entries WHERE key = ? AND work IS NOT NULL "
                                 "ORDER BY made DESC LIMIT ?", (key, most)).fetchall()
            finally:
                c.close()
        except sqlite3.Error:
            return None
        work = sorted(r[0] for r in rows)
        return work[len(work) // 2] if work else None

    def _usual(self, c, most, key=None):
        rows = c.execute("SELECT secs, cpu FROM entries WHERE key = ? AND cpu IS NOT NULL "
                         "ORDER BY made DESC LIMIT ?", (key or self.key, most)).fetchall()
        if not rows:
            return None, None
        cpus = sorted(r[1] for r in rows)
        return cpus[len(cpus) // 2], max([r[1] / r[0] for r in rows if r[0] >= 0.5] or [1.0])

    def start(self, light=False, before=(), **popen):
        """The step, running: traced, unless it already is. Below everything
        (share.adopt), unless it is light: under a second of work last time.
        before: a command it runs through (the game's lead, say), which
        is no part of its key."""
        self.t0 = time.monotonic()
        forget()
        if traced():
            return port.spawn([*before, *self.argv], cwd=ROOT, env=port.real_env(dict(self.env, **GIVEN)), **popen)
        if light:
            share.nice()
        else:
            share.adopt()     # the lookups ran at the caller's priority; the work runs below everything
        fd, self.log = tempfile.mkstemp(prefix="trace-", suffix=".log")
        os.close(fd)
        self.reads = tempfile.mkdtemp(prefix="reads-")
        if port.WINDOWS:        # a script by its #! line, as execve would; and a step reads no terminal
            popen.setdefault("stdin", subprocess.DEVNULL)
        return port.spawn([*before, tracer(), self.log] + port.command(self.argv), cwd=ROOT,
                          env=port.real_env(dict(self.env, FLOP_TRACED="1", FLOP_READS=self.reads, **GIVEN)),
                          **popen)

    def record(self, code, said, cpu=None):
        """After the run: keep it if it passed and what it read held still,
        with what it cost (cpu: its processor seconds). Returns a note when
        it could not be kept, else None."""
        secs = time.monotonic() - self.t0
        forget()
        if not self.log:
            return None
        try:
            self.work = log_work(self.log)
            if code != 0:
                return None
            inputs, outputs, why = read_log(self.log, self.reads)
            if why:
                return f"not kept: {why}"
            for o in outputs:
                if o[1] == "file":
                    put_blob(from_store(o[0]), o[2])
            now = time.time()
            c = db()
            c.execute("BEGIN IMMEDIATE")
            self.eid = c.execute("INSERT INTO entries (key, name, made, used, secs, cpu, work, inputs, outputs, said) "
                                 "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                                 (self.key, self.name, now, now, secs, cpu, self.work, json.dumps(inputs),
                                  json.dumps(outputs), said)).lastrowid
            c.execute("INSERT OR REPLACE INTO hits VALUES (?, ?, last_insert_rowid())", (ROOT, self.key))
            c.execute("DELETE FROM entries WHERE key = ? AND id NOT IN (SELECT id FROM entries "
                      "WHERE key = ? ORDER BY used DESC LIMIT ?)", (self.key, self.key, KEEP))
            c.execute("COMMIT")
            prune_daily()
            return None
        finally:
            os.remove(self.log)
            if self.reads:
                import shutil
                shutil.rmtree(self.reads, ignore_errors=True)

    def run(self, **popen):
        """lookup, then keep or start and record: (kept, exit code, said, note).
        It runs in its turn (the game's share (check/share.py)), waiting for it if it must."""
        if self.lookup():
            return True, 0, self.keep(), None
        with share.Turn(self.name) as turn:
            p = self.start(light=turn.light, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                           **popen)
            said = p.stdout.read()
            p.stdout.close()
            cpu = self.used(p, turn)
            p.wait()
        return False, p.returncode, said, self.record(p.returncode, said, cpu)

    def used(self, proc, turn):
        """Once proc has exited, before it is reaped: the processor seconds
        it used, kept for its next turn. A step inside a step is counted by
        the outer one: None."""
        if turn.free:
            return None
        if port.WINDOWS:
            proc.wait()     # its handle is kept: nothing is reaped, and its Job counts the tree
        else:
            try:
                os.waitid(os.P_PID, proc.pid, os.WEXITED | os.WNOWAIT)
            except ChildProcessError:
                return None
        cpu = share.tree_cpu(proc.pid)[0]
        port.forget(proc.pid)
        share.record(turn.what, time.monotonic() - self.t0, cpu)
        return cpu


def prune(now=None):
    """Take away what nothing needs: blobs no entry names (an hour old at
    least, so a step being kept keeps its own), and compiled objects no
    build has used in OBJECT_DAYS. Returns (files, bytes) taken."""
    now = now or time.time()
    db().execute("DELETE FROM entries WHERE used < ?", (now - ENTRY_DAYS * 86400,))
    db().execute("DELETE FROM hits WHERE id NOT IN (SELECT id FROM entries)")
    used, refs = set(), set()
    for (outputs, inputs) in db().execute("SELECT outputs, inputs FROM entries"):
        used.update(o[2] for o in json.loads(outputs) if o[1] == "file")
        for i in json.loads(inputs):
            if i[0] == "c" and len(i) > 3:
                refs.add(i[3])
                recipe = kept_json(i[3]) or {}
                refs.update(o[2] for o in recipe.get("objs", []))
    have = [r for (r,) in db().execute("SELECT ref FROM kept")]
    db().executemany("DELETE FROM kept WHERE ref = ?", [(r,) for r in have if r not in refs])
    gone = [0, 0]

    def drop(path, st):
        try:
            os.remove(path)
            gone[0] += 1
            gone[1] += st.st_size
        except OSError:
            pass
    for top, old, keep in ((os.path.join(STORE, "states"), 86400, ()),     # what a harness keeps of a state it took up
                           (os.path.join(STORE, "blobs"), 3600, used),
                           (os.path.join(STORE, "cc"), OBJECT_DAYS * 86400, ())):
        for d, _, names in os.walk(top):
            for n in names:
                path = os.path.join(d, n)
                try:
                    st = os.stat(path)
                except OSError:
                    continue
                if n not in keep and now - st.st_mtime > old and not n.endswith(".json"):
                    drop(path, st)
    shutil.rmtree(os.path.join(STORE, "cc", "direct"), ignore_errors=True)  # cc's old layout, read by nothing
    cap(used | refs, drop)
    return tuple(gone)


def store_files():
    """(blobs, other files) of the store as cap counts them: (mtime, path, name, stat) each."""
    def tree(top):
        out = []
        for d, _, names in os.walk(os.path.join(STORE, top)):
            for n in names:
                try:
                    st = os.stat(os.path.join(d, n))
                except OSError:
                    continue
                out.append((st.st_mtime, os.path.join(d, n), n, st))
        return out
    return tree("blobs"), tree("states") + tree("cc") + tree("pack")


def held(blobs=None, files=None):
    """The store's size as cap holds it under CAP: its blobs, kept states,
    compiled objects, packs and database (not SQLite's write-ahead log,
    whose size comes and goes with its checkpoints, nor the tracer's
    binary): the one count cap and its rehearsal use, so that a cap set
    half an object under it takes one thing, whatever the log holds (the
    rehearsal set it by every file of the store, and went red on 20bbd2329
    when the log was a hundred kilobytes fuller than on the landing before)."""
    if blobs is None:
        blobs, files = store_files()
    return sum(f[3].st_size for f in blobs + files) + os.path.getsize(os.path.join(STORE, "memo.sqlite"))


def cap(used, drop):
    """The store under CAP, least recently used first, whatever it is: a
    file by its mtime (a use touches a compiled object, a kept state, a
    fit), an entry by when it last held, with the blobs only it named.
    Blobs nothing names go before all. (The first cap spared every entry's
    blobs and took what no entry names first: with 9 GB of entries under a
    cap of 10, every compiled object went each hour, and every worktree
    compiled the game again.)"""
    blobs, files = store_files()
    total = held(blobs, files)
    for _, path, n, st in blobs:            # what nothing names (prune() left the young ones)
        if n not in used and time.time() - st.st_mtime > 3600:
            drop(path, st)
            total -= st.st_size
    if total <= CAP:
        return
    # Everything else, oldest first: files and entries in one line.
    line = sorted([(t, 0, path, st) for t, path, n, st in files
                   if not (n.endswith(".json") and "/cc/manifest/" not in path)] +
                  [(t, 1, i, None) for i, t in db().execute("SELECT id, used FROM entries")], key=lambda x: x[0])
    size = {n: (path, st) for _, path, n, st in blobs}
    gone = []                               # entries taken, their blobs not yet swept

    def sweep():
        nonlocal total
        if not gone:
            return
        db().execute("BEGIN IMMEDIATE")
        db().executemany("DELETE FROM entries WHERE id = ?", [(i,) for i in gone])
        db().execute("DELETE FROM hits WHERE id NOT IN (SELECT id FROM entries)")
        db().execute("COMMIT")
        gone.clear()
        named = set()
        for (outputs, inputs) in db().execute("SELECT outputs, inputs FROM entries"):
            named.update(o[2] for o in json.loads(outputs) if o[1] == "file")
        for n in [n for n in size if n not in named]:
            path, st = size.pop(n)
            if time.time() - st.st_mtime > 3600:
                drop(path, st)
                total -= st.st_size
    for t, kind, what, st in line:
        if total <= CAP:
            break
        if kind == 0:
            drop(what, st)
            total -= st.st_size
        else:
            gone.append(what)
            if len(gone) >= 200:
                sweep()
    sweep()


def prune_daily():
    """prune() once an hour, whichever step comes first: the store is held
    under CAP, and twenty lanes fill it in hours."""
    mark = os.path.join(STORE, "pruned")
    try:
        if time.time() - os.stat(mark).st_mtime < 3600:
            return
    except OSError:
        pass
    with open(mark, "w") as f:
        f.write(f"{time.strftime('%Y-%m-%d %H:%M')}\n")
    prune()


def size():
    """(entries, steps, bytes) of the store."""
    n, keys = db().execute("SELECT count(*), count(DISTINCT key) FROM entries").fetchone()
    total = 0
    for d, _, names in os.walk(STORE):
        for name in names:
            try:
                total += os.lstat(os.path.join(d, name)).st_size
            except OSError:
                pass
    return n, keys, total


def newest_outputs(key):
    """The paths the newest entry of a step wrote, as entries keep them."""
    row = db().execute("SELECT outputs FROM entries WHERE key = ? ORDER BY used DESC LIMIT 1",
                       (key,)).fetchone()
    return [o[0] for o in json.loads(row[0])] if row else []


def skipped(path):
    return path.startswith(SKIP) or ignored(path)


def ours_ignored(directory, name):
    """A name in a listing of a directory of the repo that is no input: a
    __pycache__ there (outside the repo, the listings are as they were)."""
    return name == "__pycache__" and (directory == ROOT or directory.startswith(ROOT + "/"))


def ignored(path):
    """A path read but not an input (IGNORE_*), as a trace or an entry has it.
    Nor git's own bookkeeping that every lane's branch or worktree rewrites:
    a repository's config (git worktree add, git branch write it) and the
    admin directories of the other worktrees; a step that ran git would
    otherwise go cold whenever anyone branched."""
    if "/__pycache__/" in path:
        return True
    # Nor git's objects: each is named by what it holds, so one a step read
    # says nothing the ref that led to it did not (HEAD, a branch, the packed
    # refs: inputs still), and every commit, fetch and repack by any lane
    # rewrites their files. The numbers subject, which asks git for main's
    # tree, was not kept one run in six ("pack-....pack changed while the
    # step ran"), and so ran again warm and failed the cold gate (20 Nov).
    if "/.git/objects/" in path or path.endswith("/.git/objects"):
        return True
    if "/.git/" in path and (path.endswith("/config") or path.endswith("/config.lock")
                             or ("/.git/worktrees/" in path and not path.endswith(("/HEAD", "/commondir", "/gitdir")))):
        return True
    p = to_store(path)
    if not p.startswith("@/"):
        return False
    p = p[2:]
    return p in IGNORE_FILES or any(p == d or p.startswith(d + "/") for d in IGNORE_UNDER)


# The system's temporary directories: one a step makes there itself
# (mkdtemp, tempfile.TemporaryDirectory) has a name never seen again, so
# what the step finds or misses inside it is its own, never an input: else
# the step would run again every time (the reel's check looked for a .git
# in a lane of its own there).
TEMP = tuple({port.slashed(os.path.realpath(tempfile.gettempdir())) + "/", "/tmp/", "/var/tmp/"})


def own_temp(path, written):
    """Whether path lies inside a temporary directory the step made. Never
    one inside the repository's own tree, wherever that stands: a worktree
    under /tmp (/tmp/pn-sr) had its build taken for the step's own
    temporary files, mkdir -p build/... being a write, and its subjects
    were kept on their scripts alone, in every worktree (check/memo/
    rehearsal)."""
    if not path.startswith(TEMP) or path == ROOT or path.startswith(ROOT + "/"):
        return False
    d = os.path.dirname(path)
    while d not in ("/", "") and d != os.path.dirname(d) and d + "/" not in TEMP:
        if d in written:
            return True
        d = os.path.dirname(d)
    return False


def log_work(log):
    """The instructions a traced run took, in billions: the trace's last line
    (n), from one hardware counter every process of the run inherits, user
    space only. The work itself: a busy machine stretches processor seconds
    by a tenth and more (a core's twin busy, its caches shared) and leaves
    this within a percent or two (tasks/budget-gate-under-load.md had the
    numbers). None where there was no counter."""
    try:
        with open(log, "rb") as f:
            f.seek(0, 2)
            f.seek(max(0, f.tell() - 128))
            last = f.read().rstrip(b"\n").rsplit(b"\n", 1)[-1].split(b"\t")
    except OSError:
        return None
    if len(last) == 4 and last[0] == b"n" and last[2].isdigit():
        return round(int(last[2]) / 1e9, 3)
    return None


def read_log(log, reads=None):
    """(inputs, outputs, why not) from a trace: an input is a path's first
    look before the step wrote it; an output is each path written under the
    repo, as it is now. A file the step only looked at (s, l) and then
    wrote itself is kept by its size then: what it read is gone, and its
    bytes were never read.

    Under build/, which only steps write, what a step finds at a path it
    writes itself is its own leftover from before, which it replaces: a
    look at such a path is no input, and a listing of a directory there
    leaves out every name the step writes in it. (A step that let an old
    output decide what it does would build differently from nothing; the
    full check from nothing, check --full --again, would say.)"""
    import stat as S
    written, seen, inputs, why = set(), set(), [], None
    with open(log, encoding="utf-8", errors="surrogateescape") as f:
        lines = [line.rstrip("\n").split("\t", 3) for line in f]
    events, parent, execs = [], {}, []
    for kind, pid, state, path in lines:
        if kind == "n":
            continue    # the instructions it took: log_work
        if kind == "u":     # Windows: a process the tracer could not go into (trace-windows.c)
            return [], [], f"{to_store(path)} ran untraced (a 32-bit program, or one the tracer could not enter)"
        if kind in "fx":
            parent.setdefault(int(pid), int(state))
            if kind == "x":
                execs.append((int(pid), path))
            continue
        events.append((kind, state, path, int(pid)))
    opens = {}          # a data file: the processes that opened it to read
    for kind, state, path, pid in events:
        if kind == "r" and path.endswith(".DAT"):
            opens.setdefault(path, set()).add(str(pid))
    code = Code(events, parent, execs, reads)
    if code.why:
        return [], [], code.why
    events = [(kind, state, path) for kind, state, path, pid in events
              if pid not in code.drop and (pid, path) not in code.skip]
    later_written = {path for kind, _, path in events if kind == "w"}
    children = {}       # directory: the names in it the step has written so far
    made = {}           # a directory under build/: every name in it the step writes
    build = ROOT + "/build"     # as the log spells it: with "/" on Windows too
    for path in later_written:
        if path.startswith(build + "/"):
            made.setdefault(os.path.dirname(path), set()).add(os.path.basename(path))
    for kind, state, path in events:
        if skipped(path) or (kind != "w" and own_temp(path, written)):
            continue
        if kind == "w":
            written.add(path)
            children.setdefault(os.path.dirname(path), set()).add(os.path.basename(path))
            continue
        if (kind, path) in seen or (kind != "d" and path in written):
            continue
        seen.add((kind, path))
        is_dir = state not in ("-", "") and kind != "d" and S.S_ISDIR(int(state.rsplit(":", 1)[1], 8))
        if (kind != "r" or is_dir) and path in later_written and path.startswith(build + "/"):
            continue    # its own leftover: a directory's names are its listing's business
        if kind == "k":
            kind = "r"  # opened to write and keep what was there: outside build/, a read
        if kind == "d":
            if state == "-":
                inputs.append([kind, to_store(path), "-"])
                continue
            if path == build or path.startswith(build + "/"):
                touched = made.get(path, set()) | ({"."} if path in later_written else set())
            else:
                touched = children.get(path, set()) | ({"."} if path in written else set())
            names = [n for n in state.strip("/").split("/")
                     if n and n not in touched and not ours_ignored(path, n)]
            inputs.append([kind, to_store(path), names_hash(names), sorted(touched)])
            continue
        if state == "-":
            inputs.append([kind, to_store(path), "-"])
            continue
        dev, ino, size, mtime, ctime, mode = state.split(":")
        mode = int(mode, 8)
        if S.S_ISDIR(mode):
            inputs.append([kind, to_store(path), "D"])
            continue
        if kind != "r" and S.S_ISREG(mode) and path in later_written:
            inputs.append([kind, to_store(path), f"f{size}"])
            continue
        try:
            st = os.lstat(path) if kind == "l" else os.stat(path)
        except OSError:
            st = None
        if not st or f"{dev}:{ino}:{size}:{mtime}:{ctime}" != stat_key(st):
            why = f"{to_store(path)} changed while the step ran"
            break
        inputs.append([kind, to_store(path), shape(kind, path, st)])
    if code.runs and not why:
        inputs = code.inputs(inputs)
    if reads and opens and not why:
        inputs = [parts_input(i, opens, reads) for i in inputs]
        # A data file kept by its parts was also looked at (realpath, a
        # shell's test): that look sees a regular file there, not its bytes.
        parted = {i[1] for i in inputs if i[0] == "p"}
        inputs = [[i[0], i[1], "R"] if i[0] in "sl" and i[1] in parted and i[2].startswith("F") else i
                  for i in inputs]
    outputs = []
    for path in sorted(written):
        if skipped(path) or not (path.startswith(ROOT + "/")):
            continue
        try:
            st = os.lstat(path)
        except OSError:
            outputs.append([to_store(path), "gone"])
            continue
        if S.S_ISDIR(st.st_mode):
            outputs.append([to_store(path), "dir"])
        elif S.S_ISLNK(st.st_mode):
            outputs.append([to_store(path), "link", os.readlink(path)])
        elif S.S_ISREG(st.st_mode):
            outputs.append([to_store(path), "file", file_sha(path, st), st.st_mode & 0o777])
    return inputs, outputs, why


# ---------------------------------------------------------------- the parts of a data file

def index_of(path, text=None):
    """The index floplib's packer writes beside a data file (FILE.index, pack/datafile.py):
    {"sha256", "sections": {tag: hash}, "lines": [hash, ...]}, or None when
    there is none, or it is not this file's. text: the index's own bytes,
    to read it from elsewhere (the store's blob of a build's output)."""
    try:
        if text is None:
            with open(path + ".index") as f:
                text = f.read()
        index = json.loads(text)
    except (OSError, ValueError):
        return None
    return index if isinstance(index, dict) and "sha256" in index else None


def parts_hash(index, spec):
    """One hash of the parts spec names, as they are in index."""
    h = hashlib.sha256()
    for tag in spec.get("s", []):
        h.update(f"S{tag}={index['sections'].get(tag, '-')}\n".encode())
    lines = index.get("lines", [])
    for a, b in spec.get("l", []):
        for n in range(a, b + 1):
            h.update(f"L{n}={lines[n - 1] if 0 < n <= len(lines) else '-'}\n".encode())
    return "P" + h.hexdigest()[:32]


def parts_value(path, spec):
    """What an input of the parts spec of the data file at path is now."""
    try:
        st = os.stat(path)
    except OSError:
        return "-"
    index = index_of(path)
    if not index or index["sha256"] != file_sha(path, st):
        return "?"      # no index of this very file: no part can be told apart
    return parts_hash(index, spec)


def parts_after(path, spec, after):
    """The same, for a data file a step before would put back (fresh)."""
    shape, ix = after.get(path), after.get(path + ".index")
    if not shape or not shape.startswith("F") or not ix or not ix.startswith("F"):
        return "?"
    try:
        with open(blob_path(ix[1:])) as f:
            index = index_of(None, f.read())
    except OSError:
        return "?"
    if not index or index["sha256"] != shape[1:]:
        return "?"
    return parts_hash(index, spec)


def parts_input(i, opens, reads):
    """An input as read_log() made it, or, for a data file whose every
    process that opened it said what it used of it (a harness linked with
    the game's DATA_WRAPS, check/memo/cc.py),
    the parts it used instead of its every byte: ["p", path, hash, spec]."""
    kind, path = i[0], from_store(i[1])
    if kind != "r" or path not in opens or not i[2].startswith("F"):
        return i
    tags, lines = set(), set()
    for pid in opens[path]:
        try:
            with open(os.path.join(reads, pid)) as f:
                said = f.read().splitlines()
        except OSError:
            return i    # a process that did not say: every byte stays the input
        if said[-1:] != ["."] or f"F {os.path.realpath(path)}" not in said:
            return i
        for line in said:
            if line.startswith("S "):
                tags.add(line[2:])
            elif line.startswith("L "):
                lines.add(int(line[2:]))
    if "TEXT" in tags:
        lines = set()   # all of it, as a section
    ranges = []
    for n in sorted(lines):
        if ranges and n == ranges[-1][1] + 1:
            ranges[-1][1] = n
        else:
            ranges.append([n, n])
    spec = {"s": sorted(tags), "l": ranges}
    index = index_of(path)
    if not index or "F" + index["sha256"] != i[2]:
        return i
    return ["p", i[1], parts_hash(index, spec), spec]


# ---------------------------------------------------------------- the code a step ran

def keep_json(value):
    """A JSON value kept once in the store by its hash (a code input's
    recipe, a compile's inputs, which many entries share): its name."""
    body = json.dumps(value, sort_keys=True, separators=(",", ":"))
    ref = hashlib.sha256(body.encode("utf-8", "surrogateescape")).hexdigest()[:32]
    db().execute("INSERT OR IGNORE INTO kept (ref, body) VALUES (?, ?)", (ref, body))
    return ref


_kept = {}


def kept_json(ref):
    if ref not in _kept:
        row = db().execute("SELECT body FROM kept WHERE ref = ?", (ref,)).fetchone()
        _kept[ref] = json.loads(row[0]) if row else None
    return _kept[ref]


def ran():
    import ran as r     # check/memo/ran.py
    return r


_cc = None
_cc_lock = threading.Lock()


def cc():
    """check/memo/cc as a module, for a lookup that must compile."""
    global _cc
    with _cc_lock:          # lookups run side by side (check/runner.py): one loads it, whole
        if _cc is None:
            import importlib.machinery
            import importlib.util
            loader = importlib.machinery.SourceFileLoader("memo_cc", os.path.join(HERE, "cc.py"))
            spec = importlib.util.spec_from_loader("memo_cc", loader)
            module = importlib.util.module_from_spec(spec)
            loader.exec_module(module)
            _cc = module
    return _cc


class Code:
    """What a traced step's runs of programs check/memo/cc linked say
    (check/memo/ran.py, check/memo/cover.c), made into its inputs: a
    program every run of which said what it entered is kept by the
    closures of those functions, ["c", program, value, recipe], not by its
    bytes; a program the step built itself is that too, and the looks of
    the compilers that built it are no inputs of their own (a later lookup
    compiles again what changed). A program anything else read (cp, nm, a
    run that did not say) stays every byte of it, and so do its sources."""

    def __init__(self, events, parent, execs, reads):
        self.drop, self.skip, self.runs, self.why, self.made = set(), set(), {}, None, []
        if not reads or not execs:
            return
        try:
            names = os.listdir(reads)
        except OSError:
            return
        said = {}
        for n in names:
            if n[:1] == "x" and n[1:].isdigit():
                try:
                    with open(os.path.join(reads, n), errors="surrogateescape") as f:
                        lines = f.read().split("\n")
                except OSError:
                    continue
                if lines and lines[0].startswith("X ") and "*" not in lines:
                    said[int(n[1:])] = (lines[0][2:], [int(a, 16) for a in lines[1:] if a])
        builds = {}
        for n in names:
            if n[:2] == "cc" and n[2:].split("-")[0].isdigit():   # ccPID, or ccPID-N for one of --many
                try:
                    with open(os.path.join(reads, n)) as f:
                        r = json.load(f)
                except (OSError, ValueError):
                    continue
                if r.get("cwd") == ROOT:
                    r["pid"] = int(n[2:].split("-")[0])
                    builds[r["out"]] = r
        if not said:
            return

        def rooter(roots):
            """The root in roots a process descends from, or None."""
            known = {}

            def root_of(pid):
                seen = []
                while pid and pid not in roots and pid not in known and len(seen) < 64:
                    seen.append(pid)
                    pid = parent.get(pid, 0)
                found = roots[pid] if pid in roots else known.get(pid)
                for p in seen:
                    known[p] = found
                return found
            return root_of
        written = {path for kind, _, path, _ in events if kind == "w"}
        by_exe = {}
        for pid, path in execs:
            if os.path.isfile(path):
                by_exe.setdefault(path, set()).add(pid)
        for path, pids in by_exe.items():
            side = self.sidecar(path)
            real = os.path.normcase(os.path.realpath(path))     # Windows: either slash, any case
            if not side or any(p not in said or os.path.normcase(said[p][0]) != real for p in pids):
                continue
            try:
                if side["sha256"] != file_sha(path):
                    continue    # a recipe left by another link of that name: not this program's
            except OSError:
                continue
            b = builds.get(path)
            if path in written and not b:
                continue        # made here, not by cc: nothing says how
            builder = rooter({b["pid"]: True}) if b else (lambda pid: None)
            # Anything else that opened it to read keeps every byte of it.
            # But on Windows the process that started a run: Cygwin's exec
            # opens the program to look for a #! line, then starts it as a
            # process of its own (Linux's execve is the same process).
            starters = {parent.get(p) for p in pids} if port.WINDOWS else set()
            others = [pid for kind, _, p, pid in events if p == path and kind in "rk" and pid not in pids
                      and pid not in starters and not builder(pid)]
            if others:
                continue
            fns = set()
            for p in pids:
                fns.update(ran().entered(side, said[p][1]))
                self.skip.add((p, path + ".cover"))     # cover.c's own list: the recipe's part
            self.runs[path] = (side, sorted(fns), b)
        # The compilers of each program built here: their looks are its recipe's.
        roots = {}
        for path, (side, fns, b) in self.runs.items():
            if b:
                for src, pids in b["pids"].items():
                    for p in pids:
                        roots[p] = (path, src)
        self.runs = {k: v for k, v in self.runs.items() if not v[2] or any(r[0] == k for r in roots.values())}
        root_of = rooter(roots)
        deps = {}
        for kind, state, path, pid in events:
            at = root_of(pid)
            if at is None:
                continue
            if kind == "w" and (path == ROOT or path.startswith(ROOT + "/")):
                self.runs[at[0]] = None     # a compiler that writes in the tree: no recipe
                continue
            deps.setdefault(at, []).append((kind, state, path, pid))
        self.runs = {k: v for k, v in self.runs.items() if v}
        for at, evs in deps.items():
            if at[0] in self.runs:
                self.drop.update(pid for _, _, _, pid in evs)
                deps[at] = [e[:3] for e in evs]
        self.deps = {}
        for (path, src), evs in deps.items():
            if path not in self.runs:
                continue
            got, seen, wrote = [], set(), set()
            for kind, state, p in evs:
                if kind == "w":
                    wrote.add(p)        # its own temporary files: what it reads of them is its own
                    continue
                kind = "r" if kind == "k" else kind
                if (kind, p) in seen or p in wrote or skipped(p):
                    continue
                seen.add((kind, p))
                if state == "-":
                    got.append([kind, to_store(p), "-"])
                    continue
                if kind == "d":     # a listing (clang's driver looks for the C library's)
                    got.append([kind, to_store(p), names_hash(
                        n for n in state.strip("/").split("/") if n and not ours_ignored(p, n))])
                    continue
                import stat as S
                if S.S_ISDIR(int(state.rsplit(":", 1)[1], 8)):
                    got.append([kind, to_store(p), "D"])
                    continue
                try:
                    st = os.lstat(p) if kind == "l" else os.stat(p)
                except OSError:
                    st = None
                if not st or state.rsplit(":", 1)[0] != stat_key(st):
                    self.why = f"{to_store(p)} changed while the step ran"
                    return
                got.append([kind, to_store(p), shape(kind, p, st)])
            self.deps[(path, src)] = got

    @staticmethod
    def sidecar(path, text=None):
        """The recipe check/memo/cc left beside a program, if it is this
        program's: PROGRAM.code."""
        try:
            if text is None:
                with open(path + ".code") as f:
                    text = f.read()
            side = json.loads(text)
        except (OSError, ValueError):
            return None
        return side if isinstance(side, dict) and "ranges" in side else None

    def inputs(self, inputs):
        """inputs as read_log() made them, each program run kept by what it ran."""
        out, done = [], set()
        for i in inputs:
            path = from_store(i[1])
            if path not in self.runs:
                out.append(i)
                continue
            if i[0] == "r" and i[2].startswith("F"):
                if path not in done:
                    out.append(self.input(path))
                    done.add(path)
            elif i[0] in "sl" and i[2].startswith("F"):
                out.append([i[0], i[1], "R"])
            else:
                out.append(i)
        for path in self.runs:
            if path not in done and self.runs[path][2]:
                out.append(self.input(path))
        return out

    def input(self, path):
        side, fns, b = self.runs[path]
        value = ran().Program(side["objs"], side["wrap"]).value(fns, side["link"])
        if not b:
            recipe = {"m": "file", "sha": side["sha256"], "fns": fns}
        else:
            recipe = {"m": "build", "fns": fns, "compiler": side["compiler"], "comp": side["comp"],
                      "link": b["link"], "word": side["link"],
                      "objs": [[src, obj, keep_json(self.deps.get((path, src), []))] for src, obj in side["objs"]]}
        return ["c", to_store(path), value, keep_json(recipe)]


_sidecars = {}      # (program, its sha256 when it was read): its PROGRAM.code
_compiled = {}      # (compiler, arguments, source): compile_one's answer for the tree as it is; forget() empties it


def code_value(path, ref, was, after=None):
    """What a code input of the program at path is now (Code above): was
    itself when nothing it names changed."""
    recipe = kept_json(ref)
    if not recipe:
        return "?"
    p = from_store(path)
    if recipe["m"] == "file":
        if after and path in after:
            shape_ = after[path]
            if not shape_.startswith("F"):
                return "-"
            if shape_[1:] == recipe["sha"]:
                return was
            side_shape = after.get(path + ".code", "")
            try:
                with open(blob_path(side_shape[1:])) as f:
                    side = Code.sidecar(None, f.read())
            except (OSError, IndexError):
                return "?"
            sha = shape_[1:]
        else:
            try:
                sha = file_sha(p)
            except OSError:
                return "-"
            if sha == recipe["sha"]:
                return was
            side = _sidecars.get((p, sha))
            if side is None:
                side = _sidecars[(p, sha)] = Code.sidecar(p)
        if not side or side["sha256"] != sha:
            return "?"
        try:
            return program(side["objs"], side["wrap"]).value(recipe["fns"], side["link"])
        except (OSError, ValueError):
            return "?"
    # Built in the step: each source's object as it was, unless what its
    # compiler looked at changed; then compiled again, as the step would.
    objs, same = [], True
    for src, obj, dref in recipe["objs"]:
        if deps_hold(dref, after) and os.path.exists(obj):
            objs.append([src, obj])
            continue
        same = False
        # The tree's object of src by this recipe, once a lookup: a step keeps
        # up to 64 entries, each an older tree's program, and every one of them
        # is the tree's own program again but for the functions it entered, so
        # rarity's lookup compiled (found in the store) each of its 145 sources
        # for each of 17 entries, 2,465 times, 1.4 s of its 2.2 (27 Nov).
        # Its last preprocessings' files hashed here, by their stat (file_sha),
        # not by the sha256sum compile_one forks to count them as a
        # compiler's reads, which nothing counts in a lookup: forked from a
        # process of 150 MB, 131 of them were 0.9 s of save-plant's lookup's
        # 1.6 on the clock (27 Nov).
        k = (recipe["compiler"], tuple(recipe["comp"]), src)
        got = _compiled.get(k)
        if got is None:
            m = cc()
            exe = m.which(recipe["compiler"], PATH)
            ident = m.identity(recipe["compiler"], PATH)
            known = {}
            for e in m.manifest(ident, recipe["comp"], src, os.path.realpath(ROOT)):
                for dep in e["deps"]:
                    if dep not in known:
                        try:
                            known[dep] = file_sha(os.path.join(ROOT, dep))
                        except OSError:
                            known[dep] = None
            got = _compiled[k] = m.compile_one(exe, ident, recipe["comp"], src, env=env(), cwd=ROOT, known=known)
        obj, said, ok = got
        if not ok or said.strip():
            return "?"      # it fails, or it warns: the step must run to say so
        objs.append([src, obj])
    if same:
        return was
    m = cc()
    exe = m.which(recipe["compiler"], PATH)
    ident = m.identity(recipe["compiler"], PATH)
    cobj, _, ok = m.cover_object(exe, ident, env())
    if not ok:
        return "?"
    link = [a if not (isinstance(a, str) and a.startswith("#") and a[1:].isdigit()) else int(a[1:])
            for a in recipe["link"]]
    word = m.link_word(ident, link, cobj, None)
    try:
        return program(objs, m.wrapped([o for _, o in objs])).value(recipe["fns"], word)
    except (OSError, ValueError):
        return "?"


_programs, _programs_lock = {}, threading.Lock()


def program(objs, wrap):
    """ran.Program of these objects, parsed once a process: every subject a
    harness serves looks the same program up, side by side in threads that
    share one interpreter, and parsing its objects is the dear part."""
    key = (tuple(tuple(o) for o in objs), tuple(wrap))
    with _programs_lock:
        got = _programs.get(key)
        if got is None:
            got = _programs[key] = ran().Program(objs, wrap)
    return got


_held = {}


def deps_hold(ref, after=None):
    """Whether every look a compile made is as it was (after: what a step
    before would put back, as lookup() takes it)."""
    if after:
        moved = any(path in after and after[path] != was for _, path, was in kept_json(ref) or [])
        if moved:
            return False
    if ref not in _held:
        ok = True
        for kind, path, was in kept_json(ref) or [["?", "?", "?"]]:
            k = (kind, path, False, ())
            is_ = _now.get(k)
            if is_ is None:
                is_ = _now[k] = look(kind, from_store(path), was)
            if is_ != was:
                ok = False
                break
        _held[ref] = ok
        return ok
    return _held.get(ref, False)


def put_back(outputs):
    """Make the tree hold what the run left: gone first, deepest first, then
    directories, then files and links. A file already as it was is left
    alone, but inside a traced step, where reading it would make it an
    input of the step outside: there each file is written. True when it
    changed anything."""
    import shutil
    import stat as S
    changed = False
    gone = [o for o in outputs if o[1] == "gone"]
    for o in sorted(gone, key=lambda o: -len(o[0])):
        p = from_store(o[0])
        if os.path.isdir(p) and not os.path.islink(p):
            if p.startswith(ROOT + "/build/"):
                shutil.rmtree(p, ignore_errors=True)
                changed = True
        elif os.path.lexists(p):
            os.remove(p)
            changed = True
    for o in outputs:
        if o[1] == "dir" and not os.path.isdir(from_store(o[0])):
            os.makedirs(from_store(o[0]), exist_ok=True)
            changed = True
    for o in outputs:
        p = from_store(o[0])
        if o[1] == "file":
            sha, mode = o[2], o[3]
            try:
                st = os.lstat(p)
                if S.S_ISREG(st.st_mode) and not traced() and file_sha(p, st) == sha:
                    if st.st_mode & 0o777 != mode:
                        os.chmod(p, mode)
                        changed = True
                    continue
                if S.S_ISDIR(st.st_mode):
                    shutil.rmtree(p)
            except FileNotFoundError:
                pass
            # Whole, then renamed into place: a step beside this one reading
            # the file (a compile of build/loop/said.c while the loop's build
            # puts the pack back) sees the old file or the new, never none
            # or half of one (a check from an empty store failed so, now and then).
            os.makedirs(os.path.dirname(p), exist_ok=True)
            tmp = os.path.join(os.path.dirname(p), f".{os.path.basename(p)}.memo-{os.getpid()}-{threading.get_ident()}")
            copy(blob_path(sha), tmp)
            os.chmod(tmp, mode)
            os.replace(tmp, p)
            changed = True
        elif o[1] == "link":
            if os.path.islink(p) and os.readlink(p) == o[2]:
                continue
            if os.path.lexists(p):
                os.remove(p)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            os.symlink(o[2], p)
            changed = True
    return changed


def show_inputs(eid):
    """Inside a traced step: look at a kept entry's inputs, so the tracer
    outside records them as its own."""
    row = db().execute("SELECT inputs FROM entries WHERE id = ?", (eid,)).fetchone()
    for kind, path, *_ in json.loads(row[0]):
        p = from_store(path)
        try:
            if kind == "d":
                os.listdir(p)
            elif kind == "l":
                os.lstat(p)
            else:
                os.stat(p)
        except OSError:
            pass


# ---------------------------------------------------------------- run one, from a script

def main():
    """check/memo/memo.py [--again] COMMAND ...: run a command from the repo
    root as a step: kept, or run and kept. Scripts use it for a step
    inside theirs, such as a packer."""
    args = sys.argv[1:]
    fresh = args[:1] == ["--again"]
    if fresh:
        args.pop(0)
    if not args:
        sys.exit(main.__doc__)
    kept, code, said, note = Step(args[0], args, env(), fresh).run()
    sys.stdout.write(said)
    if note:
        print(f"memo: {args[0]}: {note}", file=sys.stderr)
    return code


if __name__ == "__main__":
    sys.exit(main())
