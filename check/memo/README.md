# The store: a step runs again only when what it read has changed

`tools/pinion build` and `tools/pinion check` keep what each step did, in one
store for the machine, shared by every worktree: `~/.cache/floplib`, or
`$FLOP_STORE`. A step that read nothing that has changed since it passed,
here or in any other worktree, is not run: its outputs are put back and what
it said is said again. That is the whole of the instant loop.

| You want | Run |
|---|---|
| to know what would run, and why, before running anything | `tools/pinion fresh` (`--full`) |
| the quick check, running only what a change reaches | `tools/pinion check` |
| every subject run, kept or not | `tools/pinion check --again` (`build --again` too) |
| the store's size, or to clear what nothing needs | `tools/pinion store` (`--prune`) |

The full check (`tools/pinion check --full`) keeps each subject by what it
read too, in this store, from a clean copy: after a change only the subjects
it reaches run, on kaffe and on Glass (Kaf, 19 Nov: "I'd rather just not
check things we haven't changed"), and its verdict says which ran. A commit
that changes nothing a build step or a subject reads (only `tasks/`, `lab/`,
`content/drafts/` or a `.md`, and none of it read by a step main's checks
keep) runs nothing after it lands: `tools/land/land.py`'s `reached`.
`check --full --again` runs every subject from an empty store of its own,
trusting nothing kept: the check of the store, with `tools/check/gates/memo`.
After a full check that ran a subject it times the loop a lane lives in: no
change, one core file, one content file (`tools/show/numbers/`).

The quick check's own build (`tools/check/test/build`) is not a step: it runs
every time, untraced, half a second when nothing changed, since `cc` keeps
every object and does not even preprocess a file none of whose files
changed (its direct mode, below). The subjects are kept by what they read
of what it made, and each starts as soon as the stages of the build it
needs are done (`tools/check/test/check`'s NEEDS). The check takes no turns
for them: it is seconds of work, and the machine is shared between the
projects by their slices' weights (`the game's share (check/share.py)`). The quick
check starts them the longest first, and no more at a time than keep its
processors busy, each counted as the processors its runs kept busy
(`check`'s POOL): all at once, the longest ran at a third of a processor
until the crowd thinned, and the check was as long as that made it. While
main's quick check runs, the lanes' work slice is held to two processors
and a full check to one (`ceiling.first`), so the ceiling's processors are
the check's.

A kept verdict waits for nobody: `check`, `fresh` and `build` look up what
is kept where they are asked from, at the caller's priority, and only a
step that must run joins the project's slice (`ceiling.adopt()`). A step
of `tools/pinion build` that runs takes its turn first
(`the game's share (check/share.py)`): the processors it kept busy last time, under the
project's ceiling, shortest first, and says who is ahead while it waits; one
that last used under five processor seconds takes no turn, and one under a
second stays where it was asked from, niced. A step inside a step is in its
turn already. Each entry keeps what its run cost: its wall seconds and its
processor seconds.

## How it knows

- **`trace.c`** runs a step under a seccomp filter whose user notifications
  hand it every system call that names a path, before the call runs: every
  file opened, run, looked at or listed, and every one written, renamed or
  removed, by every process the step starts, and which process it was. No ptrace: LeakSanitizer, which
  traces itself, still works under it.
- **`trace-windows.c`** is the same on Windows, and writes the same log. It
  is a DLL put into each process before its first instruction, which
  hooks ntdll's file calls and process creation, and so enters every
  process the step starts. Paths are spelt `C:/…`, and a file's state is
  spelt as Python's `os.stat` spells it, so a key is the same on both
  systems where the inputs are. It cannot enter a 32-bit program: such a
  step is not kept. A process writes each look once (`memo.py` reads a
  path's first), and asks it by name in one call, as `os.stat` does.
- **`memo.py`** turns that into the step's inputs (each path looked at before
  the step wrote it, with what was there: a file's sha256, a directory's
  names, nothing) and outputs (what the step left at each path it wrote under
  the repo). A step that exits 0 is kept by its key (its name, its command and
  its whole environment, which is fixed apart from the names it is given) and
  its inputs. A failure is never kept. Next time, an entry whose every input
  is as it was is the result.
- **`cc`** stands in front of the compiler: each C file is compiled alone, side
  by side, and its object kept by the compiler, the flags but -D, -U and -I
  (whose effect is in the text) and the file preprocessed (every header,
  from where). A header that changes recompiles exactly the files that
  include it, and builds that differ only in a define (LINUX.COM's core,
  the dev build's, the harnesses') share every object it leaves alone. Its
  direct mode remembers what each of a file's last sixteen preprocessings,
  in any worktree, read, by sha256, and preprocesses a file again only when
  none of them still holds. Harnesses built side by side that need one
  object wait for the first to compile it. `cc` itself is a C client
  (`client.c`) of a server of `cc.py` kept warm for the worktree in
  `pinion.slice`: a compile starts no interpreter, each worker is forked
  warm into the caller's own cgroup (its weight), and the server keeps each
  file's hash by its stat. A traced step's `cc` runs `cc.py` in the step,
  where the tracer sees what it reads (hashed then by one `sha256sum`
  process, counted as the compiler's).
- **A program is kept by the code its runs entered, not by its bytes.** A
  program `cc` links from sources (never one that ships: nothing static or
  freestanding) gets each function and datum in a section of its own, and
  `cover.c` linked in, and leaves beside itself `PROGRAM.code` (the recipe:
  compiler, arguments, each source and its object; where each function
  landed, from the linker's map) and `PROGRAM.cover` (where each function of
  ours begins). Run in a traced step, `cover.c` writes an int3 over each of
  those first bytes; the first entry of each function stops once, puts the
  byte back and is noted (`FLOP_READS/x<pid>`). A program whose every run
  said so, and that nothing else read (no `cp`, no `nm`), is the step's
  input as `["c", program, value, recipe]`: the value is the hash of each
  entered function's closure (its bytes and relocations, every datum it
  refers to and every datum those refer to; a function it refers to by
  name only, since whether it ran is the run's to say), with the link and
  the constructors. `ran.py` reads the objects and computes it. A program
  the step built itself is the same, and what its compilers looked at is no
  input of its own (the tracer says which process looked, `trace.c`); a
  later lookup compiles again only the sources whose looks changed, and a
  compile that fails or warns reruns the step. So an edit to a function no
  run of a subject entered, or to data none of them can reach, keeps it.
  On Windows the same, for the harnesses (Cygwin programs): `cover.c`'s
  traps are taken by a vectored exception handler, put back in a forked
  child, and `main` counts as entered (Cygwin runs the constructors from
  inside it); `ran.py` reads the COFF objects, and lld's map or binutils'.
- **What that assumes,** which the full check from nothing (`check --full --again`) is the
  check of: a run depends on what its code and data are, never on where in
  memory they lie. A program that saves its own memory and takes it up
  again (`pinion-turn -F`) passes on what made the state (`flop_cover_save`,
  `flop_cover_load`); one that never said what made it counts every function.

## The rules it keeps

- A path is kept from the repo's root, so worktrees share entries; anything
  outside the repo (the compilers, the C library) by its absolute path.
- What the step only looked at (its size, whether it is there) and then wrote
  itself counts by its size; what it read and then wrote cannot be kept, and
  the step is not.
- Under `build/`, which only steps write, a step's own leftover at a path it
  writes again is no input, and a listing of a `build/` directory leaves out
  the names the step writes there. A step that let an old output decide what
  it does would break this, and the full check from nothing
  (`check --full --again`) would say so.
- A step inside a traced step (`FLOP_TRACED`) is looked up too, and on a hit
  shows its inputs to the tracer outside, so the outer step records them.
- Some paths a step reads are no inputs: a `__pycache__`, git's objects
  (named by what they hold; the refs that lead to them are inputs), Kaf's
  reference pictures (git-ignored), and `check/memo/memo.py` and `the game's share (check/share.py)`,
  which decide whether and when a step runs, never what it does; the full
  check from nothing (`check --full --again`) is their check. Changing anything else here
  (`cc`, which compiles) changes every key that read it.
- A step is told where the repository's git directory is (`FLOP_GIT`, no
  part of its key: `memo.py`'s `git_dir`), for what it keeps there by its
  own hash of what made it (the pack's portraits and fits). It never asks
  git: `git rev-parse` reads the worktree's `HEAD`, which every commit
  rewrites, and a step that read it is kept by no commit but its own.
- Twenty lanes share the store: a step keeps its 64 newest entries, an entry
  unused for three days goes, and a lookup tries first the entry that last
  held in its own worktree. What a lookup found at each path is shared by
  every step the process looks up.
