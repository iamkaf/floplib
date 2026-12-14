# land: landing a lane's branch on main

Several agents or people work on a game at once, each on a branch in a worktree of its own (a lane). `land/` puts a lane's branch onto `main` in seconds and checks it after, on `main`:

1. **Before**, in a second, it refuses what cannot land: nothing new, files not committed, a tip whose own quick check never passed (`tools/land/check` leaves a record when it passes), or a merge that clashes.
2. **The landing** merges the branch into `main` in a worktree of its own under `build/land/`, deletes the branch's own task file (`tasks/BRANCH.md`; every other task file it made, such as its leftovers, stays) and keeps its Report in the message, moves `main`, and pushes `main` to `origin` in the background, never with a prompt.
3. **After**, outside the command, main's quick check runs on the new `main`. A game with a web check (`check.web`) has it run after every quick check that passes, a lane's and main's, on this machine: a broken web build fails as the subject `web`, and is backed out like any other. One check of the newest landing covers every landing under it; only when it fails are they checked one by one. A landing that fails in a subject that passed before it is backed out by itself: a revert of that one merge, with a task, `tasks/back-out-BRANCH.md`, holding the failure's own lines. The branch stays as it was; mend it and land it again, and the landing puts back what was backed out. A check that only ran out of its cap runs once more at once, and is counted.
4. **Then**, on a green `main`, the full check runs (one at a time, for the newest green `main`), and the game's tour if it has one. A full check that fails puts a task on `main`, `tasks/full-check-COMMIT.md`, naming the landing that broke each subject when it can bisect them; a pass closes the tasks of earlier failures it answers.

A change that reaches nothing a check reads (only `tasks/`, `lab/`, `content/drafts/` or a `.md`, none of it read by a step the check's store keeps) is not checked again: it keeps the verdict of the commit under it.

The verdicts are in `.git/NAME/after/COMMIT`, main's colour in `.git/NAME/main.json`, the floppy's size at each green landing in `.git/NAME/size.json` (from a line `the floppy: used N bytes` in the quick check's output), and the log in `build/land/after.log`.

## A lane lands

```sh
tools/land/check && tools/land/land.py
```

`tools/land/land.py` waits for main's check after and prints its verdict; `--no-wait` returns once `main` has moved. Landings queue, first come first served.

| Command | What it does |
|---|---|
| `tools/land/land.py [BRANCH] [--no-wait] [--no-full]` | Lands BRANCH, the current one when not given. `--no-full` skips the full check after. |
| `tools/land/land.py --first BRANCH` | Puts BRANCH's landing first in the queue. |
| `tools/land/land.py --queue` | The landings waiting, in order. |
| `tools/land/land.py --status [--json]` | Whether `main` is green, what turned it red, the last full check, the cap misses and the tour. Exits 1 when `main` is red. |
| `tools/land/land.py --recheck` | Main's quick check on its tip, as the check after runs it: main's colour from its verdict, and the `main-red` tasks it answers closed. |
| `tools/land/land.py --after` | Checks the landings on `main` that no check after has checked. |
| `tools/land/check [--full]` | The game's quick or full check, on the worker it gets (below). |
| `game/floplib/land/worker.py` | Where a check would run now, and why. |
| `game/floplib/land/remote.py up\|status\|stop\|setup\|run` | The remote (below). |
| `game/floplib/land/turns.py remote CMD ...` | CMD in the remote's turn, one heavy job there at a time. |

## Setting up a game

A game that pins floplib has `land/` in `game/floplib/land/` (with `check/port.py` and `check/flopgame.py`, which it imports). It gives:

- `tools/land/land.py` and `tools/land/check`: copies of `land/stub/land.py` and `land/stub/check`, which run floplib's with the game's settings.
- `tools/land/land.toml`: its settings (below). Only `name` is needed.
- A quick check and a full check, each a command run from the tree's root that exits 0 when it passes. A failing subject prints `== SUBJECT: FAIL, why`; a check that ran out of its clock says `over its N s cap`.

```toml
name = "my-game"                # its records (.git/my-game/) and its units (my-game-*)
lanes = "../lanes/my-game"      # where its lanes' worktrees are, from the repo's root: only these are
                                # cleared away after a landing; another worktree is left as it is
here = "this machine"           # this machine's name, as verdicts say it
slice = "games"                 # the systemd user slice its jobs run in (none: the user's own)
idle_slice = "games_idle"       # and its idle work, the tour (default SLICE_idle)
slice_weight = 10               # the slice's CPU weight against the rest of the machine
units = true                    # false: jobs after run in sessions of their own, not systemd units
push = true                     # false: main is never pushed
store = "~/.cache/floplib/store"   # the check's store (check/memo/), which says what each step reads
tour = "tools/tour"             # run as `TOUR after` on a green main in an idle unit, and
                                # `TOUR status` for --status; it decides itself whether to play

[check]
quick = "tools/check/check quick"
full = "tools/check/check full"
cap_quick = 120                 # seconds, a backstop for a hang
cap_full = 600
full_remote = true              # false: the full check always runs here, never on the remote
trace = '^replay sha256 (\w+)'  # a line of the full check's output whose group the verdict names
trace_words = "the replay"
web = "tools/land/web"          # run here after a quick check that passed (the remote's too), and failing as
                                # the subject "web": a game's web build played by web/check.mjs
cap_web = 300                   # seconds

[remote]                        # leave it out for none
name = "the remote"             # as verdicts say it
ssh = "build-pc"                # the ssh host: a Windows machine with WSL
distro = "floplib"              # its WSL distribution
home = "/srv/my-game"           # the game's folder in it
turn = "remote"                 # the pool of the remote's turn in $XDG_RUNTIME_DIR/SLICE/turns.json
packages = ["dotnet-sdk-10.0"]  # more packages setup installs, beside remote.sh's

[task_fields]                   # the fields under a task's title, in this order, after its state
model = "any"
```

## The remote

With a `[remote]`, a check goes to a Windows machine's WSL distribution when it has room, and runs here when it has none, is away, or answers with anything but a pass (only a pass is taken from it). `remote.py setup` makes the distribution ready once, over ssh: a bare mirror of the repo, a worktree per job slot and a store the checks share there. A job pushes its commit to the mirror (only the objects it lacks) and runs in that commit's tree, its output streamed back; it dies with its ssh session. WSL runs below normal priority on Windows; in it the checks run first, a lane's other work (`remote.py run` without a check's class) below them, and idle work on what is left. Main's check after has a turn of its own there; lanes' checks take one at a time with one more waiting; the full check takes the lanes' turn while it runs. `remote.py stop` stops every job and the distribution.

## Variables

| Variable | What it does |
|---|---|
| `FLOP_WORKER=here` | Keeps every check on this machine. |
| `FLOP_LANES` | Replaces `lanes`. |
| `FLOP_STORE` | Replaces `store`. |
| `FLOP_CHECK_COMMAND` | Replaces the check's command in `tools/land/check`, for a rehearsal. |
| `FLOP_FULL_CHECK` | Replaces the full check's command after a landing (`{sha}` the commit). |
| `FLOP_BISECT_CHECK` | The command that says whether one subject passes, when a full check's failure is bisected (`{subject}` the subject; default the full check). |
| `FLOP_REMOTE_HOST` | Replaces `remote.ssh`. |
| `FLOP_LAND_ROOT` | The game's root, when the tools cannot find it. |

`land.py` sets `FLOP_MAIN` for main's own checks, `FLOP_MAIN_SLICE` and `FLOP_UNIT` in its units, and `FLOP_REMOTE=1`, `FLOP_WORKER=here` and `FLOP_STORE` are set for a job on the remote.

`tests/land` rehearses all of it but the remote in a throwaway repository.
