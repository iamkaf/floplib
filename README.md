# floplib

<p>
  <a href="https://github.com/iamkaf/floplib/actions/workflows/ci.yml"><picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/github/ci/iamkaf/floplib.svg?workflow=ci.yml&amp;branch=main&amp;variant=outline&amp;size=sm&amp;font=geist&amp;mode=dark"><img alt="CI status" src="https://shieldcn.dev/github/ci/iamkaf/floplib.svg?workflow=ci.yml&amp;branch=main&amp;variant=outline&amp;size=sm&amp;font=geist&amp;mode=light"></picture></a>
  <a href="LICENSE"><picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/badge/license-MIT.svg?variant=outline&amp;size=sm&amp;font=geist&amp;mode=dark"><img alt="MIT license" src="https://shieldcn.dev/badge/license-MIT.svg?variant=outline&amp;size=sm&amp;font=geist&amp;mode=light"></picture></a>
  <picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/badge/Disk-1.44_MB_floppy-f59e0b.svg?logo=lu:Save&amp;variant=secondary&amp;mode=dark" /><img alt="Games on one 1.44 MB floppy" src="https://shieldcn.dev/badge/Disk-1.44_MB_floppy-f59e0b.svg?logo=lu:Save&amp;variant=secondary&amp;mode=light" /></picture>
  <picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/badge/Written_in-freestanding_C-a78bfa.svg?logo=lu:Code&amp;variant=secondary&amp;mode=dark" /><img alt="Written in freestanding C" src="https://shieldcn.dev/badge/Written_in-freestanding_C-a78bfa.svg?logo=lu:Code&amp;variant=secondary&amp;mode=light" /></picture>
</p>

An SDK for making whole games that fit on one 1.44 MB floppy disk and run natively from it, on Linux and Windows, and in a browser.

It was drawn out of Pinion, an open-world RPG on a floppy, for Racing Stars, a 3D racing game. Both games are private for now.

## How a floplib game works

A game has three parts:

- **The core** is your game, in freestanding C. It never calls the operating system. Each tick it takes the player's input and returns one picture and one slice of sound. The same inputs always give the same output, from gcc or clang.
- **The shells** come from floplib, one per system. They open the window, play the sound, read the keyboard, mouse and pads, and call your core. A shell is the only code that touches the OS.
- **The data file** holds everything else the game needs: models, pictures, sound and, optionally, the core itself. floplib's packer builds it.

Both executables pack themselves and unpack in memory when run, so the whole game stays small.

## Try the example

You need a POSIX shell, gcc, clang, lld, llvm-objcopy, llvm-objdump and llvm-dlltool. No Python: the build compiles floplib's packer, which is C, with the machine's C compiler and packs everything with it.

```sh
git clone https://github.com/iamkaf/floplib.git
cd floplib
example/build             # makes build/example/EXAMPLE.COM, EXAMPLE.EXE and EXAMPLE.DAT
build/example/EXAMPLE.COM
```

The example is a whole game in one file (`example/core.c`): a square you move around.

| Input | What it does |
|---|---|
| Arrows, WASD or a pad's stick | move the square |
| Space or a pad's A | strike a chime from where the square is, in a small hall, and rumble the pad |
| Enter or a pad's R1 | play a recorded knock from where the square is |
| Escape or Start | quit |

A DualSense, over USB or Bluetooth, shows the rest of what a game can ask of a pad:

- the lightbar shows the square's colour;
- the player lights;
- the left trigger resists and the right one kicks like a gun (X makes both buzz);
- B plays a haptic pulse (over USB through the controller's own sound card, as on a console; as rumble where it has none);
- hold L1 to steer with the gyro;
- the touchpad places the square;
- the battery level shows as bars.

`example/check/check` runs the example's tests. `example/feel/check` compares the shells' DualSense reports, and the haptics sent to its sound card over USB, with [ds5-native](https://github.com/iamkaf/ds5-native)'s, byte for byte, with no controller needed. `example/feel/sink` plays the Linux shell's haptics into a stand-in sound card, in a sound server of its own inside a sandbox (it needs bwrap and PipeWire), and checks what arrives. `example/feel/wave` builds `wave.exe`, which tests the Windows shell's haptics against the machine's own sound cards.

## Make your own game

**1. Write a manifest.** `manifest.h` holds your game's settings, one `#define` per line. `example/manifest.h` has all of them, and `floplib.h` explains each one. Set `GAME_HAPTICS` only if your game plays a haptic waveform: without it, the shells leave out the code that plays one.

```c
#define GAME_NAME     "My Game"      /* the window title */
#define GAME_ID       "mygame"       /* the window class and save folder */
#define GAME_DATA     "MYGAME.DAT"   /* the data file, next to the executables */
#define GAME_SAVE     "MYGAME.SAV"
#define GAME_LINUX    "LINUX.COM"
#define GAME_WINDOWS  "WINDOWS.EXE"
#define GAME_ENV      "MYGAME"       /* prefix for environment settings */
#define GAME_W        640            /* picture size */
#define GAME_H        360
#define GAME_HZ       60             /* ticks per second */
#define GAME_RATE     48000          /* sound */
#define GAME_CHANNELS 2
```

**2. Write the core.** Include your manifest and `floplib.h`, then define the twelve `flop_*` functions the header declares (fourteen for a game drawn at the window's size, below). The main one is `flop_tick`:

```c
int flop_tick(const struct flop_input *in, uint32_t *pixels, int16_t *audio);
```

`in` holds the keyboard, typed text, mouse, wheel and up to four pads, with motion sensors, touch and battery where a pad has them. You write the whole picture into `pixels` and this tick's sound into `audio`. `flop_feel` lets you drive each pad's motors, trigger resistance, lights and haptics. The shell does whatever that pad supports.

The core must not call the OS, allocate memory or read a clock, and may only use floating point you have shown to be bit-exact. Link `base/rt.c` with it: `memset`, `memcpy`, `memmove` and `memcmp`, and for the web (wasm32) the 128-bit product `__int128` needs there.

**A picture at the window's size.** The picture is `GAME_W` by `GAME_H`, scaled to the window. A game that defines `GAME_MAX_W` and `GAME_MAX_H` draws at the window's own size instead, up to those: its tick keeps what it draws, and the shell draws it a band of rows at a time on every core of the machine, through two more functions, `flop_size` and `flop_band`. The renderer then filters images and smooths edges, can blur the picture above and below a sharp band as a lens tilted on a model does (`fr_tilt`, a miniature's look), and `render/ink.h` lays a HUD over the picture smooth at any size. The pictures are the same whatever the threads, so a harness draws them at `GAME_W` by `GAME_H` and hashes them as any game's. A game whose passes read the picture back across its rows (an outline round what was drawn) can draw it whole instead, on one thread, at the window's size (`RD_WHOLE`): a phone's page that fills the screen, whatever its shape. `floplib.h` has the rules, and `render/frame.h` what such a game gives up.

**A game that keeps time to its sound.** A rhythm game judges a press by when the player heard the music, not by the tick that read it, which comes up to a 60th of a second later. A game that sets `GAME_TIME 1` defines one more function, `flop_time`, last in its core's table. Before each tick every shell gives it the frame of the game's own sound the player hears now, past the shell's queue, the system's and, where the system says, the device's; and each key, mouse button, finger and pad button pressed or let go since the last tick, as the frame heard when it happened. Both are whole numbers of frames, kept with a dev build's session and played again, so a replay judges alike. What no shell can see (speakers, a television, a wireless headset) is the game's to calibrate. `base/clock.h` is the shells' clock, and `tests/clock` holds it to made-up sound devices. A game without `GAME_TIME` carries none of it.

**3. Build the executables.** Pin floplib in your repo at one commit, then run its build scripts from your game's root:

```sh
floplib/linux/build   --core "core.o rt.o" manifest.h build   # build/LINUX.COM, from gcc objects
floplib/windows/build --core "core.o rt.o" manifest.h build   # build/WINDOWS.EXE, from clang objects
```

With `--image` instead of `--core`, neither executable contains the core. The data file carries it once, compiled by gcc, and both shells load it from there. Windows then runs exactly the same instructions as Linux, and the core takes space on the disk only once. The shell unpacks the image using its bss as the decoder's scratch; a core whose bss is smaller is given the room it needs past its own, so no core pads its bss for it.

If your game has a master icon at `content/art/icon.png` (the one `pack/icon.c` reads), `windows/build` gives `WINDOWS.EXE` that icon as its resources, at 16, 32, 48 and 256 pixels, each a PNG, which Explorer, a shortcut and the taskbar show. They stay in the packed file, uncompressed, as Windows reads them: a flat icon costs a few KB, a detailed one 40 to 50 (the `.parts` file's `data icon` line). `flop-pack windows ... --icon PNG` does the same for any master of at least 256 pixels.

Each build packs its executable with floplib's packer, `flop-pack` (step 4): `pack/flop-pack`, a shell script, compiles it once with the machine's C compiler (`$CC`, else `cc`) into a cache (`$FLOPLIB_BIN`, else `~/.cache/floplib/bin`) and runs it. Set `FLOP_PACK` to use one you built or downloaded instead.

**A web build.** The same core plays in a browser, from one HTML file that holds it in WebAssembly with the data file: no Emscripten and no C library, only clang and wasm-ld. With `--game`, `web/build` compiles the core with your own core build, the manifest's `GAME_CORE`, run as `GAME_CORE --objects DIR` with `CC` set to `web/cc`, which makes each object for wasm32 (it drops the flags only x86-64 takes); so a core's sources are listed once. Or compile them yourself with the flags `web/build --flags` prints and give it the objects:

```sh
floplib/web/build --game manifest.h build                                            # build/web/index.html
clang $(floplib/web/build --flags) -O2 -include manifest.h -c core.c -o web/core.o   # or by hand: each of the core's files,
floplib/web/build --core "web/core.o web/rt.o ..." manifest.h build                  # then the page
```

The page draws the picture on a canvas scaled by whole screen pixels, portrait or landscape, plays the sound through Web Audio, reads the keyboard, the mouse, the pads (the Gamepad API) and a touch screen, and keeps the save in `localStorage`. It opens from a plain folder or straight from disk. A core may define `flop_touch` (`floplib.h`) to read the fingers itself; without it the first finger is the mouse. Such a core may draw a button that takes the page full screen on a phone, while `flop_touch`'s `full` says a tap could, and set `FLOP_WANT_FULL` when it is tapped. A game played by keys or a pad gets on-screen controls on a phone from one line of its manifest, `GAME_TOUCH`: a stick and buttons the page draws over the picture, each pressing the game's own keys or a pad's buttons and stick, so the core needs nothing more (`#define GAME_TOUCH "stick arrows; button Space 'Jump'; button KeyX"`; `floplib.h` says where each sits, upright and on its side, and how to place one). Fingers on them are theirs and the rest go as before; they show on a phone, and a key or a pad hides them. A timed game (`GAME_TIME`) is given `flop_time` as on the desktop: what is heard by where the sound's worklet is, timed by the context's `getOutputTimestamp`, and each key, button, finger and pad button by its event's own `timeStamp`. A manifest may include the game's own and change its `GAME_W` and `GAME_H`, for a picture stood upright on a phone; a game drawn by the renderer defines `RD_W` and `RD_H` alike, and the renderer draws at that size. With `--icons DIR`, the build takes the game's icons from DIR: the tab's (`favicon-16.png`, `favicon-32.png`) go inside the page, and an iPhone's (`apple-touch-180.png`) and the home screen's (`icon-192.png`, `icon-512.png`, `maskable-512.png`) go beside it, with a `manifest.webmanifest` from which a phone's "Add to home screen" installs the page as an app, where the folder is served. Beside the page, with icons or without, goes `sw.js`, a service worker the page registers where a browser allows one (https, or localhost): it asks the server first for the page and what is beside it, so a new build shows at once, and keeps the last of each, so the game plays offline once visited or installed. Alt+Enter takes the page full screen, as it does the Linux shell's window. A manifest's `GAME_COLOR` (`"#29385d"`) colours the browser's bar and the installed page. With `--credits TEXT`, the game's credits and notices (`pack/credits`) go beside the page as `credits.txt`, and inside it as a comment in its head, so the one file carries them. `node floplib/web/page.mjs build/web/index.html --touch` plays the page in a headless Chrome at a phone's size and times its ticks; it can take a still or a clip, and fingers from a script, and says what Chrome finds in the way of installing a served page (`--install`).

`node floplib/web/check.mjs build/web --needs keys,sound,save --steps save.json` holds a web build to working in a browser: served on localhost and played held, tick by tick, in a headless Chrome, it boots and draws; each device (the keys, the mouse, a finger, a pad, and each on-screen control by a finger) is tried on a copy of the module's memory and taken if the game ends otherwise; the core's sound (or, when every device's try is silent, the steps') comes out of each of the page's three sound paths, rendered and never heard; the steps' save is in the browser's storage after a reload and the core takes it; the page opens with the server gone, installs where it has a manifest, and Alt+Enter takes it full screen. `--needs` says which must pass; the rest are said. `--keep` passes a build that passed before without playing it. A game's landing runs it after its quick check (`land/`'s `check.web`), so a web build cannot break unseen.

**4. Pack the data file.** List your sections in the file your manifest names as `GAME_SECTIONS`, one maker per line. A maker is a program in any language, or a C file the packer compiles. It prints each section as a `TAG SIZE` line followed by its bytes.

The packer is one C program, `flop-pack`. `floplib/pack/flop-pack` builds it and runs it, or download it from a [release](https://github.com/iamkaf/floplib/releases) (Linux, macOS and Windows), or build it yourself. It needs no library beyond C's own:

```sh
cc -O2 floplib/pack/pack.c floplib/pack/heddle.c -o flop-pack     # gcc or clang
cl /O2 floplib\pack\pack.c floplib\pack\heddle.c /Fe:flop-pack.exe  # MSVC
```

Then run it from your game's root:

```sh
./flop-pack                                        # writes build/GAME_DATA
./flop-pack image core.elf core.map build/core     # the CORE section, for --image
./flop-pack linux linked.elf linked.map LINUX.COM  # what linux/build runs, and windows/build its own
```

At run time, the core passes the bytes it gets in `flop_load` to `flop_data_load` (`base/data.c`) and finds each section by its tag. `pack/datafile.py` documents the format.

floplib has five makers of its own, each one C file and C's library:

| Maker | Makes | Build it |
|---|---|---|
| `pack/tunes.c` | TUNE, your music for `sound/synth.c`, from a text of instruments and pieces (`pack/tunes.py` says how it is written) | `cc -O2 floplib/pack/tunes.c -o tunes -lm` |
| `pack/words.c` | WORD, your cast and their lines for `sound/talk.c`, with a table of the lines made by Yapper's phrase compiler, which needs flite and espeak-ng installed (`pack/words.py` says how they are written) | `cc -O2 floplib/pack/words.c floplib/yapper/yapper.c -o words -lm` |
| `pack/sounds.c` | SNDS, your recordings for `sound/sfx.c` and your music for `sound/music.c`, from WAVs (16-bit, mono or stereo, at any rate from 4,000 to 96,000 Hz) and loop sheets, each kept as 8-bit μ-law, 4-bit IMA ADPCM or Opus (coded by `pack/opus.h` at the rate you give it, or at the rates `pack/pick.h` picks to keep it as accurate as a coding you name, in the fewest bytes), with its class, level, priority and pitch spread (`pack/sounds.py` says how they are listed) | `cc -O2 floplib/pack/sounds.c -o sounds` |
| `pack/models.c` | MODL, every model a game draws, as `render/model.h`'s blob: each `.glb` in a folder made into floplib's model format (`FORMAT.md`) by `tools/glb`, which it builds, the textures once in a shared atlas; it needs a POSIX shell, as a game's build does (`tests/test.py` holds it to `glb -t`'s bytes) | `cc -O2 floplib/pack/models.c -o models` |
| `pack/icon.c` | ICON, your game's icon on its window and the taskbar, at 64 and 32 pixels, reduced from one master picture (a square RGBA PNG whose side is a multiple of 64, such as 1024) with its edges' alpha kept clean; your core's `flop_icon` finds them with `base/icon.h`. `windows/build` makes the executable's own icon from the same master (step 3) | `cc -O2 floplib/pack/icon.c -o icon` |

Run from your game's root, each reads its files where the Python says (`content/music/tunes.txt`, `content/words/cast.txt` and `lines.txt`, `content/sounds/sounds.txt`, the models' `content/models/` and the icon's `content/art/icon.png`) or where `--tunes`, `--cast`, `--lines`, `--sounds`, `--models` and `--icon` name them. Put the programs beside your sections file and list them there. MSVC builds them too (`cl /O2 floplib\pack\tunes.c /Fe:tunes.exe`).

A Python packer, `pack/pack`, is the reference, for makers written as Python modules; `pack/image`, `linux/pack.py` and `windows/pack.py` are the references of the core's section and the executables. They compress with liblzma, so their bytes differ from `flop-pack`'s by a few per stream. Build `flop-pack` with `-DHEDDLE_LIBLZMA` and `-llzma` and it makes the Python's bytes exactly.

**A game with no Python** builds as the example does (`example/build`): a shell script that compiles the core, runs `linux/build` and `windows/build`, and runs `pack/flop-pack` on sections whose makers are programs or C files, never Python modules. With `--image`, the core's section is `flop-pack image`, run by the command the manifest names as `GAME_CORE`. Python is then only for floplib's own tests, as their reference.

**Credits and notices.** Some of what a game ships asks for its notice to go with it: floplib's, Heddle's and ds5-native's MIT licences in every game, and libopus's BSD licence, Noto Serif's font licence and Yapper's in a game that ships `sound/opus.c`, `render/ink.c` or `sound/talk.c`. `pack/credits` puts them after your own credits, read from the files floplib holds, as one plain text file for the floppy, beside the executables:

```sh
floplib/pack/credits content/credits.txt opus > build/disk/CREDITS.TXT   # opus, ink, yapper: the parts you ship
```

Your own credits name the music, sounds, fonts and models the game ships with what their licences ask, such as an author, a title, a link and the licence's link. The web build takes the same file (`--credits`, below).

**5. Add a check (optional).** floplib's check runs your game's tests and remembers each result by the files it read, so only what a change touches runs again. A headless harness of the core plays scripted input and hashes every tick, and recorded play sessions can be replayed on new code. `check/README.md` shows how to set it up, and `example/check/` is a working one.

## Drawing less, and counting it

A picture drawn at the window's size spends most of its time in its bands, and most of that reading textures for pixels that something nearer covers later. These change no pixel:

- **Count instructions first, then time.** A build's instructions are the same run after run, even on a busy machine, so they compare two builds exactly, where a clock needs a quiet machine and many runs. `check/harness`'s bench (`-b`) gives each tick's instructions and time, the tick and its bands together, on one thread. For a picture drawn on threads, open `check/harness/kit.h`'s `flop_counter_open` on each thread that calls `flop_band`, read `flop_instructions` before and after each call, and keep each stage's sum and its busiest thread's: the picture waits for the busiest. Instructions miss what costs time without costing instructions, a branch guessed wrong or memory far off, so code with fewer branches gains more on the clock than in instructions. Confirm on the clock what instructions show before you keep it.
- **Draw the world nearest first.** The depth test throws a hidden pixel away before its texture is read, but only if what hides it was drawn first. A game whose world is one model, drawn first after `fr_clear`, sets `md_near_first` (`render/model.h`). A world of several models (chunks) takes `from = fr_kept()` right after `fr_clear`, draws them all, then calls `dr_near_first(from)` (`render/draw.h`). Draw bodies, decals and particles after the world, in their own order. Ties between faces in one plane still go to the face kept first, so the picture is the same to the pixel.
- **Leave out what cannot be seen.** `md_far` drops a model too small to matter before any vertex is placed, and `md_draw` drops one whose box lies wholly beyond a side of the view (behind the eye or off an edge) the same way, so a world split into models, each its own chunk, pays a few sums for each chunk out of view. Leaving out saves the tick's transforms; nearest first saves the bands' pixels. A game whose tick is cheap and whose bands are dear needs only the second.

## What is in this repository

| Path | What it is |
|---|---|
| `floplib.h` | The contract between a core and a shell. Start here. |
| `linux/` | The Linux shell: a static x86-64 program with no C library. It talks to X11 and PulseAudio directly, reads pads through evdev, and reads a DualSense through hidraw. Over USB, a DualSense's haptics go to its own sound card (`hap.c`). |
| `web/` | The web shell: the core in WebAssembly and a page (`shell.html`) with a canvas, Web Audio, the keyboard, the mouse, the Gamepad API, touch and `localStorage`, in one HTML file (`build`, with `cc` for a core's own build); `page.mjs` plays a page in a headless Chrome, `check.mjs` holds a game's web build to working there (`chrome.mjs` starts the browser for both). |
| `windows/` | The Windows shell: Win32, waveOut, XInput, and a DualSense through HID, its haptics over USB going to its own sound card (`hap.c`). It is cross-built on Linux with clang and lld-link. |
| `render/` | A software 3D renderer: textured, lit and fogged polygons, terrain, sky and shadows. Your game configures it in its own `render-game.h`, and `render/game.h` lists the options. With `RD_ROLL` in its manifest the view rolls, for a game that flies. `particle.h` draws fire, smoke, sparks, debris and trails from a pool the game keeps outside its state. `text.c` is a 5×7 font, drawn at any scale with a shadow, and `ink.c` the HUD of a game drawn at the window's size, smooth at any size: boxes, lines and that font's words; and finer, in sixteenths of its unit, hairline rules, rings, filled and stroked paths of curves, and words in an outline font (Noto Serif, or the game's own named by `RD_INK_FONT`, made into a table by `tools/inkfont`). |
| `base/` | Helpers for the core: fixed-point maths, SSE2, data-file sections, loading a core from the data file, the loading picture, the game's icon for `flop_icon` (`icon.h`), the save in its two slots, the same on every shell and the web (`save.h`: a write never costs the save before it), key tables, the DualSense, and the feel of a blow (`jolt.h`: a hit-stop, a slow motion, a shaken view, and a pad's thumps as a haptic waveform or as rumble). |
| `sound/` | Sound for the core, in integers, the same from gcc and clang. `synth.c` plays pieces of music on instruments of FM and filtered waves, with an echo, in stereo; a piece's channels can be layered and eased in and out (`sy_layers`). `talk.c` says a cast's lines in [Yapper](https://github.com/tyrannyme/yapper)'s voices, one at a time, and tells the game who is speaking and how far they have got, for a card of their words. `place.h` places a sound in 3D for an ear that moves: each side's share, the air's low-pass that darkens it with distance and behind the ear, the Doppler shift and the time it takes to arrive. `sfx.c` plays effects, many at once, placed by `place.h`: recipes of layered tones, filtered noise and FM, and recordings (`pack/sounds.c`), each resampled to the game's rate at a pitch of its own, one-shot or looping; a voice's priority keeps what matters from being stolen, each class has its level, and a room's echo, a muffle, scattered one-shots over a bed and a limiter come with it. It allocates nothing. `opus.c` decodes Opus, by [libopus](https://github.com/xiph/opus)'s CELT layer in fixed point (`opus/`, about 31 KB packed), for recordings in a third of the bytes of μ-law or ADPCM, or less (`SFX_OPUS`), and for `music.c`, which plays pieces of layers on one clock, each round its own loop, faded in and out by the game (a combat loop's drums as a fight heats up), crossfaded from piece to piece, at a rate of their own. |
| `model/` | `flm.c`, which reads models into the core: nodes, sockets, colliders, meshes, materials, textures, animations and skins; and `clip.c`, which plays a model's clips, looping or holding, faded one into the next. `render/model.c` draws them with the renderer, at rest or posed by a clip (`MD_POSED`): rigid parts on hinges, or a mesh on a skin, each vertex weighed between up to four joints, so a character walks; and casts their shadows; with `md_mipmap` their textures are mipmapped, so a face far off is not noise (and with `dr_img_aniso`, at a slant, taken along the slant from finer levels, so a floor far off keeps its pattern and is not streaks), with `md_normals` each pixel keeps its face's normal, for a game that lights the picture itself after it is drawn, and with `md_colour_light` a light baked into their vertices' colours (an ambient occlusion, darker in corners and under what overhangs) scales their light. Many copies of shared parts take colours of their own: `md_recolour` makes a set once (a material's own colour, or a swap of its texture's colours: a club's kit, a venue's seats), and `md_colours` picks one for each draw, for a lookup a face; `md_attach` places a part on a posed body's node (hair on a head). |
| `tools/loud/` | The sound standard (`standard.txt`): a class for each kind of sound, its loudness and its ceilings on peak and harshness, and the meter that holds a sound to it by BS.1770 (`loud.h` for a game's harness, `loud.c` on a WAV). It builds with one `cc` line. |
| `tools/glb/` | `glb.c`, which converts glTF binaries (`.glb`) to floplib's model format (`FORMAT.md`). It builds with one `cc` line. `build OUT` builds it into `OUT`, and again only when its sources change, by their bytes and not their times (a pinned copy keeps floplib's times): what a game's model maker runs before it imports. |
| `pack/` | The packer, in C (`pack.c`, which `flop-pack` builds and runs): the data file, the core's section and the shells' executables (`exe.c`), with a Python version of each used as a byte-for-byte reference. `tunes.c` makes a game's music (TUNE) from a text of instruments and pieces, `words.c` its cast and lines (WORD), with Yapper's phrase compiler, `sounds.c` its recordings (SNDS) from WAVs, and `icon.c` its icon (ICON) from one master picture, with `icon.h`, which also gives the Windows executable its icon; `tunes.py`, `words.py`, `sounds.py` and `icon.py` are their references, and the Python packer runs the C ones when the C packer packs. |
| `dev/` | The dev build, which never ships: a shell with the core linked in that keeps every session it plays by its inputs (`keep.c`), and Tab, or both sticks pressed on a pad (L3 and R3), to mark a moment with words for whoever reads them next, kept with the picture (`mark.c`): Enter or A keeps it, Escape or B drops it. `build` makes it from a game's core objects; `check/replay/replay marks` lists the marks, and `replay show` plays a session again to a mark's tick. |
| `check/` | The test runner, its result cache, the headless harness and session replay. |
| `land/` | The landing tool: a lane's branch merged onto main in seconds, main's quick check after it, a landing that turns main red backed out by itself, the full check and a tour after on a green main, and the checks sent to a Windows machine's WSL when it has room. A game sets it up in its `tools/land/land.toml`; `land/README.md` says how. |
| `opus/` | [libopus](https://github.com/xiph/opus)'s CELT layer, fixed point, which `sound/opus.c` decodes with and `pack/opus.h` codes with. It is pinned in `opus/opus.sha256`, and `opus/pin` updates it. |
| `heddle/` | [Heddle](https://github.com/iamkaf/heddle), the code filter and LZMA codec that compress the executables and the core. It is pinned in `heddle/heddle.sha256`, and `heddle/pin` updates it. |
| `ds5/` | [ds5-native](https://github.com/iamkaf/ds5-native)'s DualSense protocol in freestanding C. It is pinned in `ds5/ds5.sha256`, and `ds5/pin` updates it. |
| `yapper/` | [Yapper](https://github.com/tyrannyme/yapper), a tiny speech synthesizer in freestanding C, for a game whose people talk: `yapper.c` (drop, its smallest size, about 9 KB) goes in the core, or the files of `puddle/` (its next size, about 64 KB, a clearer voice that reads English properly, with the same calls), or those of `pond/` (its third size, about 520 KB, which sounds like a person, with puddle's reader; each speaker in `pond/voices/` that a game defines the flag of adds about 450 KB more), and its phrase compiler (`cli.c`, `compile.c`, `pitch.c`) runs in the game's build to say known lines better. It speaks at 44.1 kHz, so a game at another rate resamples it. It is pinned in `yapper/yapper.sha256`, and `yapper/pin` updates it. |
| `example/` | The example game and its checks. |
| `tests/` | Tests for the models, the packer, the renderer, the sound and the marks. Run `python3 tests/test.py`, `python3 tests/pack.py` and `python3 tests/makers.py`. |

## Contributing and security

Read [CONTRIBUTING.md](CONTRIBUTING.md) before you open a pull request: it has the checks CI runs and what they need. Report a suspected vulnerability privately, as [SECURITY.md](SECURITY.md) describes, not in a public issue.

## License

floplib is under the MIT license, in [LICENSE](LICENSE). [NOTICE](NOTICE) lists the code of other projects it carries:

- `heddle/` is [Heddle](https://github.com/iamkaf/heddle), under the MIT license ([heddle/LICENSE](heddle/LICENSE)). Its `lzma/` is from the LZMA SDK 9.20 by Igor Pavlov, in the public domain ([heddle/lzma/LICENSE](heddle/lzma/LICENSE)).
- `ds5/` is from [ds5-native](https://github.com/iamkaf/ds5-native), under the MIT license ([ds5/LICENSE](ds5/LICENSE)).
- `yapper/` is [Yapper](https://github.com/tyrannyme/yapper) 2.0.1's three smallest sizes, drop, puddle and pond with pond's speakers, and its phrase compiler, under the MIT license ([yapper/LICENSE](yapper/LICENSE)); puddle and pond hold data from the works [yapper/NOTICE](yapper/NOTICE) names, under their own licenses.
- `opus/` is [libopus](https://github.com/xiph/opus)'s CELT layer, under the BSD license ([opus/COPYING](opus/COPYING)); a game that ships `sound/opus.c` carries that notice with its documentation, as `pack/credits` puts it.
- `tools/glb/stb_image.h` is [stb_image](https://github.com/nothings/stb) v2.34 by Sean Barrett, in the public domain or under the MIT license, as its own text says.
