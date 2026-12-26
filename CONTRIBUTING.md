# Contributing

Bug reports, fixes and measurements are welcome. Open an [issue](https://github.com/iamkaf/floplib/issues) for a bug or an idea, and a pull request for a change. Report a suspected vulnerability privately, as the [security policy](SECURITY.md) describes, not in a public issue.

## What fits

floplib holds what any floppy game would want: the contract between a core and a shell (`floplib.h`), the shells, the renderer, the data file's packer, the model reader and the check. A fix, a port of a shell, a smaller or faster piece, or a piece that a second game needs too all fit. What belongs to one game does not: nothing here names a game, a world or a story, and a game's names come from its own manifest. [AGENTS.md](AGENTS.md) has the rules the code keeps.

`heddle/`, `locket/`, `ds5/`, `opus/`, `tine/` and `yapper/` are pinned copies of other projects: send changes to them upstream ([AGENTS.md](AGENTS.md) names each).

## Set up

You need, on Linux:

- gcc, which builds the Linux shell and a core for Linux;
- clang, lld and LLVM's binary tools (`llvm-objcopy`, `llvm-objdump`, `llvm-dlltool`), which cross-build the Windows shell (CI uses LLVM 22; 18 is too old);
- liblzma's headers, for the test that holds the C packer to the Python's bytes;
- flite and espeak-ng, which Yapper's phrase compiler runs, for the test that holds the C makers to the Python's bytes;
- Python 3 with Pillow, for the tests, which hold the C to the Python references (nothing builds a game with Python);
- Node 22 or later, for the web shell's check, and Chrome or Chromium if it is to play the page too;
- Rust (cargo) and git, for the DualSense check only: it fetches [ds5-native](https://github.com/iamkaf/ds5-native) itself.

The tests build what they need into `build/`, which git ignores.

## Run the checks

CI runs these on Ubuntu 26.04 (GCC 15, LLVM 22), from the repository root:

```sh
python3 tests/test.py
python3 tests/pack.py
python3 tests/makers.py
python3 tests/names.py
tests/fx
mkdir -p build
cc -O2 -I tests -I . -o build/image tests/image.c render/draw.c render/frame.c render/view.c render/tex.c base/fix.c -lm
build/image
tests/list
tests/model
tests/skin
tests/cast
tests/shore
tests/bands
tests/inked
tests/parts
tests/sky
tests/whole
tests/roll
tests/jolt
tests/hand
tests/pointer
tests/screen
tests/ux
tests/hold
tests/particle
tests/place
tests/voice
tests/synth
tests/sfx
tests/opus
tests/pick
tests/music
tests/tine
tests/save
example/build
example/ui/build
example/check/check
tests/gain
tests/clock
check/memo/rehearsal
tests/nice
tests/faults
python3 tests/shipped.py
tests/locket
tests/marks
tests/play
tests/web/check
example/feel/check
example/feel/sink
```

What each check holds:

- `tests/test.py`: imports every test model with `tools/glb` and reads it back with `model/flm.c`, built by gcc and by clang, held to a Python reader of the `.glb`. Holds the importer's versions 3 and 4 to `tests/reference.py`, and the reader's unpacking of each to version 2, byte for byte. Unpacks a thousand damaged copies of three models under the address and undefined-behaviour sanitizers. Holds `tools/glb/build` to rebuilding the importer when a source changes, even to an older time, and only then.
- `tests/pack.py`: holds the C packer to the Python, byte for byte: the data file, the core's section, and the shells' executables (`pack/exe.c` to `linux/pack.py` and `windows/pack.py`), the Windows one with an icon too, its resources read back as Explorer reads them. Reads every data file and stream back with the game's own loader (`base/data.c` and Heddle's decoder, `tests/pack/load.c`). Builds the example with no Python on PATH.
- `tests/makers.py`: holds the makers in C (`pack/tunes.c`, `pack/words.c`, `pack/sounds.c`, `pack/icon.c`), built by gcc and by clang, to their Python (`tunes.py`, `words.py`, `sounds.py`, `icon.py`), byte for byte, on test inputs, random inputs and what both refuse; the icons to Pillow's reduction too, and `base/icon.h` to finding them. `--game DIR` holds them to a game's own music, cast, lines, recordings and icon.
- `tests/names.py`: no two of floplib's own sources (`base/`, `render/`, `sound/`, `model/`) define a function of the same name, which would stop a game that links both from building.
- `tests/fx`: holds the effects compiler (`tools/fx`), built by gcc and by clang under the sanitizers, to `tests/fx.py`, byte for byte, on `tests/effects/`, on files made at random and on damaged ones, and to naming the line of what it refuses. Then the player (`render/fx.h`) on what it makes of `tests/effects/`: births, along the way of a mount that moves too, lives, motion, strips, chance, a pool far too small, the largest numbers a file may have, the line a streak is drawn along, in the world and of its own, and the colours and widths on the picture, by the eye too, alike from gcc, from clang under the sanitizers and in WebAssembly. Builds it freestanding for Linux, Windows and the web, and holds a core that does not call it to the same bytes with it linked; it prints what it adds to one that does.
- `build/image`: the renderer's image on a face, against sums done in the test.
- `tests/list`: a frame kept as a list for a GPU (`render/list.h`), drawn back in software: the picture, to the pixel; and a build without `RD_LIST` keeps nothing of it, with a picture of one size and with one of the window's. Also builds the renderer with `RD_PLAIN`.
- `tests/model`: draws the test kit's models with `render/model.c`, alike from gcc and clang.
- `tests/skin`: a model bent on its skin by its clip (`MD_POSED`), every vertex and normal held to glTF's skinning in doubles.
- `tests/cast`: a square's shadow on a floor, held to the square's outline; and the shadows parts lay themselves (`tests/decal.c`), alike whether an image is on for the faces or not.
- `tests/shore`: a round island's shore as the terrain draws it (`render/terrain.c`): sea, beach (`RD_BEACH`) and grass each where the ground's height says, and the sea by a steep shore lit as the sky.
- `tests/bands`: a sized picture (`render/frame.h`'s bands) at three sizes, the same with the bands done in order, in reverse and on several threads. Also `MD_BOUNCE`, `RD_TINT` gradients, drawing nearest first (`dr_near_first`, `md_near_first`) and the tilt-shift (`fr_tilt`). Stamps turned to any two axes and flat shapes that show through (`render/decal.h`) are held to the same sums in doubles, and faces of one plain colour, filled four pixels at a time, to the same faces read a texel at a time. Builds the renderer's sized files freestanding.
- `tests/inked`: ink (`render/ink.h`) on a picture of one size (`ink_onto`): boxes, lines, rings, paths and words drawn at once, a second outline face (`ink_use`), one side darkened (`ink_side`), alike from gcc and clang, and at 1280 pixels wide under the sanitizers; builds `ink.c` freestanding for a one-size core.
- `tests/parts`: a kit's parts drawn many times, plainly and in bands at three sizes: sets of colours (`md_recolour`) to the pixel, parts placed on a posed node (`md_attach`), no gap between stands' parts, culling by the view, haze on a long floor (`DR_FOG`), and baked light (`md_colour_light`).
- `tests/sky`: stars, a ringed planet, a moon and a ring across the sky over cloud, the same at three sizes, whole and in bands.
- `tests/whole`: a picture drawn whole (`RD_WHOLE`) at six sizes, each held to the same picture built at that size.
- `tests/roll`: the view that rolls (`RD_ROLL`), held to sums in double.
- `tests/jolt`: the feel of a blow (`base/jolt.h`), built freestanding.
- `tests/hand`: what the player last used, the keys, the mouse or a pad (`base/hand.h`), and what its buttons have printed on them, by its maker.
- `tests/pointer`: when the shells hide the mouse's pointer for a pad, and show it again (`base/pointer.h`).
- `tests/screen`: the keys by which the shells switch between the window and the whole screen, and which never reach the core (`base/screen.h`), for a core that takes them itself too.
- `tests/ux`: how an interface works (`render/ux.h`): the buttons of each device, a line of prompts, words in rows, a meter, a wipe, built freestanding for Linux, Windows and the web, and nothing of it kept that a core doesn't call. Then `example/ui`, one screen in three looks, played by a script: every picture alike from gcc and clang. `--stills` writes the pictures.
- `tests/hold`: a DualSense's triggers and rumble held while another program writes to it too (`base/ds5.c`), on a controller made of bytes.
- `tests/particle`: particles (`render/particle.h`), moving and drawn, built freestanding.
- `tests/place`: a sound placed in 3D (`sound/place.h`), built freestanding.
- `tests/voice`: checks the copy of Yapper against `yapper/yapper.sha256`, builds drop, puddle and pond (alone and with its speakers) freestanding, holds a line alike from gcc and clang in each, and builds its phrase compiler.
- `tests/synth`: builds the synthesizer, the cast's lines and the font freestanding, plays a piece from `pack/tunes.py`, and holds the meter (`tools/loud`) to BS.1770's sines.
- `tests/sfx`: the effects player (`sound/sfx.c`) on recordings from `pack/sounds.c`: fidelity, pitch, place, priorities, classes, room, limiter and scattered one-shots. Plays four thousand damaged sections under the sanitizers; builds freestanding with and without the room and Opus.
- `tests/opus`: the Opus decoder (`sound/opus.c`) held to the reference vectors in `tests/opus-vectors/`, from gcc and clang at -O2 and freestanding at -Os; `pack/opus.h` to the bytes of the nine vectors it coded; a hundred thousand damaged packets under the sanitizers. `tests/opus LIBOPUS`, given a libopus checkout at the commit `opus/pin` names, holds the hashes to libopus too; `--write LIBOPUS` makes the vectors again.
- `tests/pick`: `pack/pick.h`, which picks an Opus stream's rates by masked error, alike from gcc and clang, also at -O3 with fused multiply-adds.
- `tests/music`: the music player (`sound/music.c`): layers on one clock, fades, rates, crossfades, cues, a piece over the music and one taken up where it left off, under the sanitizers and freestanding.
- `tests/tine`: checks the copy of Tine against `tine/tine.sha256`, and plays the two pieces of `tests/music.tine` through `sound/tine.c` and `sound/music.c`: each held to a whole render by Tine, its start held until it is ready (a piece over the music too), taken up where it left off, the pool and the arena filled, damaged banks refused; alike from gcc and clang, under the sanitizers, and built freestanding for Linux, Windows and the web. Then it builds them for a page, and holds the render a page's worker does (`tests/tine.mjs`, with the worker's code taken from `web/shell.html`) to the core's own, tick by tick.
- `tests/save`: the save in two slots (`base/save.h`): a write cut short survived, the newer slot taken, what the game cannot read refused; built freestanding for x86-64 and wasm32.
- `example/build`, `example/ui/build` and `example/check/check`: the example game and the interface example for Linux and Windows, and the game's check: a script plays alike from gcc and clang, the keys work, a kept session plays again.
- `tests/gain`: the game's gain (`base/gain.h`, `GAME_GAIN`): its multiplier held to 10^(dB/20) from -24 to +12 dB, every sample at five gains from gcc and clang, built freestanding for Linux, Windows and the web, and the example's harness at -6 dB, its hashes the core's and its WAV the core's sound at the gain.
- `tests/clock`: the shells' song clock (`base/clock.h`, for `flop_time`) on made-up sound devices; a timed core's sessions played again; the timed shells and Linux's dev build built.
- `check/memo/rehearsal`: the store never keeps a step one of whose inputs changed, and never gives a step that compiles what another compiler, or another front of it (`$FLOPLIB_CC`), made.
- `tests/nice`: the store's compiler server started by a build under `nice` runs at that nice.
- `tests/faults`: `check/faults/faults` on a small game made for it: each fault of memory planted is found at its line, by a drive of each kind, the same game without them is clean, the function no drive enters is named, and what the build ships holds none of the checks.
- `tests/shipped.py`: `check/shipped.py` finds a word in a floppy's programs, core, sections and text, in a page and in a picture's packed note, and none in bytes made at random. After `example/build`.
- `tests/locket`: the copy of Locket against `locket/locket.sha256`; built by gcc and by clang, each makes the same disk of a folder, track 1 marked bad, and reads it back.
- `tests/marks`: a dev build's mark (`dev/`) on the example's core, from the keys and from a pad's L3 and R3, and the session played again; the example's dev build links; and the names of the Windows dev build's files (`windows/utf.h`).
- `tests/play`: a game built to be played (`dev/play`): an edit to the core makes the program again, an edit to anything the data is made of the data, by itself; what fails to build does not play; and what the game's own build left is not touched.
- `tests/web/check`: builds the example for the web shell (`web/`) and holds the module, played by Node, to gcc's harness on every tick; `base/fix.c`'s square root and `base/rt.c`'s `__multi3` in WebAssembly to BigInt's. Holds Opus decoded in WebAssembly to the reference vectors. Holds the shell's pacing (`tests/web/pace.mjs`) against made-up displays: one tick a frame at the game's rate, a quick core catching up, a slow one that draws in its tick playing one a frame. Holds the maker it reads of a pad (`tests/web/maker.mjs`) to what Chrome, Firefox and Safari call pads. Holds the turns browsers take on one machine (`tests/web/turns.mjs`): a place in the queue whose program is gone is given up. Holds how large it shows a picture of one size (`tests/web/fit.mjs`): the whole steps and the fractions, and in Chrome the page's pixels, alike wherever they stand, and the mouse on them. Where Chrome or Chromium is installed it also checks the page's install and offline files, plays it headless at a phone's size, and runs `web/check.mjs` on the example, on `tests/web/probe.c`, and on three probes broken on purpose, which it must fail; the goals a core names (`flop_goal`), told once each to the page that holds the game, and nothing of them in a Linux build; and the GPU's picture (`web/build --gpu`) of `tests/web/gpu.c`, with every pass of `render/pass.h`, against the core's, and three of it broken on purpose; and the same over a tape, by `web/tape.mjs`, with a second place, `tests/web/shade.c`, for every shadow of `render/shadow.h` and `cast.h` and the materials of `render/tex.h`, and a third, `tests/web/sized.c`, whose picture is the window's size, with passes of its own (`fr_paint`) and all of `render/decal.h`, at three sizes, and by `web/check.mjs`, which draws only the pictures it compares and the one before each.
- `tests/web/d3d.mjs`: the same tapes, which `tests/web/check` leaves in `build/web/d3d`, played by Direct3D 11 on Windows, whose shader compiler is its own and can read a right shader wrong: by WARP in CI, and with `d3d11` on the machine's card. Run it on a card too when you change `web/gpu.js`.
- `example/feel/check`: holds the reports the shells send a DualSense to ds5-native's Rust crate, at the commit `ds5/ds5.sha256` pins, fetched from GitHub into `build/ds5-native` (`DS5_NATIVE` names a checkout to use instead).
- `example/feel/sink`: plays the Linux shell's DualSense haptics over USB into a stand-in sound card, in a sandboxed sound server; it needs bwrap, PipeWire, WirePlumber, pipewire-pulse and pactl, and CI runs it in a job of its own.

Most checks build what they test with gcc and with clang and hold the two alike, and build what a game ships freestanding. All of it takes about a minute. A pull request needs CI to pass.

Six things CI does not run:

- `tests/buttons` after `example/build` builds `build/example/buttons.exe`. Run it on Windows to check that a hidden window keeps mouse capture through a chord and lets it go on the last release, loss of capture or loss of focus, and shows no pointer over the picture while a pad's use hides it. A nonzero exit code is the failing line in `tests/buttons.c`.
- `example/feel/wave` builds `wave.exe`, which tests the Windows shell's haptics: run it on Windows when you change `windows/hap.c`.
- `tests/parts --time W H [frames]` times a sized frame of 22 posed figures and 200 placements, with sets of colours and without, and with a tilt-shift and without; it prints the median CPU ms of each and what three sets cost to make.
- `tests/bench [frames]` times seven fixed 640 × 360 scenes (101 frames each by default) and prints the median CPU ms per frame of each and their sum, checking every picture's hash. Both timings run headless, built with `CC` (default `cc`) at a core's `-Os`.
- `FLOPLIB_WINE=1 python3 tests/test.py` also runs the model reader's Windows build under Wine. Setting up a Wine prefix can take minutes; `FLOPLIB_WINEPREFIX` names one already set up.
- `tests/models/make.py` makes the test models again, in headless Blender. The models are committed, so only a change to the models needs it.

A shell that changes should also be run by hand, on Linux and on Windows, from a floppy if you have one: the example's keys and pads are listed in the README.

## Write the change

Keep what a game ships freestanding and small. If a change affects the size of the shells, the renderer or a core, say what it costs on the disk in the pull request; the example's build prints its sizes.

If you add a check to a reader or a packer, add a test that fails without it. A change to the data file's format, or to how an executable is packed, goes into the C packer and the Python reference together, and `tests/pack.py` must still pass; a change to a section a maker makes goes into its C and its Python together, and `tests/makers.py` must still pass. A maker in C is held to its Python where Python decides a byte: `pack/maker.h` reads text, white space and numbers as Python does, and a number is worked out in doubles in the Python's order.

Make each commit one change. Write its subject as a short plain sentence, and use its body to say why the change is needed and anything a reader of the diff can't see.
