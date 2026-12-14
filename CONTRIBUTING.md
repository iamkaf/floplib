# Contributing

Bug reports, fixes and measurements are welcome. Open an [issue](https://github.com/iamkaf/floplib/issues) for a bug or an idea, and a pull request for a change. Report a suspected vulnerability privately, as the [security policy](SECURITY.md) describes, not in a public issue.

## What fits

floplib holds what any floppy game would want: the contract between a core and a shell (`floplib.h`), the shells, the renderer, the data file's packer, the model reader and the check. A fix, a port of a shell, a smaller or faster piece, or a piece that a second game needs too all fit. What belongs to one game does not: nothing here names a game, a world or a story, and a game's names come from its own manifest. [AGENTS.md](AGENTS.md) has the rules the code keeps.

`heddle/` and `ds5/` are pinned copies of [Heddle](https://github.com/iamkaf/heddle) and [ds5-native](https://github.com/iamkaf/ds5-native), and `opus/` of [libopus](https://github.com/xiph/opus)'s CELT layer (`opus/pin` says the two changes it makes): send changes to them there. `tools/glb/stb_image.h`, `heddle/lzma/` and `yapper/` are third-party code, kept unchanged; `yapper/` is [Yapper](https://github.com/tyrannyme/yapper), copied by `yapper/pin`.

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
mkdir -p build
cc -O2 -I tests -I . -o build/image tests/image.c render/draw.c render/frame.c render/view.c render/tex.c base/fix.c -lm
build/image
tests/model
tests/skin
tests/cast
tests/bands
tests/whole
tests/roll
tests/jolt
tests/particle
tests/place
tests/voice
tests/synth
tests/sfx
tests/opus
tests/pick
tests/music
tests/save
example/build
example/check/check
tests/clock
check/memo/rehearsal
tests/land
tests/marks
tests/web/check
example/feel/check
example/feel/sink
```

`tests/test.py` imports every test model with `tools/glb`, reads it back with `model/flm.c` built by gcc and by clang, and holds both to a Python reader of the `.glb`; holds the importer's versions 3 and 4 to `tests/reference.py`'s, and the reader's unpacking of each to version 2, byte for byte, a world whose light is baked into its colours among the models; unpacks a thousand damaged copies of three models under the address and undefined-behaviour sanitizers; it holds `tools/glb/build` to building the importer again when a source changes to an older time, and not when none has. `tests/pack.py` holds the packer in C to the Python, byte for byte: the data file, the core's section, and the shells' executables (`pack/exe.c` to `linux/pack.py` and `windows/pack.py`), the Windows one with an icon from three masters too, its resources read back as Explorer reads them and each picture held to Pillow's reduction, and the inputs they refuse; reads every data file and stream it makes back with the game's own loader (`base/data.c` and Heddle's decoder, `tests/pack/load.c`), as a shell links it and as an image does, never with another decoder; and builds the example with no Python on PATH. `tests/makers.py` holds floplib's makers in C (`pack/tunes.c`, `pack/words.c`, `pack/sounds.c`, `pack/icon.c`), built by gcc and by clang, to the Python ones (`tunes.py`, `words.py`, `sounds.py`, `icon.py`), byte for byte: on the test texts and WAVs, on texts and icons made at random, and on what both refuse; it holds the icons to Pillow's own reduction too, and `base/icon.h` to finding them; `--game DIR` holds them to a game's own music, cast, lines, recordings and icon too. `build/image` checks the renderer's image on a face against sums done in the test. `tests/model` draws the test kit's models with `render/model.c`, built by gcc and by clang, and holds the pictures alike. `tests/skin` draws the test aerial bent on its skin by its clip (`MD_POSED`), holds every vertex and normal to glTF's skinning done in doubles, and each face's normal outward, mirrored or not, from gcc and clang. `tests/cast` casts a square's shadow on a floor and holds the pixels it shades to the square's outline, to a sixth of the mask's cell in the clean picture (`RD_CLEAN`), from gcc and clang. `tests/bands` draws a sized picture (`render/frame.h`'s bands) at three sizes, models (one bent on its skin), a floor, a cast shadow, the sky and ink over them, and holds its pixels the same with the bands done in order, in reverse and on several threads, from gcc and clang; it builds the renderer's files a sized game takes freestanding. It also checks the light and shadow shares of `MD_BOUNCE` and clipped RGB gradients on solid and textured faces with `RD_TINT`, with and without bands. And it holds a scene of panels laid on panels, drawn nearest first (`render/draw.h`'s `dr_near_first`, and a model with `md_near_first`), to the same pixels drawn in order, with their depths' ties. `tests/whole` draws a sized picture whole (`render/frame.h`'s `RD_WHOLE`) at six sizes and holds each to the same picture built at that size (`RD_W`, `RD_H`), with the clean finish and without, from gcc and clang; it builds the renderer's files such a game takes freestanding. `tests/roll` holds the view that rolls (`RD_ROLL`) to sums in double, from gcc and clang. `tests/jolt` holds the feel of a blow (`base/jolt.h`: a hit-stop, a slow motion, a shake and a pad's thumps) to what it says, alike from gcc and clang, and builds it freestanding. `tests/particle` holds particles (`render/particle.h`) to what they say, moving and drawn, alike from gcc and clang, and builds them freestanding. `tests/place` holds a sound placed in 3D (`sound/place.h`) to what it says, alike from gcc and clang, and builds it freestanding. `tests/voice` checks the copy of Yapper against `yapper/yapper.sha256`, builds each of its three sizes, drop, puddle and pond (pond alone and with its four speakers), freestanding with nothing from outside it, holds a line said by gcc's build and by clang's alike in each, and builds its phrase compiler. `tests/synth` builds the synthesizer (`sound/synth.c`), the cast's lines (`sound/talk.c`) and the font (`render/text.c`) freestanding, plays a piece made by `pack/tunes.py` alike from gcc and clang, and holds the meter (`tools/loud`) to BS.1770's sines. `tests/sfx` makes recordings with `pack/sounds.c` and holds the effects player (`sound/sfx.c`) to what it says: the codecs' fidelity, the pitch, the place, the priorities, the classes, the room, the limiter's ceiling and the scattered one-shots, alike from gcc and clang; it plays four thousand damaged sections under the address and undefined-behaviour sanitizers, and builds the player freestanding, with the room and without, with Opus and without. `tests/opus` holds the Opus decoder (`sound/opus.c`, libopus's CELT layer in fixed point) to the reference vectors in `tests/opus-vectors/`, streams each with the hash of what libopus's own `opus_decode` makes of it, from gcc and clang at -O2 and freestanding at -Os; holds `pack/opus.h`, built by each, to the bytes of the nine vectors it coded; and decodes a hundred thousand damaged packets and streams under the sanitizers. `tests/opus LIBOPUS`, given a checkout of libopus at the commit `opus/pin` names, builds libopus fixed point and holds the hashes to it too; `tests/opus --write LIBOPUS` makes the vectors again. `tests/pick` holds `pack/pick.h`, which picks an Opus stream's rates by a meter of masked error, built by gcc and by clang, and again by each at -O3 for the machine with every multiply-add fused that may be, to printing alike: the meter measures no error as none and noise 12 dB louder as 12 dB more; a sound picked to match Opus at a rate is no bigger and no less accurate than that coding, and alike twice; and one picked to match mu-law is no less accurate than it, or refused. `tests/music` holds the music player (`sound/music.c`) to what it says: layers on one clock, each round its own loop, summed exactly as each decodes alone; a layer faded back in on the clock; a rate; a crossfade and a cue that ends; alike from gcc and clang, under the sanitizers, and freestanding. `tests/save` holds the save in two slots (`base/save.h`) to what it says: a write to the slot not holding the newest, a write cut short survived, the newer of two slots and of two copies taken, another version and a record the game cannot read refused, a write that went nowhere made again to the same slot, and a fresh start forgetting the writes since, from gcc and clang, and builds it freestanding for x86-64 and wasm32. `example/build` makes the example game for Linux and Windows, and `example/check/check` runs its check: the core plays a script alike from gcc and clang, the keys do what they should, and a kept session plays again as it was played. `tests/clock` holds the shells' song clock (`base/clock.h`, for `flop_time`) to sound devices made up in `tests/clock.c`, alike from gcc and clang: PipeWire's quanta, waveOut, a web page's resampler, a tick dropped; each press placed within a millisecond or two of the frame heard when it happened. It runs the example's core timed (`tests/timed/core.c`, `GAME_TIME`) in the harness: a session kept with its times plays again alike, and with its times changed plays otherwise, kept as changed; and it builds the timed shells, Linux's and Windows's with the core linked in or loaded from the data file, and Linux's dev build. `check/memo/rehearsal` holds the store to never keeping a step one of whose inputs changed, in a throwaway repository, with floplib's own share. `tests/land` rehearses the landing tool (`land/`) in a game in small, a throwaway repository with a bare origin: a landing with its check after, its size, its push, its full check and its tour; a landing never checked, refused; the web check after the quick check, a lane's own and two lanes that break it together, the second backed out; two lanes that break main together, the second backed out by itself and then landed again, mended; and a full check that fails, with its task. `tests/marks` makes a mark as a dev build does (`dev/`), on the example's core, from gcc and clang: Tab holds the game and draws the words over its picture, Enter keeps them with the picture as the game drew it, keys still down reach the game only once let go, and the session, of the ticks alone, plays again as it was played; and the example's dev build links (`dev/build`). `tests/web/check` builds the example for the web shell (`web/`), its core in WebAssembly by clang and wasm-ld, and holds the module, played by Node with the input of a session gcc's harness keeps, to that harness's picture, sound and state on every tick; holds `base/fix.c`'s square root and `base/rt.c`'s 128-bit product (`__multi3`, which clang calls on wasm32) in WebAssembly to BigInt's (`tests/web/sqrt.mjs`, `tests/web/mul.mjs`); builds it with icons (`--icons`) and holds the page's head, the files beside it and the web manifest to what `web/build` says, and, where Chrome is, serves it on localhost to hold it installable, its service worker giving a new build next and the last one with the server gone (`tests/web/offline.mjs`); then, where Chrome or Chromium is installed, plays the page headless at a phone's size (`web/page.mjs`) and holds it to starting with no error, drawing the picture whole and moving the square for an arrow held, and showing its on-screen controls (`GAME_TOUCH`), the square moved by a finger on the stick; and runs `web/check.mjs`, a game's check of its web build, on the example, on `tests/web/probe.c` (a core every part of it can see, built by `web/build --game` through a core build of its own made for x86-64, which `web/cc` makes for wasm32, again with a web manifest that turns its view by the captured mouse, and with one that gives it on-screen controls, each taken by a finger), on a probe that sounds only for Q, which it must hear in the steps alone, and on three probes broken on purpose, a save never taken back, no sound and an on-screen control that does nothing, which it must fail. `example/feel/check` holds the reports the shells send a DualSense to ds5-native's Rust crate, at the commit `ds5/ds5.sha256` pins, which it fetches from GitHub with its crates into `build/ds5-native` (`DS5_NATIVE` names a checkout to use instead). All of it takes about a minute. `example/feel/sink` plays the Linux shell's DualSense haptics over USB into a stand-in sound card, in a sound server of its own in a sandbox; it needs bwrap, PipeWire, WirePlumber, pipewire-pulse and pactl, and CI runs it in a job of its own. `example/feel/wave` builds `wave.exe`, which tests the Windows shell's haptics and is not in CI: run it on Windows when you change `windows/hap.c`. A pull request needs CI to pass.

Three things CI does not run:

- `tests/bench [frames]` times seven fixed 640 × 360 pictures headless, with `CC` (default `cc`) at a core's `-Os`. It reports median CPU ms per frame for each scene and their sum. It checks every picture against its hash, including one warmup per scene. The clock covers clearing through finishing, leaving out the hashes, model loading, mip generation and building the static shadow levels. The default is 101 measured frames per scene.
- `FLOPLIB_WINE=1 python3 tests/test.py` also runs the model reader's Windows build under Wine. Setting up a Wine prefix can take minutes; `FLOPLIB_WINEPREFIX` names one already set up.
- `tests/models/make.py` makes the test models again, in headless Blender. The models are committed, so only a change to the models needs it.

A shell that changes should also be run by hand, on Linux and on Windows, from a floppy if you have one: the example's keys and pads are listed in the README.

## Write the change

Keep what a game ships freestanding and small. If a change affects the size of the shells, the renderer or a core, say what it costs on the disk in the pull request; the example's build prints its sizes.

If you add a check to a reader or a packer, add a test that fails without it. A change to the data file's format, or to how an executable is packed, goes into the C packer and the Python reference together, and `tests/pack.py` must still pass; a change to a section a maker makes goes into its C and its Python together, and `tests/makers.py` must still pass. A maker in C is held to its Python where Python decides a byte: `pack/maker.h` reads text, white space and numbers as Python does, and a number is worked out in doubles in the Python's order.

Make each commit one change. Write its subject as a short plain sentence, and use its body to say why the change is needed and anything a reader of the diff can't see.
