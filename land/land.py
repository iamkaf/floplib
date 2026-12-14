#!/usr/bin/env python3
"""land/land.py: a lane's branch goes onto main in seconds, merge first,
and is checked after, on main; a landing that turns main red is backed out
by itself. A game runs it as tools/land/land.py, with its settings in
tools/land/land.toml (README.md). Standard library only.

    tools/land/land.py [BRANCH] [--no-wait] [--no-full]
    tools/land/land.py --first BRANCH      put BRANCH's landing first
    tools/land/land.py --queue             the landings waiting, in order
    tools/land/land.py --after             check the landings on main not yet checked
    tools/land/land.py --status [--json]   whether main is green, and what turned it red
    tools/land/land.py --recheck           main's quick check on its tip, as the check after
                                           runs it: main's colour from its verdict, and a
                                           main-red task it answers closed

BRANCH is the current one when not given. One landing at a time on the
machine, the rest wait in a queue, first come first served (queue()); a
branch refused for a reason not its own goes before them when it comes
back, and one put first (--first) before all. Each takes seconds:

 1. It refuses, in a second, with the one thing to do: nothing to land;
    uncommitted or untracked files in the branch's worktree; a branch
    whose own quick check did not pass on its tip, or was never run
    (quick_passed(): a record tools/land/check leaves when it passes on a
    committed tree; never a run); a merge that clashes.
 2. It merges the branch into main in a worktree of its own (build/land/),
    deletes the branch's own task file (own_task(): named after it, or one
    it made; never one it only edited), writes the task's Report into the
    message, and moves main to it (advance()), then pushes main in the
    background, never with a prompt (push()). If main moved meanwhile, it
    merges again.
 3. It starts the check after (after()), outside itself, and waits for its
    verdict on this landing (not with --no-wait), which is all the rest of
    its output.

The check after (`land.py after`, a transient unit of the user's systemd
manager, so it outlives whatever started it) takes the landings on main
not yet checked: one quick check of the newest covers every landing under
it; only when that fails are they checked one by one, oldest first. For
each, the quick check of that merge:

 - passes: the floppy's size it measured (a line "the floppy: used N
   bytes" in the check's output) goes into .git/NAME/size.json with the
   commit (record_size()); the branch and its worktree are cleared away (a
   worktree a process stands in, its lane's session, is kept instead, its
   branch moved on to the landing: keep_lane()), but only a lane's
   worktree, one under `lanes`: any other, which another session made and
   may hold files git does not track, is left as it is, files and branch;
 - fails in subjects that passed on the merge's first parent: the landing
   is backed out (back_out()), a revert of that one merge, with a task,
   tasks/back-out-<branch>.md, that holds the failure's own lines. If
   landings came after it, the revert must apply cleanly and the quick
   check must pass on it; else nothing is reverted, and it says so. The
   branch stays as it was: mend it and land it again, and the landing puts
   back what was backed out. A landing is backed out once at most, and a
   back-out is never itself backed out;
 - fails, and nothing failed that had passed before it: main was red
   already, and nothing is reverted;
 - only misses its cap (missed(): over its clock, no subject failing): not
   a broken main, a slow one. It is recorded (.git/NAME/misses, CAP MISSES
   in --status) and run once more at once, and main's colour follows that
   second run; missed twice, main is neither green nor red (--recheck runs
   it again by hand).

Nothing of this runs for a change that reaches nothing a build step or a
subject reads (reached(): only tasks/, lab/, content/drafts/ or a .md, and
none of it read by a step the check's store keeps): its landings and
main's tip keep the verdicts of the commit under them that was checked.

Then, on the newest landing that passed, while main still stands there,
the full check starts (full_check(): one at a time; a task,
tasks/full-check-<commit>.md, when it fails, naming the landing that broke
each failing subject when it can bisect them; a pass closes the tasks of
earlier failures it answers). Last, on a green main, the game's tour
(`tour` in land.toml: `TOUR after`, which decides itself whether to run)
in an idle unit. The verdicts are in .git/NAME/after/<commit>, main's
colour in .git/NAME/main.json, the log in build/land/after.log; --status
says it.

--no-full skips the full check. FLOP_FULL_CHECK replaces the full check's
command, for a rehearsal.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True
import conf  # noqa: E402  land/conf.py: the game, its root and its settings
import port  # noqa: E402  floplib's check/port.py: a lock on Linux and Windows alike
import worker  # noqa: E402  land/worker.py: here or the remote

if not port.WINDOWS:     # Windows has no resource module, and no core files
    import resource
    try:   # no core file, so no crash notice on the desktop of whoever works beside it
        resource.setrlimit(resource.RLIMIT_CORE, (1, 1))
    except (ValueError, OSError):
        pass

if not port.WINDOWS and os.environ.get("DBUS_SESSION_BUS_ADDRESS", "") != "disabled:":
    # No session bus for what this starts: a library that finds none set may
    # launch one of its own. The user's bus is kept aside (FLOP_USER_BUS),
    # for the push's credentials.
    os.environ["FLOP_USER_BUS"] = os.environ.get("DBUS_SESSION_BUS_ADDRESS") or \
        f"unix:path={os.environ.get('XDG_RUNTIME_DIR') or f'/run/user/{os.getuid()}'}/bus"
    os.environ["DBUS_SESSION_BUS_ADDRESS"] = "disabled:"

GAME = conf.NAME                      # its records (.git/GAME/), its units (GAME-*)
CALLER = os.getcwd()                  # where the landing was run from
REPO = conf.ROOT                      # main() sets it to the repo's first worktree
LANES = None                          # main() sets it: where the lanes' worktrees are, the only ones a landing clears away
SLICE = conf.get("slice")             # the systemd user slice main's own work runs in, or None
IDLE_SLICE = conf.get("idle_slice") or f"{SLICE or GAME}_idle"   # and idle work (the tour)
TOUR = conf.get("tour")               # the game's tour after a green check after, from the tree's root
MARK = "Landed-by: tools/land/land.py"     # the trailer of a landing the check after takes
LANDED = "Landed-by: tools/land"      # what finds one
TRIES = 5                             # merges onto a main that moved, before a refusal
AFTER, FULL = 10000, 1000             # the weights of main's quick check and of main's other work in the slice
WAIT = 1800                           # seconds a landing waits for its verdict


class Refuse(Exception):
    """A refusal; own is False when the reason is not the branch's own
    (main moved under it, main's checkout would not move): such a landing
    keeps its place at the front of the queue when it comes back."""
    def __init__(self, why, own=True):
        super().__init__(why)
        self.own = own


class Stands(Exception):
    """A failure an open task already tells (stands_as): nothing to record."""


def say(*a):
    print(*a, flush=True)


def quiet_pipes():
    """A closed pipe is not a failure: `land.py --status | head` reads what
    it wants and goes. stdout and stderr then write to /dev/null from the
    moment their reader goes, so the command finishes its work (a landing,
    a check) and its exit code is its own."""
    import errno

    class Quiet:
        def __init__(self, stream):
            self._s = stream

        def _gone(self):
            try:
                null = os.open(os.devnull, os.O_WRONLY)
                os.dup2(null, self._s.fileno())     # what children print goes too
                os.close(null)
            except (OSError, ValueError):
                pass

        def write(self, s):
            try:
                return self._s.write(s)
            except (BrokenPipeError, OSError) as e:
                if isinstance(e, BrokenPipeError) or e.errno in (errno.EPIPE, errno.EINVAL):
                    self._gone()
                    return len(s)
                raise

        def flush(self):
            try:
                self._s.flush()
            except (BrokenPipeError, OSError) as e:
                if isinstance(e, BrokenPipeError) or e.errno in (errno.EPIPE, errno.EINVAL):
                    self._gone()
                    return
                raise

        def __getattr__(self, name):
            return getattr(self._s, name)
    sys.stdout, sys.stderr = Quiet(sys.stdout), Quiet(sys.stderr)


LOCKED = re.compile(r"Unable to create '([^']+\.lock)': File exists")


def git(*a, cwd=None, check=True):
    """git a, in cwd: its output (git_run)."""
    p = git_run(a, cwd, text=True)
    if check and p.returncode:
        raise Refuse(f"git {' '.join(a)}: {(p.stderr or p.stdout).strip()}")
    return p.stdout.strip()


def git_run(a, cwd=None, **kw):
    """subprocess.run of git a, in cwd, its output captured: every git the
    tool runs that may take a lock. When another git holds one of git's own
    locks (a worktree's index.lock, a ref's: "Another git process seems to
    be running"), it waits for it, up to two minutes; a lock no git process
    holds and nothing has touched for a minute is one a killed git left
    behind, and it is taken away (git itself says so: "the lock file may be
    stale")."""
    end = time.time() + 120
    while True:
        p = subprocess.run(["git", *a], cwd=cwd or REPO, capture_output=True, **kw)
        err = p.stderr.decode(errors="replace") if isinstance(p.stderr, bytes) else (p.stderr or "")
        m = LOCKED.search(err) if p.returncode else None
        if not m or time.time() > end:
            return p
        lock = m.group(1)
        try:
            idle = time.time() - os.path.getmtime(lock)
        except OSError:
            continue                    # gone meanwhile: again
        if idle > 60 and not git_running(cwd or REPO):
            try:
                os.unlink(lock)
                say(f"   took away {lock}: no git held it, untouched for {idle:.0f} s")
            except OSError:
                pass
            continue
        time.sleep(0.5)


def git_running(where):
    """Whether a git process stands in the worktree where now: the one
    that could hold a lock of that worktree's."""
    where = os.path.realpath(where)
    for d in os.listdir("/proc"):
        if d.isdigit():
            try:
                with open(f"/proc/{d}/comm") as f:
                    if f.read().strip() != "git":
                        continue
                cwd = os.path.realpath(os.readlink(f"/proc/{d}/cwd"))
            except OSError:
                continue
            if cwd == where or cwd.startswith(where + os.sep):
                return True
    return False


def status(cwd, *a):
    """[(xy, path)]: git status of the worktree cwd, unstripped."""
    out = subprocess.run(["git", "status", "--porcelain", "-z", *a], cwd=cwd, capture_output=True,
                         text=True).stdout.split("\0")
    got, i = [], 0
    while i < len(out):
        e = out[i]
        i += 1
        if len(e) > 3:
            got.append((e[:2], e[3:]))
            if "R" in e[:2] or "C" in e[:2]:
                i += 1                  # a rename or copy: its old path is the next field, not an entry
    return got


def holds(*a, cwd=None):
    """git a succeeds: a question asked of git."""
    return subprocess.run(["git", *a], cwd=cwd or REPO, capture_output=True).returncode == 0


def run(cmd, cwd, log=None, env=None, timeout=None):
    """Run cmd in cwd, its output shown indented; (exit, output)."""
    p = subprocess.Popen(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                         env=env, shell=isinstance(cmd, str))
    out, t0 = [], time.time()
    for line in p.stdout:
        out.append(line.rstrip("\n"))
        print(f"   {line}", end="", file=log or sys.stdout, flush=True)
        if timeout and time.time() - t0 > timeout:
            p.kill()
            out.append(f"FAIL stopped after {timeout} s")
            break
    return p.wait(), out


def verdict(out):
    """The line of a tool's output that says why: its last FAIL line, else
    its last line."""
    fails = [s.strip() for s in out if s.strip().startswith(("FAIL", "error="))]
    return (fails or [s.strip() for s in out if s.strip()] or ["no output"])[-1]


def bare(s):
    """A line of a check's output as the subject said it: without the
    "  | " check.py puts before each line it passes on."""
    s = s.strip()
    return s[1:].strip() if s.startswith("|") else s


def reasons(out, n=3):
    """The subjects' own reasons for failing, as they said them (their FAIL
    lines, not the check's summary of them), up to n; else verdict()."""
    own = []
    for s in out:
        s = bare(s)
        if s.startswith("FAIL") and not re.match(r"FAIL (quick|full) check\b", s) and s not in own:
            own.append(s)
    if not own:
        return verdict(out)
    return "; ".join(own[:n]) + (f"; and {len(own) - n} more" if len(own) > n else "")


def failing(out):
    """The subjects the check's output says failed."""
    return sorted({m.group(1) for s in out for m in [re.match(r"== (\S+): FAIL\b", bare(s))] if m})


def worktrees(cwd=None):
    """[(path, branch or None)], the repo's first worktree first."""
    out, path = [], None
    for line in git("worktree", "list", "--porcelain", cwd=cwd).split("\n") + [""]:
        if line.startswith("worktree "):
            path, branch = line[9:], None
        elif line.startswith("branch refs/heads/"):
            branch = line[18:]
        elif not line and path:
            out.append((path, branch))
            path = None
    return out


COMMON = {}


def state_dir(*sub):
    if REPO not in COMMON:
        COMMON[REPO] = git("rev-parse", "--path-format=absolute", "--git-common-dir")
    d = os.path.join(COMMON[REPO], GAME, *sub)
    os.makedirs(d, exist_ok=True)
    return d


def write_atomic(path, text):
    with open(path + f".{os.getpid()}", "w") as f:
        f.write(text)
    os.replace(path + f".{os.getpid()}", path)


def turn(name, who):
    """Wait for, then hold, the machine's lock name; returns its file."""
    path = os.path.join(state_dir(), name)
    f = open(path, "a+")
    try:
        port.flock(f, port.LOCK_EX | port.LOCK_NB)
    except BlockingIOError:
        f.seek(0)
        say(f"   waiting: {f.read().strip() or 'another landing'} holds the turn")
        port.flock(f, port.LOCK_EX)
    f.seek(0)
    f.truncate()
    f.write(f"{who}, since {time.strftime('%H:%M:%S')} (pid {os.getpid()})\n")
    f.flush()
    return f


def try_turn(name, who):
    """The machine's lock name if it is free now, held; else None."""
    f = open(os.path.join(state_dir(), name), "a+")
    try:
        port.flock(f, port.LOCK_EX | port.LOCK_NB)
    except BlockingIOError:
        f.close()
        return None
    f.seek(0)
    f.truncate()
    f.write(f"{who}, since {time.strftime('%H:%M:%S')} (pid {os.getpid()})\n")
    f.flush()
    return f


def held(name):
    """Whether a job holds the machine's lock name now (turn, try_turn)."""
    path = os.path.join(state_dir(), name)
    if not os.path.exists(path):
        return False
    with open(path, "a+") as f:
        try:
            port.flock(f, port.LOCK_EX | port.LOCK_NB)
        except BlockingIOError:
            return True
        port.flock(f, port.LOCK_UN)
    return False


def listed(name, branch=None, keep=None):
    """The branches on the machine's list name (front: refused for a reason
    not their own; first: put first by hand). keep True adds branch at the
    end, False takes it off."""
    path = os.path.join(state_dir(), name)
    have = open(path).read().split() if os.path.isfile(path) else []
    if branch and keep is not None:
        have = [b for b in have if b != branch] + ([branch] if keep else [])
        write_atomic(path, "".join(b + "\n" for b in have))
    return have


def front(branch=None, keep=None):
    return listed("front", branch, keep)


def queue():
    """[(ticket, branch)]: the landings waiting, in the order they go. A
    ticket is a file of the queue's directory, named by when its landing
    asked, held locked by the landing while it lives: one nobody holds is
    gone, and is taken away. The one landing now is first; then the
    branches put first (--first), then those refused for a reason not
    their own, each list in its own order; then the rest, first come first
    served."""
    d = state_dir("queue")
    first, fronts, out = listed("first"), front(), []
    for name in sorted(os.listdir(d)):
        path = os.path.join(d, name)
        if name.startswith("."):
            continue
        try:
            with open(path) as f:
                try:
                    port.flock(f, port.LOCK_SH | port.LOCK_NB)
                except BlockingIOError:
                    said = f.read().split()
                    out.append((path, said[0] if said else "?", said[1:] == ["landing"]))
                    continue
            os.unlink(path)     # nobody holds it: that landing is over
        except OSError:
            pass

    def rank(t):
        b = t[1]
        return ((-1, 0) if t[2] else (0, first.index(b)) if b in first else
                (1, fronts.index(b)) if b in fronts else (2, 0), t[0])
    return [t[:2] for t in sorted(out, key=rank)]


class Ticket:
    """A landing's place in the queue, held for as long as it waits and lands."""

    def __init__(self, branch):
        d = state_dir("queue")
        tmp = os.path.join(d, f".{os.getpid()}")
        self.file = open(tmp, "w")
        self.file.write(branch + "\n")
        self.file.flush()
        port.flock(self.file, port.LOCK_EX)
        self.path = os.path.join(d, f"{time.time_ns():020d}-{os.getpid()}")
        os.rename(tmp, self.path)       # seen only once it is held
        self.branch = branch

    def close(self):
        try:
            os.unlink(self.path)
        except OSError:
            pass
        self.file.close()


def land_turn(branch):
    """The turn to land: the place in the queue (queue()), then the
    machine's lock. Returns (the lock, the ticket); close both when done."""
    ticket = Ticket(branch)
    told = None
    try:
        while True:
            order = queue()
            places = [t for t, _ in order]
            if places and places[0] == ticket.path:
                lock = turn("land.lock", f"the landing of {branch}")
                if queue()[:1] and queue()[0][0] == ticket.path:
                    ticket.file.write("landing\n")    # first in the queue from now on
                    ticket.file.flush()
                    return lock, ticket
                lock.close()            # one went first meanwhile (--first)
                continue
            ahead = order[:places.index(ticket.path)] if ticket.path in places else order
            news = f"{len(ahead)} ahead in the queue, first {ahead[0][1]}" if ahead else None
            if news and news != told:
                say(f"   waiting: {news}")
                told = news
            time.sleep(0.2)
    except BaseException:
        ticket.close()
        raise


def advance(new, old):
    """Move main from old to new: a fast-forward of main's checkout, if it
    has one, which refuses rather than touch a file changed there; then
    main pushed (push_main)."""
    if git("rev-parse", "main") != old:
        raise Refuse("main moved while this landed", own=False)
    home = [p for p, b in worktrees() if b == "main"]
    if home:
        rec = os.path.join(state_dir(), "advancing")
        heal(home[0], rec)
        write_atomic(rec, f"{old} {new}\n")
        p = git_run(["merge", "--ff-only", "-q", new], home[0], text=True)
        os.unlink(rec)
        if p.returncode:
            if git("rev-parse", "main") != old:
                raise Refuse("main moved while this landed", own=False)
            raise Refuse(f"main's checkout, {home[0]}, would not fast-forward: "
                         f"{(p.stderr or p.stdout).strip().splitlines()[-1]}; commit or put aside what is "
                         "changed there, and land again", own=False)
    else:
        git("update-ref", "-m", "tools/land/land.py", "refs/heads/main", new, old)
    push_main()


def push_main():
    """main onto its remote, origin, in the background, after every move of
    it (push = false in land.toml: never). One push at a time (push()); its
    words in .git/GAME/push.log."""
    if conf.get("push", True) is False:
        return
    log = open(os.path.join(state_dir(), "push.log"), "a")
    subprocess.Popen([sys.executable, os.path.abspath(__file__), "push"], cwd=REPO, stdin=subprocess.DEVNULL,
                     stdout=log, stderr=subprocess.STDOUT, **port.detached())
    log.close()


def push():
    """land.py push: main to origin, again while main moved during it: a push
    asked while one runs leaves word (push.wanted), and the one running
    takes it up."""
    wanted = os.path.join(state_dir(), "push.wanted")
    write_atomic(wanted, f"{time.strftime('%H:%M:%S')}\n")
    while True:
        lock = try_turn("push.lock", "a push of main")
        if lock is None:
            return                      # the one running takes it up
        try:
            while os.path.exists(wanted):
                os.remove(wanted)
                sha = git("rev-parse", "main")
                # The credentials' helper may want the user's session bus (a
                # keyring), which this tool turns off for what else it runs
                # (FLOP_USER_BUS keeps it); never a prompt: a push that needs
                # one fails, and says so here.
                p = git_run(["push", "-q", "origin", "main"], REPO, text=True,
                            env=dict(os.environ, DBUS_SESSION_BUS_ADDRESS=os.environ.get("FLOP_USER_BUS", ""),
                                     GIT_TERMINAL_PROMPT="0", GIT_ASKPASS="/bin/false", SSH_ASKPASS="/bin/false"))
                said = (p.stderr or p.stdout).strip().splitlines()
                say(f"{time.strftime('%Y-%m-%d %H:%M:%S')} " + (f"pushed main, {sha[:9]}" if p.returncode == 0 else
                    f"main, {sha[:9]}, NOT pushed: {said[-1] if said else 'exit ' + str(p.returncode)}"))
        finally:
            lock.close()
        if not os.path.exists(wanted):
            return


def heal(home, rec):
    """Main's checkout, home, as a fast-forward cut off half-way left it (its
    files and index those of the commit it moved to, main not moved), put
    back as main is: only when that is all it differs by, so nothing of
    anyone's is lost. rec holds "old new" while a fast-forward runs."""
    try:
        old, new = open(rec).read().split()
    except (OSError, ValueError):
        return
    if git("rev-parse", "main") == old and status(home) and \
            holds("diff", "--quiet", cwd=home) and \
            not [f for xy, f in status(home) if xy == "??"] and \
            git("write-tree", cwd=home, check=False) == git("rev-parse", f"{new}^{{tree}}"):
        git("reset", "-q", "--hard", "HEAD", cwd=home)
        say(f"   main's checkout was left half-way to {new[:9]} by a landing cut off: put back as main is")
    os.unlink(rec)


def runner(what):
    """Whether a background job of this tool (`land.py full ... what`, or
    `land.py after`) is alive."""
    pattern = "land.py after" if what == "after" else f"land.py full .*{re.escape(what)}"
    return subprocess.run(["pgrep", "-f", pattern], capture_output=True).returncode == 0


def unfinished(ref="main"):
    """[(sha, subject)]: the landings on main, since the full check first
    kept a verdict there, that no verdict covers (one of the landing, or of
    a later commit, passed or failed), that reached something a check reads
    and whose full check is not running."""
    if full_running():                # one runs: the newest green main's follows it (start_full)
        return []
    log = git("log", ref, "--first-parent", "--format=%H %s").split("\n")
    since = [i for i, line in enumerate(log) if line.split(" ", 1)[-1].startswith("The full check")]
    if not since:
        return []
    checked = [re.match(r"The full check of ([0-9a-f]+)", line.split(" ", 1)[1]) for line in log[:since[-1] + 1]]
    checked = [m.group(1) for m in checked if m]
    covered = under(checked)
    out = []
    for line in log[:since[-1]]:
        sha, subject = line.split(" ", 1)
        if not subject.startswith("Land "):
            continue
        if sha in covered:
            continue
        if os.path.isfile(os.path.join(state_dir("regenerated"), sha)) and not made_on(sha):
            continue                  # it reached nothing a check reads: the verdict under it is its own
        if not runner(sha):
            out.append((sha, subject))
    return out


def under(commits):
    """Every commit that is one of commits or under one, those of them that
    are here: asked of git twice in all, not a cat-file and a merge-base a
    commit and a verdict at a time (a thousand git processes, and seconds,
    for every status asked)."""
    if not commits:
        return set()
    p = subprocess.run(["git", "cat-file", "--batch-check"], cwd=REPO, input="\n".join(commits) + "\n",
                       capture_output=True, text=True)
    here = [w[0] for w in (line.split() for line in p.stdout.splitlines()) if len(w) == 3 and w[1] == "commit"]
    return set(git("rev-list", *here, cwd=REPO).split()) if here else set()


# The trees in build/land/ a job of this tool keeps and makes again by
# itself, under its lock: never a landing's leftovers.
KEPT_TREES = {"after": "after.lock"}


def clear_leftovers(home):
    """The worktrees an earlier landing left in build/land/ (cut off, or
    its full check killed): never a tree a job of this tool keeps
    (KEPT_TREES), one whose job runs, or one a process stands in."""
    land_dir = os.path.join(home, "build", "land")
    for name in sorted(os.listdir(land_dir)) if os.path.isdir(land_dir) else []:
        path = os.path.join(land_dir, name)
        if not os.path.isdir(path) or name in KEPT_TREES or runner(path) or standing_in(path) or \
                name.startswith("full-") and (held("full.lock") or time.time() - os.path.getmtime(path) < 300):
            continue
        git("worktree", "remove", "--force", path, check=False)
        shutil.rmtree(path, ignore_errors=True)
        say(f"   cleared {os.path.relpath(path, home)}, left by an earlier landing")
    git("worktree", "prune", check=False)


def weigh(w):
    """This unit's weight in the slice, now: FLOP_UNIT, or the unit this
    process stands in (its cgroup's last name), whoever started it."""
    unit = os.environ.get("FLOP_UNIT")
    if not unit:
        try:
            with open("/proc/self/cgroup") as f:
                last = f.read().strip().rsplit("/", 1)[-1]
            unit = last if last.startswith(f"{GAME}-") and last.endswith((".service", ".scope")) else None
        except OSError:
            unit = None
    if unit and conf.get("units", True) and shutil.which("systemctl"):
        subprocess.run(["systemctl", "--user", "set-property", "--runtime", unit, f"CPUWeight={w}"],
                       capture_output=True)


def start_unit(cmd, unit, cwd, log, idle=False, weight=None):
    """cmd in the background, outliving this process and its session: a
    transient unit of the user's systemd manager, in the slice (land.toml's
    `slice`, its weight `slice_weight` against the rest of the machine) at
    weight (FULL unless said), marked main's (FLOP_MAIN_SLICE) for all it
    runs; or, idle, in the idle slice, at an idle weight; else, with no
    systemd, a session of its own. The unit knows its own name (FLOP_UNIT),
    to change its weight as it goes (weigh)."""
    env = [f"--setenv={k}={v}" for k, v in os.environ.items() if "\n" not in v
           and k not in ("FLOP_REMOTE_TURN", "FLOP_REMOTE_ASKED", "FLOP_TRACED", "FLOP_UNIT")]   # its own turns
    env.append(f"--setenv=FLOP_UNIT={unit}.service")
    slice_, weight = ([f"--slice={SLICE}.slice"] if SLICE else []), f"--property=CPUWeight={weight or FULL}"
    if SLICE and conf.get("slice_weight") and conf.get("units", True) and shutil.which("systemctl"):
        w = conf.get("slice_weight")
        subprocess.run(["systemctl", "--user", "set-property", "--runtime", f"{SLICE}.slice", f"CPUWeight={w}",
                        f"IOWeight={w}"], capture_output=True)
    if not idle:        # main's own: ahead of the rest of the slice's work
        env.append("--setenv=FLOP_MAIN_SLICE=1")
    else:               # nobody's first: in front of nothing
        env = [e for e in env if not e.startswith(("--setenv=FLOP_MAIN_SLICE=", "--setenv=FLOP_MAIN="))]
        if conf.get("units", True) and shutil.which("systemctl"):
            subprocess.run(["systemctl", "--user", "set-property", "--runtime", f"{IDLE_SLICE}.slice",
                            "CPUWeight=idle", "IOWeight=1"], capture_output=True)
        slice_, weight = [f"--slice={IDLE_SLICE}.slice"], "--property=CPUWeight=idle"
    units = conf.get("units", True) and shutil.which("systemd-run")
    p = subprocess.run(["systemd-run", "--user", "--collect", "--quiet", f"--unit={unit}", "--property=LimitCORE=1",
                        *slice_, weight, f"--working-directory={cwd}", f"--property=StandardOutput=append:{log}",
                        f"--property=StandardError=append:{log}", *env, "--", *cmd],
                       capture_output=True, text=True) if units else None
    if p and p.returncode == 0:
        return f"the user unit {unit}"
    subprocess.Popen(cmd, cwd=cwd, stdout=open(log, "a"), stderr=subprocess.STDOUT,
                     stdin=subprocess.DEVNULL, **port.detached())
    return "a session of its own (no systemd-run: it ends with this machine's login)"


def standing_in(path):
    """{directory: pid}: where processes stand inside path (their working
    directories), the landing's caller among them."""
    path = os.path.realpath(path)
    found = {}
    for pid, cwd in [("caller", CALLER)] + [(d, None) for d in os.listdir("/proc") if d.isdigit()]:
        try:
            cwd = cwd or os.readlink(f"/proc/{pid}/cwd")
        except OSError:
            continue
        cwd = os.path.realpath(cwd)
        if cwd == path or cwd.startswith(path + os.sep):
            found.setdefault(cwd, pid)
    return found


def own_tree():
    """This landing's process and everything under it: what it runs itself
    uses the trees it clears only as it means to."""
    kids = {}
    for d in os.listdir("/proc"):
        if d.isdigit():
            try:
                with open(f"/proc/{d}/stat") as f:
                    kids.setdefault(f.read().rsplit(")", 1)[1].split()[1], []).append(d)
            except (OSError, IndexError):
                pass
    out, todo = set(), [str(os.getpid())]
    while todo:
        p = todo.pop()
        out.add(p)
        todo += kids.get(p, [])
    return out


def using(path):
    """{pid: the path it uses}: processes, not this landing's own, whose
    working directory, program, open files or mapped files lie inside
    path. Where one stands is not all a run uses: a sweep run from the
    repo's root stands there and writes into build/, and a landing that
    emptied build/ under it would lose its work."""
    path = os.path.realpath(path)
    mine, found = own_tree(), {}

    def inside(p):
        return p == path or p.startswith(path + os.sep)
    for pid in os.listdir("/proc"):
        if not pid.isdigit() or pid in mine:
            continue
        links = [f"/proc/{pid}/cwd", f"/proc/{pid}/exe"]
        try:
            links += [f"/proc/{pid}/fd/{fd}" for fd in os.listdir(f"/proc/{pid}/fd")]
        except OSError:
            pass
        for link in links:
            try:
                p = os.path.realpath(os.readlink(link))
            except OSError:
                continue
            if inside(p):
                found[pid] = p
                break
        else:
            try:
                with open(f"/proc/{pid}/maps") as f:
                    for line in f:
                        w = line.split(None, 5)
                        if len(w) == 6 and inside(w[5].strip()):
                            found[pid] = w[5].strip()
                            break
            except OSError:
                pass
    return found


def empty(path, keep):
    """Remove everything in path but the directories in keep and the way
    down to them, which are emptied the same way."""
    for e in os.scandir(path):
        if e.is_dir(follow_symlinks=False) and any(k == e.path or k.startswith(e.path + os.sep) for k in keep):
            empty(e.path, keep)
        elif e.is_dir(follow_symlinks=False):
            shutil.rmtree(e.path)
        else:
            os.unlink(e.path)


def clear_worktree(path):
    """git worktree remove path; or, when a process stands in it, which a
    removal would leave in a directory that is gone (its next getcwd
    fails), empty it and keep the directories they stand in."""
    if git("status", "--porcelain", cwd=path):
        raise Refuse(f"{path} has uncommitted files")
    keep = standing_in(path)
    if not keep:
        git("worktree", "remove", path)
        say(f"   removed the worktree {path}")
        return
    empty(os.path.realpath(path), list(keep))
    git("worktree", "prune")
    if any(p == path for p, _ in worktrees()):
        raise Refuse(f"git still lists the worktree {path}")
    say(f"   emptied the worktree {path}, and kept it as an empty directory: "
        f"{', '.join(f'{k} ({v})' for k, v in keep.items())} stand{'s' * (len(keep) == 1)} there; "
        "remove it when nothing does")


def keep_lane(path, branch, sha):
    """A lane's worktree something stands in (its session): moved on to its
    landing, sha, on main, on its own branch name, files git ignores kept. A
    lane sent back to work after its landing finds a working tree at main
    and goes on, named as the same lane."""
    if git("status", "--porcelain", "--untracked-files=no", cwd=path):
        raise Refuse(f"{path} has uncommitted changes, so it stays on {branch} as it was")
    git("merge", "--ff-only", "-q", sha, cwd=path)
    say(f"   kept the worktree {path}, something stands in it: {branch} moved on to its landing, {sha[:9]}, "
        "on main, to go on working there")
    clear_build(path)


def clear_build(path):
    """The worktree's build/ emptied, but the directories a process stands
    in: a removed worktree takes its build/ with it, and a kept one would
    hold hundreds of megabytes each. Whatever the lane builds next comes
    back from the check's store. Left whole while a process uses anything
    in it (using(): a sweep, a check, a player run from the worktree), to
    be emptied at the next landing."""
    build = os.path.join(os.path.realpath(path), "build")
    if not os.path.isdir(build) or os.path.islink(build):
        return
    busy = using(build)
    if busy:
        pid, what = next(iter(busy.items()))
        say(f"   left its build/ as it is: {len(busy)} process{'es' * (len(busy) > 1)} use{'s' * (len(busy) == 1)} "
            f"it ({pid}: {os.path.relpath(what, build)}); the next landing empties it")
        return
    size = 0
    for d, _, names in os.walk(build):
        for n in names:
            try:
                size += os.lstat(os.path.join(d, n)).st_size
            except OSError:
                pass
    try:
        empty(build, list(standing_in(build)))
        say(f"   emptied its build/, {size / 1e6:.0f} MB")
    except OSError as e:
        say(f"   its build/ not emptied whole: {e}")


def slug(branch):
    return re.sub(r"[^A-Za-z0-9._-]+", "-", branch)


def own_task(branch, path, base):
    """Whether the task file path is the branch's own: named after it
    (lane/NAME and tasks/NAME.md), or one it created (not there at base). A
    task file the branch only edited, such as a standing list, is someone
    else's."""
    return (re.fullmatch(r"tasks/[^/]+\.md", path) is not None and path != "tasks/README.md" and
            (os.path.basename(path)[:-3] == branch.rsplit("/", 1)[-1]
             or not holds("cat-file", "-e", f"{base}:{path}")))


def task_of(branch, changed, tip, base):
    """(path, text) of the branch's task file, or (None, None): of the task
    files it changed that are its own (own_task), the one named after it,
    else the one it created; never one it only edited."""
    tasks = [p for p in changed if own_task(branch, p, base) and holds("cat-file", "-e", f"{tip}:{p}")]
    if len(tasks) > 1:
        tasks = [p for p in tasks if os.path.basename(p)[:-3] == branch.rsplit("/", 1)[-1]]
    if len(tasks) != 1:
        return None, None
    path = tasks[0]
    text = git("show", f"{tip}:{path}")
    if re.search(r"^state: open$", text, re.M):
        before = git("show", f"{base}:{path}", check=False)
        if re.search(r"^state: running$", before, re.M):
            return None, None  # partial landing: the lane explicitly reopened its task
    return path, text


# ---------------------------------------------------------------- records

def clean_tree(cwd):
    """The tree of HEAD in the worktree cwd if nothing there differs from
    it (untracked files included, ignored ones not), else None."""
    if git("status", "--porcelain", cwd=cwd, check=False):
        return None
    return git("rev-parse", "HEAD^{tree}", cwd=cwd, check=False) or None


def work_tree(cwd):
    """The tree the files in the worktree cwd make as they stand: HEAD's,
    with every change and every untracked file in it (ignored ones not),
    written into the store from an index of its own (a copy of the
    worktree's, so that only what changed is read again); the worktree's
    own index is never touched. What a commit of everything there would
    hold, so that a pass on uncommitted work is found again once it is
    committed as it was checked; or None."""
    index = git("rev-parse", "--path-format=absolute", "--git-path", "index", cwd=cwd, check=False)
    if not index:
        return None
    with tempfile.TemporaryDirectory() as d:
        own = os.path.join(d, "index")
        if os.path.isfile(index):
            shutil.copyfile(index, own)
        env = dict(os.environ, GIT_INDEX_FILE=own)
        for a in (["add", "-A"], ["write-tree"]):
            p = subprocess.run(["git", *a], cwd=cwd, env=env, capture_output=True, text=True)
            if p.returncode:
                return None
        return p.stdout.strip() or None


def record_pass(tree):
    if tree:
        write_atomic(os.path.join(state_dir("passed"), tree), time.strftime("%Y-%m-%d %H:%M:%S\n"))


def passed_tree(tree):
    return os.path.isfile(os.path.join(state_dir("passed"), tree))


def quick_passed(branch, tip):
    """How we know the branch's own quick check passed on its tip, or None:
    a record of a pass on the tree of the tip, or of a commit before it on
    the branch that the tip changes only in tasks/ (a Report written after
    the check)."""
    for line in git("log", "--first-parent", "-n", "50", "--format=%H %T", tip).split("\n"):
        sha, tree = line.split()
        if passed_tree(tree):
            moved = [p for p in git("diff", "--name-only", sha, tip).split("\n") if p]
            if all(p.startswith("tasks/") for p in moved):
                return f"it passed on {sha[:9]}" + (f", and {tip[:9]} adds only {', '.join(moved)}" if moved else "")
            break
    return None


def after_verdict(sha):
    path = os.path.join(state_dir("after"), sha)
    return open(path).read() if os.path.isfile(path) else None


def set_after(sha, text):
    write_atomic(os.path.join(state_dir("after"), sha), text.rstrip("\n") + "\n")


SIZE = re.compile(r"the floppy: used (\d+) bytes")
WORKER = re.compile(r"^ok: quick check on (.+?): passed")


def record_size(sha, out):
    """The floppy's size at sha, as the quick check that passed on it
    measured it (its line "the floppy: used N bytes", on whichever worker
    ran it), into size.json beside main.json, where a dashboard may read
    it. Only for a commit on main, and never one under the commit already
    recorded (a first parent checked after its landing)."""
    used = [int(m.group(1)) for s in out if (m := SIZE.search(s))]
    on = [m.group(1) for s in out if (m := WORKER.search(s))]
    if not used or git_run(["merge-base", "--is-ancestor", sha, "main"]).returncode:
        return
    path = os.path.join(state_dir(), "size.json")
    try:
        with open(path) as f:
            old = json.load(f)["commit"]
        if git_run(["merge-base", "--is-ancestor", old, sha]).returncode:
            return
    except (OSError, ValueError, KeyError):
        pass
    write_atomic(path, json.dumps({"commit": git("rev-parse", sha), "used": used[-1], "on": on[-1] if on else "?",
                                   "when": time.strftime("%Y-%m-%d %H:%M:%S")}) + "\n")


def set_main(sha, green, what):
    write_atomic(os.path.join(state_dir(), "main.json"), json.dumps(
        {"commit": sha, "green": green, "what": what, "when": time.strftime("%Y-%m-%d %H:%M:%S")}) + "\n")


def main_status():
    path = os.path.join(state_dir(), "main.json")
    try:
        with open(path) as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def trailer(msg, key):
    return [m.group(1).strip() for m in re.finditer(rf"^{key}: (.+)$", msg, re.M)]


def backouts(branch, ref="main"):
    """[(revert, landing)]: the back-outs of the branch's landings on ref
    not put back since, oldest first."""
    log = git("log", ref, "--first-parent", "--format=%H%x00%B%x01").split("\x01")
    out, again = [], set()
    for entry in log:
        if "\x00" not in entry:
            continue
        sha, msg = entry.strip().split("\x00", 1)
        again.update(trailer(msg, "Reapplies"))
        for b in trailer(msg, "Backed-out"):
            name, landing = b.rsplit(" ", 1)
            if name == branch and sha not in again:
                out.append((sha, landing))
    return out[::-1]


# ---------------------------------------------------------------- landing

def preflight(branch, tip, old):
    """What is true of the branch in a second: (the back-outs to put back)."""
    pending = backouts(branch)
    if holds("merge-base", "--is-ancestor", tip, old) and not pending:
        raise Refuse(f"{branch} has nothing that is not on main already")
    for path, b in worktrees():
        if b == branch:
            files = [f for _, f in status(path)]
            if files:
                raise Refuse(f"{path} has uncommitted or untracked files ({', '.join(files[:6])}"
                             f"{', ...' if len(files) > 6 else ''}): commit them or drop them, and land again")
    how = quick_passed(branch, tip)
    if not how:
        raise Refuse(f"no quick check passed on {branch}'s tip, {tip[:9]}: run tools/land/check in its "
                     "worktree, then land again")
    say(f"   its quick check: {how}")
    return pending


def merge_in(wt, branch, tip, old, pending):
    """The merge of tip into main in the worktree wt, uncommitted, with
    the task file gone and the back-outs of this branch put back first, as
    if it had stayed, so that the branch's mends since go on top of it;
    returns (task, text)."""
    for revert, landing in pending:
        if git("log", "-1", "--format=%H", f"--grep=This reverts commit {revert}", f"{old}..{tip}"):
            continue            # the branch put it back itself
        say(f"   putting back {landing[:9]}, backed out by {revert[:9]}")
        r = git_run(["diff", "--binary", revert, f"{revert}^"], wt)
        a = git_run(["apply", "--index", "--3way"], wt, input=r.stdout)
        if a.returncode:
            raise Refuse(f"what {revert[:9]} backed out no longer goes back cleanly onto main with the branch "
                         f"({a.stderr.decode().strip().splitlines()[-1:]}): bring main into the branch, "
                         f"git revert {revert[:9]} there, settle, check, and land again")
        git("commit", "-q", "--no-verify", "-m", f"Put back {landing[:9]}", cwd=wt)  # what the merge goes onto
    base = git("merge-base", old, tip)
    p = git_run(["merge", "--no-ff", "--no-commit", tip], wt, text=True)
    if p.returncode:
        clash = git("diff", "--name-only", "--diff-filter=U", cwd=wt).split()
        if not clash:
            raise Refuse(f"git merge failed: {(p.stderr or p.stdout).strip()}")
        mine = [c for c in clash if own_task(branch, c, old) and
                (not holds("cat-file", "-e", f"{tip}:{c}") or task_of(branch, [c], tip, base)[0])]
        for c in mine:      # the branch's own task file, which the landing deletes anyway
            git("rm", "-q", "-f", "--", c, cwd=wt)
        rest = [c for c in clash if c not in mine]
        if rest:
            raise Refuse(f"{', '.join(rest)} clash with main: bring main into the branch (git merge main), "
                         f"settle them, commit, check, and land again")
    changed = [p for p in git("diff", "--name-only", base, tip).split("\n") if p]
    task, text = task_of(branch, changed, tip, base)
    if pending and not task:          # landed again: its task file, which main never had
        mine = [p for p in git("ls-tree", "--name-only", tip, "tasks/").split("\n")
                if p.endswith(".md") and not holds("cat-file", "-e", f"{old}:{p}")]
        task, text = task_of(branch, mine, tip, old)
    if task:
        git("rm", "-q", "-f", "--ignore-unmatch", "--", task, cwd=wt)
    stale = f"tasks/back-out-{slug(branch)}.md"
    if os.path.exists(os.path.join(wt, stale)):
        git("rm", "-q", "-f", "--", stale, cwd=wt)
    return task, text


def land(branch, home):
    old = git("rev-parse", "main")
    tip = git("rev-parse", branch)
    pending = preflight(branch, tip, old)
    wt = os.path.join(home, "build", "land", slug(branch))
    if os.path.exists(wt):
        git("worktree", "remove", "--force", wt, check=False)
        shutil.rmtree(wt, ignore_errors=True)
        git("worktree", "prune")
    git("worktree", "add", "-q", "--detach", wt, old)
    try:
        say(f"== merging {branch} ({tip[:9]}) into main ({old[:9]})")
        task, text = merge_in(wt, branch, tip, old, pending)
        stray = [f for xy, f in status(wt, "--untracked-files=all") if xy[1] != " "]
        if stray:
            raise Refuse(f"the merge left files out of the index: {', '.join(stray)}")
        title = (re.search(r"^# (.+)$", text, re.M).group(1) if text else branch)
        tree = git("write-tree", cwd=wt)
        parents = ["-p", old] + (["-p", tip] if not holds("merge-base", "--is-ancestor", tip, old) else [])
        report = (f"{task}, deleted on landing; its Report:\n\n"
                  + (text.split("## Report", 1)[1].strip() if "## Report" in text else "(none)")) if task else ""
        msg = "\n\n".join([f"Land {branch}: {title}", *([report] if report else []),
                           "\n".join([MARK, f"Branch: {branch}", f"Tip: {tip}"]
                                     + [f"Reapplies: {r}" for r, _ in pending])])
        new = subprocess.run(["git", "commit-tree", tree, *parents], cwd=wt, input=msg, capture_output=True,
                             text=True, check=True).stdout.strip()
        advance(new, old)
        return new, task
    finally:
        git("merge", "--abort", cwd=wt, check=False)
        git("worktree", "remove", "--force", wt, check=False)
        shutil.rmtree(wt, ignore_errors=True)
        git("worktree", "prune", check=False)


# The tools as a commit has them, copied beside the records for the check
# after to run alone: main's checkout moves under it with every landing.
TOOLS = ("game/floplib/land", "game/floplib/check/port.py", "game/floplib/check/flopgame.py")


def tools_tree(rev):
    """The tree id of the landing tools at rev: what names their copy."""
    return git("rev-parse", f"{rev}:game/floplib/land", check=False)


def copy_tools(rev):
    """The landing tools at rev, copied into .git/GAME/tool/TREE/ as floplib
    lays them out (land/ beside check/), once; returns the copy's land.py."""
    tree = tools_tree(rev)
    d = state_dir("tool", tree[:12])
    if not os.path.isfile(os.path.join(d, "land", "land.py")):
        tmp = tempfile.mkdtemp(dir=os.path.dirname(d))
        files = git("ls-tree", "-r", "--name-only", rev, "--", *TOOLS).split("\n")
        for path in [f for f in files if f]:
            dest = os.path.join(tmp, os.path.relpath(path, "game/floplib"))
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            with open(dest, "wb") as f:
                f.write(git_run(["show", f"{rev}:{path}"]).stdout)
        shutil.rmtree(d, ignore_errors=True)
        os.replace(tmp, d)
    return os.path.join(d, "land", "land.py")


def running_tree():
    """The tree id this process's tools are a copy of, or None when they
    are a checkout's (copy_tools)."""
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    return os.path.basename(here) if os.path.basename(os.path.dirname(here)) == "tool" else None


def start_after(home, sha, full):
    """The check after, in the background (`land.py after`): this tool as it
    is at sha, run from a copy beside the records."""
    src = copy_tools(sha)
    log = os.path.join(home, "build", "land", "after.log")
    os.makedirs(os.path.dirname(log), exist_ok=True)
    cmd = [sys.executable, src, "after"] + ([] if full else ["--no-full"])
    return start_unit(cmd, f"{GAME}-after-{sha[:9]}-{os.getpid()}", home, log, weight=AFTER), log


def wait_for(sha, log):
    """The check after's verdict on the landing sha: (passed, words)."""
    t0 = time.time()
    while time.time() - t0 < WAIT:
        said = after_verdict(sha)
        if said:
            return said.startswith(("pass", "red before")), said.strip()
        if time.time() - t0 > 5 and not runner("after"):
            time.sleep(1)
            said = after_verdict(sha)
            if said:
                return said.startswith(("pass", "red before")), said.strip()
            return None, (f"the check after stopped with no verdict on {sha[:9]} ({log}); "
                          "the next landing's check takes it, or tools/land/land.py --after")
        time.sleep(0.5)
    return None, f"no verdict on {sha[:9]} after {WAIT} s; it goes on in the background ({log})"


# ---------------------------------------------------------------- the check after

def landings_unchecked(ref="main", depth=200):
    """[(sha, branch)]: landings by this tool on ref with no verdict of the
    check after, oldest first."""
    out = []
    for entry in git("log", ref, "--first-parent", f"-n{depth}", "--format=%H%x00%B%x01").split("\x01"):
        if "\x00" not in entry:
            continue
        sha, msg = entry.strip().split("\x00", 1)
        if LANDED in msg and not after_verdict(sha):
            out.append((sha, (trailer(msg, "Branch") or ["?"])[0]))
    return out[::-1]


CAPPED = r"over its \d+ (?:s|processor-second) cap"   # a check that ran out of its clock says so


def missed(out):
    """Whether a check's output is a cap miss and only that: it ran out of
    its clock, and no subject that finished failed. Not a broken main: a
    slow one."""
    return any(re.search(CAPPED, s) for s in out) and not failing(out)


def cap_of(out):
    """The cap a check's output says it missed: "240 processor-second cap"
    or "200 s cap", else "cap"."""
    m = re.search(r"over its (\d+ (?:s|processor-second) cap)", "\n".join(out))
    return m.group(1) if m else "cap"


def full_missed(out):
    """A full check's output that only missed its cap, no subject failing."""
    text = "\n".join(out)
    return bool(re.search(CAPPED, text)) and not re.search(r"== \S+: FAIL\b", text)


def failed_subjects(out):
    """The subjects a check's output says failed ("== fights: FAIL, ..."),
    as a set: what a failure is, whatever its last line says."""
    return set(re.findall(r"== (\S+): FAIL\b", "\n".join(out)))


def failed_in_task(text):
    """The subjects a failure's task says failed: its "Failing subjects:"
    line, else the ones its quoted verdict names."""
    m = re.search(r"^Failing subjects: ([^.\n]+)\.", text, re.M)
    return set(m.group(1).split(", ")) if m else failing_in(text)


def failing_in(text):
    """The subjects a verdict's words say failed, as a set."""
    return set(re.findall(r"(?:^|; |s: |\| )([a-z][\w-]*): FAIL\b", text))


NO_BUILD = "the harnesses did not build"     # a check's word for a build that failed


def stands_as(wt, kind, sha, failing, said=""):
    """The open task of this kind (its path) that already says this failure
    on sha, or None: one of a commit sha has in it, whose failing subjects
    are these or more (what fails now is told there, whatever landed since:
    a landing that mends none of it changes nothing a lane must do); with
    no subject named, one of a build that failed when this is (NO_BUILD:
    until it builds nothing else can be said), or one that says the same
    and since which nothing but records changed (reached). Its red verdict
    stands for sha as a green one does: no task, no commit, rather than one
    commit on main for every full check of the same failure."""
    for path, text in open_tasks(wt, kind):
        m = re.search(rf"{re.escape(kind)}-([0-9a-f]+)\.md$", path)
        if not m or not holds("cat-file", "-e", m.group(1)) \
                or not holds("merge-base", "--is-ancestor", m.group(1), sha):
            continue
        told = failed_in_task(text)
        if (failing and failing <= told) or (not failing and not told and NO_BUILD in said and NO_BUILD in text) \
                or (told == failing and reached(m.group(1), sha) is None):
            return path
    return None


def open_tasks(wt, kind):
    """[(path, text)] of the open tasks/<kind>-<commit>.md in the worktree
    wt: a failure's task, named by its commit, and no lane's task whose name
    only begins the same way."""
    out = []
    tasks = os.path.join(wt, "tasks")
    for name in sorted(os.listdir(tasks)) if os.path.isdir(tasks) else []:
        if re.fullmatch(rf"{re.escape(kind)}-[0-9a-f]{{7,40}}\.md", name):
            with open(os.path.join(tasks, name)) as f:
                out.append((f"tasks/{name}", f.read()))
    return out


def record_miss(sha, out, again, which="quick"):
    """A cap miss, kept where --status shows it (.git/GAME/misses: a line
    each), loud: check times are velocity."""
    line = next((s.strip() for s in out if re.search(r"(?i)" + CAPPED, s)), "over its cap")
    line = line[-300:] if "OVER its" in line else line     # a pass's line names every subject first
    load = port.load()
    with open(os.path.join(state_dir(), "misses"), "a") as f:
        f.write(f"{time.strftime('%Y-%m-%d %H:%M:%S')}\t{sha[:9]}{'' if which == 'quick' else ' (' + which + ')'}"
                f"\tload {load:.0f}\t{line}\t"
                f"{'passed on its work, over the clock' if 'OVER its' in line else 'then passed' if again == 0 else 'missed again' if again == 2 else 'then failed'}\n")


def quick_twice(wt, sha, log):
    """The quick check of sha, and once more at once if it only missed its
    cap (missed): what the first run left kept makes the second short.
    (exit, output, missed the first time); exit 2 when it missed both
    times."""
    code, out = quick_in(wt, sha, log)
    if code == 0 or not missed(out):
        return code, out, False
    say(f"   the quick check of {sha[:9]} missed its cap, no subject failing: once more, at once")
    code2, out2 = quick_in(wt, sha, log)
    again = 0 if code2 == 0 else 2 if missed(out2) else 1
    record_miss(sha, out, again)
    return (2 if again == 2 else code2), out2, True


def quick_in(wt, sha, log):
    """The quick check of sha in the worktree wt, with its own tools/land/check: (exit, output)."""
    git("checkout", "-q", "-f", "--detach", sha, cwd=wt)
    git("clean", "-q", "-f", "-d", cwd=wt)
    print(f"== the quick check of {sha[:9]}", file=log, flush=True)
    code, out = run(["tools/land/check"], wt, log=log)
    tree = git("rev-parse", f"{sha}^{{tree}}")
    if code == 0:
        record_pass(tree)
        record_size(sha, out)
    elif failing(out):
        write_atomic(os.path.join(state_dir("failed"), tree), " ".join(failing(out)) + "\n")
    return code, out


def task_file(title, body, proof="The quick check passes, and the branch lands."):
    """A task, as the game's tasks/ keep them: its title, its state and
    land.toml's task_fields (a table, in its order), then its Goal, Out of
    scope, Proof and Report."""
    fields = "".join(f"{k}: {v}\n" for k, v in (conf.get("task_fields") or {}).items())
    return f"# {title}\n\nstate: open\n{fields}\n## Goal\n\n{body}\n\n" \
           f"## Out of scope\n\nAnything the failure does not need.\n\n## Proof\n\n{proof}\n\n" \
           "## Report\n\n- **Changed:**\n- **Leftovers:**\n"


def commit_onto_main(wt, files, msg, base=None):
    """Commit files (path: text, or bytes for a binary file) onto main (or
    base, which must be main), from the worktree wt: the new main, or None
    if main moved first."""
    old = git("rev-parse", "main")
    if base and base != old:
        return None
    git("checkout", "-q", "-f", "--detach", old, cwd=wt)
    for path, text in files.items():
        if text is None:                # None: the file goes
            git("rm", "-q", "--ignore-unmatch", "--", path, cwd=wt)
            continue
        os.makedirs(os.path.dirname(os.path.join(wt, path)), exist_ok=True)
        with open(os.path.join(wt, path), "wb" if isinstance(text, bytes) else "w") as f:
            f.write(text)
        git("add", "--", path, cwd=wt)
    git("commit", "-q", "-m", msg, cwd=wt)
    try:
        advance(git("rev-parse", "HEAD", cwd=wt), old)
    except Refuse:
        return None
    return git("rev-parse", "HEAD", cwd=wt)


def answered(wt, kind, sha):
    """The failure tasks of this kind on main (tasks/<kind>-<commit>.md) that
    a pass on sha answers: those of commits sha has in it. Paths, as in wt."""
    out = []
    tasks = os.path.join(wt, "tasks")
    for name in sorted(os.listdir(tasks)) if os.path.isdir(tasks) else []:
        m = re.fullmatch(rf"{re.escape(kind)}-([0-9a-f]{{7,40}})\.md", name)
        if m and holds("merge-base", "--is-ancestor", m.group(1), sha):
            out.append(f"tasks/{name}")
    return out


def close_onto_main(wt, kind, sha, msg):
    """Delete from main the failure tasks of kind that a pass on sha
    answers (answered), in a commit of their own: the new main, or None."""
    for _ in range(TRIES):
        old = git("rev-parse", "main")
        git("checkout", "-q", "-f", "--detach", old, cwd=wt)
        closed = answered(wt, kind, sha)
        if not closed:
            return None
        git("rm", "-q", "--", *closed, cwd=wt)
        git("commit", "-q", "-m", f"{msg}: it answers, and closes, {', '.join(closed)}", cwd=wt)
        try:
            advance(git("rev-parse", "HEAD", cwd=wt), old)
            return git("rev-parse", "HEAD", cwd=wt)
        except Refuse:
            continue
    return None


def back_out(wt, sha, branch, bad, out, log):
    """Revert the landing sha alone from main, with a task holding the
    failure's own lines; or say why not. Returns the verdict's words."""
    def note(s):
        print(f"   {s}", file=log, flush=True)
    for _ in range(3):
        cur = git("rev-parse", "main")
        done = [s for s in git("log", f"{sha}..{cur}", "--first-parent", "--format=%H",
                               f"--grep=^Backed-out: .* {sha}$").split("\n") if s]
        if done:
            return f"backed out by {done[0][:9]}"
        git("checkout", "-q", "-f", "--detach", cur, cwd=wt)
        git("clean", "-q", "-f", "-d", cwd=wt)
        p = git_run(["revert", "--no-commit", "-m", "1", sha], wt, text=True)
        if p.returncode:
            git("revert", "--abort", cwd=wt, check=False)
            later = git("log", "--first-parent", "--format=%h %s", f"{sha}..{cur}")
            return (f"red, not backed out: reverting {sha[:9]} clashes with what landed after it "
                    f"({later.replace(chr(10), '; ')}): mend main by hand")
        lines = [s.strip() for s in out if s.strip().startswith("FAIL")][:40]
        task = f"tasks/back-out-{slug(branch)}.md"
        body = (f"`{branch}` landed as {sha[:9]}, and the quick check of that merge failed in "
                f"{', '.join(bad)}, which passed on main before it. It was backed out; the branch is as it was.\n\n"
                + "\n".join(f"    {s}" for s in lines) +
                f"\n\nMend it on the branch, run `tools/land/check` there, and land it again: the landing "
                f"puts back what was backed out. If you bring main into the branch first, run "
                f"`git revert <the back-out>` there after, or your work is gone from the branch.")
        with open(os.path.join(wt, task), "w") as f:
            f.write(task_file(f"{branch}, backed out", body))
        git("add", "--", task, cwd=wt)
        msg = (f"Back out {branch} ({sha[:9]}): the quick check failed in {', '.join(bad)}\n\n"
               + "\n".join(lines[:12]) + f"\n\nThis reverts commit {sha}.\n\nBacked-out: {branch} {sha}")
        git("commit", "-q", "-m", msg, cwd=wt)
        rev = git("rev-parse", "HEAD", cwd=wt)
        if cur != sha:
            note(f"landings came after {sha[:9]}: the quick check of the revert, {rev[:9]}, on them")
            code, out2 = quick_in(wt, rev, log)
            if code:
                later = git("log", "--first-parent", "--format=%h %s", f"{sha}..{cur}")
                return (f"red, not backed out: without {sha[:9]} main still fails ({reasons(out2)}); what "
                        f"landed after it may need it ({later.replace(chr(10), '; ')}): mend main by hand")
        try:
            advance(rev, cur)
        except Refuse:
            note("main moved while backing out: again")
            continue
        set_main(rev, True, f"{branch} ({sha[:9]}) backed out by {rev[:9]}")
        return f"backed out by {rev[:9]}: failed in {', '.join(bad)}: {reasons(out)}"
    return f"red, not backed out: main kept moving while {sha[:9]} was being backed out"


def green(sha, full, home, log):
    """On the landing sha, green, if main still stands there: the full
    check, unless sha changes nothing a check reads since the last commit
    it ran on (reached), whose verdict then stands. .git/GAME/regenerated/
    SHA says which: "ran", "kept BASE", or "running PID" for a job cut off
    (this one, under the same lock, does it again)."""
    done = os.path.join(state_dir("regenerated"), sha)
    try:
        with open(done) as f:
            marker = f.read()
    except OSError:
        marker = ""
    if git("rev-parse", "main") != sha or marker and not marker.startswith("running"):
        return
    base = since(sha, made_on)
    if base and reached(base, sha) is None:     # nothing to check again: the last verdicts stand
        write_atomic(done, f"kept {base}\n")
        print(f"== nothing to check again: {sha[:9]} changes nothing a build step or a subject reads since "
              f"{base[:9]}: the full check of then stands", file=log, flush=True)
        return
    write_atomic(done, f"running {os.getpid()}\n")
    if full:
        start_full(home, sha, (trailer(git("log", "-1", "--format=%B", sha), "Branch") or ["?"])[0], log)
    write_atomic(done, "ran\n")


def made_on(sha):
    """Whether the full check was started on sha (green), not kept from a
    commit under it."""
    try:
        with open(os.path.join(state_dir("regenerated"), sha)) as f:
            return f.read().startswith("ran")       # not "kept", nor "running": a job cut off made nothing
    except OSError:
        return False


def full_running():
    """Whether a full check holds its lock now."""
    return held("full.lock")


# How many landings may go by with no full check of theirs before one is
# started anyway, beside the landings waiting for their quick check: a
# full check put off while landings kept queuing would find what broke ten
# landings late.
GAP = 4


def start_full(home, head, branch, log):
    """The full check of head, one at a time and for the newest green main
    only: while one runs, none starts beside it or queues behind it; when
    it ends it starts one for main as it then stands, if that is newer,
    green and unchecked (full_next), which covers every landing between.
    Whether it started."""
    if full_running():
        print("   a full check runs: when it ends, the newest green main's follows it", file=log, flush=True)
        return False
    # Never while a landing waits for its quick verdict, which is what a
    # lane waits on: the check after starts the full one when it has given
    # it, of main as it then stands.
    waits = landings_unchecked()
    gap = unfinished() if waits else []
    if waits and len(gap) < GAP:
        print(f"   {len(waits)} landing{'s' if len(waits) > 1 else ''} wait for the quick check: the full check "
              "follows it", file=log, flush=True)
        return False
    if waits:
        print(f"   {len(gap)} landings without a full check (at most {GAP}): it starts now, beside the "
              f"{len(waits)} waiting for the quick check", file=log, flush=True)
    fwt = os.path.join(home, "build", "land", f"full-{head[:9]}")
    if os.path.exists(fwt) or os.path.exists(os.path.join(home, "build", "full", f"{head[:9]}.txt")):
        return False
    git("worktree", "add", "-q", "--detach", fwt, head)
    flog = os.path.join(home, "build", "full", f"{head[:9]}.log")
    os.makedirs(os.path.dirname(flog), exist_ok=True)
    open(flog, "w").close()
    how = start_unit([sys.executable, os.path.join(fwt, "tools", "land", "land.py"), "full", head, fwt, branch],
                     f"{GAME}-full-{head[:9]}", fwt, flog, weight=FULL)
    print(f"   the full check of {head[:9]} runs in {how}: {flog}", file=log, flush=True)
    return True


# The tools' own records (a failure's task): what a check writes about main
# is not main moving on (reached), or every full check's task would count
# as main moving on, and the full check would check its own record, fail
# the same way and file it again, for ever.
RECORDS = re.compile(r"^tasks/(full-check|tour-[a-z]+|main-red|back-out)-[\w-]+\.md$")
# Paths no build reads: the builds run untraced, so only these may be found
# unread; a change to any other path reaches the check.
QUIET = re.compile(r"^(tasks/|lab/|content/drafts/)|\.md$")
STORE = os.path.expanduser(os.environ.get("FLOP_STORE") or conf.get("store") or os.path.join(
    os.environ.get("XDG_CACHE_HOME") or "~/.cache", "floplib", "store"))   # floplib's check/memo/memo.py's


def main_reads():
    """{(listing, path): step}: what the checks read, as the store keeps it
    (floplib's check/memo/): every input of every entry. Paths from the
    repo's root, "" the root; listing says it was a directory's names that
    were read. None: no store."""
    import sqlite3
    db = os.path.join(STORE, "memo.sqlite")
    if not os.path.isfile(db):
        return None
    c = sqlite3.connect(f"file:{db}?mode=ro", uri=True, timeout=60)
    try:
        rows = list(c.execute("SELECT name, inputs FROM entries"))
    finally:
        c.close()
    reads = {}
    for name, inputs in rows:
        for i in json.loads(inputs):
            p = i[1] if len(i) > 1 and isinstance(i[1], str) else ""
            if p == "@" or p.startswith("@/"):
                reads.setdefault((i[0] == "d", p[2:]), name)
    return reads


def reached(a, b, reads=None):
    """What a build step or a subject of the check reads of the change from
    commit a to b, in words (the first path, and what reads it), or None
    when it reaches nothing: every path it changes is QUIET, and none of
    them, nor the names of a directory it adds to or takes from, is read by
    a step the store keeps (main_reads). The tools' own records (RECORDS)
    never count: what a check writes about main is not main moving on."""
    changed = []
    for line in git("diff", "--no-renames", "--name-status", a, b).splitlines():
        st, path = line.split("\t", 1)
        if not RECORDS.match(path):
            changed.append((st[:1], path))
    if not changed:
        return None
    loud = [p for _, p in changed if not QUIET.search(p)]
    if loud:
        return f"{loud[0]}" + (f" and {len(loud) - 1} more" if len(loud) > 1 else "")
    reads = main_reads() if reads is None else reads
    if reads is None:
        return f"{changed[0][1]} (no store to ask what reads it)"
    trees = {}
    for st, path in changed:
        if (False, path) in reads:
            return f"{path}, which {reads[(False, path)]} reads"
        if st in "AD":            # the names of each directory it comes into or goes from
            for c in (a, b):
                trees.setdefault(c, set(git("ls-tree", "-r", "-t", "--name-only", c).splitlines()))
            parts = path.split("/")
            for k in range(1, len(parts) + 1):
                child, parent = "/".join(parts[:k]), "/".join(parts[:k - 1])
                if (child in trees[a]) != (child in trees[b]) and (True, parent) in reads:
                    return f"{path}, in {parent or 'the root'}, whose names {reads[(True, parent)]} reads"
    return None


def since(sha, kind, depth=50):
    """The newest commit under sha on main's first line (sha itself not) that
    kind(commit) holds for, or None."""
    for c in git("rev-list", "--first-parent", f"--max-count={depth}", f"{sha}^", check=False).split():
        if kind(c):
            return c
    return None


def full_next(home, sha):
    """After the full check of sha: one of main as it stands now, if main
    moved on in anything a check reads (reached), is green and none has run
    for it."""
    s = main_status()
    head = git("rev-parse", "main")
    if not s or not s["green"] or head == sha or holds("merge-base", "--is-ancestor", head, sha):
        return
    if reached(sha, head) is None:    # nothing a check reads: this verdict stands for main
        return
    msg = git("log", "-1", "--format=%B", head)
    start_full(home, head, (trailer(msg, "Branch") or ["?"])[0], sys.stdout)


def lanes_own(path):
    """Whether a worktree is plainly a lane's: under LANES."""
    return bool(LANES) and os.path.realpath(path).startswith(LANES + os.sep)


def clear_branch(branch, sha):
    """The branch that landed as sha, and its worktree, cleared away: unless
    it moved on since, and only a lane's worktree (lanes_own). Another
    worktree is left as it is, and so is its branch, which it holds."""
    try:
        if holds("rev-parse", "--verify", "-q", f"refs/heads/{branch}") and \
                holds("merge-base", "--is-ancestor", branch, sha):
            theirs = [path for path, b in worktrees() if b == branch and not lanes_own(path)]
            if theirs:
                say(f"   left the worktree {theirs[0]} and the branch {branch} as they are: it is no lane's "
                    f"(not under {LANES}), so whatever it holds that git does not track stays; the branch "
                    "is merged, and may be deleted with it by whoever made it")
                return
            kept = False
            for path, b in worktrees():
                if b == branch and (standing_in(path) or using(path)):
                    keep_lane(path, branch, sha)
                    kept = True
                elif b == branch:
                    clear_worktree(path)
            if not kept:
                git("branch", "-D", branch)
                say(f"   cleared away the branch {branch}")
    except Refuse as e:
        say(f"   the branch {branch} is not cleared away: {e}")


def after_tree(home):
    """The check after's own worktree, build/land/after, made again if it is gone."""
    wt = os.path.join(home, "build", "land", "after")
    if not os.path.isdir(os.path.join(wt, ".git")) and not os.path.isfile(os.path.join(wt, ".git")):
        shutil.rmtree(wt, ignore_errors=True)
        git("worktree", "prune", check=False)
        git("worktree", "add", "-q", "--detach", wt, "main")
    return wt


def passed_on(wt, sha, branch, t0, miss, out, covering=()):
    """A pass of main's check after on sha: its verdict on each landing it
    covers, main green, the main-red tasks it answers closed, the branches
    cleared away."""
    took = time.time() - t0
    if covering:
        for c, b in covering:
            set_after(c, f"pass: covered by the quick check of {sha[:9]}, the newest, which passed in {took:.0f} s")
            clear_branch(b, c)
        set_main(sha, True, f"the quick check of {sha[:9]} ({branch}) passed, covering {len(covering) - 1} "
                            "landings under it")
    else:
        set_after(sha, f"pass: the quick check of {sha[:9]} passed in {took:.0f} s"
                  + (", the second time: the first missed its cap" if miss else ""))
        set_main(sha, True, f"the quick check of {sha[:9]} ({branch}) passed"
                 + (" on its second run, after a cap miss" if miss else ""))
    if any("OVER its" in s for s in out):       # passed on its work, over the clock: counted
        record_miss(sha, out, 0)
    if close_onto_main(wt, "main-red", sha, f"Main's check after passed at {sha[:9]}"):
        say("   the main-red tasks this pass answers are closed")
    if not covering:
        clear_branch(branch, sha)


def after(full=True):
    """The check after: every landing on main not yet checked. Newest first:
    one check of the newest covers every landing under it, so twenty lanes
    landing at once cost one check a round, not twenty in a row; only when
    it fails are they checked one by one, oldest first, to find whose it
    is.

    One check after at a time, and only one alive: one started while
    another runs leaves word (after.wanted) and ends, and the one running
    takes its landing up; before each round it takes up main's tools if
    they changed (newer_tool), and when it is done it looks once more, so
    no landing waits for a check after that is not coming."""
    home = worktrees()[0][0]
    lock = try_turn("after.lock", "the check after")
    wanted = os.path.join(state_dir(), "after.wanted")
    if lock is None:
        write_atomic(wanted, f"{time.strftime('%H:%M:%S')}\n")
        say("   the check after runs already: it takes this landing up (--status)")
        return
    try:
        os.remove(wanted)
    except OSError:
        pass
    weigh(AFTER)                          # main's check: above the rest of the slice's work, whoever started this
    log = sys.stdout
    try:
        wt = after_tree(home)
        one_by_one = None                 # the newest of a batch that failed: until it, oldest first
        while True:
            newer_tool(lock)              # main's tools, if they changed: this process starts again on them
            todo = landings_unchecked()
            if not todo:
                break
            if one_by_one is None and kept_after(todo):
                continue
            if len(todo) > 1 and one_by_one is None:
                sha, branch = todo[-1]
                t0 = time.time()
                say(f"== {time.strftime('%H:%M:%S')} the newest of {len(todo)} landings, {sha[:9]}, {branch}")
                os.environ["FLOP_MAIN"] = "1"
                code, out, miss = quick_twice(wt, sha, log)
                os.environ.pop("FLOP_MAIN", None)
                if code == 0:
                    passed_on(wt, sha, branch, t0, miss, out, covering=todo)
                    continue
                say(f"   it did not pass: the {len(todo)} landings one by one, oldest first")
                one_by_one = sha
                continue
            sha, branch = todo[0]
            if sha == one_by_one:
                one_by_one = None
            t0 = time.time()
            say(f"== {time.strftime('%H:%M:%S')} the landing {sha[:9]}, {branch}")
            os.environ["FLOP_MAIN"] = "1"   # main's check
            code, out, miss = quick_twice(wt, sha, log)
            os.environ.pop("FLOP_MAIN", None)
            if code == 0:
                passed_on(wt, sha, branch, t0, miss, out)
                continue
            if code == 2:                   # missed twice, nothing failing: slow, not broken
                said = (f"MISSED its cap twice: the quick check of {sha[:9]} ran out of its {cap_of(out)} both times, "
                        f"no subject failing ({reasons(out)}); not red, not green: --recheck")
                set_after(sha, said)
                set_main(sha, False, said)
                say(f"   {said}")
                continue
            bad = failing(out)
            parent = git("rev-parse", f"{sha}^1")
            ptree = git("rev-parse", f"{parent}^{{tree}}")
            failed = os.path.join(state_dir("failed"), ptree)
            if passed_tree(ptree):
                before = []
            elif os.path.isfile(failed):
                before = open(failed).read().split()
            else:
                say(f"== the merge's first parent, {parent[:9]}")
                pcode, pout = quick_in(wt, parent, log)
                before = None if pcode and not failing(pout) else failing(pout) if pcode else []
            new = [s for s in bad if before is not None and s not in before]
            if not bad or before is None:
                said = (f"red, not backed out: the quick check of {sha[:9]} failed ({reasons(out)}), and no "
                        "subject it names passed on the merge's first parent that I can tell: mend main by hand")
            elif not new:
                said = (f"red before: {sha[:9]} failed only in {', '.join(bad)}, which failed on main before it "
                        f"too ({reasons(out)})")
            else:
                said = back_out(wt, sha, branch, new, out, log)
            set_after(sha, said)
            if said.startswith("red before"):
                clear_branch(branch, sha)       # it landed; what is red is not its doing
            backed = git("log", "--first-parent", "--format=%h", "--grep=^Backed-out: ", f"{sha}..main")
            if said.startswith("red before") and backed:
                pass        # what turned it red is backed out since: main's colour is that back-out's
            elif not said.startswith("backed out"):
                set_main(sha, False, said)
                if said.startswith("red, not"):
                    commit_onto_main(wt, {f"tasks/main-red-{sha[:9]}.md": task_file(
                        f"Main is red since {sha[:9]}", said + "\n\n" + "\n".join(
                            f"    {s.strip()}" for s in out if s.strip().startswith("FAIL")))},
                        f"Main is red since {sha[:9]}: a task for it")
            say(f"   {said}")
        s = main_status()
        weigh(FULL)                       # the check is over: what follows it, still ahead of the rest
        if s and s["green"]:              # on main as it stands, if it is green
            green(git("rev-parse", "main"), full, home, log)
    finally:
        lock.close()
    tour_maybe(home, log)
    if landings_unchecked() or os.path.exists(wanted):     # landed meanwhile: this one takes it up
        newer_tool(None)
        return after(full)


def kept_after(todo):
    """The landings todo, oldest first, all given the verdict of the newest
    commit under them whose quick check passed, when together they reach
    nothing the check reads (reached): no check runs. Whether they were."""
    sha, branch = todo[-1]
    base = since(todo[0][0], lambda c: passed_tree(git("rev-parse", f"{c}^{{tree}}")))
    if not base or reached(base, sha) is not None:
        return False
    record_pass(git("rev-parse", f"{sha}^{{tree}}"))
    said = (f"pass: kept: {sha[:9]} ({branch}) changes nothing a build step or a subject reads since "
            f"{base[:9]}, whose quick check passed; no check ran")
    for c, b in todo:
        set_after(c, said)
        clear_branch(b, c)
    set_main(sha, True, said.removeprefix("pass: "))
    say(f"== {time.strftime('%H:%M:%S')} {said}")
    return True


def newer_tool(lock):
    """When main's landing tools are not the ones this process runs (the
    tree of game/floplib/land differs, or this is a checkout's, not a
    copy): a copy of main's beside the records, and this process started
    again on it (the lock let go first; the new one takes it), so a fix on
    main is live at the next round, not when old checks after happen to
    end."""
    theirs = tools_tree("main")
    if not theirs or (running_tree() or "") == theirs[:12]:
        return
    src = copy_tools("main")
    say(f"   main's landing tools changed: the check after goes on with them ({os.path.dirname(src)})")
    if lock is not None:
        lock.close()
    sys.stdout.flush()
    os.execv(sys.executable, [sys.executable, src] + sys.argv[1:])


def recheck(full=True):
    """--recheck: main's quick check on main's tip, as the check after runs
    it, and main's colour from its verdict; when it passes, the main-red
    tasks it answers closed, and what waits on a green main (the full
    check) done. The way to say "main is fine" once the cause of a red
    verdict is gone."""
    home = worktrees()[0][0]
    if held("after.lock"):              # the check after runs: it checks main's newest next, and its verdict is main's
        say("   the check after runs: it checks main's newest landing next, and that verdict is main's colour; "
            "no recheck waits behind it (--status)")
        return 0
    lock = turn("after.lock", "a recheck of main")
    log = sys.stdout
    try:
        wt = after_tree(home)
        sha = git("rev-parse", "main")
        os.environ["FLOP_MAIN"] = "1"     # main's check: at the check after's weight
        weigh(AFTER)
        code, out, miss = quick_twice(wt, sha, log)
        weigh(FULL)
        os.environ.pop("FLOP_MAIN", None)
        if code == 2:
            said = (f"MISSED its cap twice on a recheck: the quick check of {sha[:9]} ran out of its {cap_of(out)}, "
                    f"no subject failing ({reasons(out)})")
            set_main(sha, False, said)
            say(f"   {said}")
            return 1
        if code:
            said = f"red on a recheck: the quick check of {sha[:9]} failed ({reasons(out)})"
            set_main(sha, False, said)
            say(f"   {said}")
            return 1
        set_main(sha, True, f"the quick check of {sha[:9]} passed, rechecked by hand")
        for c in landings_unchecked():
            set_after(c[0], f"pass: covered by the recheck of {sha[:9]}")
        if close_onto_main(wt, "main-red", sha, f"Main rechecked at {sha[:9]}, green"):
            say("   the main-red tasks the recheck answers are closed")
        say(f"   main is green at {sha[:9]}: rechecked")
        green(git("rev-parse", "main"), full, home, log)
    finally:
        lock.close()
    return 0


def tour_maybe(home, log):
    """After the check after, on a green main: the game's tour (land.toml's
    `tour`, `TOUR after`) in an idle unit of its own, which decides itself
    whether a landing since its last run reached what it plays, and runs
    one at a time."""
    tour = TOUR and os.path.join(home, TOUR)
    s = main_status()
    if not tour or not port.runnable(tour) or not s or not s["green"]:
        return
    tlog = os.path.join(home, "build", "tours", "after.log")
    os.makedirs(os.path.dirname(tlog), exist_ok=True)
    how = start_unit([tour, "after"], f"{GAME}-tours-{s['commit'][:9]}-{os.getpid()}", home, tlog,
                     idle=True)
    print(f"   the tour, if a landing reached it, in {how}: {tlog}", file=log, flush=True)


def tour_words():
    """The tour's last result, in a line (`TOUR status`)."""
    tour = TOUR and os.path.join(worktrees()[0][0], TOUR)
    if not tour or not port.runnable(tour):
        return None
    p = subprocess.run([tour, "status"], capture_output=True, text=True)
    return p.stdout.strip() or None


# A full check that fails more than one landing after the last that passed
# names, for each failing subject (BISECTED of them at most), the landing
# that broke it: a task naming only the commit checked leaves the newest
# landings suspected, often wrongly.
BISECTED = 4


def last_passed(sha):
    """The commit whose full check passed last, on sha's first parent: as
    main's own record says it ("The full check of X passed"), or None."""
    for line in git("log", sha, "--first-parent", "--format=%s", "-n", "2000").split("\n"):
        m = re.match(r"The full check of ([0-9a-f]+) passed", line)
        if m and holds("merge-base", "--is-ancestor", m.group(1), sha):
            return git("rev-parse", m.group(1))
    return None


def landings_between(good, bad):
    """[(sha, subject)], oldest first: the landings on bad's first parent
    after good, through bad."""
    out = []
    for line in git("log", f"{good}..{bad}", "--first-parent", "--format=%H %s").split("\n"):
        if line and line.split(" ", 1)[1].startswith("Land "):
            out.append(tuple(line.split(" ", 1)))
    return out[::-1]


def subject_passes(home, sha, subject):
    """Whether subject passes at commit sha: run alone in a worktree of its
    own (FLOP_BISECT_CHECK, {subject} the subject; by default the full
    check), every step kept by what it read in the machine's store, so each
    step of a bisect runs only what that landing reached."""
    wt = os.path.join(home, "build", "land", f"bisect-{sha[:9]}")
    git("worktree", "remove", "--force", wt, check=False)
    shutil.rmtree(wt, ignore_errors=True)
    git("worktree", "add", "-q", "--detach", wt, sha)
    try:
        cmd = os.environ.get("FLOP_BISECT_CHECK", "tools/land/check --full").format(subject=subject)
        p = subprocess.run(cmd, shell=True, cwd=wt, capture_output=True, text=True,
                           env=dict(os.environ, FLOP_UNCAPPED="1", FLOP_WORKER="here"))
        return p.returncode == 0
    finally:
        git("worktree", "remove", "--force", wt, check=False)
        shutil.rmtree(wt, ignore_errors=True)
        git("worktree", "prune", check=False)


def culprits(home, sha, failing):
    """{subject: (landing, its subject line)} for each failing subject, the
    first landing since the last full check that passed on which it fails,
    found by bisecting it over them; {} when that check is one landing back
    or none is known (the failure is the landing checked)."""
    good = last_passed(sha)
    between = landings_between(good, sha) if good else []
    if len(between) < 2:
        return {}
    out = {}
    for subject in sorted(failing)[:BISECTED]:
        lo, hi = 0, len(between) - 1          # the first failing is in lo..hi; the newest fails (it was checked)
        while lo < hi:
            mid = (lo + hi) // 2
            say(f"   bisecting {subject}: {between[mid][0][:9]}, {mid + 1} of {len(between)} landings")
            if subject_passes(home, between[mid][0], subject):
                lo = mid + 1
            else:
                hi = mid
        out[subject] = between[lo]
    return out


def full_check(sha, wt, branch):
    """In the background: the full check of sha, in the worktree wt; then,
    onto main, a task when it failed, or the closing of the tasks a pass
    answers."""
    home = worktrees()[0][0]
    lock = turn("full.lock", f"the full check of {sha[:9]}")
    weigh(FULL)
    cmd = os.environ.get("FLOP_FULL_CHECK", "tools/land/check --full").format(sha=sha)
    say(f"== {cmd}")
    code, out = run(cmd, wt)
    missed_twice = False
    if code and full_missed(out):     # a cap miss, no subject failing: slow, not broken; once more at once
        say(f"   the full check of {sha[:9]} missed its cap, no subject failing: once more, at once")
        code2, out2 = run(cmd, wt)
        again = 0 if code2 == 0 else 2 if full_missed(out2) else 1
        record_miss(sha, out, again, "full")
        code, out, missed_twice = code2, out2, again == 2
    port.flock(lock, port.LOCK_UN)
    said = verdict(out)
    if re.search(CAPPED, said) and failed_subjects(out):     # the cap's line hides them
        said += f" (and failed before the cap: {', '.join(sorted(failed_subjects(out)))})"
    report = os.path.join(wt, "build", "full", f"{sha[:9]}.txt")
    keep = os.path.join(home, "build", "full", f"{sha[:9]}.txt")
    os.makedirs(os.path.dirname(keep), exist_ok=True)
    if os.path.isfile(report):
        shutil.copyfile(report, keep)
    else:
        with open(keep, "w") as f:
            f.write(f"the full check of {sha[:9]}, {time.strftime('%Y-%m-%d %H:%M')}\n{said}\n")
    broke = {}
    if code and not missed_twice and failed_subjects(out):
        try:
            broke = culprits(home, sha, failed_subjects(out))
        except Refuse as e:
            say(f"   the bisect did not finish: {e}")
    lock = turn("land.lock", f"the full check of {sha[:9]}, its record")
    try:
        old = git("rev-parse", "main")
        git("checkout", "-q", "-f", "--detach", old, cwd=wt)
        if code == 0 and any("OVER its" in line for line in out):
            record_miss(sha, out, 0, "full")
        if code == 0:
            closed = answered(wt, "full-check", sha)     # what this pass answers: earlier failures' tasks
            if not closed:
                say("   nothing to record")
                raise Stands()
            git("rm", "-q", "--", *closed, cwd=wt)
            git("commit", "-q", "-m", f"The full check of {sha[:9]} passed: it answers, and closes, "
                f"{', '.join(closed)}", cwd=wt)
        elif missed_twice:            # no task: it is recorded (--status), and the next full check runs it again
            say(f"   the full check of {sha[:9]} MISSED its cap twice, no subject failing: recorded, no task")
            raise Stands()
        else:
            path = f"tasks/full-check-{sha[:9]}.md"
            failing = failed_subjects(out)
            # A failure an open task already tells: its red verdict stands
            # for this commit too. No new task, no commit; a landing made
            # meanwhile still gets its own check (full_next, below).
            told = stands_as(wt, "full-check", sha, failing, said)
            if told:
                say(f"   the full check of {sha[:9]} fails as {told} says"
                    + (f" ({', '.join(sorted(failing))})" if failing else "") + ": its verdict stands, no new task")
                raise Stands()
            # The newest verdict on main is the truth about every earlier one:
            # each open full-check task of a commit under this one is this
            # failure now (what of it still fails is said here; the rest passed).
            under_ = set(answered(wt, "full-check", sha))
            same = [t[0] for t in open_tasks(wt, "full-check") if t[0] in under_ and t[0] != path]
            subject = git("log", "-1", "--format=%s", sha)
            body = (f"The full check of {sha[:9]} (\"{subject}\"), which landed {branch}, failed:\n\n    {said}\n\n"
                    f"Find the change that broke it and mend it. `tools/land/check --full`, in a checkout of "
                    f"{sha[:9]}, gives the same verdict; build/full/{sha[:9]}.txt and .log hold this one."
                    + (f"\n\nFailing subjects: {', '.join(sorted(failing))}." if failing else "")
                    + (f"\n\n{broken_words(broke)}" if broke else ""))
            with open(os.path.join(wt, path), "w") as f:
                f.write(task_file(f"The full check of {sha[:9]} failed", body, "`tools/land/check --full` passes."))
            git("add", "--", path, cwd=wt)
            if same:
                git("rm", "-q", "--", *same, cwd=wt)
            git("commit", "-q", "-m", f"The full check of {sha[:9]} failed: a task for it"
                + "".join(f"; {n} broken by {c[:9]}" for n, (c, _) in sorted(broke.items()))
                + (f", in place of the same failure's {', '.join(same)}" if same else ""), cwd=wt)
        advance(git("rev-parse", "HEAD", cwd=wt), old)
        say(f"== main is {git('rev-parse', '--short=9', 'main')}")
    except Stands:
        pass
    except Refuse as e:
        say(f"FAIL the full check's record did not reach main: {e}")
    finally:
        git("worktree", "remove", "--force", wt, check=False)
        shutil.rmtree(wt, ignore_errors=True)
        git("worktree", "prune", check=False)
        lock.close()
    try:
        full_next(home, sha)          # the newest green main's, covering the landings since
    except Refuse as e:
        say(f"   the next full check did not start: {e}")


def broken_words(broke):
    """What a failure's task says of the landings that broke its subjects."""
    return "Broken by, each subject bisected over the landings since the last full check that passed:\n\n" + \
        "\n".join(f"- {n}: {c[:9]} ({line})" for n, (c, line) in sorted(broke.items()))


def status_words():
    s = main_status()
    if not s:
        return "main: no verdict yet from the check after"
    pending = landings_unchecked(depth=50)
    return (f"main is {'green' if s['green'] else 'RED'} at {s['commit'][:9]}, {s['when']}: {s['what']}"
            + (f"; {len(pending)} landing{'s' * (len(pending) != 1)} not checked yet" if pending else "")
            + "".join(f"\n{w}" for w in kept_words(s, pending))
            + (f"\n{miss_words()}" if miss_words() else "")
            + (f"\n{tour_words()}" if tour_words() else ""))


def kept_words(s, pending):
    """Lines: whether main's tip keeps the verdict of the commit main's
    check last judged, and the last full check's, because nothing a build
    step or a subject reads changed since (reached)."""
    head, out = git("rev-parse", "main"), []
    if s["commit"] != head and not pending and holds("cat-file", "-e", s["commit"]):
        r = reached(s["commit"], head)
        out.append(f"main is at {head[:9]}: " + (
            f"it changes nothing a build step or a subject reads since {s['commit'][:9]}, so that verdict is kept"
            if r is None else f"it changes {r} since {s['commit'][:9]}: tools/land/land.py --recheck checks it"))
    home = worktrees()[0][0]
    for c in git("rev-list", "--first-parent", "--max-count=50", head, check=False).split():
        try:
            with open(os.path.join(home, "build", "full", f"{c[:9]}.txt")) as f:
                said = (f.read().splitlines() + ["", "?"])[1][:240]
        except OSError:
            continue
        r = None if c == head else reached(c, head)
        out.append(f"the full check of {c[:9]}: {said}" + (
            "" if c == head else "; main keeps it: nothing since reaches a build step or a subject" if r is None
            else f"; main changed {r} since"))
        break
    return out


def miss_words():
    """The cap misses of main's check today, loud, in a line (or None)."""
    try:
        with open(os.path.join(state_dir(), "misses")) as f:
            today = [l.rstrip("\n").split("\t") for l in f if l.startswith(time.strftime("%Y-%m-%d"))]
    except OSError:
        return None
    if not today:
        return None
    last = today[-1]
    return (f"CAP MISSES of main's checks today: {len(today)}; the last {last[0][11:]} on {last[1]}, "
            f"{last[2]}, {last[4]}: {last[3][:160]}")


def main():
    quiet_pipes()
    global REPO, LANES
    REPO = worktrees(cwd=os.getcwd())[0][0]   # the repo stood in; never the lane's worktree,
                                              # which a landing removes
    lanes = os.environ.get("FLOP_LANES") or conf.get("lanes")
    LANES = lanes and os.path.realpath(os.path.join(REPO, os.path.expanduser(lanes)))
    a = sys.argv[1:]
    if a[:1] == ["full"] and len(a) == 4:
        full_check(*a[1:])
        return 0
    if a == ["push"]:                       # main to origin, after a move (push_main)
        push()
        return 0
    if a[:1] == ["--recheck"]:
        return recheck(full="--no-full" not in a)
    if a[:1] == ["after"] or a[:1] == ["--after"]:
        after(full="--no-full" not in a)
        return 0
    if a == ["--status", "--json"]:
        s = main_status()
        if s:
            s["unchecked"] = len(landings_unchecked(depth=50))
            s["tours"] = tour_words()
            s["misses"] = miss_words()
        say(json.dumps(s))
        return 0
    if a == ["--status"]:
        say(status_words())
        s = main_status()
        return 0 if not s or s["green"] else 1
    if a == ["tree"]:                       # tools/land/check, before: the clean tree it checks
        say(clean_tree(os.getcwd()) or "")
        return 0
    if a == ["worktree"]:                   # and the tree its files make, committed or not
        say(work_tree(os.getcwd()) or "")
        return 0
    if a[:1] == ["passed"] and len(a) == 2:  # and after it passed: kept, if the files still make that tree
        if a[1] and work_tree(os.getcwd()) == a[1]:
            record_pass(a[1])
        return 0
    if a == ["unfinished"]:
        for sha, subject in unfinished():
            say(f"unfinished: the full check of {sha[:9]} ({subject}) has no verdict and is not running: "
                f"tools/land/check --full in a checkout of {sha[:9]}, or the next landing's covers it")
        return 0
    if a == ["--queue"]:
        order = queue()
        for n, (_, b) in enumerate(order, 1):
            say(f"{n:3}  {b}" + (" (first)" if b in listed("first") else " (refused, not its fault)"
                                 if b in front() else ""))
        say(f"ok: {len(order)} landing{'s' * (len(order) != 1)} waiting or landing")
        return 0
    full = "--no-full" not in a
    wait = "--no-wait" not in a
    a = [x for x in a if x not in ("--no-full", "--no-wait")]
    first = a[:1] == ["--first"]
    if first:
        a = a[1:]
        if len(a) != 1:
            say("refused: usage: land.py --first BRANCH")
            return 2
    if len(a) > 1 or a and a[0].startswith("-"):
        say("refused: usage: land.py [BRANCH] [--no-wait] [--no-full] | --first BRANCH | --queue "
            "| --after | --status | --recheck")
        return 2
    branch = a[0] if a else git("rev-parse", "--abbrev-ref", "HEAD", cwd=os.getcwd())
    if branch in ("main", "HEAD"):
        say("refused: land a lane's branch, not main")
        return 1
    if not holds("rev-parse", "--verify", "-q", f"refs/heads/{branch}"):
        say(f"refused: there is no branch {branch}")
        return 1
    if first:
        listed("first", branch, True)
        if any(b == branch for _, b in queue()):
            say(f"ok: {branch} goes first: its landing, waiting, is now at the front of the queue")
            return 0
    t0 = time.time()
    if landings_unchecked(depth=20) and not runner("after"):     # one cut off before it started its own
        say(f"   the check after of an earlier landing: started, in "
            f"{start_after(worktrees()[0][0], git('rev-parse', 'main'), full)[0]}")
    lock, ticket = land_turn(branch)
    before = git("rev-parse", "main")
    home = worktrees()[0][0]
    try:
        clear_leftovers(home)
        for n in range(TRIES):
            try:
                new, task = land(branch, home)
                break
            except Refuse as e:
                if e.own or n + 1 == TRIES or "main moved" not in str(e):
                    raise
                say(f"   main moved to {git('rev-parse', '--short=9', 'main')} while this landed: merging again")
        front(branch, False)
        listed("first", branch, False)
    except Refuse as e:
        front(branch, not e.own)
        if e.own:
            listed("first", branch, False)
        say(f"refused, and main is as it was: {e}"
            + ("" if e.own else "; not the branch's own fault, so it keeps its place at the front: land again"))
        return 1
    except Exception as e:            # a fault of the tool's own: say where, and where main is
        import traceback
        traceback.print_exc(file=sys.stdout)
        where = traceback.extract_tb(e.__traceback__)[-1]
        now = git("rev-parse", "main")
        say(f"refused: tools/land/land.py broke at {os.path.basename(where.filename)}:{where.lineno}, in "
            f"{where.name} ({type(e).__name__}: {e}); main is "
            f"{'as it was' if now == before else 'now ' + now[:9]}")
        return 3
    finally:
        lock.close()
        ticket.close()
    took = time.time() - t0
    say(f"== main is {new[:9]}, {took:.1f} s after the command")
    how, log = start_after(home, new, full)
    say(f"   the quick check of main runs after, in {how}: {os.path.relpath(log, home)}")
    if not wait:
        say(f"ok: landed {branch} on main as {new[:9]} in {took:.1f} s" + (f" ({task})" if task else "")
            + "; its check after runs: tools/land/land.py --status")
        return 0
    passed, said = wait_for(new, log)
    if passed is None:
        say(f"ok: landed {branch} on main as {new[:9]} in {took:.1f} s; {said}")
        return 0
    if not passed and said.startswith("backed out"):
        say(f"refused after landing: {said}; the branch {branch} is as it was: mend it, check, and land again "
            f"(tasks/back-out-{slug(branch)}.md)")
        return 1
    if not passed:
        say(f"landed {branch} on main as {new[:9]} in {took:.1f} s, and main is red: {said}")
        return 1
    then = (f"main was red before it, and nothing new failed ({said.split(': ', 1)[-1]})"
            if said.startswith("red before") else f"the quick check of main passed after it ({said.split(': ', 1)[-1]})")
    say(f"ok: landed {branch} on main as {new[:9]} in {took:.1f} s; {then}" + (f"; {task} deleted" if task else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
