# floplib

<p>
  <a href="https://github.com/iamkaf/floplib/actions/workflows/ci.yml"><picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/github/ci/iamkaf/floplib.svg?workflow=ci.yml&amp;branch=main&amp;variant=outline&amp;size=sm&amp;font=geist&amp;mode=dark"><img alt="CI status" src="https://shieldcn.dev/github/ci/iamkaf/floplib.svg?workflow=ci.yml&amp;branch=main&amp;variant=outline&amp;size=sm&amp;font=geist&amp;mode=light"></picture></a>
  <a href="LICENSE"><picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/badge/license-MIT.svg?variant=outline&amp;size=sm&amp;font=geist&amp;mode=dark"><img alt="MIT license" src="https://shieldcn.dev/badge/license-MIT.svg?variant=outline&amp;size=sm&amp;font=geist&amp;mode=light"></picture></a>
  <picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/badge/Disk-1.44_MB_floppy-f59e0b.svg?logo=lu:Save&amp;variant=secondary&amp;mode=dark" /><img alt="Games on one 1.44 MB floppy" src="https://shieldcn.dev/badge/Disk-1.44_MB_floppy-f59e0b.svg?logo=lu:Save&amp;variant=secondary&amp;mode=light" /></picture>
  <picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/badge/Written_in-freestanding_C-a78bfa.svg?logo=lu:Code&amp;variant=secondary&amp;mode=dark" /><img alt="Written in freestanding C" src="https://shieldcn.dev/badge/Written_in-freestanding_C-a78bfa.svg?logo=lu:Code&amp;variant=secondary&amp;mode=light" /></picture>
</p>

The SDK for making whole games that ship on one 1.44 MB floppy disk and run natively from it, on Linux and Windows.

A game is a freestanding C core that never calls the OS: each tick it takes the player's input and gives back one picture and one slice of sound, the same every time for the same inputs. floplib gives it the thin shells that own the window, the sound and the pads on each system, and the tools that pack, check, replay and put the game on a disk.

It is being drawn out of Pinion, an open-world RPG on a floppy, for Racing Stars, a 3D racing game; both are private for now. So far it holds the contract, the shells, the data file's packer, the renderer and the check.

```sh
git clone https://github.com/iamkaf/floplib.git
cd floplib
example/build      # build/example/EXAMPLE.COM, EXAMPLE.EXE and EXAMPLE.DAT
```

## What is here

| | |
|---|---|
| `floplib.h` | the contract between a core and a shell, all of it: read it first |
| `linux/` | the Linux shell: a static x86-64 program with no C library, X11 and PulseAudio spoken by hand, evdev pads and a DualSense through hidraw; its build and packer |
| `windows/` | the Windows shell: Win32, waveOut, XInput, a DualSense through HID and another Sony pad through winmm, cross-built on Linux with clang and lld-link; its build and packer |
| `render/` | the software 3D renderer: convex polygons clipped and rasterized into one depth buffer, lit by a sun and fogged, a texture generated or an image (a model's atlas) on each (`draw.c`); the view (`view.c`); the frame and its dithered finish (`frame.c`); generated textures (`tex.c`); the ground as a clipmap (`terrain.c`); the sky (`sky.c`); every shadow by one light (`shadow.c`, `cast.c`); Pixzip's picture reader (`pixzip.c`). A game says what it is to draw in its own `render-game.h` (`render/game.h` says what) |
| `base/` | `rt.c`, the four functions compilers call; `fix.c`, the fixed-point maths; `sse.h`, SSE2 on any machine; `data.c`, a core's sections of the data file; `image.c`, a core loaded from the data file; `card.c`, the picture shown while the data file is read; `keys.h`, the shells' key tables; `ds5.c`, the DualSense's state and `flop_feel` in its reports, which both shells include |
| `pack/` | the data file's packer in C (`pack.c`, built with one `cc` line, needing liblzma and no Python), the core's image packed into its section (its `image`, by `image.ld`) and the card's section (`card.h`); and the same in Python, the reference the C is held to byte for byte (`pack`, `datafile.py`, which says the format, `image`, `core.py`, `card.py`; `python3 tests/pack.py`) |
| `heddle/` | the code filter and LZMA codec that pack the executables and the core, Python and C ([iamkaf/heddle](https://github.com/iamkaf/heddle), pinned in `heddle/heddle.sha256`) |
| `ds5/` | the DualSense's protocol in freestanding C, from [iamkaf/ds5-native](https://github.com/iamkaf/ds5-native), pinned in `ds5/ds5.sha256` (`ds5/pin` copies it again) |
| `check/` | the check any game's is made of (`check/README.md`): the store that keeps every build step and subject by the files it read, for every worktree of every game on the machine; the runner of a game's subjects on a clock; the harness, a core headless on scripted input, hashed; sessions kept and played again |
| `example/` | a whole game in one file: a square, a tone, the keys and the pads, and a data file of one section, its colours; `feel/check` holds the shells' DualSense reports to the Rust crate's |
| `model/` | `flm.c`, the reader of a model: the node tree with its names (sockets among them) and colliders, the triangles, materials, textures, animations and skins, freestanding, for a core |
| `tools/glb/` | `glb.c`, a glTF 2.0 binary (`.glb`) into a model (`FORMAT.md`), built with one `cc` line; it names what it drops. With `-t FILE`, the textures many models share go in one file, each once |
| `tests/` | the models' tests: `python3 tests/test.py`, and the test models, made by headless Blender (`tests/models/make.py`); the packer's: `python3 tests/pack.py`; the renderer's image on a face: `tests/image.c`, which says its one `cc` line |

## How a game uses floplib

**1. A manifest.** The game's choices, one `#define` a line, in its `manifest.h`: the picture's size, ticks a second, the sound's rate and channels, and its names (`example/manifest.h` has all of them; `floplib.h` says what each does).

```c
#define GAME_NAME     "My Game"      /* the window's title */
#define GAME_ID       "mygame"       /* the window's class, the save's folder */
#define GAME_DATA     "MYGAME.DAT"   /* the data file, beside the executables */
#define GAME_SAVE     "MYGAME.SAV"
#define GAME_LINUX    "LINUX.COM"
#define GAME_WINDOWS  "WINDOWS.EXE"
#define GAME_ENV      "MYGAME"       /* MYGAME_READ_RATE, ... */
#define GAME_W        640
#define GAME_H        360
#define GAME_HZ       60
#define GAME_RATE     48000
#define GAME_CHANNELS 2
```

**2. A core.** Freestanding C that includes the manifest and `floplib.h` and defines the twelve `flop_*` functions the header declares. `flop_tick` is the game: it takes the devices as they are (keys by place, typed text, the mouse, the wheel, up to four pads, each with what it has of a kind, motion sensors, touch points and a battery) and writes the whole picture and the tick's sound; `flop_feel` asks each pad for what the core wants of it (the motors, the triggers' resistance, the lights and a haptic waveform), and a shell does what it can. It never calls the OS, allocates, reads a clock or uses floating point it has not proved bit-exact, so the same inputs give the same pictures, sound and `flop_hash` from gcc and clang. Link `base/rt.c` with it.

**3. The executables.** Pin floplib by commit (a `floplib.sha256` naming the commit and each file's hash, say) and run its builds from the game's root:

```sh
floplib/linux/build   --core "core.o rt.o" manifest.h build   # build/LINUX.COM, gcc objects
floplib/windows/build --core "core.o rt.o" manifest.h build   # build/WINDOWS.EXE, clang objects
```

**4. The data file.** The game lists its sections in a file its manifest names (`GAME_SECTIONS`), a line a maker of them: a program in any language beside that file, or a C file there, which the packer compiles; it writes each section as a line, `TAG SIZE`, then its bytes. floplib's packer makes `GAME_DATA` of them, run from the game's root, with floplib's own maker of the core's image, `core` (`pack/pack.c` says how, and `pack/datafile.py` the format):

```sh
cc -O2 floplib/pack/pack.c floplib/pack/heddle.c -llzma -o flop-pack
./flop-pack                    # build/GAME_DATA
./flop-pack image core.elf core.map build/core   # the section CORE, for GAME_CORE's command to run
```

A game whose makers are Python modules can use the Python packer instead, `floplib/pack/pack` (`datafile.py` says what a module may have), which makes the same bytes. The core gives `flop_load`'s bytes to `flop_data_load` (`base/data.c`) and finds each section by its tag.

**5. The check.** The game lists its subjects in a file, a line a subject: its name, its form (quick, full, soak) and the commands it runs; its manifest names its check module (`GAME_CHECK`), which gives the runner the file, the build, the caps and the rest (`check/README.md`), and a command of its own calls `check/runner.py`'s `main()`. Every subject is a step of the store, run again only when a file it read has changed; a harness of the core (`check/harness/build`) runs it on scripted input and prints each tick's hashes, and a session kept as it was played (`check/replay/`) plays again on the code now.

Each executable packs itself and unpacks in memory when run. With `--core` the core is linked into each shell, compiled for each system. With `--image` instead, neither executable holds the core: the data file carries it once, in its section `CORE`, compiled by gcc, and both shells load it from there (`base/image.c` says the format), so Windows runs the very instructions Linux does and the core is on the disk once. A game's harness can link the core and call it directly, as a shell does; and with `-DFLOP_DEV` a shell gives a game's dev tools what only a shell can (the end of `floplib.h`).

**The example.** `example/build` makes `build/example/EXAMPLE.COM`, `EXAMPLE.EXE` and `EXAMPLE.DAT` from this tree alone: arrows, WASD or a pad move the square, Space or a pad's A sounds a tone heard from where the square is (and rumbles that pad, whose lightbar shows the square's colour), Escape or Start quits; its colours are its data file's one section, `LOOK`, and without the file the sky is red. A DualSense, by USB or Bluetooth, shows the rest of `flop_feel`: its player lights, the left trigger resisting and the right one a gun's (X makes both buzz, Y sets the right one's raw bytes), B a pulse heard in its haptics from where the square is and a knock when the square meets a side (on USB, as rumble), L1 with the gyro to steer, the touchpad to place the square, and its battery as bars under its dot; `example/feel/check` holds the shells' reports for all of it to [ds5-native](https://github.com/iamkaf/ds5-native)'s, byte for byte, with no controller. Its check, `example/check/check`, runs three subjects by floplib's runner and store: the core plays a script alike from gcc and clang, the keys do what this paragraph says, and a session kept as it was played plays again so. It needs gcc, clang, lld and llvm-objcopy, llvm-objdump and llvm-dlltool, liblzma for the data file's packer, and Python 3 to pack the executables (`linux/pack`, `windows/pack`); the data file needs no Python.

## Contributing and security

Read [CONTRIBUTING.md](CONTRIBUTING.md) before you open a pull request: it has the checks CI runs and what they need. Report a suspected vulnerability privately, as [SECURITY.md](SECURITY.md) describes, not in a public issue.

## License

floplib is under the MIT license, in [LICENSE](LICENSE).

- `heddle/` is [Heddle](https://github.com/iamkaf/heddle), under the MIT license ([heddle/LICENSE](heddle/LICENSE)). Its `lzma/` is from the LZMA SDK 9.20 by Igor Pavlov, in the public domain ([heddle/lzma/LICENSE](heddle/lzma/LICENSE)).
- `ds5/` is from [ds5-native](https://github.com/iamkaf/ds5-native), under the MIT license ([ds5/LICENSE](ds5/LICENSE)).
- `tools/glb/stb_image.h` is [stb_image](https://github.com/nothings/stb) v2.34 by Sean Barrett, in the public domain or under the MIT license, as its own text says.
