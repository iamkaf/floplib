#!/usr/bin/env python3
"""check/runner.py: a game's one check over every subject, quick or full.

    RUN [quick|full|soak] [--pictures | --again | --why] [subject ...]

where RUN is the game's check command (floplib's example/check/check,
say), which gives its choices (its check
module's `check`, below) and calls main(). quick, the default, is what a
merge waits for: every subject the game's subjects file puts in it. full
adds the rest. soak runs what neither does (a fuzzer, say), which a game
runs in the background.

The subjects file, a subject a line:

    NAME FORM COMMAND [&& COMMAND ...]

FORM is quick, lane (in a quick check but main's own, which the game
says: a landing's lane ran it on its tip), full or soak, with +pictures
when the subject keeps pictures' notes (--pictures writes them). '#'
starts a comment; a name given twice is refused (a merge by union puts an
old line back beside a new one). Only a subject whose own scripts name
CHECK is given the check's form, so the rest are one step for the quick
check and the full one alike.

The caps: each form's seconds on the clock (CAPS) are the subjects' work,
from the build's end: what WORK processor seconds do in that time (twelve
processors, by default), counted from the check's own cgroup where the
share names one, or its processes. The clock is a backstop for a hang
only, ten caps. At a cap the check stops what is running and fails,
naming what was slowest; it says its clock and its work either way. A
limit inside a subject is of processor time (the share's CAP for a
subject).

The game's build (BUILD) runs first, every time, untraced, saying "ready
STAGE" on a line of its own as each stage is done; each subject of the
quick check starts as soon as the stages it NEEDS are ready. Every subject
is a step of the store (check/memo/memo.py), kept by the bytes of every
file it read: a subject none of whose files changed since it passed, here
or in any worktree on the machine, is not run again: "kept", and what it
said then is said again. --again runs every one anyway; --why builds, then
says which would run and why, and runs none. --pictures runs the subjects
with pictures' notes, writing them; it is never kept. Exits non-zero when
a subject fails, and its last line says which and why.

The game's choices, its check module's (the manifest's GAME_CHECK) class
or object `check`, each optional (Game below has the defaults): NAME,
SUBJECTS, BUDGETS, LINUX_ONLY, LINUX_NAME, BUILD, BUILT, COSTS, CAPS, WORK,
NEEDS, NEEDS_DEFAULT, LEAD, SCRIPT; and build_env(form), step_env(form),
begin(form, writing, why), mains_own(form), timed(form), uncapped(),
asked(), main(). Standard library only."""
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
for _d in (HERE, os.path.join(HERE, "memo")):
    if _d not in sys.path:
        sys.path.insert(1, _d)
import flopgame  # noqa: E402  check/flopgame.py: the game, its root and its hooks
import memo  # noqa: E402  check/memo/memo.py: the store
import port  # noqa: E402  check/port.py: what Linux and Windows do differently

ROOT = flopgame.ROOT
share = memo.share


class Game:
    """What a game chooses for its check, each with its default."""
    NAME = "check"                      # the command, as messages name it
    SUBJECTS = "check/subjects"         # the subjects file, from the root
    BUDGETS = None                      # a file of each subject's budget: NAME QUICK FULL, billions of instructions
    LINUX_ONLY = None                   # a file of the subjects only Linux runs: NAME WHY
    LINUX_NAME = "Linux"                # what runs them, as the verdict says it
    BUILD = ("true",)                   # the build, run from the root, each stage saying "ready STAGE"
    BUILT = "the build"                 # what it makes, as the check says it
    COSTS = os.path.join("build", "test", "costs.json")   # what each subject cost, written after each check
    CAPS = {"quick": 20, "full": 120}   # seconds on the clock
    WORK = None                         # processor seconds in each cap; None: twelve processors' worth
    NEEDS = {}                          # {subject: the stages of the build it waits for}
    NEEDS_DEFAULT = frozenset()         # what any other waits for
    LEAD = os.path.join(HERE, "lead")   # the command the subject a check ends with runs through
    SCRIPT = None                       # the game's check command, for its lookups (--lookups)

    def build_env(self, form):
        """Names the build is given: the check's form."""
        return {"FLOP_CHECK_FORM": form}

    def step_env(self, form):
        """The game's names every subject's step runs with, each part of its key."""
        return {}

    def begin(self, form, writing, why):
        """Before the clock starts: the game's turn on the machine, and its names."""

    def mains_own(self, form):
        """Whether this is a check of main's, which holds the rest of the work back."""
        return False

    def timed(self, form):
        """Whether this check is a timing, from an empty store."""
        return False

    def uncapped(self):
        """No cap: work outside the checks (a bisection, a soak)."""
        return bool(os.environ.get("FLOP_UNCAPPED"))

    def asked(self):
        """When the command was typed, seconds since 1970, for the clock the
        person waiting sees; None: from the check's start."""
        return None

    def main(self):
        """Whether this is main's own quick check, which leaves out the lane subjects."""
        return False


class _Chosen:
    """The game's choices over Game's defaults."""

    def __init__(self, given):
        self.given, self.default = given, Game()

    def __getattr__(self, name):
        key = name.upper() if name.upper() in vars(Game) else name
        return getattr(self.given, key) if hasattr(self.given, key) else getattr(self.default, key)


G = _Chosen(flopgame.hook("check", object()))
G.name, G.subjects, G.budgets, G.linux_only, G.linux_name = G.NAME, G.SUBJECTS, G.BUDGETS, G.LINUX_ONLY, G.LINUX_NAME
G.build, G.built, G.costs, G.needs, G.needs_default = G.BUILD, G.BUILT, G.COSTS, G.NEEDS, G.NEEDS_DEFAULT
G.lead_script, G.script = G.LEAD, G.SCRIPT or os.path.relpath(os.path.abspath(sys.argv[0]), ROOT)
CAPS = dict(G.CAPS)
WORK = dict(G.WORK) if G.WORK else {k: 12 * v for k, v in CAPS.items()}


def subjects():
    """The game's subjects file: {subject: (the commands it runs, in order; in
    the quick check)} of the quick and full checks, the subjects with
    pictures' notes, and the soak's subjects, which neither check runs:
    {subject: commands}. A lane subject is in a quick check and the full
    check, and not in main's own quick check (G.main()): the lane ran it on
    its tip before it landed, and the full check runs it on main after."""
    out, pictures, soak = {}, [], {}
    with open(os.path.join(ROOT, G.subjects)) as f:
        for line in f:
            w = line.split("#")[0].split(None, 2)
            if w and (w[0] in out or w[0] in soak):
                sys.exit(f"{G.name}: {G.subjects} gives {w[0]} two lines: keep the newest "
                         "(a merge by union put the old one back)")
            if w and w[1] == "soak":
                soak[w[0]] = w[2].split(" && ")
            elif w:
                out[w[0]] = (w[2].split(" && "), w[1].startswith("quick")
                             or (w[1].startswith("lane") and not G.main()))
                pictures += [w[0]] if w[1].endswith("+pictures") else []
    return out, tuple(pictures), soak


SUBJECTS, PICTURES, SOAK = subjects()
COMMANDS = {**{n: c for n, (c, _) in SUBJECTS.items()}, **SOAK}


def using(used):
    """The processors a full check of main's says it uses (share.first),
    with used, its (clock, work) of the seconds before: the most it used
    in a second of the last three, and share.AHEAD more to grow into
    (its build, then a few long subjects side by side, then one or two:
    clang 5, capital 3, fight and ruins one each). None before it has been
    seen for a second: then the lanes are held as for a quick check."""
    import math
    work = work_used()
    if work is None:
        return None
    used.append((time.monotonic(), work))
    del used[:-4]
    rates = [(w1 - w0) / (t1 - t0) for (t0, w0), (t1, w1) in zip(used, used[1:]) if t1 > t0]
    return math.ceil(max(rates)) + share.AHEAD if rates else None


def work_used():
    """Processor seconds this check has used: its cgroup's, which holds its
    subjects and the compiles the store's server ran for it (check/memo/cc
    moves its workers into the caller's cgroup); where there is no cgroup to
    read, its own processes' and everything under them, live or reaped;
    on Windows the Job it stands in (port.own_cpu: main() gives it
    one), which keeps every process that ever ran in it."""
    if port.WINDOWS:
        return port.own_cpu()
    cg = share.cgroup()
    try:                    # only a unit of the project's own: elsewhere a cgroup holds others' work too
        if share.NAME and f"/{share.NAME}" in cg:
            with open(f"/sys/fs/cgroup{cg}/cpu.stat") as f:
                for line in f:
                    if line.startswith("usage_usec"):
                        return int(line.split()[1]) / 1e6
    except (OSError, ValueError):
        pass
    import resource
    me = resource.getrusage(resource.RUSAGE_SELF)
    return share.tree_cpu(os.getpid())[0] + me.ru_utime + me.ru_stime


def clock_cap(form, cap):
    """The cap on the clock: only a backstop for a hang, three caps. Every
    check, a lane's before it lands, main's after, on Linux or Windows, is
    judged on its work (WORK): what the code does, not how busy the hour is.
    Ten caps: at half share with twenty lanes a whole rerun took a minute
    of clock for its 180 processor seconds; a stuck subject is caught
    sooner, by its processor time standing still (share.STALL)."""
    return 10 * cap
def needs(n):
    """What of the build subject n of the quick check needs before it is
    looked up and run: the stages the build says are ready (the game's
    NEEDS, else NEEDS_DEFAULT); the full check waits for the whole build."""
    return G.needs.get(n, G.needs_default)


def linux_only():
    """{subject: why}: the subjects only Linux can run (the game's
    LINUX_ONLY, a file of a line each: its name and why), which a check on
    Windows leaves to Linux, and says so; elsewhere none."""
    if not port.WINDOWS:
        return {}
    out = {}
    if not G.linux_only:
        return {}
    with open(os.path.join(ROOT, G.linux_only)) as f:
        for line in f:
            w = line.split("#")[0].split(None, 1)
            if w:
                out[w[0]] = w[1].strip() if len(w) > 1 else ""
    return out


# The quick check starts its subjects the longest first, and only as many
# at a time as keep its processors busy (share.room(): what the share
# allows now, less the lanes' part when the check is main's), each counted
# as the processors its runs kept busy (memo.Step.usual), at least NARROW.
# All at once, forty-odd subjects shared sixteen processors, so the longest
# (theseus, 11 s of processor) ran at a third of one until the crowd
# thinned, and the check was as long as that made it: 18.6 s of subjects
# for 171 s of work in main's check of 757a9b0c2 (20 Nov, nineteen lanes,
# the quota at 18). The longest alone on a processor ends in its own
# time, and the short ones fill the rest behind it: from the store's own
# costs, 14 s where all at once took 18 on fifteen processors. A subject
# never measured counts as one processor, and runs last. One longer than
# all that are running starts at once, room or not.
NARROW = 0.75       # a subject's least count: one program waits a little on its tracer and its pipes


def pool(form, steps):
    """(room, cost, wide): the processors' worth of subjects the check keeps
    busy at once, None for no limit (the full check, whose subjects another
    rule may order; a check inside a check, in its turn already); each
    subject's usual processor seconds, and the processors it keeps busy."""
    cost, wide = {}, {}
    room = share.room() if form == "quick" and not os.environ.get("FLOP_TRACED") else None
    if room:
        guess = budgeted()
        for n, step in steps.items():
            cpu, at_once = step.usual()
            # Never measured here (an empty store, a store pruned): what it
            # cost in the machine's own store (memo.Step.usual_elsewhere), else
            # its budget, as processor seconds at a quiet pace, so the longest
            # still start first, and one that arrives late and long (asphodel
            # and save, after the opening they start from) starts at once:
            # counted as nothing, they waited 5 to 7 s for room and were the
            # check's end. Budgets alone misorder it: each is seconds at its
            # subject's own pace, 4 to 21 billion a second, so from an empty
            # store linux (11 s of processor) waited 2.4 s behind worlds (6.5),
            # and watch (1.8), ranked with the smallest, started last and was
            # the end (25 Nov).
            if cpu is None:
                cpu, at_once = step.usual_elsewhere()
            cost[n], wide[n] = cpu or guess.get(n, 0.0), min(room, max(NARROW, at_once or 1.0))
    return room, cost, wide


def longest_alone(steps):
    """The full check's subject longest on the clock alone: its usual
    processor seconds over the processors it keeps busy (memo.Step.usual,
    else what the machine's own store measured), or None where none was."""
    def alone(n):
        cpu, wide = steps[n].usual()
        if cpu is None:
            cpu, wide = steps[n].usual_elsewhere()
        return (cpu or 0.0) / max(NARROW, wide or 1.0)
    pole = max(steps, key=alone, default=None)
    return pole if pole is not None and alone(pole) > 0 else None


PACE = 12       # billions of instructions a processor second, about, at a quiet pace (the budgets)


def budgeted():
    """{subject: its quick budget (else its full one), in processor seconds
    at PACE}: what a subject the store never measured is guessed to cost."""
    out = {}
    try:
        if not G.budgets:
            return out
        with open(os.path.join(ROOT, G.budgets)) as f:
            for line in f:
                w = line.split("#")[0].split()
                if len(w) >= 3 and w[0] != "unit":
                    try:
                        out[w[0]] = float(w[1] if w[1] != "-" else w[2]) / PACE
                    except ValueError:
                        pass
    except OSError:
        pass
    return out


class Lookups:
    """Each subject's lookup (step.lookup()) in a process apart, one of a
    pool of this script's own (--lookups) that each look up one subject
    after another: a lookup after a change to the code works out, in
    Python, whether the functions the subject's program entered are still
    the same, and thirty of them as threads of one interpreter took their
    turns: 15 s before the first subject ran (main's check after a landing,
    18 Nov). Side by side in processes they take a second; one process for
    each lookup started an interpreter each time (70 ms of the 140 a lookup
    cost), and parsed again the objects and recipes its neighbours had (the
    same harness serves eight subjects). A process of the pool keeps what
    never changes (an object in the store, a program's recipe by its hash,
    the closures of a program's functions) and forgets before each lookup
    what the tree holds now (memo.forget()). What the lookup found is put on
    step, as lookup() leaves it. Anything amiss: the lookup here, as it
    always was."""

    def __init__(self, env, most=8):
        import queue
        import threading
        self.env, self.most, self.free, self.all = env, most, queue.Queue(), []
        self.lock = threading.Lock()

    def look(self, step, n):
        import json
        import queue
        if step.fresh:
            return step.lookup()
        try:
            proc = self.free.get_nowait()
        except queue.Empty:
            proc = None
            with self.lock:
                if len(self.all) < self.most:
                    try:
                        proc = subprocess.Popen([sys.executable, os.path.join(ROOT, G.script), "--lookups"], cwd=ROOT,
                                                text=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                                stderr=subprocess.DEVNULL)
                        self.all.append(proc)
                    except OSError:
                        return step.lookup()
            proc = proc or self.free.get()
        try:
            proc.stdin.write(json.dumps({"n": n, "env": self.env}) + "\n")
            proc.stdin.flush()
            got = json.loads(proc.stdout.readline())
        except (OSError, ValueError):
            got = None
        if not got or got.get("n") != n:
            proc.kill()         # amiss: out of the pool, and this one looked up here
            with self.lock:
                self.all.remove(proc)
            return step.lookup()
        self.free.put(proc)
        step.why, step.last = got["why"], got["last"]
        step.entry = tuple(got["entry"]) if got["entry"] else None
        return got["hit"]

    def close(self):
        for proc in self.all:
            try:
                proc.stdin.close()
            except OSError:
                pass
        for proc in self.all:
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()


def lookups_here():
    """--lookups: subjects' lookups, one a line on standard input ({"n",
    "env"}), each answered on a line of standard output (Lookups), until
    standard input ends. Anything a lookup prints goes to standard error."""
    import json
    answers = os.fdopen(os.dup(1), "w")
    os.dup2(2, 1)
    for line in sys.stdin:
        ask = json.loads(line)
        memo.forget()           # what the tree held: subjects and the build have written since
        step = subject_step(ask["n"], ask["env"])
        hit = step.lookup()
        answers.write(json.dumps({"n": ask["n"], "hit": bool(hit), "why": step.why, "last": step.last,
                                  "entry": list(step.entry) if step.entry else None}) + "\n")
        answers.flush()
    return 0


def main():
    if sys.argv[1:2] == ["--lookups"]:
        return lookups_here()
    share.watch()             # a step may adopt a scope from a worker thread
    args = sys.argv[1:]
    form = "quick"
    if args and args[0] in ("quick", "full", "soak"):
        form = args.pop(0)
    writing = again = why = None
    if args and args[0] in ("--pictures", "--again", "--why"):
        flag = args.pop(0)
        writing = flag == "--pictures"
        again, why = flag == "--again", flag == "--why"
    bad = [a for a in args if a not in COMMANDS]
    if bad:
        sys.exit(f"{G.name}: no subject {', '.join(bad)}; subjects: {' '.join(COMMANDS)}")
    names = args or (list(SOAK) if form == "soak" else
                     [n for n, (_, quick) in SUBJECTS.items() if quick or form == "full"])
    if writing and not args:
        names = list(PICTURES)
    # On Windows, what only Linux can run is left to Linux, and said so, at
    # the start and in the verdict, never passed over in silence.
    left_out = {n: why for n, why in linux_only().items() if n in names}
    if left_out:
        names = [n for n in names if n not in left_out]
        print(f"     left to {G.linux_name}, which alone runs them: " + "; ".join(f"{n} ({why})" for n, why in left_out.items()),
              flush=True)
    port.contain()      # Windows: a Job of its own, so every process it starts is counted (work_used) and ends with it
    # The names the subjects read; each is part of their key.
    env = step_env(form, writing)
    # The game's turn on the machine (its BEGIN: a lane's quick check, say,
    # waits for its turn, and the clock starts with it).
    G.begin(form, writing, why)
    t0 = time.monotonic()
    # A check of main's holds the rest of the work back while it runs
    # (share.first): said now, every second, and unsaid as it ends (the
    # game's MAINS_OWN says which checks are main's).
    mains_own = not writing and not why and G.mains_own(form)
    used = []           # (clock, work) of a full check of main's, each second: what it says it uses
    # A timing of a quick check from an empty store says it uses the
    # processors the caps are reckoned in (WORK), and the rest keep the
    # rest (the game's TIMED).
    timed = WORK[form] // CAPS[form] if G.timed(form) and form == "quick" else None
    if mains_own:
        import atexit
        share.first(want=timed)
        atexit.register(share.first, False)
    cap = None if writing or why or G.uncapped() else CAPS.get(form)
    # From when the command was typed (the game's ASKED), what the person
    # waiting sees; else from here.
    asked = G.asked()
    started = t0 - max(0.0, time.time() - float(asked)) if asked and form == "quick" else t0
    wall = clock_cap(form, cap) if cap else None
    deadline = started + wall if cap else float("inf")
    work_cap = WORK.get(form) if cap else None
    t0 = started            # and every time it says is from there too
    # The build runs every time, as itself: not traced, not kept. Kept, it
    # would save half a second; traced, a build that must compile takes
    # twice as long (every header the compilers open is a notice to the
    # tracer). check/memo/cc keeps each object, and does not preprocess a
    # file none of whose files changed, so a build with nothing to do is
    # half a second. The subjects are kept by what they read of what it made.
    share.adopt()
    work0 = work_used()     # in the cgroup the check now stands in: its work from here
    # The subject the check's end waits for runs first within this check's
    # own unit (the share's lead(), kept so every half second):
    # see LEAD below.
    import atexit
    lead = share.lead() if form in ("quick", "full") and not writing and not why else None
    kept_lead = time.monotonic()
    if lead:
        atexit.register(share.drop_lead, lead)
    import signal
    import threading
    if not port.WINDOWS:
        import resource
        before = resource.getrusage(resource.RUSAGE_CHILDREN)
    # Counted, not traced (check/memo/trace -c): its instructions, the work.
    import tempfile
    fd, counted = tempfile.mkstemp(prefix="build-work-")
    os.close(fd)
    atexit_remove(counted)
    # (Windows: in a Job of its own, port.spawn, which is how its tree is stopped.)
    build = port.spawn([memo.tracer(), "-c", counted, *port.command(list(G.build))], cwd=ROOT, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, env=dict(os.environ, **G.build_env(form)),
                       text=True, start_new_session=True)
    # What the build has finished, as it says it: a line "ready STAGE" each.
    ready, said_build, ready_at = set(), [], {}

    def listen():
        for line in build.stdout:
            said_build.append(line)
            if line.startswith("ready "):
                ready.add(line.split()[1])
                ready_at[line.split()[1]] = time.monotonic() - t0   # when, for the line that says it was built
    listener = threading.Thread(target=listen, daemon=True)
    listener.start()

    steps = {n: subject_step(n, env, fresh=again or bool(writing)) for n in names}
    # Each subject is looked up, and run when it must be, as soon as what it
    # needs is built: in the quick check, its NEEDS; else the whole build.
    room, usual, wide = pool(form, steps)
    pole = longest_alone(steps) if form == "full" and lead else None     # LEAD, in the full check
    pending = sorted(names, key=lambda n: -(usual.get(n) or steps[n].last or 0))   # the longest first
    waiting, running, done_, costs, built, looked = [], {}, [], {}, None, 0.0
    said_first, held_back = time.monotonic(), set()     # main's word, last said; the subjects that waited for room
    work_built = None       # this check's work when its build ended: its subjects' is from there
    # Each lookup in a thread of its own, side by side: a lookup on a new
    # tree recompiles what its program's looks changed (check/memo/cc), which
    # takes seconds and waits on the build's own compiles; one after another
    # in this loop, they once stood the last subject 20 s behind the first.
    import concurrent.futures
    lookups = concurrent.futures.ThreadPoolExecutor(max_workers=16)
    apart = Lookups(env)
    atexit.register(apart.close)
    looking, asked, found = {}, {}, {}
    records, recording = concurrent.futures.ThreadPoolExecutor(max_workers=8), {}
    while pending or looking or waiting or running or recording or built is None:
        work = work_used()
        # The subjects' work, from the build's end: the build is no part of it
        # (a cold store after a merge, not the code; the clock still bounds it).
        over_work = bool(work_cap and work_built is not None and work is not None and work - work_built > work_cap)
        if time.monotonic() >= deadline or over_work:
            if built is None:
                if port.WINDOWS:
                    port.kill_tree(build.pid)
                else:
                    os.killpg(build.pid, signal.SIGTERM)    # the build and every compiler it started
                build.wait()
            return over_cap(form, f"{work_cap} processor-second" if over_work else wall, t0, running,
                            pending + list(looking) + waiting, done_, built is None)
        if lead and time.monotonic() - kept_lead >= 0.5:
            kept_lead = time.monotonic()
            share.keep_lead(lead)
        if built is None and share.ended(build):
            build.wait()
            listener.join()
            if build.returncode:
                for proc, *_ in running.values():
                    proc.terminate()
                print("".join(said_build).rstrip())
                print(f"FAIL {G.build[0]}: {G.built} did not build")
                return 1
            if port.WINDOWS:        # the build's Job (port.spawn): its whole tree
                cpu = port.job_cpu(build.pid) or 0.0
            else:
                after = resource.getrusage(resource.RUSAGE_CHILDREN)
                cpu = after.ru_utime + after.ru_stime - before.ru_utime - before.ru_stime
            built = {"cpu": round(cpu, 2),
                     "wall": round(time.monotonic() - t0, 2), "kept": False, "work": memo.log_work(counted)}
            built["ready"] = {k: round(v, 2) for k, v in ready_at.items()}   # each stage's end, from the check's start
            costs["build"] = built
            work_built = work_used()
            stages = ", ".join(f"{k} {v:.1f}" for k, v in sorted(ready_at.items(), key=lambda kv: kv[1]))
            print(f"     built {G.built} in {built['wall']:.1f} s, "
                  f"{built['cpu']:.0f} s of processor (and the subjects that could, meanwhile); "
                  f"ready at: {stages}", flush=True)
        for n in list(pending):
            if built is None and (form != "quick" or not needs(n) <= ready):
                continue
            pending.remove(n)
            asked[n] = time.monotonic()     # what it needs is built: its lookup begins
            looking[n] = lookups.submit(apart.look, steps[n], n)
        for n, f in list(looking.items()):
            if not f.done():
                continue
            del looking[n]
            found[n] = time.monotonic()     # its lookup over: kept, or waiting for room to run
            if f.result():
                if why:
                    print(f"     {n}: kept")
                    continue
                said = steps[n].keep()
                secs, cpu, work = steps[n].cost()
                costs[n] = {"cpu": cpu, "wall": secs, "work": work, "kept": True, "entry": steps[n].eid,
                            "at": round(time.monotonic() - t0, 2)}
                print(f"== {n}: kept, ran in {secs:.0f} s" + (f", {cpu:.0f} s of processor" if cpu is not None else ""))
                show(n, True, said, None, done_)
            elif why:
                print(f"     {n}: runs: {steps[n].why_words()}")
            else:
                waiting.append(n)
        if mains_own and time.monotonic() - said_first >= 1:
            said_first = time.monotonic()
            share.first(want=using(used) if form == "full" else timed)
        if room:            # the longest first, while there is room: never past one that must wait
            waiting.sort(key=lambda n: -usual[n])
        busy = sum(wide[m] for m in running) if room else 0
        for n in list(waiting):
            # It waits for room behind anything as long as itself, never behind
            # shorter ones: a subject that arrives late and is longer than all
            # that run is what the check's end now waits for (moments, 25 s of
            # processor, which the dev build makes ready seconds after the
            # rest: held for room, it started 4 s late and the check ended
            # with it, 2af42576c, 20 Nov).
            if room and busy + wide[n] > room and any(usual[m] >= usual[n] for m in running):
                held_back.update(waiting)       # they wait for room
                break
            busy += wide[n] if room else 0
            waiting.remove(n)
            step = steps[n]
            if writing:      # writes the pictures' files: run as it is, never kept
                share.adopt()
                step.t0 = time.monotonic()
                proc = subprocess.Popen(step.argv, cwd=ROOT, env=step.env, stdout=subprocess.PIPE,
                                        stderr=subprocess.STDOUT, text=True)
            else:
                # LEAD: the longest subject left goes first within the unit:
                # it starts last of the long ones (worlds, once the data, the
                # terminal hosts and every harness are built), and the check
                # ends with it. Beside forty-odd others at one weight it ran
                # at half a processor or less: 11 s on the clock for 8 s of
                # processor at a load of 44, the check 23.8 s (d56c9d428).
                # Putting the build's own slowest path first (the data's
                # pack, the terminal hosts) won nothing: the harnesses, which
                # worlds needs as well, were built that much later (26 Nov).
                # The full check starts every subject at once, and its end
                # waits for the one longest on the clock alone (longest_alone):
                # fight, whose lost duel is counted drawn, every tick, on one
                # processor, 45 s of it; beside fourteen others and the lanes
                # it took 85 to 121 s, one machine's leg 97 to 138 (26 Nov).
                first = n == pole if form == "full" else room and lead and (usual.get(n) or 0) >= max(
                    [usual.get(m) or 0 for m in [*pending, *looking, *waiting, *running]] or [0])
                proc = step.start(before=(G.lead_script, lead) if first else (),
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            running[n] = (proc, time.monotonic(), share.Meter(proc), Drain(proc))
        time.sleep(0.02 if built is None or running or looking or recording else 0.2)
        procs = None
        if time.monotonic() - looked > 2:
            looked, procs = time.monotonic(), share.table()
        # What every subject that ended used, from one look at /proc for all
        # of them: one look each (share.table(), 0.1 to 0.3 s at a load of
        # 30 to 50) held this loop 1 to 2 s whenever several ended at once,
        # and nothing was started meanwhile (three such waits made 6 s of a
        # cold check's last 8 at a load of 55, 25 Nov).
        ended = {n for n, (proc, *_r) in running.items() if share.ended(proc)}
        final = share.table() if ended else None
        for n, (proc, start, meter, out) in list(running.items()):
            over = meter.look(procs) if procs is not None else None
            done = n in ended
            if not done and not over:
                continue
            if done:
                meter.look(final)
            else:
                proc.terminate()    # the tracer takes down everything the subject started
            proc.wait()
            out = out.text()
            del running[n]
            secs = time.monotonic() - start
            code = -9 if over else proc.returncode
            # Kept in the store by a thread of its own: reading the trace,
            # hashing what the subject read and putting what it wrote in the
            # store took this loop 7.9 s from an empty store (1.2 s for one
            # subject), and while it did, nothing was started or reaped.
            recording[n] = (records.submit(lambda n=n, code=code, out=out, cpu=meter.cpu:
                                           None if writing else steps[n].record(code, out, cpu)),
                            code, out, secs, start, meter.cpu, over)
        for n, (rec, code, out, secs, start, cpu, over) in list(recording.items()):
            if not rec.done():
                continue
            del recording[n]
            note = rec.result()
            work = None if writing else steps[n].work
            costs[n] = {"cpu": round(cpu, 2), "wall": round(secs, 2), "work": work, "kept": False,
                        "at": round(start - t0, 2), "ready": round(asked[n] - t0, 2), "looked": round(found[n] - t0, 2),
                        "entry": steps[n].eid}
            print(f"== {n}: {'ok' if code == 0 else 'FAIL'}, {secs:.0f} s, {cpu:.0f} s of processor"
                  + (f", {work:.1f} billion instructions" if work is not None else ""))
            show(n, code == 0, out, f"FAIL {n}: {over}" if over else None, done_)
            if note:
                print(f"   {note}")
            sys.stdout.flush()
    if why:
        ran = [n for n in names if not steps[n].entry]
        print(f"ok   {len(names) - len(ran)} of {len(names)} subjects kept, "
              f"{len(ran)} would run" + (f": {' '.join(ran)}" if ran else ""))
        return 0

    secs = time.monotonic() - t0
    write_costs(form, costs)
    if held_back:
        print(f"     the subjects started the longest first, {room} processors' worth at a time: "
              f"{len(held_back)} of them waited for room", flush=True)
    failed = [(n, why) for n, ok, why, _ in done_ if not ok]
    moved = [n for n, _, _, notes in done_ if notes]
    pics = f"; pictures moved in {', '.join(moved)}" if moved else ""
    ran = sum(1 for n in names if not steps[n].entry)
    kept = f" ({len(names) - ran} kept, {ran} ran)" if ran < len(names) else ""
    if form == "full":
        print(f"     this leg took {secs:.1f} s on the clock")
    if failed:
        elapsed = "" if form == "full" else f", {secs:.0f} s"
        print(f"FAIL {form} check, {len(failed)} of {len(done_)} subjects{elapsed}: " +
              "; ".join(f"{n}: {why[0] if why else 'failed'}" for n, why in failed) + pics
              + (f"; left to {G.linux_name}: {', '.join(left_out)}" if left_out else ""))
        return 1
    work = work_used()
    used = (f" and {work - work_built:.0f} s of processor, past a build of {work_built - work0:.0f}"
            if work is not None and work0 is not None and work_built is not None else "")
    # The caps are on the clock: a pass over one passed on its work and
    # says, loud, that it missed.
    late = f"; OVER its {CAPS[form]} s cap on the clock: a miss" if cap and secs > CAPS.get(form, secs) else ""
    timing = f" in {secs:.1f} s{used}"
    if form == "full":
        timing = f", {work - work0:.0f} s of processor including the build" if work is not None and work0 is not None else ""
    left = f"; left to {G.linux_name}: {', '.join(left_out)}" if left_out else ""
    print(f"ok   {form} check: {', '.join(n for n, *_ in done_)} passed{timing}{kept}{pics}{late}{left}")
    return 0


def costs_path():
    return os.path.join(ROOT, G.costs)


def over_cap(form, cap, t0, running, waiting, done, building=False):
    """At the cap: stop every subject still running, and fail, the slowest
    first."""
    now = time.monotonic()
    late = sorted(((now - start, n) for n, (_, start, _, _) in running.items()), reverse=True)
    for n, (proc, *_rest) in running.items():
        proc.terminate()    # the tracer takes down everything the subject started
    for n, (proc, *_rest) in running.items():
        proc.wait()
    say = ", ".join(f"{n} ({secs:.0f} s)" for secs, n in late)
    say = ("the build, " if building else "") + say
    cap = f"{cap:.0f} s" if isinstance(cap, (int, float)) else cap
    print(f"FAIL {form} check over its {cap} cap at {now - t0:.0f} s: still running: {say or 'nothing'}"
          + (f"; not yet started: {' '.join(waiting)}" if waiting else "")
          + (f"; {len(done)} finished" if done else ""))
    return 1


def atexit_remove(path):
    import atexit
    atexit.register(lambda: os.path.exists(path) and os.remove(path))


def write_costs(form, costs):
    """What each subject cost, run here or kept: its processor seconds, its
    billions of instructions (work: what the budgets hold it to, None where
    not counted) and its wall seconds, as the game's COSTS (build/test/costs.json),
    which a game may record and hold to its budgets; and the store's entry
    it stands on, whose inputs say what it read.
    And when, in seconds from the check's start: what a subject needs was
    built ("ready"), its lookup was over ("looked"), it started ("at"; a
    kept one, when it was kept), and each stage of the build was ready
    (the build's "ready"): the run's timeline."""
    import json
    path = costs_path()
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "w") as f:
        json.dump({"form": form, "subjects": costs}, f, indent=1, sort_keys=True)
    os.replace(path + ".tmp", path)


def reads_check(n):
    """Whether subject n's own scripts read CHECK, the check's form: only
    those are given it, so a subject that runs alike in the quick and the
    full check is one step, kept by either for the other. A script that
    reads it says so by name."""
    import re
    for cmd in COMMANDS[n]:
        path = os.path.join(ROOT, cmd.split()[0])
        try:
            with open(path, errors="replace") as f:
                if re.search(r"\bCHECK\b", f.read()):
                    return True
        except OSError:
            return True     # not a file of ours: assume it may
    return False


def step_env(form, writing=False):
    """The environment every subject's step runs in, part of its key: CHECK
    (the check's form), PICTURES (write, when the pictures' notes are
    written), and the game's own (its STEP_ENV)."""
    return memo.env(CHECK=form, PICTURES="write" if writing else os.environ.get("PICTURES"), **G.step_env(form))


def full_work(names):
    """{subject: (billions of instructions its full form's runs took, its
    seconds on the clock alone)}, for those measured in the machine's store:
    the median of its newest runs' work (memo.Step.usual_work), and its usual
    processor seconds over the processors it keeps busy (longest_alone's
    measure): what a game weighs a full check's split between machines by."""
    env = step_env("full")
    out = {}
    for n in names:
        step = subject_step(n, env)
        w = step.usual_work()
        if w is not None:
            cpu, wide = step.usual()
            out[n] = (w, (cpu or 0.0) / max(NARROW, wide or 1.0))
    return out


def subject_step(n, env, fresh=False):
    """A subject as a step (check/memo/memo.py)."""
    if "CHECK" in env and not reads_check(n):
        env = {k: v for k, v in env.items() if k != "CHECK"}
    return memo.Step(f"check {n}", ["sh", "-c", " && ".join(COMMANDS[n])], env, fresh=fresh)


class Drain:
    """A subject's output, read as it comes, so a subject that says much
    never stops on a full pipe while the check only looks at its processor."""

    def __init__(self, proc):
        import threading
        self.parts = []
        self.thread = threading.Thread(target=lambda: self.parts.append(proc.stdout.read()), daemon=True)
        self.thread.start()

    def text(self):
        self.thread.join()
        return "".join(self.parts)


def show(n, ok, out, late, done):
    """Print a subject's output, and note how it ended."""
    why = [line for line in out.splitlines() if line.startswith("FAIL")]
    if late:
        why.insert(0, late)
    elif not ok and not why:
        why = [f"FAIL {n}: {(out.strip().splitlines() or ['no output'])[-1]}"]
    for line in out.rstrip().splitlines():
        print(f"   {line}")
    done.append((n, ok, why, [line for line in out.splitlines() if line.startswith("note pictures")]))



