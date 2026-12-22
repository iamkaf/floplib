# The check

What any game's check is made of, naming no game: the store that keeps every step by what it read, the runner that runs a game's subjects on a clock, the harness that runs a core headless, and the replay of a kept session. A game lists its own subjects and gives its own choices; floplib runs them. `example/check/check` is a game's check whole, from this tree alone.

| | |
|---|---|
| `memo/` | the store: each build step, compiled object and subject kept by the bytes of every file it read, shared by every worktree of every game on the machine (`memo/README.md`); its tracer (`trace.c`, `trace-windows.c`), which also counts a step's instructions (`trace -c`), and its compiler (`cc`) |
| `runner.py` | the subject runner: a game's subjects file, quick, full or soak, each subject a step, the longest first, on a cap of seconds and of processor seconds; `--why` says what would run, `--again` runs all |
| `harness/` | the third shell (`harness.c`): a core on `floplib.h` run headless, ticked by a script, its pictures, sound and state hashed each tick, frames as PNG, the sound as WAV, a bench of each tick's instructions; `build` links one; `kit.h` the parts every harness of a core needs, with the hash (`../dev/fnv.h`) |
| `replay/` | `replay`: the sessions a dev build kept (`../dev/`, by their inputs; a harness keeps one with `-k`), listed, one played again headless (`harness -p`) against the code now, begun with its save where it names one, a tick shown, and the marks made in them listed |
| `shipped.py` | looks for a game's own list of words, which must not ship, in a floppy's image or a web build, opened down to the core and the data file's sections |
| `flopgame.py` | which game: its root, its manifest, and what its check module gives |
| `share.py` | the machine's share a game's work runs in, when the game gives none: nothing held back |
| `port.py` | what Linux and Windows do differently, for the tools; `site/` makes every Python a step starts behave the same |
| `lead` | runs the subject a check ends with first within the check's own cgroup |

## A game's check

**1. Subjects.** A file, a subject a line: its name, its form, the commands it runs.

```
same     quick         example/check/same
plays    quick         example/check/plays
fuzz     soak          tools/fuzz-check
walk     full+pictures tools/walk/check
```

`quick` runs in every check, `full` only in the full one, `lane` in every branch's quick check but not main's own (which the game says: the branch ran it before it merged, and main's full check runs it after), `soak` in neither (a game runs those in the background). `+pictures` marks a subject that writes pictures' notes when the check is run with `--pictures`. A subject passes by exiting 0; a line beginning `FAIL` says why it did not.

**2. A check module.** The manifest names it (`#define GAME_CHECK "check/game.py"`, from the manifest's directory). Every name in it is optional:

| | |
|---|---|
| `check` | the runner's choices, an object with any of: `NAME` (the command, as messages name it), `SUBJECTS`, `BUDGETS` (a file, a subject a line: its quick and full budgets, billions of instructions), `LINUX_ONLY` (a file of the subjects only Linux runs, and why), `LINUX_NAME`, `BUILD` (the build, run from the root every time, each stage saying `ready STAGE` on a line of its own), `BUILT`, `COSTS` (where what each subject cost is written), `CAPS` and `WORK` (each form's seconds on the clock and processor seconds), `NEEDS` and `NEEDS_DEFAULT` (the stages each subject waits for), `LEAD`, `SCRIPT`; and the methods `build_env(form)`, `step_env(form)` (the game's names each subject runs with, part of its key), `begin(form, writing, why)` (the game's turn, before the clock starts), `mains_own(form)`, `timed(form)`, `uncapped()`, `asked()`, `main()`. `runner.py`'s `Game` has each default. |
| `share()` | the machine's share: a module with `share.py`'s names, which holds the game's work below its person's programs, in turns |
| `IGNORE_UNDER`, `IGNORE_FILES` | paths under the root no step's key reads (pictures git ignores, say) |
| `DATA_WRAPS` | the core's functions that read the data file, which a harness that says what of it it read wraps (`memo/cc.py`) |
| `TOOLCHAIN`, `WINDOWS_PATH`, `WINDOWS_AFTER` | on Windows: where the compilers are (else `~/GAME_ID/toolchain`), and what a step's PATH holds before and after Git Bash's |

**3. A command,** run from the game's root, that imports `runner` and calls `runner.main()`; a game that keeps its manifest elsewhere sets `FLOP_ROOT` and `FLOP_MANIFEST` first, as `example/check/check` does.

## The names it speaks

`FLOP_STORE` (the store), `FLOP_STORE_GB` (its size), `FLOP_TRACED` and `FLOP_READS` (inside a traced step), `FLOP_GIT` (the repository's git directory, given to every step), `FLOP_SLICE` and `FLOP_SLICED` (the share's systemd slice), `FLOP_USER_BUS` (the person's session bus, kept aside), `FLOP_ROOT`, `FLOP_MANIFEST`, `FLOP_SHARE_FILE`, `FLOP_TOOLCHAIN`, `FLOP_UNCAPPED`, `FLOP_CHECK_FORM` (the build's), `FLOP_SESSIONS` (where a dev build keeps its sessions; else `~/.local/share/GAME_ID/sessions`).
