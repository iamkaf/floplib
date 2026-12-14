#!/usr/bin/env python3
"""land/check.py [--full]: a game's quick or full check, on the worker it
gets: what a lane runs before it lands (a game's tools/land/check runs
this), and what land.py runs on main after a landing (FLOP_MAIN).

The check (tools/land/land.toml's check.quick or check.full, from the
tree's root) runs on the worker it gets (land/worker.py): the remote when
it has room and the tree is committed, in the tree of HEAD there; this
machine otherwise, under nice. Only a pass is taken from the remote:
anything else (a failure, the remote gone, the remote full) runs again
here, whose verdict stands. A lane's pass is recorded by the tree its files
make, for land.py's preflight.

The web check (check.web, a command from the tree's root, such as a game's
web build played headless by floplib's web/check.mjs) runs after a quick
check that passed, on this machine, which has the browser: a failure is a
subject of its own, "== web: FAIL, ...", so main's check after backs out a
landing that broke the web build as it does any other; over its cap
(check.cap_web, 300 s) it is slow, not broken. A remote's job leaves it to
the machine that asked.

--full is the full check: its verdict also goes into build/full/COMMIT.txt,
where land.py reads it, with the trace it played to (check.trace, a
pattern whose group is the trace, said as check.trace_words) when the
check prints one. land.py runs it after on a green main; a lane never runs
it before landing.

    tools/land/check [--full]       from the repo's root or a worktree's

The last line is the verdict: "ok: ..." or "FAIL ...", the failure's own
lines before it; a check that ran out of its cap says "over its CAP s cap"
(land.py's missed(): slow, not broken). FLOP_CHECK_COMMAND replaces the
check's command, for a rehearsal. Standard library only."""

import os
import re
import subprocess
import sys
import time

sys.dont_write_bytecode = True   # nothing written into the tree it checks
import conf  # noqa: E402
import worker

ROOT = conf.ROOT
FULL = sys.argv[1:2] == ["--full"]
FORM = "full" if FULL else "quick"
CMD = os.environ.get("FLOP_CHECK_COMMAND") or conf.get(f"check.{FORM}", f"tools/check/check {FORM}")
CAP = conf.get(f"check.cap_{FORM}", 600 if FULL else 120)   # seconds: a backstop for a hang (the check holds its own)
PASSED = re.compile(rf"^ok   {FORM} check: .*", re.M)
TRACE = conf.get("check.trace") and re.compile(conf.get("check.trace"), re.M)
REMOTE = bool(os.environ.get("FLOP_REMOTE"))        # this is the remote, running a job of ours
WEB = conf.get("check.web")                          # the web check, after a quick check that passed
WEB_CAP = conf.get("check.cap_web", 300)


def say(*a):
    print(*a, flush=True)


def here():
    """The check in ROOT, on this machine: (exit, output, seconds)."""
    t0 = time.monotonic()
    nice = [] if REMOTE else ["nice", "-n", "19"]
    try:
        p = subprocess.run(nice + ["sh", "-c", CMD], cwd=ROOT, capture_output=True, text=True, timeout=CAP,
                           stdin=subprocess.DEVNULL)
        return p.returncode, p.stdout + p.stderr, time.monotonic() - t0
    except subprocess.TimeoutExpired as e:
        out = (e.stdout or b"").decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
        return None, out, time.monotonic() - t0


def where():
    return conf.REMOTE if REMOTE else conf.HERE_NAME


def words(code, out, secs):
    """The output's lines and its verdict, as land.py reads them: (verdict, exit)."""
    lines = out.rstrip().splitlines()
    if code == 0:     # the last 20 lines, and the floppy's size wherever it fell (land.py record_size reads it)
        for line in [l for l in lines[:-20] if l.startswith("the floppy: ")] + lines[-20:]:
            say(f"  | {line}")
        say(f"ok   {FORM} check: passed in {secs:.1f} s on {where()}")
        return f"ok: {FORM} check on {where()}: passed in {secs:.1f} s", 0
    for line in lines[-40:]:
        say(f"  | {line}")
    label = where() if FULL else "check"      # land.py's failed_subjects() reads the full check's by machine
    if code is None:
        say(f"== {label}: OVER its {CAP} s cap on {where()}, stopped")
        return f"FAIL {FORM} check over its {CAP} s cap on {where()}: stopped, no failure seen", 1
    why = next((l.strip() for l in reversed(lines) if l.strip()), f"exit {code}")
    say(f"== {label}: FAIL, {why}")
    return f"FAIL {FORM} check on {where()}: {why}", 1


def local():
    code, out, secs = here()
    said, status = words(code, out, secs)
    if FULL:
        said = full_verdict(code, out, secs, where())
    return said, status


def full_verdict(code, out, secs, on):
    """The full check's verdict, as worker.full_words says it, with the
    trace it played to."""
    want = TRACE.findall(out) if TRACE else []
    if code == 0:
        return worker.full_words([f"{on}: {CMD} passed in {secs:.0f} s"
                                  + (f", {conf.get('check.trace_words', 'trace')} {want[-1]}" if want else "")], [])
    why = "over its cap" if code is None else next((l.strip() for l in reversed(out.splitlines()) if l.strip()),
                                                   f"exit {code}")
    return worker.full_words([], [f"{on}: {why}"])


def web():
    """The web check, here, after a quick check that passed: (verdict's
    words, exit). Its own lines are said as they are; a failure is the
    subject "web"."""
    t0 = time.monotonic()
    nice = [] if REMOTE else ["nice", "-n", "19"]
    try:
        p = subprocess.run(nice + ["sh", "-c", WEB], cwd=ROOT, capture_output=True, text=True, timeout=WEB_CAP,
                           stdin=subprocess.DEVNULL)
        code, out = p.returncode, p.stdout + p.stderr
    except subprocess.TimeoutExpired as e:
        code, out = None, (e.stdout or b"").decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
    secs = time.monotonic() - t0
    lines = out.rstrip().splitlines()
    for line in lines[-12 if code == 0 else -40:]:
        say(f"  | {line}")
    if code == 0:
        say(f"ok   web: passed in {secs:.1f} s on {where()}")
        return f"web passed in {secs:.1f} s", 0
    if code is None:
        say(f"== web: OVER its {WEB_CAP} s cap on {where()}, stopped")
        return f"FAIL {FORM} check's web over its {WEB_CAP} s cap on {where()}: stopped, no failure seen", 1
    why = next((l.strip() for l in reversed(lines) if l.strip()), f"exit {code}")
    say(f"== web: FAIL, {why}")
    return f"FAIL {FORM} check on {where()}: web: {why}", 1


def land(*a):
    p = subprocess.run([sys.executable, os.path.join(conf.HERE, "land.py"), *a], cwd=ROOT,
                       capture_output=True, text=True)
    return p.stdout.strip().splitlines()[-1] if p.stdout.strip() else ""


def head():
    return subprocess.run(["git", "rev-parse", "HEAD"], cwd=ROOT, capture_output=True, text=True).stdout.strip()


def main():
    t0 = time.monotonic()
    mains = bool(os.environ.get("FLOP_MAIN")) or FULL   # main's own (or a full check, of a clean copy)
    tree = "main's" if mains or REMOTE else land("tree")   # clean: the remote may take it
    whole = None if mains or REMOTE else land("worktree")
    sha = head()
    if REMOTE or os.environ.get("FLOP_WORKER") == "here":
        said, code = local()
    elif FULL and not conf.get("check.full_remote", True):
        say(f"   the worker: {conf.HERE_NAME} (the full check stays here: check.full_remote)")
        said, code = local()
    elif not tree:
        say(f"   the worker: {conf.HERE_NAME} (uncommitted changes: the remote checks a commit)")
        said, code = local()
    else:
        got = worker.job(sha, ["tools/land/check"] + (["--full"] if FULL else []),
                         lambda status, out: status == 0 and bool(PASSED.search(out)), local, say=say,
                         timeout=CAP + 120,
                         flags=("--class=full" if FULL else "--class=main" if mains else "--class=check",))
        if got[0] == "here":
            said, code = got[1]
        else:
            _, status, out, secs = got
            for line in out.splitlines():
                say(f"  {line}")
            ran = PASSED.findall(out)[-1]
            m = re.search(r"passed in ([\d.]+) s", ran)
            said, code = f"ok: {FORM} check on {conf.REMOTE}: passed in {m.group(1) if m else '?'} s, " \
                         f"{secs:.1f} s from asking", 0
            if FULL:          # the remote's own verdict, with its trace
                said = next((l.strip() for l in reversed(out.splitlines()) if l.strip().startswith("ok: ")), said)
    if code == 0 and WEB and not FULL and not REMOTE:
        words_, code = web()
        said = f"{said}; {words_}" if code == 0 else words_
    if code == 0 and whole:
        land("passed", whole)     # kept by the tree the files made, for land.py's preflight
    if FULL and not REMOTE:
        said += f"; {time.monotonic() - t0:.0f} s on the clock"
        os.makedirs(os.path.join(ROOT, "build", "full"), exist_ok=True)
        with open(os.path.join(ROOT, "build", "full", f"{sha[:9]}.txt"), "w") as f:
            f.write(f"the full check of {sha}, {time.strftime('%Y-%m-%d %H:%M')}\n{said}\n")
    say(said)
    return code


if __name__ == "__main__":
    sys.exit(main())
