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

**A picture at the window's size.** The picture is `GAME_W` by `GAME_H`, scaled to the window. A game that defines `GAME_MAX_W` and `GAME_MAX_H` draws at the window's own size instead, up to those:

- its tick keeps what it draws, and the shell draws it a band of rows at a time on every core, through two more functions, `flop_size` and `flop_band`;
- the renderer filters images and smooths edges, and can blur the picture above and below a sharp band, a miniature's look (`fr_tilt`);
- `render/ink.h` lays a HUD over the picture, smooth at any size, and `render/ux.h` holds what a HUD and its menus do, for a look of the game's own;
- the pictures are the same whatever the threads, so a harness draws them at `GAME_W` by `GAME_H` and hashes them as any game's.

A game whose passes read the picture back across its rows (an outline round what was drawn) can draw it whole instead, on one thread, at the window's size (`RD_WHOLE`), such as a phone's page that fills the screen. `floplib.h` has the rules, and `render/frame.h` what such a game gives up.

**A game that keeps time to its sound.** A rhythm game judges a press by when the player heard the music, not by the tick that read it, which comes up to a 60th of a second later. A game that sets `GAME_TIME 1` defines one more function, `flop_time`, last in its core's table. Before each tick every shell gives it the frame of the game's own sound the player hears now, past the shell's queue, the system's and, where the system says, the device's; and each key, mouse button, finger and pad button pressed or let go since the last tick, as the frame heard when it happened. Both are whole numbers of frames, kept with a dev build's session and played again, so a replay judges alike. What no shell can see (speakers, a television, a wireless headset) is the game's to calibrate. `base/clock.h` is the shells' clock, and `tests/clock` holds it to made-up sound devices. A game without `GAME_TIME` carries none of it.

**A game as loud as the others.** `GAME_GAIN` in the manifest is the decibels every shell turns the core's sound by on its way out (`base/gain.h`), so one game plays as loud as the next and a player going between them never reaches for the volume knob. The core's samples and every hash over them stay the same. `tools/loud/mix SCRIPT TICKS`, run from your game's root after its build, plays a script of play headless, measures the mix as a player hears it and holds it to the sound standard's mix class, -24 LUFS within 1.5 LU and its peak under -3 dBFS; `--title SECS` holds the game's first screen, left alone, to the same; when it fails it says the `GAME_GAIN` that puts it there. Put it in your game's check, and the loudness cannot drift.

**3. Build the executables.** Pin floplib in your repo at one commit, then run its build scripts from your game's root:

```sh
floplib/linux/build   --core "core.o rt.o" manifest.h build   # build/LINUX.COM, from gcc objects
floplib/windows/build --core "core.o rt.o" manifest.h build   # build/WINDOWS.EXE, from clang objects
```

With `--image` instead of `--core`, neither executable contains the core. The data file carries it once, compiled by gcc, and both shells load it from there. Windows then runs exactly the same instructions as Linux, and the core takes space on the disk only once. The shell unpacks the image using its bss as the decoder's scratch; a core whose bss is smaller is given the room it needs past its own, so no core pads its bss for it.

If your game has a master icon at `content/art/icon.png` (the one `pack/icon.c` reads), `windows/build` gives `WINDOWS.EXE` that icon as its resources, at 16, 32, 48 and 256 pixels, each a PNG, which Explorer, a shortcut and the taskbar show. They stay in the packed file, uncompressed, as Windows reads them: a flat icon costs a few KB, a detailed one 40 to 50 (the `.parts` file's `data icon` line). `flop-pack windows ... --icon PNG` does the same for any master of at least 256 pixels. Where a render blurs at 16 pixels, draw that one by hand, 16 by 16, as `content/art/icon-16.png` beside the master: it is used as drawn.

Each build packs its executable with floplib's packer, `flop-pack` (step 4): `pack/flop-pack`, a shell script, compiles it once with the machine's C compiler (`$CC`, else `cc`) into a cache (`$FLOPLIB_BIN`, else `~/.cache/floplib/bin`) and runs it. Set `FLOP_PACK` to use one you built or downloaded instead.

**A web build.** The same core plays in a browser, from one HTML file that holds it in WebAssembly with the data file: no Emscripten and no C library, only clang and wasm-ld. With `--game`, `web/build` compiles the core with your own core build (the manifest's `GAME_CORE`, run as `GAME_CORE --objects DIR` with `CC` set to `web/cc`, which makes each object for wasm32), so a core's sources are listed once. Or compile them yourself with the flags `web/build --flags` prints and give it the objects:

```sh
floplib/web/build --game manifest.h build                                            # build/web/index.html
clang $(floplib/web/build --flags) -O2 -include manifest.h -c core.c -o web/core.o   # or by hand: each of the core's files,
floplib/web/build --core "web/core.o web/rt.o ..." manifest.h build                  # then the page
```

The page:

- fills the page with the picture, portrait or landscape, by whole screen pixels where they fill it, and by a fraction with every pixel still alike, and plays the sound through Web Audio;
- reads the keyboard, the mouse, pads (the Gamepad API) and a touch screen; without `flop_touch` (`floplib.h`) the first finger is the mouse;
- keeps the save in `localStorage`, and opens from a plain folder or straight from disk;
- goes full screen on Alt+Enter, or when a core that defines `flop_touch` sets `FLOP_WANT_FULL` (a button it draws on a phone);
- gives a game played by keys or a pad on-screen controls on a phone from one manifest line, `GAME_TOUCH` (`"stick arrows; button Space 'Jump'; button KeyX"`): a stick and buttons drawn over the picture that press the game's own keys or a pad's, shown on a phone and hidden by a key or a pad; `floplib.h` says how to place them;
- gives a timed game (`GAME_TIME`) `flop_time` as on the desktop, from the audio context's output timestamp and each event's own `timeStamp`;
- tells the page that holds it what the player has done, for a core that defines `flop_goal` (below).

**Goals, for a page that holds the game.** A core can name what its player has done, and a page with the game in a frame can do something about it. `flop_goal` returns a goal's name once it is reached, and 0 until then:

```c
const char *flop_goal(void) { return level > 3 ? "third-level" : 0; }
```

The web page calls it after each tick and posts each name once to its parent, `{ flop: "goal", game: GAME_ID, goal: "third-level" }`:

```js
addEventListener("message", e => {
  if (e.source === frame.contentWindow && e.data?.flop === "goal") reached(e.data.game, e.data.goal);
});
```

The Linux and Windows builds never call it, and leave it out. `floplib.h` has the rules.

A manifest may include the game's own and change `GAME_W` and `GAME_H` (and `RD_W` and `RD_H`, for a game drawn by the renderer), for a picture stood upright on a phone. `GAME_COLOR` (`"#29385d"`) colours the browser's bar and the installed page. Beside the page goes:

- `sw.js`, a service worker (where the browser allows one: https or localhost) that asks the server first, so a new build shows at once, and keeps the last copy, so the game plays offline once visited;
- with `--icons DIR`, the game's icons: the tab's (`favicon-16.png`, `favicon-32.png`) inside the page, and an iPhone's (`apple-touch-180.png`) and the home screen's (`icon-192.png`, `icon-512.png`, `maskable-512.png`) beside it, with a `manifest.webmanifest` so a phone can install the page as an app;
- with `--credits TEXT`, the game's credits and notices (`pack/credits`) as `credits.txt`, and inside the page as a comment in its head.

`node floplib/web/page.mjs build/web/index.html --touch` plays the page in a headless Chrome at a phone's size and times its ticks; it can take a still or a clip, play fingers from a script, and say what stops a served page installing (`--install`).

`web/build --game --gpu` makes a page that draws a 3D game on the GPU, at the game's own size and as the core draws it. The renderer fills most of a 3D tick's time, so a web build needn't: the core keeps each frame as a list of triangles, lit and fogged (`render/list.h`, `RD_LIST`), and `web/gpu.js` draws them in WebGL2 by the renderer's own rules, down to its depth, its texels and its smaller images. Everything the game decides runs as ever, so its saves and sessions are the same. A browser without WebGL2, or that runs it on the processor, plays the same page drawn by the core. It is for a game that draws with floplib's renderer and its clean finish (`RD_CLEAN`); a game that makes an image again in place says so with `dr_img_changed`, and what it lays over a whole frame (shadows on the floor, a glow, fog on a pane, a hole through to another place, coloured lamps, a colour grade, a sheet of liquid, a fade, the last picture over the next) it does with `render/pass.h`'s calls, which are drawn either way; a loop of its own over the picture's buffers would be missing, but for a sky it draws itself, pixel by pixel, after the world. The sun's shadows are drawn either way too: what stands in place (`shadow.h`), what moves (`cast.h`) and what a part lays itself (`dr_decal`). `tex.h`'s materials are too, from the tiles `tex_make` made. A frame with a town's shadows, a painted card's, or a part's own by `sh_area` is drawn by the core. A picture of the window's size (`GAME_MAX_W`) is drawn at that size, its images filtered, its edges smoothed, its smoke, its paint (`decal.h`) and its tilt-shift as in the core; what the game does to the world by a job of its own it says to the list instead, in a listed frame: points behind everything, a veil over all that is drawn, a ring that bends the picture, the last picture fading into this one (`fr_list_far`, `fr_list_veil`, `fr_list_bend` and `fr_list_fade`), or, over the finished picture, as a shader of its own (`fr_paint`). What a game draws over the finished picture says how much of it shows through (`fr_keep`, `fr_mix`). Hold it with `web/check.mjs --needs gpu`, which compares the two pictures over a few steps, and a whole game with `web/tape.mjs`, over a recorded play or a session a dev build kept. A floppy's build carries none of it.

`node floplib/web/check.mjs build/web --needs keys,sound,save --steps save.json` holds a web build to working in a browser. It serves the page on localhost and plays it tick by tick in a headless Chrome, and checks that:

- it boots and draws;
- each device (keys, mouse, a finger, a pad, each on-screen control) changes the game, tried on a copy of the module's memory;
- the core's sound comes out of each of the page's three sound paths, rendered and never heard;
- the steps' save survives a reload and the core takes it back;
- it opens with the server gone, installs where it has a manifest, and goes full screen on Alt+Enter;
- a page built with `--gpu` shows the picture the core draws, and plays alike.

`--needs` says which must pass; the rest are reported, but the GPU's picture, the longest of them, is played only when it is asked for. Asked for alone (`--needs gpu`) it is all that is played, so a game can run it beside the rest. `--times` says how long each part took. `--keep` passes a build that passed before without playing it. A game runs it after its quick check.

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
| `pack/sounds.c` | SNDS, your recordings for `sound/sfx.c` and your music for `sound/music.c`, from WAVs (16-bit, mono or stereo, at any rate from 4,000 to 96,000 Hz) and loop sheets, each kept as 8-bit μ-law, 4-bit IMA ADPCM or Opus (coded by `pack/opus.h` at the rate you give it, or at the rates `pack/pick.h` picks to keep it as accurate as a coding you name, in the fewest bytes), or a piece of a [Tine](https://github.com/iamkaf/tine) bank, with its class, level, priority and pitch spread (`pack/sounds.py` says how they are listed) | `cc -O2 floplib/pack/sounds.c -o sounds` |
| `pack/models.c` | MODL, every model a game draws, as `render/model.h`'s blob: each `.glb` in a folder made into floplib's model format (`FORMAT.md`) by `tools/glb`, which it builds, the textures once in a shared atlas; it needs a POSIX shell, as a game's build does (`tests/test.py` holds it to `glb -t`'s bytes) | `cc -O2 floplib/pack/models.c -o models` |
| `pack/icon.c` | ICON, your game's icon on its window and the taskbar, at 64 and 32 pixels, reduced from one master picture (a square RGBA PNG whose side is a multiple of 64, such as 1024) with its edges' alpha kept clean; your core's `flop_icon` finds them with `base/icon.h`. `windows/build` makes the executable's own icon from the same master (step 3) | `cc -O2 floplib/pack/icon.c -o icon` |

Run from your game's root, each reads its files where the Python says (`content/music/tunes.txt`, `content/words/cast.txt` and `lines.txt`, `content/sounds/sounds.txt`, the models' `content/models/` and the icon's `content/art/icon.png`) or where `--tunes`, `--cast`, `--lines`, `--sounds`, `--models` and `--icon` name them. Put the programs beside your sections file and list them there. MSVC builds them too (`cl /O2 floplib\pack\tunes.c /Fe:tunes.exe`).

A Python packer, `pack/pack`, is the reference, for makers written as Python modules; `pack/image`, `linux/pack.py` and `windows/pack.py` are the references of the core's section and the executables. They compress with liblzma, so their bytes differ from `flop-pack`'s by a few per stream. Build `flop-pack` with `-DHEDDLE_LIBLZMA` and `-llzma` and it makes the Python's bytes exactly.

**A game with no Python** builds as the example does (`example/build`): a shell script that compiles the core, runs `linux/build` and `windows/build`, and runs `pack/flop-pack` on sections whose makers are programs or C files, never Python modules. With `--image`, the core's section is `flop-pack image`, run by the command the manifest names as `GAME_CORE`. Python is then only for floplib's own tests, as their reference.

**Credits and notices.** Some of what a game ships asks for its notice to go with it: floplib's, Heddle's and ds5-native's MIT licences in every game, and libopus's BSD licence, Noto Serif's font licence, Yapper's and Tine's in a game that ships `sound/opus.c`, `render/ink.c`, `sound/talk.c` or `sound/tine.c`. `pack/credits` puts them after your own credits, read from the files floplib holds, as one plain text file for the floppy, beside the executables:

```sh
floplib/pack/credits content/credits.txt opus > build/disk/CREDITS.TXT   # opus, ink, yapper, tine: the parts you ship
```

Your own credits name the music, sounds, fonts and models the game ships with what their licences ask, such as an author, a title, a link and the licence's link. The web build takes the same file (`--credits`, above). If you hold the copyright of floplib, Heddle, ds5-native and Tine, or have their holder's leave, `--others` before the file leaves those four's notices out; everybody else's stay.

**5. Add a check (optional).** floplib's check runs your game's tests and remembers each result by the files it read, so only what a change touches runs again. A headless harness of the core plays scripted input and hashes every tick, and recorded play sessions can be replayed on new code. `check/README.md` shows how to set it up, and `example/check/` is a working one. `check/shipped.py WORDS PATH...` looks through what you ship, a floppy's image or a web build, for words that must not be in it (a codename, a path of your machine), with every packed part of it opened.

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
| `web/` | The web shell: the core in WebAssembly and a page (`shell.html`) with a canvas, Web Audio, the keyboard, the mouse, the Gamepad API, a DualSense by WebHID where the browser grants it (the native shells' own reports, from `base/ds5.c`), touch and `localStorage`, in one HTML file (`build`, with `cc` for a core's own build; `--gpu`, with `cc-gpu`, draws with `gpu.js`); `page.mjs` plays a page in a headless Chrome, `check.mjs` holds a game's web build to working there, and `tape.mjs` its GPU picture to the core's over a recorded play (`chrome.mjs` starts the browser for all three). |
| `windows/` | The Windows shell: Win32, waveOut, XInput, and a DualSense through HID, its haptics over USB going to its own sound card (`hap.c`). It is cross-built on Linux with clang and lld-link. |
| `render/` | A software 3D renderer: textured, lit and fogged polygons, terrain, sky and shadows, configured in a game's own `render-game.h` (`render/game.h` lists the options; `RD_ROLL` rolls the view, for a game that flies). `particle.h` draws fire, smoke, sparks, debris and trails from a table in your core. `fx.h` plays whole effects made as files and compiled by `tools/fx`, in colours of their own: emitters on a schedule, on a mount that moves, in integers and counted in ticks (about 4.5 KB packed beside `particle.c`, which it draws with; nothing in a core that does not call it). `text.c` is a 5×7 font at any scale. `ink.c` is a game's HUD: boxes, lines, rings, curved paths and words in an outline font (Noto Serif, or the game's own via `RD_INK_FONT` and `tools/inkfont`, and more faces beside it, `ink_use`), smooth at any size, at the window's size in a sized game and on its picture in a game of one size (`ink_onto`). `ux.h` is how an interface works, and nothing of how it looks: which button to show for the device in hand (`ux_button`), a line of prompts, a meter that eases and trails, a wipe's timing, words in rows, a stretched frame. The game draws all of it in functions of its own, so no two games need look alike (under 2 KB packed if a game uses every part, and 0.7 KB more for `ux_sign`, which draws a button's sign plainly; what it doesn't call costs nothing). |
| `base/` | Helpers for the core: fixed-point maths, SSE2, data-file sections, loading a core from the data file, the loading picture, the game's icon (`icon.h`), key tables, the DualSense, the save in two slots, the same on every shell and the web (`save.h`), the feel of a blow (`jolt.h`: hit-stop, slow motion, a shaken view and a pad's thumps), and what the player last used, the keys or which pad, with its buttons' names, for the prompts (`hand.h`), which the shells hide the mouse's pointer by (`pointer.h`). |
| `sound/` | Sound for the core, in integers, the same from gcc and clang, allocating nothing:<br>`synth.c` plays music on FM and filtered-wave instruments, with echo and layered channels (`sy_layers`);<br>`talk.c` says a cast's lines in [Yapper](https://github.com/tyrannyme/yapper)'s voices and tells the game who speaks and how far they've got;<br>`place.h` places a sound in 3D for a moving ear: panning, distance low-pass, Doppler and delay;<br>`sfx.c` plays many effects at once, placed by `place.h`: tone, noise and FM recipes and recordings (`pack/sounds.c`), with pitch, priorities, class levels, a room's echo, a muffle, scattered one-shots and a limiter;<br>`opus.c` decodes Opus with [libopus](https://github.com/xiph/opus)'s CELT layer in fixed point (about 31 KB packed), for recordings in a third of the bytes or less (`SFX_OPUS`);<br>`tine.c` renders [Tine](https://github.com/iamkaf/tine)'s music, a score of a few kilobytes a minute, as the game runs, a slice of work a tick that is counted, never timed (`MU_TINE`; a web page has a worker do the slices, with the same result), and `music.c` plays a piece as soon as its start is rendered;<br>`music.c` plays pieces of layers on one clock, each looping on its own, faded in and out by the game, crossfaded from piece to piece, and a sting played once over the music (`mu_over`). |
| `model/` | `flm.c` reads models into the core: nodes, sockets, colliders, meshes, materials, textures, animations and skins; `clip.c` plays their clips, looping or holding, faded one into the next. `render/model.c` draws them, at rest or posed (`MD_POSED`: rigid parts on hinges, or a mesh on a skin of up to four joints a vertex), and casts their shadows. Options: `md_mipmap` (and `dr_img_aniso` for slanted faces), `md_normals` for a game that lights the picture itself, `md_colour_light` for light baked into vertex colours, `md_recolour` and `md_colours` for many copies of a part in colours of their own (a club's kit), `md_attach` to place a part on a posed body's node, `md_spin` to turn a node of a pose about its own axis (a head after something), and `md_wear` for a face worn of the many a model keeps (its `eyes_`, `mouth_` and `ears_` nodes). |
| `tools/loud/` | The sound standard (`standard.txt`): a class for each kind of sound, and the whole mix, its loudness and its ceilings on peak and harshness, and the meter that holds a sound to it by BS.1770 (`loud.h` for a game's harness, `loud.c` on a WAV). It builds with one `cc` line. `mix` holds a game's mix to it, played headless at the game's gain (`GAME_GAIN`). |
| `tools/glb/` | `glb.c`, which converts glTF binaries (`.glb`) to floplib's model format (`FORMAT.md`). It builds with one `cc` line. `build OUT` builds it into `OUT`, and again only when its sources change, by their bytes and not their times (a pinned copy keeps floplib's times): what a game's model maker runs before it imports. |
| `tools/fx/` | `fx.c`, which compiles effects files (`SET.fx.json`, fire, smoke, sparks and trails as a table) to the packed rows `FORMAT.md` describes ("Effects") and `render/fx.h` plays, and names their numbers in a header for your core. It refuses a wrong file with the line and what is wrong. It builds with one `cc` line; `build OUT` is as `tools/glb/`'s. |
| `pack/` | The packer, in C (`pack.c`, which `flop-pack` builds and runs): the data file, the core's section and the shells' executables (`exe.c`), with a Python version of each used as a byte-for-byte reference. `tunes.c` makes a game's music (TUNE) from a text of instruments and pieces, `words.c` its cast and lines (WORD), with Yapper's phrase compiler, `sounds.c` its recordings (SNDS) from WAVs, and `icon.c` its icon (ICON) from one master picture, with `icon.h`, which also gives the Windows executable its icon; `tunes.py`, `words.py`, `sounds.py` and `icon.py` are their references, and the Python packer runs the C ones when the C packer packs. |
| `dev/` | The dev build, which never ships: a shell with the core linked in that keeps every session it plays (`keep.c`), and marks a moment with words for whoever reads them next, kept with the picture (`mark.c`: Tab, or L3 and R3 together on a pad, opens a note of any length; Enter or A keeps it, Shift and Enter begins a new line, Escape or B discards it). `play` makes what a person plays, and nothing that ships, from the game's own `game/core/build` and `game/pack/build`, each doing only what an edit changed, and starts it; `build` makes the program alone from a game's core objects; `check/replay/replay marks` lists the marks, and `replay show` plays a session to a mark's tick. |
| `check/` | The test runner, its result cache, the headless harness and session replay. |
| `opus/` | [libopus](https://github.com/xiph/opus)'s CELT layer, fixed point, which `sound/opus.c` decodes with and `pack/opus.h` codes with. It is pinned in `opus/opus.sha256`, and `opus/pin` updates it. |
| `tine/` | [Tine](https://github.com/iamkaf/tine)'s decoder, which `sound/tine.c` renders a game's music with. It is pinned in `tine/tine.sha256`, and `tine/pin` updates it. |
| `heddle/` | [Heddle](https://github.com/iamkaf/heddle), the code filter and LZMA codec that compress the executables and the core. It is pinned in `heddle/heddle.sha256`, and `heddle/pin` updates it. |
| `locket/` | [Locket](https://github.com/iamkaf/locket), which makes the floppy: a folder in, a verified 1.44 MB FAT12 image out. A game's build compiles its one command (`main.c` and `locket.c`); none of it ships. It is pinned in `locket/locket.sha256`, and `locket/pin` updates it. |
| `ds5/` | [ds5-native](https://github.com/iamkaf/ds5-native)'s DualSense protocol in freestanding C. It is pinned in `ds5/ds5.sha256`, and `ds5/pin` updates it. |
| `yapper/` | [Yapper](https://github.com/tyrannyme/yapper), a tiny speech synthesizer in freestanding C, in three sizes with the same calls: drop (`yapper.c`, about 9 KB), puddle (`puddle/`, about 64 KB, clearer, reads English properly) and pond (`pond/`, about 520 KB, sounds like a person; each speaker in `pond/voices/` adds about 450 KB). Its phrase compiler (`cli.c`, `compile.c`, `pitch.c`) runs in the game's build to say known lines better. It speaks at 44.1 kHz. Pinned in `yapper/yapper.sha256`; `yapper/pin` updates it. |
| `example/` | The example game and its checks. `ui/` is one screen in three looks with nothing in common, on `render/ux.h`: `core.c` is how it works, and each look a file of its own (`example/ui/build`). |
| `tests/` | Tests for the models, the packer, the renderer, the sound and the marks. Run `python3 tests/test.py`, `python3 tests/pack.py` and `python3 tests/makers.py`. |

## Contributing and security

Read [CONTRIBUTING.md](CONTRIBUTING.md) before you open a pull request: it has the checks CI runs and what they need. Report a suspected vulnerability privately, as [SECURITY.md](SECURITY.md) describes, not in a public issue.

## License

floplib is under the MIT license, in [LICENSE](LICENSE). [NOTICE](NOTICE) lists the code of other projects it carries:

- `heddle/` is [Heddle](https://github.com/iamkaf/heddle), under the MIT license ([heddle/LICENSE](heddle/LICENSE)). Its `lzma/` is from the LZMA SDK 9.20 by Igor Pavlov, in the public domain ([heddle/lzma/LICENSE](heddle/lzma/LICENSE)).
- `locket/` is [Locket](https://github.com/iamkaf/locket), under the MIT license ([locket/LICENSE](locket/LICENSE)). It is a build tool, so no game carries it.
- `ds5/` is from [ds5-native](https://github.com/iamkaf/ds5-native), under the MIT license ([ds5/LICENSE](ds5/LICENSE)).
- `tine/` is [Tine](https://github.com/iamkaf/tine)'s decoder, under the MIT license ([tine/LICENSE](tine/LICENSE)); a game that ships `sound/tine.c` carries that notice, as `pack/credits` puts it.
- `yapper/` is [Yapper](https://github.com/tyrannyme/yapper) 2.0.1's three smallest sizes, drop, puddle and pond with pond's speakers, and its phrase compiler, under the MIT license ([yapper/LICENSE](yapper/LICENSE)); puddle and pond hold data from the works [yapper/NOTICE](yapper/NOTICE) names, under their own licenses.
- `opus/` is [libopus](https://github.com/xiph/opus)'s CELT layer, under the BSD license ([opus/COPYING](opus/COPYING)); a game that ships `sound/opus.c` carries that notice with its documentation, as `pack/credits` puts it.
- `tools/glb/stb_image.h` is [stb_image](https://github.com/nothings/stb) v2.34 by Sean Barrett, in the public domain or under the MIT license, as its own text says.
