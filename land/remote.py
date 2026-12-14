#!/usr/bin/env python3
"""land/remote.py: jobs on the remote, a Windows machine's WSL distribution,
run from here over ssh (tools/land/land.toml's [remote]).

In the distribution `remote.distro`, the game's folder `remote.home` holds a
bare mirror of the repo (mirror.git), one worktree per job (jobs/ID) and
the store its checks share (store/, FLOP_STORE). This machine pushes a
commit to the mirror (only the objects it lacks), and the job runs in a
worktree of it, its output streamed back and its exit status returned.
WSL's machine runs below normal priority on Windows; in it, the checks
run first, other work below them (niced) and idle work on what is left. A job takes one of eight slots, trees kept
between jobs with their build/, so a lane's build there is seconds, as in
its own worktree; --keep gives it a tree of its own, kept.

    remote.py run [--keep] [--idle | --class=C] [--put LOCAL[=THERE]] [--get THERE[=LOCAL]] REV -- CMD ...
                        CMD (shell text, its words joined as ssh joins them)
                        in REV's tree there, in its class's turn (WAITS; from
                        CMD unless said): --idle for work nothing waits on,
                        which takes only what the checks leave; --put sends
                        files or directories into the tree first, --get
                        brings them back after
    remote.py up        reachable? jobs running, room for how many
    remote.py status    what of ours runs there
    remote.py stop      stops all of it: every job, and the distribution
    remote.py setup     makes the distribution ready (once; again is harmless):
                        its one program, its folders, the mirror, and the
                        packages (remote.sh's, and remote.packages)

Nothing of ours starts by itself: WSL starts the distribution when a job
asks and shuts it down when it has been idle. A job dies with its ssh
session (Ctrl-C here, or this machine going away): the job's runner watches
its stdin. Standard library only."""

import base64
import os
import shlex
import subprocess
import sys
import time

sys.dont_write_bytecode = True   # nothing written into the tree it checks
import conf  # noqa: E402

ROOT = conf.ROOT
HOST = os.environ.get("FLOP_REMOTE_HOST") or conf.get("remote.ssh")
DISTRO = conf.get("remote.distro", "floplib")
HOME = conf.get("remote.home", f"/srv/{conf.NAME}")
NAME = conf.REMOTE
SSH = ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=10"]

# The one program installed in the distribution: runs the shell text given
# base64-encoded as its one argument, stdin and stdout untouched. Everything
# else is sent with each call, so what runs there is always this checkout's.
PJ = '#!/bin/sh\neval "$(printf %s "$1" | base64 -d)"\n'


def pj(script):
    """The command line, for cmd.exe on the remote, that runs script (shell
    text) as root in the distribution: base64 keeps it whole."""
    return f"wsl.exe -d {DISTRO} -u root --exec {HOME}/bin/pj {base64.b64encode(script.encode()).decode()}"


def wsl(script, stdin=None, capture=False, timeout=None):
    return subprocess.run(SSH + [HOST, pj(script)], stdin=stdin, capture_output=capture, text=capture, timeout=timeout)


def powershell(script):
    """The command line, for cmd.exe on the remote, that runs a PowerShell
    script: encoded, so no quote is lost on the way."""
    return f"powershell -NoProfile -NonInteractive -EncodedCommand {base64.b64encode(script.encode('utf-16-le')).decode()}"


def lower():
    """WSL's machine, below the remote's own programs: its processors are
    the threads of vmmemWSL, which WSL starts at normal priority. In the
    background, beside a job: started, and waited on after."""
    return subprocess.Popen(SSH + [HOST, powershell("Get-Process vmmemWSL -ErrorAction SilentlyContinue | "
                                                    "% { $_.PriorityClass = 'BelowNormal' }")],
                            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def remote_sh():
    """remote.sh without its comment lines (cmd.exe's line holds 8191), with
    the game's folder and the extra packages."""
    extra = " ".join(conf.get("remote.packages", []))
    with open(os.path.join(conf.HERE, "remote.sh")) as f:
        return f"EXTRA={shlex.quote(extra)}\n" + "".join(
            f"H={HOME}\n" if l.startswith("H=") else l for l in f if not l.lstrip().startswith("#"))


def git(*a, **kw):
    return subprocess.run(["git", *a], cwd=ROOT, check=True, capture_output=True, text=True, **kw).stdout.strip()


def push(sha, ref):
    """sha onto the mirror as ref, and main as main: git's own transport,
    through ssh and wsl.exe, so only what the mirror lacks crosses (main is
    what it advertises, which every lane's commit mostly shares)."""
    env = dict(os.environ, GIT_SSH_VARIANT="simple",
               GIT_SSH_COMMAND=f"{sys.executable} {os.path.abspath(__file__)} git-ssh")
    # main only tells the mirror what it has: losing its race to another
    # push (its lock) is harmless; the job's own ref must arrive.
    for _ in range(3):
        p = subprocess.run(["git", "push", "--porcelain", "--no-verify", "-f", f"remote:{HOME}/mirror.git",
                            f"{sha}:{ref}", "main:refs/heads/main"], cwd=ROOT, env=env, capture_output=True, text=True)
        if any(l.split("\t")[0] in ("*", "+", " ", "=") and f":{ref}\t" in l for l in p.stdout.splitlines()):
            return
        time.sleep(0.3)
    sys.exit(f"error=could not put {sha[:9]} on {NAME}: " + " / ".join((p.stdout + p.stderr).strip().splitlines()[-4:]))


def git_ssh(args):
    """GIT_SSH_COMMAND: git gives `[options] remote COMMAND`; COMMAND runs in the distribution."""
    sys.exit(wsl(f"cd {HOME} && exec {args[-1]}").returncode)


# A job's class decides its turn there (remote.sh's job_run), with how long
# it waits for it before it gives up (exit 198, and this machine takes it).
# Lanes' checks go one at a time, with one more waiting at most CHECK s
# (beside another a check takes half as long again); main's check after a
# landing has a turn of its own (it mostly finds the lane's subjects kept:
# seconds); the full check takes the lanes' turn for as long as it runs
# (waiting at most 20 s), and lanes' checks run here meanwhile.
WAITS = {"check": 20, "main": 120, "full": 20, "idle": 0, "other": 0}


def job_class(text):
    """The class of a job by what it runs, when the caller did not say."""
    if os.environ.get("FLOP_MAIN") and os.environ.get("FLOP_MAIN_SLICE"):   # main's, by land.py's units
        return "main"
    if "check full" in text or "check --full" in text:
        return "full"
    if "check" in text:
        return "check"
    return "other"


def pair(arg):
    """--put LOCAL[=THERE], --get THERE[=LOCAL]: (first, second); the
    second, unsaid, is the first when that is relative, else its name."""
    a, _, b = arg.partition("=")
    return a, b or (a if not os.path.isabs(a) else os.path.basename(a.rstrip("/")))


def send(job, puts):
    """Files and directories from here into the job's tree, before it runs:
    a tar, streamed to jobs/ID.in.tar there. A relative LOCAL is from the
    caller's directory; THERE from the tree's root."""
    import tarfile
    p = subprocess.Popen(SSH + [HOST, pj(f"cat > {HOME}/jobs/{job}.in.tar")], stdin=subprocess.PIPE)
    with tarfile.open(fileobj=p.stdin, mode="w|") as tar:
        for local, there in puts:
            tar.add(local, arcname=os.path.normpath(there))
    p.stdin.close()
    if p.wait():
        sys.exit(f"error=could not send {', '.join(l for l, _ in puts)} to {NAME}")


def fetch(job, gets):
    """The job's GETS back here, after it ran: THERE (from the tree's root)
    to LOCAL (from the caller's directory), files or directories."""
    import tarfile
    p = subprocess.Popen(SSH + [HOST, pj(f"f={HOME}/jobs/{job}.out.tar; [ -f $f ] && cat $f; rm -f $f")],
                         stdout=subprocess.PIPE)
    where = {os.path.normpath(t): l for t, l in gets}
    got = set()
    try:
        with tarfile.open(fileobj=p.stdout, mode="r|") as tar:
            for m in tar:
                top = next((t for t in where if m.name == t or m.name.startswith(t + "/")), None)
                if top is None:
                    continue
                dest = os.path.join(where[top], os.path.relpath(m.name, top)) if m.name != top else where[top]
                m.name = os.path.relpath(os.path.abspath(dest), "/")
                tar.extract(m, "/", filter="data")
                got.add(top)
    except tarfile.ReadError:
        pass                                # nothing came: the job made none of them
    p.wait()
    for t in where:
        if t not in got:
            print(f"remote: {t} was not there to bring back", file=sys.stderr)


def run(args):
    keep, kind, puts, gets = False, None, [], []
    while args and (args[0] in ("--keep", "--idle", "--put", "--get") or args[0].startswith("--class=")):
        if args[0] == "--keep":
            keep = True
        elif args[0] in ("--put", "--get") and len(args) > 1:
            (puts if args[0] == "--put" else gets).append(pair(args[1]))
            args = args[1:]
        else:
            kind = "idle" if args[0] == "--idle" else args[0].split("=", 1)[1]
        args = args[1:]
    if len(args) < 3 or args[1] != "--" or kind not in (None, *WAITS):
        sys.exit("usage: remote.py run [--keep] [--idle | --class=check|main|full|other] "
                 "[--put LOCAL[=THERE]] [--get THERE[=LOCAL]] REV -- CMD ...")
    rev, cmd = args[0], args[2:]
    kind = kind or job_class(" ".join(cmd))
    try:
        sha = git("rev-parse", "--verify", rev + "^{commit}")
    except subprocess.CalledProcessError:
        sys.exit(f"error=no commit {rev}")
    t0 = time.time()
    job = f"{time.strftime('%m%d-%H%M%S')}-{os.getpid()}"
    push(sha, f"refs/jobs/{job}")
    if puts:
        send(job, puts)
    t1 = time.time()
    there = " ".join(shlex.quote(a) for a, _ in gets)
    script = (remote_sh() + f"\njob_run {job} {sha} {int(keep)} {kind} {WAITS[kind]} {shlex.quote(' '.join(cmd))}"
              f" {shlex.quote(there)}\n")
    # stdin a pipe we hold open: when this process goes, the job sees EOF and stops.
    r, w = os.pipe()
    p = subprocess.Popen(SSH + [HOST, pj(script)], stdin=r)
    os.close(r)
    low = lower()
    try:
        code = p.wait()
    except KeyboardInterrupt:
        os.close(w)
        p.wait()
        code = 130
    else:
        os.close(w)
    low.wait()
    if gets and code != 130:
        fetch(job, gets)
    print(f"remote: {job} exit {code}: {t1 - t0:.1f} s to put {sha[:9]} there, {time.time() - t1:.1f} s to run",
          file=sys.stderr)
    sys.exit(code)


def jobs():
    """The jobs running, as lines `ID SECONDS CMD`, or None if the remote cannot be reached."""
    try:
        p = wsl(remote_sh() + "\njob_list\n", capture=True, timeout=60)
    except subprocess.TimeoutExpired:
        return None
    if p.returncode:
        return None
    return [l for l in p.stdout.splitlines() if l.strip()]


def up(_):
    js = jobs()
    if js is None:
        print("remote: unreachable, room for 0")
        sys.exit(1)
    # Room for lanes' checks: one running and one waiting at most, none while
    # the full check holds or waits for their turn (WAITS). "N running":
    # the checks and the full check running or waiting, not idle work.
    checks = [j for j in js if "[check]" in j]
    full = [j for j in js if "[full]" in j]
    busy = [j for j in js if "[idle]" not in j]
    room = 0 if full else max(0, 2 - len(checks))
    print(f"remote: up, {len(checks) + len(full)} running ({len(busy) - len(checks) - len(full)} other, "
          f"{len(js) - len(busy)} idle beside), room for {room}")


def status(_):
    js = jobs()
    if js is None:
        print("remote: unreachable (or the distribution is not set up: remote.py setup)")
        sys.exit(1)
    for l in js:
        print("  " + l)
    p = wsl(remote_sh() + "\nusage\n", capture=True, timeout=60)
    print(f"remote: {len(js)} jobs of ours running; {p.stdout.strip()}")


def stop(_):
    """Every job, then the distribution itself: nothing of ours left running."""
    try:
        wsl(remote_sh() + "\njob_stop_all\n", timeout=60)
    except subprocess.TimeoutExpired:
        pass
    p = subprocess.run(SSH + [HOST, powershell(
        f"wsl.exe --terminate {DISTRO} | Out-Null; "
        f"(wsl.exe -l --running) -replace \"`0\", '' | Select-String -Quiet '^{DISTRO}'")],
        capture_output=True, text=True, timeout=120)
    if p.stdout.strip() == "True":
        sys.exit("remote: the distribution is still running")
    print(f"remote: stopped; nothing of ours runs on {NAME}")


def setup(_):
    """The distribution's one program, its folders, the mirror and the packages."""
    b64 = base64.b64encode(PJ.encode()).decode()
    p = subprocess.run(["ssh", HOST, f"wsl.exe -d {DISTRO} -u root --exec sh -c \"mkdir -p {HOME}/bin && "
                                     f"echo {b64} | base64 -d > {HOME}/bin/pj && chmod +x {HOME}/bin/pj\""])
    if p.returncode:
        sys.exit("error=could not install pj")
    sys.exit(wsl(remote_sh() + "\nsetup\n").returncode)


VERBS = {"run": run, "up": up, "status": status, "stop": stop, "setup": setup, "git-ssh": git_ssh}

if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1] not in VERBS:
        sys.exit(__doc__)
    if not HOST:
        sys.exit("remote: tools/land/land.toml names no remote ([remote] ssh = \"...\")")
    VERBS[sys.argv[1]](sys.argv[2:])
