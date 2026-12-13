"""check/share.py: the machine's share a game's checks run in, when the
game gives none of its own (check/flopgame.py's share()).

floplib's store and runner ask the share when a step may run, how many
processors the check may keep busy, and what a step used. This one shares
nothing: every step runs at once, where it was asked from, and the check
keeps every processor busy. A game that runs many checks on one machine
beside its person's own programs gives a share of its own, with these
names, from its check module (check/README.md): one game's holds every
step below its person's programs, in turns, and main's check ahead of
every branch's.

Standard library only."""

import os
import sys
import time

sys.path.insert(1, os.path.dirname(os.path.abspath(__file__)))
import port  # noqa: E402  check/port.py

NAME = None         # the systemd slice the work runs in (FLOP_SLICE), None for none
AHEAD = 0           # processors past what a check of main's used that the rest leave it to grow into
CAP = 3600          # seconds of processor time a subject of the check may use
STALL = 600         # seconds a subject may sit with nothing runnable and no processor used
POOLS = {"check": os.cpu_count() or 4}


def adopt():
    """Move this process into the share's ground for work: nothing here."""


def nice():
    """Below the rest of the game's work: nothing here."""


def watch():
    """Take what a share needs from the main thread: here, a Windows Job,
    so what a check starts ends with it."""
    if port.WINDOWS:
        port.contain()


def record(what, secs, cpu):
    """What a step used, for its next turn: nothing kept here."""


def room():
    """The processors' worth of subjects a quick check keeps busy at once:
    every processor."""
    return os.cpu_count() or 4


def held(pool="cpu"):
    """Whether this process holds a turn of pool already: always, here."""
    return True


def who():
    return os.path.basename(os.getcwd())


def first(on=True, want=None):
    """A check of main's says it runs, so the rest stand back: nothing here."""


def lead():
    """The subject a check ends with, run first: nothing here."""
    return None


def keep_lead(d, again=False):
    pass


def drop_lead(d):
    pass


def own_unit():
    return ""


def cgroup(pid="self"):
    try:
        with open(f"/proc/{pid}/cgroup") as f:
            return f.read().strip().rsplit(":", 1)[-1]
    except OSError:
        return ""


class Turn:
    """A turn for what: given at once, here. Never light (a step runs below
    everything, share.adopt) and never free (what it used is counted)."""

    def __init__(self, what, want=None, pool="cpu", expect=None, first=None):
        self.what, self.pool, self.got = what, pool, True
        self.light = self.free = False

    def ready(self):
        return True

    def wait(self):
        return self

    def release(self):
        pass

    def __enter__(self):
        return self.wait()

    def __exit__(self, *exc):
        self.release()


def table():
    """{pid: (parent, state, seconds of processor, its own and its reaped children's)}."""
    return {pid: p[:3] for pid, p in port.processes().items()}


def tree_cpu(pid, procs=None):
    """(seconds of processor pid and everything under it has used, whether
    any of it is runnable): the live processes' own and what they reaped.
    Windows reaps nothing into a parent: where port.spawn() gave pid a Job,
    the Job's count, which keeps every process that ever ran in it."""
    job = port.job_cpu(pid)
    if job is not None:
        return job, bool(port.job_running(pid))
    procs = procs if procs is not None else table()
    kids = {}
    for p, (parent, _, _) in procs.items():
        kids.setdefault(parent, []).append(p)
    total, running, todo = 0.0, False, [pid]
    while todo:
        p = todo.pop()
        if p in procs:
            total += procs[p][2]
            running |= procs[p][1] == "R"
            todo += kids.get(p, [])
    return total, running


def ended(proc):
    """Whether a Popen has exited, without reaping it, so its zombie's
    processor time (with everything it reaped) can still be read."""
    if port.WINDOWS:
        return proc.poll() is not None
    try:
        return os.waitid(os.P_PID, proc.pid, os.WEXITED | os.WNOHANG | os.WNOWAIT) is not None
    except ChildProcessError:
        return True


class Meter:
    """Watches a running step: what processor it has used, and whether it is
    over its allowance (cap) or stuck (nothing runnable, nothing used, for
    STALL seconds)."""

    def __init__(self, proc, cap=CAP):
        self.proc, self.cap = proc, cap
        self.cpu, self.moved = 0.0, time.monotonic()

    def look(self, procs=None):
        """None while all is well, else why it must be stopped."""
        cpu, running = tree_cpu(self.proc.pid, procs)
        if cpu > self.cpu or running:
            self.moved = time.monotonic()
        self.cpu = max(self.cpu, cpu)
        if self.cpu > self.cap:
            return f"used {self.cap} s of processor time and had not ended"
        if time.monotonic() - self.moved > STALL:
            return f"stuck: nothing of it ran for {STALL} s"
        return None
