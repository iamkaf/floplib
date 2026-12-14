#!/usr/bin/env python3
"""land/worker.py: the machine a job runs on: this one, or the remote.

A job (a lane's quick check, main's check after, a tour) asks for a worker
here and gets the remote (tools/land/land.toml's [remote]: a Windows
machine's WSL, land/remote.py) when it says it has room and nobody holds
its turn (land/turns.py: a job on Windows itself, which runs above all of
WSL there), this machine otherwise. Nothing ever fails because the remote is away: a job the remote
does not answer, or answers with anything but what the job asks of it,
runs again here, which says so.

    python3 game/floplib/land/worker.py     where a job would run now, and why

FLOP_WORKER=here keeps every job here (the remote's own jobs say it, so a
check there never asks for another remote). Standard library only."""

import os
import re
import shlex
import subprocess
import sys
import time

sys.dont_write_bytecode = True   # nothing written into the tree it checks
import conf  # noqa: E402

UP_TIMEOUT = 75                 # seconds remote.py up may take: ssh, then WSL waking from idle


def remote(verb, *a, **kw):
    """land/remote.py verb a..., run in ROOT: subprocess.run's result."""
    return subprocess.run([sys.executable, os.path.join(conf.HERE, "remote.py"), verb, *a], cwd=conf.ROOT, **kw)


def room():
    """(how many more jobs the remote takes, the words why): 0 when down."""
    if not conf.REMOTE:
        return 0, "no remote (tools/land/land.toml names none)"
    if os.environ.get("FLOP_WORKER") == "here":
        return 0, "FLOP_WORKER=here"
    import turns
    holding = [] if turns.held() else turns.holders()
    if holding:     # a job on the remote's own side (Windows), which outranks all of WSL there
        return 0, f"{conf.REMOTE}'s turn is held ({'; '.join(holding)})"
    try:
        p = remote("up", capture_output=True, text=True, timeout=UP_TIMEOUT)
    except subprocess.TimeoutExpired:
        return 0, f"remote.py up said nothing in {UP_TIMEOUT} s"
    said = (p.stdout + p.stderr).strip()
    if p.returncode:
        return 0, f"{conf.REMOTE} is down" + (f": {said.splitlines()[-1]}" if said else "")
    m = re.search(r"room for (\d+)", said)
    n = int(m.group(1)) if m else 0
    return n, f"{conf.REMOTE} is up, room for {n}" if n else f"{conf.REMOTE} is up and full"


def up_and_full(why):
    """Whether room()'s words say the remote answered but takes no more now."""
    return why == f"{conf.REMOTE} is up and full"


def pick():
    """("remote" or "here", the words why)."""
    n, why = room()
    return ("remote" if n > 0 else "here"), why


def full_words(covered, failed):
    """The full check's verdict, a line: "ok: ..." when each leg passed,
    "FAIL: ..." when one failed."""
    return ("FAIL: " + "; ".join(failed) + ("; and " + "; ".join(covered) if covered else "")) if failed \
        else "ok: " + "; ".join(covered)


def on_remote(rev, argv, env=None, timeout=None, flags=()):
    """argv on the remote in the tree of commit rev: (exit status, output,
    seconds), or (None, the words why, seconds) when the remote's command
    could not start. flags go to remote.py run (--class=C, --idle)."""
    t0 = time.monotonic()
    try:            # the remote's run takes shell text: argv quoted, as one word
        p = remote("run", *flags, rev, "--", " ".join(shlex.quote(a) for a in argv),
                   capture_output=True, text=True, timeout=timeout, env=env)
    except OSError as e:
        return None, f"remote.py run: {e}", time.monotonic() - t0
    except subprocess.TimeoutExpired:
        return None, f"remote.py run gave no answer in {timeout} s", time.monotonic() - t0
    return p.returncode, p.stdout + p.stderr, time.monotonic() - t0


def job(rev, argv, verdict, here, say=print, env=None, timeout=None, flags=()):
    """A job, on the worker it gets. On the remote, argv runs in the tree of
    rev; verdict(status, output) says whether its answer is taken (else it
    dropped out, or said what only this machine may say, and it runs again
    here). here() runs it on this machine. Returns ("remote", status,
    output, seconds) or ("here", whatever here() returned)."""
    where, why = pick()
    if where == "remote":
        say(f"   the worker: {conf.REMOTE} ({why}); {rev[:9]} there")
        status, out, secs = on_remote(rev, argv, env=env, timeout=timeout, flags=flags)
        if status is not None and verdict(status, out):
            return "remote", status, out, secs
        said = [line for line in out.strip().splitlines() if not line.startswith("remote: ")]
        say(f"   {conf.REMOTE}, after {secs:.0f} s: {(said or [f'exit {status}'])[-1].strip()}: again on {conf.HERE_NAME}")
    else:
        say(f"   the worker: {conf.HERE_NAME} ({why})")
    return "here", here()


def main():
    where, why = pick()
    print(f"{conf.REMOTE if where == 'remote' else conf.HERE_NAME}: {why}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
