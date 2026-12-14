#!/usr/bin/env python3
"""land/turns.py: the remote's turns, one heavy job there at a time.

A tool that runs heavy work on the remote (a build there, a game played
there: a game's own tools, which call `turns.py remote CMD ...`) waits for
the remote's turn and holds it while CMD runs. The queue is shared by every
game on the machine that names the same slice (tools/land/land.toml's
`slice`): its state is $XDG_RUNTIME_DIR/SLICE/turns.json, under
turns.lock, the pool `remote.turn` ("remote" unless said) beside whatever
other pools a game's own share keeps there. Main's work (land.py's units,
FLOP_MAIN_SLICE) goes first; then first come, first served.

    turns.py remote CMD ...     CMD in the remote's turn; inside one already
                                (FLOP_REMOTE_TURN): CMD at once, after giving
                                way to a turn of main's that waits (give_way)
    turns.py                    the queue as it stands

CMD learns that its turn was asked for by FLOP_REMOTE_ASKED, so a tool that
asks for its own turn when run bare (and runs this) asks only once.
Standard library only."""

import json
import os
import subprocess
import sys
import time

sys.dont_write_bytecode = True   # nothing written into the tree it checks
import conf  # noqa: E402
import port  # noqa: E402  floplib's check/port.py: a lock, and a process's birth, on Linux and Windows alike

NAME = os.environ.get("FLOP_SLICE") or conf.get("slice") or conf.NAME
POOL = conf.get("remote.turn", "remote")
RUN = os.path.join(os.environ.get("XDG_RUNTIME_DIR") or (
    os.path.join(os.environ.get("LOCALAPPDATA") or os.path.expanduser("~"), "Temp", f"{NAME}-run")
    if port.WINDOWS else f"/tmp/{NAME}-{os.getuid()}"), NAME)
UNKNOWN = 60        # seconds a turn is guessed to take, for the words while one waits


def mains():
    """Whether this is main's own work: what land.py's units run."""
    return bool(os.environ.get("FLOP_MAIN_SLICE"))


def held():
    """Whether this process runs inside a turn of the remote's already."""
    return bool(os.environ.get("FLOP_REMOTE_TURN"))


def who(root=conf.ROOT):
    """The lane asking, as people know it: its branch, else its commit."""
    p = subprocess.run(["git", "rev-parse", "--abbrev-ref", "HEAD"], cwd=root, capture_output=True, text=True)
    head = p.stdout.strip()
    return head if head and head != "HEAD" else os.path.basename(root)


def _locked(f):
    """Run f(state) under the machine's lock, with the queue's state; what
    f returns is returned, and the state as f left it written back."""
    os.makedirs(RUN, exist_ok=True)
    with open(os.path.join(RUN, "turns.lock"), "a") as lock:
        port.flock(lock, port.LOCK_EX)
        path = os.path.join(RUN, "turns.json")
        try:
            with open(path) as s:
                state = json.load(s)
        except (OSError, ValueError):
            state = {"turns": []}
        before = json.dumps(state)
        out = f(state)
        if json.dumps(state) != before:
            with open(path + ".tmp", "w") as s:
                json.dump(state, s)
            os.replace(path + ".tmp", path)
        return out



def settle(state):
    """Drop the turns of processes that are gone; then, in the remote's
    pool only (the other pools of the shared queue are their own tools'),
    hand the turn to the first waiting one when nobody holds it (rank)."""
    alive = {}
    for t in state["turns"]:
        if t["pid"] not in alive:
            alive[t["pid"]] = port.born(t["pid"])
    state["turns"] = [t for t in state["turns"] if t["born"] is not None and alive[t["pid"]] == t["born"]]
    mine = [t for t in state["turns"] if t["pool"] == POOL]
    used = sum(t["want"] for t in mine if t.get("got"))
    for t in sorted(mine, key=rank):
        if t.get("got"):
            continue
        # A held turn that gives way (give_way()) holds nothing from main's.
        lent = sum(h["want"] for h in mine if h.get("got") and h.get("lent")) if t.get("first") else 0
        if used - lent + t["want"] <= 1:
            t["got"] = time.time()
            used += t["want"]
        break


def rank(t):
    """A waiting turn's place: main's first; within each, a turn's guessed
    length counts against it (a game's own share may give one), so the
    shortest goes first and waiting ages a long one forward."""
    return (0 if t.get("first") else 1, t["asked"] + min(t.get("cost") or t.get("expect") or UNKNOWN, 600))


class Turn:
    """The remote's turn for what: wait() waits for it, release() gives it back."""

    def __init__(self, what):
        self.what, self.first, self.id, self.expect = what, mains(), None, None

    def entry(self):
        self.id = f"{os.getpid()}-{id(self)}"
        return {"id": self.id, "pid": os.getpid(), "born": port.born(os.getpid()), "who": who(),
                "what": self.what, "pool": POOL, "want": 1, "expect": self.expect, "cost": self.expect,
                "asked": time.time(), **({"first": True} if self.first else {})}

    def ready(self):
        def ask(state):
            if self.id is None:
                state["turns"].append(self.entry())
            settle(state)
            mine = [t for t in state["turns"] if t["id"] == self.id]
            if not mine:        # dropped (this process looked gone?): ask again next time
                self.id = None
                return False
            return bool(mine[0].get("got"))
        return _locked(ask)

    def wait(self, say):
        told = 0.0
        while not self.ready():
            if time.monotonic() - told > 60:
                told = time.monotonic()
                say(f"   {self.what}: " + _locked(lambda s: (settle(s), waiting_words(s, self.id))[1]))
            time.sleep(0.5)

    def release(self):
        if self.id is not None:
            _locked(lambda s: (s.__setitem__("turns", [t for t in s["turns"] if t["id"] != self.id]), settle(s)))
            self.id = None


def holders():
    """The turns that hold the remote now, as "who: what" each."""
    state = _locked(lambda s: (settle(s), s)[1])
    return [f"{t['who']}: {t['what']}" for t in state["turns"] if t["pool"] == POOL and t.get("got")]


def give_way(say):
    """Inside a turn held by a lane, between its runs (a tool that asks for
    the remote again inside its turn): while a turn of main's waits for the
    remote or holds it, this turn lends it (settle()) and waits; then goes
    on. A lane's measurement could otherwise hold the remote for many runs
    while main's check waited behind it. The turn is FLOP_REMOTE_TURN's
    (the id its command was given); main's own never gives way."""
    own, said = os.environ.get("FLOP_REMOTE_TURN"), False
    while own:
        def look(state):
            settle(state)
            mine = next((t for t in state["turns"] if t["id"] == own), None)
            if not mine or mine.get("first"):
                return False
            if any(t["pool"] == POOL and t.get("first") for t in state["turns"]):
                mine["lent"] = True
                settle(state)
                return True
            mine.pop("lent", None)
            return False
        if not _locked(look):
            return
        if not said:
            say(f"giving {conf.REMOTE} to main's check between runs; going on after it")
        said = True
        time.sleep(0.5)


def mins(secs):
    return f"{secs:.0f} s" if secs < 90 else f"{secs / 60:.0f} min"


def waiting_words(state, mine):
    """"waiting its turn: ..." for the turn mine."""
    now = time.time()
    turns = [t for t in state["turns"] if t["pool"] == POOL]
    holding = [t for t in turns if t.get("got")]
    waiting = [t for t in sorted(turns, key=rank) if not t.get("got")]
    me = next((t for t in waiting if t["id"] == mine), None)
    ahead = waiting[:waiting.index(me)] if me else waiting
    left = sum(max(5, (t.get("expect") or UNKNOWN) - (now - t["got"])) for t in holding)
    left += sum(t.get("expect") or UNKNOWN for t in ahead)
    by = "; ".join(f"{t['who']}: {t['what']}" for t in holding) or "nobody"
    return (f"waiting its turn: {conf.REMOTE} held by {by}" + (f"; {len(ahead)} asked before" if ahead else "")
            + f"; it starts in about {mins(left)}")


def main():
    a = sys.argv[1:]
    if not a:
        state = _locked(lambda s: (settle(s), s)[1])
        now = time.time()
        for t in [t for t in state["turns"] if t["pool"] == POOL]:
            print(f"{t['who']}: {t['what']}: " + (f"holds it, {mins(now - t['got'])}" if t.get("got")
                                                  else f"waits, {mins(now - t['asked'])}"))
        return 0
    if a[0] != "remote" or len(a) < 2:
        sys.exit(__doc__)
    cmd, say = a[1:], (lambda line: print(line, file=sys.stderr, flush=True))
    env = dict(os.environ, FLOP_REMOTE_ASKED="1")
    if held():          # a run inside a turn already: main's go first between runs
        give_way(say)
        return subprocess.run(port.command(cmd), env=env).returncode
    turn = Turn(" ".join(os.path.basename(x) for x in cmd[:2]))
    try:
        turn.wait(say)
        env["FLOP_REMOTE_TURN"] = turn.id
        return subprocess.run(port.command(cmd), env=env).returncode
    finally:
        turn.release()


if __name__ == "__main__":
    sys.exit(main())
