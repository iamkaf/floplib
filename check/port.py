"""check/port.py: what the tools ask of the system, on Linux and on Windows.

A game's tools are written for Linux and run on Windows too. Everything they need that the two systems
do differently is here, once, so the rest calls one function and never
asks which system it is on:

  flock(f, op)      a lock on a whole open file, as fcntl.flock: LOCK_SH,
                    LOCK_EX, LOCK_NB, LOCK_UN. Windows: LockFileEx on one
                    byte far past the end, so the lock never stops a read
                    or a write of the file itself.
  processes()       {pid: (parent, state, processor seconds, start)}, what
                    /proc/*/stat says; state "R" while a thread can run.
                    Windows: one NtQuerySystemInformation.
  born(pid)         a process's start, which with its pid says who it is.
  below(pid)        a process below every program of its person's. Windows: the
                    idle priority class (its children are born in it), very
                    low IO and memory priority, and no crash box.
  contain()         this process and all it starts die together: Windows,
                    a Job object that kills on close (Linux: scopes and
                    signals, the game's share: check/share.py).
  spawn(argv, ...)  subprocess.Popen, but on Windows the child starts in a
                    Job of its own, so its whole tree can be counted
                    (tree_cpu) and killed (kill_tree), the way a zombie's
                    reaped children are counted on Linux.
  detached()        Popen's arguments for a child that outlives this
                    command: Linux, a session of its own; Windows, out of
                    contain()'s Job (start_new_session does nothing there).
  command(argv)     argv as the system can run it: on Windows a script run
                    by its name (no .exe) is run through its #! line, a
                    shell script by Git Bash's sh.exe and Python by this
                    interpreter.
  real_env(env)     the environment a step starts with, from the one its
                    key holds (memo.py): on Windows the system's PATH for
                    Linux's /usr/bin:/bin, and what Windows needs to run.

Imported on Windows, it makes this Python behave as on Linux (lf(),
run_scripts()): text it writes is LF and UTF-8, and a script it starts by
its path runs by its #! line. And every Python it starts too, by
PYTHONPATH and check/site/sitecustomize.py, whether or not it imports this.
On Linux importing it changes nothing.

Standard library only (ctypes on Windows)."""

import os
import shutil
import subprocess
import sys

WINDOWS = os.name == "nt"
HERE = os.path.dirname(os.path.abspath(__file__))     # where this file is, or a game's file that runs it
# floplib's check/, which a game's own port.py that runs this one names
# (FLOP_CHECK): there the game's sitecustomize.py stands beside its port.py.
_CHECK = globals().get("FLOP_CHECK") or HERE
if _CHECK not in sys.path:
    sys.path.insert(1, _CHECK)
import flopgame  # noqa: E402  check/flopgame.py: the game's root and its hooks

LOCK_SH, LOCK_EX, LOCK_NB, LOCK_UN = 1, 2, 4, 8

if not WINDOWS:
    import fcntl
    LOCK_SH, LOCK_EX, LOCK_NB, LOCK_UN = fcntl.LOCK_SH, fcntl.LOCK_EX, fcntl.LOCK_NB, fcntl.LOCK_UN

    def flock(f, op):
        fcntl.flock(f, op)
else:
    import ctypes
    from ctypes import wintypes as W

    _k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    _ntdll = ctypes.WinDLL("ntdll")
    import msvcrt

    class _OVERLAPPED(ctypes.Structure):
        _fields_ = [("Internal", ctypes.c_void_p), ("InternalHigh", ctypes.c_void_p),
                    ("Offset", W.DWORD), ("OffsetHigh", W.DWORD), ("hEvent", W.HANDLE)]

    _k32.LockFileEx.argtypes = [W.HANDLE, W.DWORD, W.DWORD, W.DWORD, W.DWORD, ctypes.POINTER(_OVERLAPPED)]
    _k32.UnlockFileEx.argtypes = [W.HANDLE, W.DWORD, W.DWORD, W.DWORD, ctypes.POINTER(_OVERLAPPED)]
    _FAR = 0x40000000   # the high word of the locked byte's offset: 2^62, past any file's end

    def flock(f, op):
        fd = f if isinstance(f, int) else f.fileno()
        h = msvcrt.get_osfhandle(fd)
        ov = _OVERLAPPED(0, 0, 0, _FAR, None)
        if op & LOCK_UN:
            _k32.UnlockFileEx(h, 0, 1, 0, ctypes.byref(ov))
            return
        flags = (0x2 if op & LOCK_EX else 0) | (0x1 if op & LOCK_NB else 0)
        if not _k32.LockFileEx(h, flags, 0, 1, 0, ctypes.byref(ov)):
            err = ctypes.get_last_error()
            if err in (33, 158):        # ERROR_LOCK_VIOLATION, ERROR_NOT_LOCKED
                raise BlockingIOError(11, "the file is locked")
            raise ctypes.WinError(err)


# ---------------------------------------------------------------- processes

def processes():
    """{pid: (parent, state, processor seconds, start)} of every process:
    state "R" while any thread of it is running or ready to; processor
    seconds its own (Linux adds what it reaped; Windows reaps nothing, and
    spawn()'s Job counts a tree instead)."""
    return _processes_nt() if WINDOWS else _processes_proc()


def _processes_proc():
    tick = os.sysconf("SC_CLK_TCK")
    out = {}
    for d in os.listdir("/proc"):
        if not d.isdigit():
            continue
        try:
            with open(f"/proc/{d}/stat") as f:
                rest = f.read().rsplit(")", 1)[1].split()
        except (OSError, IndexError):
            continue
        out[int(d)] = (int(rest[1]), rest[0], sum(int(x) for x in rest[11:15]) / tick, int(rest[19]))
    return out


def born(pid):
    """A process's start (clock ticks since boot on Linux, its creation
    time on Windows): with its pid, who it is. None when it is gone."""
    if not WINDOWS:
        try:
            with open(f"/proc/{pid}/stat") as f:
                return int(f.read().rsplit(")", 1)[1].split()[19])
        except (OSError, ValueError, IndexError):
            return None
    h = _open_process(int(pid), 0x1000)        # PROCESS_QUERY_LIMITED_INFORMATION
    if not h:
        return None
    try:
        t = [W.FILETIME() for _ in range(4)]
        code = W.DWORD()
        if _k32.GetExitCodeProcess(h, ctypes.byref(code)) and code.value != 259:   # STILL_ACTIVE
            return None
        if not _k32.GetProcessTimes(h, *[ctypes.byref(x) for x in t]):
            return None
        return (t[0].dwHighDateTime << 32) | t[0].dwLowDateTime
    finally:
        _k32.CloseHandle(h)


def alive(pid):
    return born(pid) is not None


if WINDOWS:
    _k32.OpenProcess.restype = W.HANDLE
    _k32.OpenProcess.argtypes = [W.DWORD, W.BOOL, W.DWORD]
    _k32.CloseHandle.argtypes = [W.HANDLE]
    _k32.GetProcessTimes.argtypes = [W.HANDLE] + [ctypes.POINTER(W.FILETIME)] * 4
    _k32.GetExitCodeProcess.argtypes = [W.HANDLE, ctypes.POINTER(W.DWORD)]
    _k32.TerminateProcess.argtypes = [W.HANDLE, ctypes.c_uint]
    _k32.SetPriorityClass.argtypes = [W.HANDLE, W.DWORD]
    _k32.GetPriorityClass.argtypes = [W.HANDLE]
    _k32.GetCurrentProcess.restype = W.HANDLE
    _k32.CreateJobObjectW.restype = W.HANDLE
    _k32.CreateJobObjectW.argtypes = [ctypes.c_void_p, W.LPCWSTR]
    _k32.SetInformationJobObject.argtypes = [W.HANDLE, ctypes.c_int, ctypes.c_void_p, W.DWORD]
    _k32.QueryInformationJobObject.argtypes = [W.HANDLE, ctypes.c_int, ctypes.c_void_p, W.DWORD, ctypes.c_void_p]
    _k32.AssignProcessToJobObject.argtypes = [W.HANDLE, W.HANDLE]
    _k32.TerminateJobObject.argtypes = [W.HANDLE, ctypes.c_uint]
    _k32.IsProcessInJob.argtypes = [W.HANDLE, W.HANDLE, ctypes.POINTER(W.BOOL)]
    _k32.OpenThread.restype = W.HANDLE
    _k32.OpenThread.argtypes = [W.DWORD, W.BOOL, W.DWORD]
    _k32.ResumeThread.argtypes = [W.HANDLE]
    _k32.CreateToolhelp32Snapshot.restype = W.HANDLE
    _k32.CreateToolhelp32Snapshot.argtypes = [W.DWORD, W.DWORD]
    _k32.Thread32First.argtypes = _k32.Thread32Next.argtypes = [W.HANDLE, ctypes.c_void_p]
    _k32.SetErrorMode.argtypes = [ctypes.c_uint]
    _ntdll.NtQuerySystemInformation.argtypes = [ctypes.c_int, ctypes.c_void_p, ctypes.c_ulong,
                                                ctypes.POINTER(ctypes.c_ulong)]
    _ntdll.NtSetInformationProcess.argtypes = [W.HANDLE, ctypes.c_int, ctypes.c_void_p, ctypes.c_ulong]


def _open_process(pid, access):
    return _k32.OpenProcess(access, False, pid)


def _processes_nt():
    """SystemProcessInformation (5): each process, then its threads."""
    size = ctypes.c_ulong(1 << 20)
    while True:
        buf = ctypes.create_string_buffer(size.value)
        got = ctypes.c_ulong(0)
        st = _ntdll.NtQuerySystemInformation(5, buf, size, ctypes.byref(got)) & 0xFFFFFFFF
        if st == 0xC0000004:        # STATUS_INFO_LENGTH_MISMATCH
            size = ctypes.c_ulong(max(got.value, size.value) + (1 << 16))
            continue
        if st:
            return {}
        break
    raw, out, at = buf.raw, {}, 0
    u32 = lambda o: int.from_bytes(raw[o:o + 4], "little")         # noqa: E731
    u64 = lambda o: int.from_bytes(raw[o:o + 8], "little")         # noqa: E731
    while True:
        threads = u32(at + 4)
        create, user, kern = u64(at + 32), u64(at + 40), u64(at + 48)
        pid, parent = u64(at + 80), u64(at + 88)
        state = "S"
        for i in range(threads):
            t = at + 256 + i * 80
            if u32(t + 68) in (1, 2, 7):     # Ready, Running, DeferredReady
                state = "R"
                break
        if pid:
            out[pid] = (parent, state, (user + kern) / 1e7, create)
        nxt = u32(at)
        if not nxt:
            return out
        at += nxt


def load():
    """The machine's load: Linux's one-minute average; Windows has none, so
    the threads running or ready to run now, which is what it averages."""
    if not WINDOWS:
        return os.getloadavg()[0]
    return float(_runnable_nt())


def _runnable_nt():
    size = ctypes.c_ulong(1 << 20)
    while True:
        buf = ctypes.create_string_buffer(size.value)
        got = ctypes.c_ulong(0)
        st = _ntdll.NtQuerySystemInformation(5, buf, size, ctypes.byref(got)) & 0xFFFFFFFF
        if st == 0xC0000004:
            size = ctypes.c_ulong(max(got.value, size.value) + (1 << 16))
            continue
        if st:
            return 0
        break
    raw, n, at = buf.raw, 0, 0
    while True:
        threads = int.from_bytes(raw[at + 4:at + 8], "little")
        if int.from_bytes(raw[at + 80:at + 88], "little"):       # not the idle process
            for i in range(threads):
                t = at + 256 + i * 80
                n += int.from_bytes(raw[t + 68:t + 72], "little") in (1, 2, 7)
        nxt = int.from_bytes(raw[at:at + 4], "little")
        if not nxt:
            return n
        at += nxt


def kill(pid):
    """A process killed at once (SIGKILL; TerminateProcess)."""
    if not WINDOWS:
        import signal
        try:
            os.kill(pid, signal.SIGKILL)
        except OSError:
            pass
        return
    h = _open_process(int(pid), 0x0001)        # PROCESS_TERMINATE
    if h:
        _k32.TerminateProcess(h, 137)
        _k32.CloseHandle(h)


# ---------------------------------------------------------------- below the person's programs

IDLE, BELOW_NORMAL, NORMAL = 0x40, 0x4000, 0x20


def below(pid="self"):
    """Windows: a process below every program of its person's, which is
    born normal: the idle priority class, low IO priority and very low memory
    priority, and no crash box, all of which its children inherit. True if
    it was moved. (Linux: ceiling.below.)

    Low IO, not very low: very low is background IO, which Windows holds
    back while any other IO runs, and Defender reads every file a build
    writes as it is written. A quick check after a change to the core
    passed in 53 and 58 s at very low, 28 and 39 s at low (the same 15
    subjects run); low is still below the person's programs, which are
    normal."""
    if not WINDOWS:
        return False
    me = pid == "self" or int(pid) == os.getpid()
    h = _k32.GetCurrentProcess() if me else _open_process(int(pid), 0x0200 | 0x1000)
    if not h:
        return False
    try:
        moved = _k32.GetPriorityClass(h) != IDLE
        if moved:
            _k32.SetPriorityClass(h, IDLE)
        if me:
            for info, value in ((33, 1), (39, 1)):  # ProcessIoPriority: low; ProcessPagePriority: very low
                v = ctypes.c_ulong(value)
                _ntdll.NtSetInformationProcess(h, info, ctypes.byref(v), 4)
            quiet_crashes()
        return moved
    finally:
        if not me:
            _k32.CloseHandle(h)


def is_below(pid):
    if not WINDOWS:
        return False
    h = _open_process(int(pid), 0x1000)
    if not h:
        return False
    try:
        return _k32.GetPriorityClass(h) == IDLE
    finally:
        _k32.CloseHandle(h)


def nice():
    """Below the project's other work (nice 10 on Linux): Windows, below
    normal, unless already idle."""
    if not WINDOWS:
        try:
            if os.getpriority(os.PRIO_PROCESS, 0) < 10:
                os.setpriority(os.PRIO_PROCESS, 0, 10)
        except OSError:
            pass
        return
    h = _k32.GetCurrentProcess()
    if _k32.GetPriorityClass(h) not in (IDLE, BELOW_NORMAL):
        _k32.SetPriorityClass(h, BELOW_NORMAL)


def quiet_crashes():
    """A crash of anything we run puts no box on the person's screen: the error
    mode, which every child inherits (SEM_FAILCRITICALERRORS,
    SEM_NOGPFAULTERRORBOX, SEM_NOOPENFILEERRORBOX)."""
    if WINDOWS:
        _k32.SetErrorMode(0x0001 | 0x0002 | 0x8000)


# ---------------------------------------------------------------- jobs: a tree, counted and killed

class _JOBOBJECT_BASIC_LIMIT_INFORMATION(ctypes.Structure if WINDOWS else object):
    if WINDOWS:
        _fields_ = [("PerProcessUserTimeLimit", ctypes.c_int64), ("PerJobUserTimeLimit", ctypes.c_int64),
                    ("LimitFlags", W.DWORD), ("MinimumWorkingSetSize", ctypes.c_size_t),
                    ("MaximumWorkingSetSize", ctypes.c_size_t), ("ActiveProcessLimit", W.DWORD),
                    ("Affinity", ctypes.c_size_t), ("PriorityClass", W.DWORD), ("SchedulingClass", W.DWORD)]


class _EXTENDED(ctypes.Structure if WINDOWS else object):
    if WINDOWS:
        _fields_ = [("Basic", _JOBOBJECT_BASIC_LIMIT_INFORMATION), ("IoInfo", ctypes.c_uint64 * 6),
                    ("ProcessMemoryLimit", ctypes.c_size_t), ("JobMemoryLimit", ctypes.c_size_t),
                    ("PeakProcessMemoryUsed", ctypes.c_size_t), ("PeakJobMemoryUsed", ctypes.c_size_t)]


KILL_ON_CLOSE, BREAKAWAY_OK, SILENT_BREAKAWAY_OK = 0x2000, 0x0800, 0x1000
BREAKAWAY = 0x01000000          # CREATE_BREAKAWAY_FROM_JOB: a child that is to outlive us (a server)
_SUSPENDED = 0x4


def _job(flags):
    job = _k32.CreateJobObjectW(None, None)
    if not job:
        return None
    info = _EXTENDED()
    info.Basic.LimitFlags = flags
    _k32.SetInformationJobObject(job, 9, ctypes.byref(info), ctypes.sizeof(info))   # JobObjectExtendedLimitInformation
    return job


_contained = []


def contain():
    """This process and everything it starts from now on die together: on
    Windows, a Job that kills on close, which the system closes when this
    process ends however it ends (Linux has scopes and signals for it:
    the game's share, check/share.py). A server that is to outlive us is started with
    BREAKAWAY among its creationflags."""
    if not WINDOWS or _contained:
        return
    job = _job(KILL_ON_CLOSE | BREAKAWAY_OK)
    if job and _k32.AssignProcessToJobObject(job, _k32.GetCurrentProcess()):
        _contained.append(job)


_jobs = {}      # pid: the Job spawn() put it in


def _main_thread(pid):
    """The one thread of a process just created suspended."""
    class TE(ctypes.Structure):
        _fields_ = [("dwSize", W.DWORD), ("cntUsage", W.DWORD), ("th32ThreadID", W.DWORD),
                    ("th32OwnerProcessID", W.DWORD), ("tpBasePri", ctypes.c_long),
                    ("tpDeltaPri", ctypes.c_long), ("dwFlags", W.DWORD)]
    snap = _k32.CreateToolhelp32Snapshot(0x4, 0)     # TH32CS_SNAPTHREAD
    if snap in (None, W.HANDLE(-1).value):
        return None
    try:
        te = TE()
        te.dwSize = ctypes.sizeof(TE)
        ok = _k32.Thread32First(snap, ctypes.byref(te))
        while ok:
            if te.th32OwnerProcessID == pid:
                return te.th32ThreadID
            ok = _k32.Thread32Next(snap, ctypes.byref(te))
    finally:
        _k32.CloseHandle(snap)
    return None


def spawn(argv, **popen):
    """subprocess.Popen(command(argv), **popen). On Windows the child starts
    in a Job of its own before it runs a single instruction, so everything
    it starts is in it too: tree_cpu() counts the tree's processor time,
    reaped or not, and kill_tree() ends all of it; the Job dies with us."""
    if not WINDOWS:
        return subprocess.Popen(argv, **popen)
    popen["creationflags"] = popen.get("creationflags", 0) | _SUSPENDED
    proc = subprocess.Popen(command(argv), **popen)
    job = _job(KILL_ON_CLOSE)
    if job:
        _k32.AssignProcessToJobObject(job, int(proc._handle))
        _jobs[proc.pid] = job
    tid = _main_thread(proc.pid)
    th = _k32.OpenThread(0x0002, False, tid) if tid else None     # THREAD_SUSPEND_RESUME
    if th:
        _k32.ResumeThread(th)
        _k32.CloseHandle(th)
    proc.job = job
    return proc


def job_cpu(pid):
    """Processor seconds of everything that ever ran in spawn()'s Job of
    pid, ended or not; None where it has none."""
    job = _jobs.get(pid) if WINDOWS else None
    if not job:
        return None
    info = (ctypes.c_int64 * 6)()       # JOBOBJECT_BASIC_ACCOUNTING_INFORMATION: user, kernel, ...
    if not _k32.QueryInformationJobObject(job, 1, info, ctypes.sizeof(info), None):
        return None
    return (info[0] + info[1]) / 1e7


def job_running(pid):
    """Whether any process of pid's Job is still there."""
    job = _jobs.get(pid) if WINDOWS else None
    if not job:
        return None
    info = (ctypes.c_uint32 * 12)()     # ... TotalProcesses at byte 36, ActiveProcesses at 40
    if not _k32.QueryInformationJobObject(job, 1, info, ctypes.sizeof(info), None):
        return None
    return info[10] > 0


def kill_tree(pid):
    """pid and everything under it ended at once: its Job where spawn()
    made one; else the tree as the process table has it, deepest last."""
    job = _jobs.get(pid) if WINDOWS else None
    if job:
        _k32.TerminateJobObject(job, 137)
        return
    procs = processes()
    kids = {}
    for p, (parent, *_) in procs.items():
        kids.setdefault(parent, []).append(p)
    todo, tree = [pid], []
    while todo:
        p = todo.pop()
        tree.append(p)
        todo += kids.get(p, [])
    for p in tree:
        kill(p)


def own_cpu():
    """Processor seconds of this process and everything it ever started:
    Linux, its own and its reaped children's (getrusage); Windows, the Job
    it stands in, which keeps every process that ever ran in it (contain()
    gives it one of its own). None where neither is known."""
    if not WINDOWS:
        import resource
        me, kids = resource.getrusage(resource.RUSAGE_SELF), resource.getrusage(resource.RUSAGE_CHILDREN)
        return me.ru_utime + me.ru_stime + kids.ru_utime + kids.ru_stime
    info = (ctypes.c_int64 * 6)()       # JOBOBJECT_BASIC_ACCOUNTING_INFORMATION: user, kernel, ...
    if not _k32.QueryInformationJobObject(None, 1, info, ctypes.sizeof(info), None):
        return None
    return (info[0] + info[1]) / 1e7


def forget(pid):
    """spawn()'s Job of pid let go, once nothing more is asked of it."""
    job = _jobs.pop(pid, None) if WINDOWS else None
    if job:
        _k32.CloseHandle(job)


def detached(below=True):
    """Popen's arguments for a child that is to outlive the command that
    starts it (a play session's keeper, a long-running helper, a window
    someone asked for). Linux: a session of its own. Windows, where
    start_new_session does nothing: out of the Job contain() keeps the
    command in, which would end it as the command returns, in a process
    group of its own and with no console window; below normal priority
    unless below=False (a window someone plays)."""
    if not WINDOWS:
        return {"start_new_session": True}
    return {"creationflags": BREAKAWAY | 0x08000000 | 0x200 | (0x4000 if below else 0)}


# ---------------------------------------------------------------- running a script by its name

_EXE = (".exe", ".com", ".bat", ".cmd")


def git_bash(name="sh"):
    """Git Bash's sh.exe (or bash.exe, env.exe ...): its usr/bin, found from
    the git on PATH. None where there is none."""
    found = shutil.which(name)
    if found and "system32" not in found.lower():
        return found
    git = shutil.which("git")
    roots = [os.path.dirname(os.path.dirname(git))] if git else []
    roots.append(r"C:\Program Files\Git")
    for root in roots:
        for sub in ("usr\\bin", "bin"):
            p = os.path.join(root, sub, name + ".exe")
            if os.path.isfile(p):
                return p
    return None


def shebang(path):
    """The interpreter line of a script, as [program, args...], or None."""
    try:
        with open(path, "rb") as f:
            first = f.readline(256)
    except OSError:
        return None
    if not first.startswith(b"#!"):
        return None
    words = first[2:].decode("utf-8", "replace").split()
    if words and os.path.basename(words[0]) == "env":
        words = [w for w in words[1:] if w != "-S"]
    return words or None


def runnable(path):
    """Whether path is a file that runs. Linux: its x bit. Windows, where
    os.access(X_OK) is true of any file: a program by its extension (.exe,
    .com, .bat, .cmd, as a FAT disk mounted with showexec says), or a script
    by its #! line, which command() runs it through."""
    if not os.path.isfile(path):
        return False
    if not WINDOWS:
        return os.access(path, os.X_OK)
    return path.lower().endswith((".exe", ".com", ".bat", ".cmd")) or shebang(path) is not None


def command(argv):
    """argv as the system can run it. Linux: as it is. Windows: a script
    named by its path with no .exe runs through its #! line: python3 by
    this interpreter (-X utf8), sh, bash and the like by Git Bash's; a bare
    python3 or python is this interpreter (scoop's python3 is a 32-bit shim,
    which the store's tracer cannot enter); a bare name that only a script on
    PATH has (a game's own bin of commands: a prlimit, say), that script."""
    if not WINDOWS or not argv:
        return argv
    argv = list(argv)
    first = argv[0]
    if first in ("python3", "python"):
        return [sys.executable, *argv[1:]]
    if not os.path.isfile(first) and not os.path.dirname(first) and not shutil.which(first):
        for d in os.environ.get("PATH", "").split(os.pathsep):
            if d and os.path.isfile(os.path.join(d, first)) and shebang(os.path.join(d, first)):
                first = argv[0] = os.path.join(d, first)
                break
    if first.lower().endswith(_EXE) or not os.path.isfile(first):
        return argv
    line = shebang(first)
    if not line:
        return argv
    prog = os.path.basename(line[0])
    if prog.startswith("python"):
        return [sys.executable, "-X", "utf8", *line[1:], first, *argv[1:]]
    exe = git_bash(prog)
    return [exe or prog, *line[1:], first, *argv[1:]]


# ---------------------------------------------------------------- paths and the environment

def slashed(path):
    """A path as the tools spell it: Linux's own; on Windows with "/" for
    "\\" and an upper-case drive (C:/Users/...), which Windows takes as it
    takes its own, so that a path under the repo is the same string
    whoever made it (the store keeps paths from the repo's root)."""
    if not WINDOWS or not path:
        return path
    path = path.replace("\\", "/")
    if len(path) > 1 and path[1] == ":":
        path = path[0].upper() + path[1:]
    return path


# Where a Windows machine's compilers are (a toolchain directory):
# FLOP_TOOLCHAIN, else the game's (its check module's TOOLCHAIN), else
# ~/GAME_ID/toolchain.
TOOLCHAIN = (os.environ.get("FLOP_TOOLCHAIN") or flopgame.hook("TOOLCHAIN") or
             os.path.join(os.path.expanduser("~"), flopgame.define("ID") or "floplib", "toolchain")) if WINDOWS else ""
# What a program on Windows needs of the environment to run at all, and
# what says nothing about what a step does: given to every step, no part
# of its key (check/memo/memo.py's GIVEN is the same kind).
_SYSTEM = ("SYSTEMROOT", "SYSTEMDRIVE", "WINDIR", "COMSPEC", "PATHEXT", "TEMP", "TMP", "USERPROFILE",
           "APPDATA", "LOCALAPPDATA", "PROGRAMDATA", "PROGRAMFILES", "PROGRAMFILES(X86)", "COMMONPROGRAMFILES",
           "NUMBER_OF_PROCESSORS", "PROCESSOR_ARCHITECTURE", "OS", "USERNAME", "COMPUTERNAME")


def toolchain_bins():
    """The bin directories of the compilers in the toolchain directory
    (TOOLCHAIN): TOOLCHAIN/bin,
    TOOLCHAIN/*/bin and an MSYS2's native compilers (msys64/ucrt64/bin and
    the like, never its usr/bin, whose shell is not Git Bash's), those that
    are there."""
    out = []
    subs = sorted(os.listdir(TOOLCHAIN)) if os.path.isdir(TOOLCHAIN) else []
    for d in [TOOLCHAIN] + [os.path.join(TOOLCHAIN, n) for n in subs] +             [os.path.join(TOOLCHAIN, "msys64", n) for n in ("ucrt64", "mingw64", "clang64")]:
        b = os.path.join(d, "bin")
        if os.path.isdir(b):
            out.append(b)
    return out


def system_path():
    """Windows: the PATH a step runs with, in place of Linux's /usr/bin:/bin:
    this Python, the game's own (its check module's WINDOWS_PATH: say,
    a bin of commands of its own, python3 as this Python, since scoop's is a 32-bit
    shim the tracer cannot enter), the toolchain's compilers, Git Bash's
    usr/bin (sh and the commands a shell script uses, ahead of System32's
    find, sort and WSL's bash), the user's own programs (scoop's shims)
    and the system's."""
    sh = git_bash("sh")
    git = os.path.dirname(os.path.dirname(sh)) if sh else None      # .../Git/bin/sh.exe or .../Git/usr/bin/sh.exe
    if git and os.path.basename(git).lower() == "usr":
        git = os.path.dirname(git)
    root = os.environ.get("SYSTEMROOT", r"C:\Windows")
    dirs = [os.path.dirname(sys.executable), *flopgame.hook("WINDOWS_PATH", ()), *toolchain_bins()]
    if git:
        dirs += [os.path.join(git, "usr", "bin"), os.path.join(git, "mingw64", "bin")]
    dirs += flopgame.hook("WINDOWS_AFTER", ())     # what the game's checks run that has no shim of scoop's
    dirs += [os.path.expanduser(r"~\scoop\shims"), os.path.join(root, "System32"), root,
             os.path.join(root, "System32", "Wbem")]
    return os.pathsep.join(dict.fromkeys(d for d in dirs if os.path.isdir(d)))


def real_env(env):
    """The environment a step is started with, from the one its key holds:
    on Linux the same; on Windows its PATH the system's (system_path()),
    what Windows needs to run anything (_SYSTEM), and Python in UTF-8 (the
    tree is UTF-8, Windows' own code page is not)."""
    if not WINDOWS:
        return env
    out = {k: os.environ[k] for k in _SYSTEM if k in os.environ}
    out.update(env)
    if env.get("PATH") == "/usr/bin:/bin":
        out["PATH"] = system_path()
    out.setdefault("PYTHONUTF8", "1")
    out.setdefault("PYTHONPATH", SITE)
    out.setdefault("MSYS", "winsymlinks:native")
    return out


def utf8():
    """Windows: this Python again in UTF-8 mode (-X utf8), when it is not:
    the tree's text is UTF-8, and Windows' own code page would misread it
    and print "…" as "?". Run at a tool's first line; the first process
    waits for the second and exits as it did."""
    if not WINDOWS or sys.flags.utf8_mode:
        return
    contain()
    sys.exit(subprocess.run([sys.executable, "-X", "utf8", *sys.orig_argv[1:]]).returncode)


_patched = []


def run_scripts():
    """Windows: every subprocess this Python starts runs a script by its
    #! line (command()), whichever call starts it (run, Popen,
    check_output), as Linux's execve would: the tools name their scripts
    by path in hundreds of places. Once a process; Linux: nothing."""
    if not WINDOWS or _patched:
        return
    _patched.append(True)
    inner = subprocess.Popen._execute_child

    def execute_child(self, args, executable, *rest, **kw):
        if executable is None and isinstance(args, (list, tuple)):
            args = command([os.fspath(a) for a in args])
        return inner(self, args, executable, *rest, **kw)
    subprocess.Popen._execute_child = execute_child


def c_compiler():
    """The C compiler a tool builds this machine's own programs with (the
    store's tracer, a packer's checker). Linux: cc. Windows: clang, from
    the toolchain's directory or PATH, else an MSYS2 or other gcc that
    makes Windows programs; None when there is none. A gcc that makes
    Linux programs (a cross compiler for a game's core) is never this one."""
    if not WINDOWS:
        return shutil.which("cc")
    found = shutil.which("clang", path=system_path())
    if found:
        return found
    for d in system_path().split(os.pathsep):
        found = shutil.which("gcc", path=d)
        if found and "linux" not in subprocess.run([found, "-dumpmachine"], capture_output=True,
                                                    text=True).stdout:
            return found
    return None


_lf = []


def lf():
    """Windows: text this Python writes is LF and UTF-8, as on Linux, unless
    the call says otherwise: open() for writing gets newline="\n" and,
    without an encoding, UTF-8; stdout and stderr write "\n" as it is.
    Python's own default writes "\r\n" (a header the build makes would
    differ from Linux's, and from git's) in the system's code page."""
    if not WINDOWS or _lf:
        return
    _lf.append(True)
    import builtins
    import io
    real = io.open

    def open_(file, mode="r", buffering=-1, encoding=None, errors=None, newline=None, closefd=True, opener=None):
        if "b" not in mode:
            if encoding is None:
                encoding = "utf-8"
            if newline is None and any(c in mode for c in "wax+"):
                newline = "\n"
        return real(file, mode, buffering, encoding, errors, newline, closefd, opener)
    builtins.open = io.open = open_
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(newline="\n")
        except (AttributeError, ValueError, OSError):
            pass


# ---------------------------------------------------------------- the checks' own programs

def replace(src, dst, tries=40):
    """os.replace, which on Windows is refused while another process has dst
    open or is replacing it too (two compiles of one object, a reader of a
    manifest): tried again for a second or two. Linux: os.replace."""
    if not WINDOWS:
        return os.replace(src, dst)
    import time
    for i in range(tries):
        try:
            return os.replace(src, dst)
        except PermissionError:
            if i == tries - 1:
                raise
            time.sleep(0.05)


def msys_root(exe):
    """The root of the MSYS2 (or Cygwin) an executable belongs to, when it is
    one of its programs (ROOT/usr/bin/X.exe, beside msys-2.0.dll or
    cygwin1.dll), spelt with "/"; else None. Such a compiler speaks of its
    own files as /usr/include/..., which only it can open."""
    if not WINDOWS or not exe:
        return None
    d = os.path.dirname(os.path.abspath(exe))
    if os.path.basename(d).lower() != "bin" or not any(
            os.path.isfile(os.path.join(d, dll)) for dll in ("msys-2.0.dll", "cygwin1.dll")):
        return None
    usr = os.path.dirname(d)
    return slashed(os.path.dirname(usr)) if os.path.basename(usr).lower() == "usr" else None


def from_msys(path, root):
    """A path as an MSYS2 program of root spelt it, as Windows spells it:
    /usr/include/x.h is ROOT/usr/include/x.h, /c/Users/... is C:/Users/...
    Any other path as it is."""
    if not root or not path.startswith("/") or path.startswith("//"):
        return path
    if len(path) > 2 and path[2] == "/" and path[1].isalpha():
        return path[1].upper() + ":" + path[2:]
    if path.startswith("/cygdrive/") and len(path) > 11:
        return path[10].upper() + ":" + path[11:]
    return root + path


def compiler_env(exe, env=None, args=()):
    """The environment a compiler runs in: env as it is, but for an MSYS2
    one on Windows (msys_root; or clang given an MSYS2 as its --sysroot,
    which links through that MSYS2's gcc), whose cc1, as and ld load their
    DLLs from ROOT/usr/bin, put first on PATH for it alone (never for the
    steps: its sh and coreutils are not Git Bash's). None stays None
    elsewhere."""
    root = msys_root(exe)
    for a in args if WINDOWS and not root else ():
        if a.startswith("--sysroot="):
            root = msys_root(os.path.join(a.split("=", 1)[1], "usr", "bin", "sh.exe"))
    if not root:
        return env
    out = dict(os.environ if env is None else env)
    out["PATH"] = os.path.join(root, "usr", "bin").replace("/", "\\") + os.pathsep + out.get("PATH", "")
    return out


SITE = os.path.join(HERE, "site")    # site/sitecustomize.py beside this file: it imports this file as port

if WINDOWS:
    lf()
    run_scripts()
    os.environ.setdefault("PYTHONUTF8", "1")
    if SITE not in os.environ.get("PYTHONPATH", "").split(os.pathsep):
        os.environ["PYTHONPATH"] = os.pathsep.join(p for p in (SITE, os.environ.get("PYTHONPATH")) if p)
    # Pillow, which the tools' pictures use (a Linux system's Python has it): in
    # TOOLCHAIN/python, never in its person's own Python.
    if os.path.isdir(os.path.join(TOOLCHAIN, "python")) and os.path.join(TOOLCHAIN, "python") not in sys.path:
        sys.path.append(os.path.join(TOOLCHAIN, "python"))
