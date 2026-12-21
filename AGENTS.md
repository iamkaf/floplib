# Working on floplib

floplib is an SDK for whole games that ship on one 1.44 MB floppy disk and run natively from it. Read this file and [`README.md`](README.md) first: the README's table says what each directory holds, and [`floplib.h`](floplib.h) is the contract between a game's core and a shell.

## What belongs here

- **Only what any game would want.** Nothing in floplib names a game, a world or a story; a game's names come from its own manifest (`example/manifest.h` has every one). The README's history line is the one place a game is named.
- **How it grows:** a piece moves here when a second game needs something the first one has. The game it came from moves onto the copy here in the same change, and both still build.
- **How games use it:** each game pins one commit of floplib by hash, in a file naming the commit and each file's sha256, as `heddle/heddle.sha256` pins Heddle here.
- **Pinned copies are changed upstream.** `heddle/` is [Heddle](https://github.com/iamkaf/heddle), `locket/` is [Locket](https://github.com/iamkaf/locket), `ds5/` is [ds5-native](https://github.com/iamkaf/ds5-native)'s freestanding layer, `tine/` is [Tine](https://github.com/iamkaf/tine)'s decoder and `opus/` is [libopus](https://github.com/xiph/opus)'s CELT layer: change them in their own repositories and copy them again from GitHub (`heddle/pin`, `locket/pin`, `ds5/pin`, `tine/pin`, `opus/pin`, which makes its two changes: libopus's includes, and its test for a lost packet, a hook for leaving the loss concealment out), never here. `tools/glb/stb_image.h`, `heddle/lzma/` and `yapper/` are third-party code, unchanged; `yapper/` is [Yapper](https://github.com/tyrannyme/yapper), an MIT library, copied by `yapper/pin` from one of its commits on GitHub.

## Rules of the code

- **Freestanding C, no C library,** for everything a game ships: the shells, the renderer, the core's helpers. Assembly only for small pieces. The tools and tests run on the machine that builds a game, and may use its C library.
- **A core never calls the OS and is deterministic:** the same inputs give the same pictures, sound and `flop_hash` from gcc and clang. It never allocates, reads a clock or uses floating point it has not proved bit-exact.
- **Native executables only.** Linux cannot be dropped; Windows is wanted. Windows executables are cross-built on Linux with clang and lld-link.
- **A game builds with no Python.** What a game's build runs is C, or a POSIX shell script that only runs programs: the shells' builds, the packer (`pack/pack.c`, `pack/flop-pack`), the makers. Python is the tests' reference only.
- **The C is held to the Python.** Where a tool exists in both (the packer of the data file, the core's section and the executables, the makers, the model reader's reference), the Python is the reference and the C makes the same bytes; a change goes into both.
- **Bytes are measured.** A change to anything a game ships says what it costs on the disk.
- **Comments say what the code does and why,** for a reader who has only this repository.

## How to check

From the repository's root, a quick check; [`CONTRIBUTING.md`](CONTRIBUTING.md) has every command CI runs, and what each needs:

```sh
python3 tests/test.py
python3 tests/pack.py
example/build
example/check/check
```

## Git

Make each commit one change, its subject a short plain sentence and its body why the change is needed.
