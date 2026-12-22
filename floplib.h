/* floplib.h: the whole contract between a game's core and a shell.

   One call to flop_tick gives one picture and one slice of sound. The core has
   no clock, no threads, no allocation and no OS calls; the shell owns the
   window, the pacing, the buffers, the sound device, the keyboard, the
   mouse and the pads, and gives the core what the devices did, as they did
   it: which keys are down, what was typed, the pointer, the wheel and each
   pad. What a key or a button does is the core's.

   The game's choices come from its manifest (manifest.h), which the shells
   and the core include before this header: the picture's size, ticks a
   second, the sound's rate and channels, and, optionally, the pointer's
   size and a save slot's size. Each is a whole number:

     GAME_W, GAME_H      the picture, in pixels
     GAME_HZ             ticks a second
     GAME_RATE           sample frames a second; GAME_RATE % GAME_HZ == 0
     GAME_CHANNELS       1 mono, 2 stereo
     GAME_POINTER_W, _H  the core's pointer, at most 32 each (16 by 16 if unset)
     GAME_SLOT           bytes in each of the save's two slots (16384 if unset)
     GAME_HAPTICS        1: the core plays a haptic waveform (flop_feel's
                         haptic); unset or 0, no pad offers one, and the
                         shells carry none of the code that plays it
     GAME_MAX_W, _H      set: the picture is the window's own size, up to
                         these, drawn a band at a time on the shell's
                         threads (flop_size and flop_band, below); GAME_W
                         and GAME_H are then its least and first size
     GAME_TIME           1: the core keeps time to its sound, and defines
                         flop_time (below), which every shell then calls;
                         unset or 0, no shell carries the clock
     GAME_OWN_SCREEN     1: the core takes Alt+Enter and F11 itself, and
                         switches between the window and the whole screen by
                         flop_want; unset or 0, the shells switch on them,
                         and neither press reaches the core

   One more is a number in decibels, not a whole one: GAME_GAIN, from -24
   to +12, what every shell turns the core's sound by on its way out, so
   the game plays as loud as the others on floplib (base/gain.h;
   tools/loud/mix measures the game and says what to set). The core's
   samples, and every hash over them, are the same at any gain. Unset, 0.

   and, as strings, the names the shells use: GAME_NAME (the window's
   title, the messages), GAME_FOLDER (the folder a save falls back to on
   Windows, GAME_NAME if unset: a game given a new name keeps its old one
   here, so the saves in it are still found),
   GAME_ID (the window's class, the folder under ~/.local/share), GAME_DATA
   (the data file, beside the executables), GAME_SAVE (the save beside it:
   GAME_DATA's name with .SAV), GAME_LINUX and GAME_WINDOWS (the
   executables' names), GAME_ENV (the prefix of the variables a shell
   reads: GAME_ENV "_READ_RATE"), and GAME_TOUCH (the web page's on-screen
   controls on a touch screen, below flop_touch; none if unset).

   The rules:
   - Read the whole of the data file, from the directory the executable is
     in, and pass it to flop_load once, before flop_init. The core keeps what it
     needs, so the file's bytes may be freed afterwards. flop_load returns
     non-zero if the data is missing or damaged; the core should then still
     run and draw an unmistakable error picture, so a shell needs no
     message of its own.
   - Call flop_init once before the first tick. Calling it again resets the
     core to exactly the state of a fresh start, so a harness can replay. It
     keeps the loaded data.
   - Call flop_tick FLOP_HZ times a second. Each call writes every one of the
     FLOP_W * FLOP_H pixels and every one of the FLOP_SAMPLES * FLOP_CHANNELS
     samples; the shell never needs to clear either buffer. Neither pointer
     is ever NULL.
   - But for an unseen tick (struct flop_input's unseen; a harness's, or a
     sized game's web page's while it catches up): the
     core may leave the pixels as they were and skip drawing, as a harness
     that hashes or keeps only some pictures asks, so that a long run is
     quick. The game plays the same, and its sound and state are the same,
     drawn or not; a tick drawn after unseen ones is the picture it would
     have been.
   - pixels: 0x00RRGGBB, row 0 at the top, rows packed with no padding. The
     shell scales the picture to its window, by whole numbers, centred.
     A game with GAME_MAX_W draws at the window's size instead, a band at
     a time (flop_band, below): its flop_tick writes no pixel.
   - audio: signed 16-bit samples at FLOP_RATE, FLOP_CHANNELS of them a frame,
     interleaved left then right. The shell queues them to its device.
   - flop_tick returns non-zero when the core wants to quit. The shell also
     quits when its window closes, saving as flop_save says.
   - flop_hash hashes the game's state after the last tick, for a harness.
   - Determinism: the same flop_init and the same sequence of inputs give the
     same pixels, samples and hash from every compiler and system the game
     is built for: gcc for Linux and clang for Windows. The core therefore
     uses no floating point it has not proved bit-exact, reads no clock and
     keeps no state outside what flop_init resets.
   - The core defines memset, memcpy, memmove and memcmp itself
     (base/rt.c), because compilers emit calls to them; every other symbol
     it needs is inside the core. */

#ifndef FLOPLIB_H
#define FLOPLIB_H

#include <stdint.h>            /* a freestanding header; the only include */

#if !defined GAME_W || !defined GAME_H || !defined GAME_HZ || !defined GAME_RATE || !defined GAME_CHANNELS
#error "include the game's manifest.h, which defines GAME_W, GAME_H, GAME_HZ, GAME_RATE and GAME_CHANNELS, before floplib.h"
#endif

#define FLOP_W        GAME_W
#define FLOP_H        GAME_H
#define FLOP_HZ       GAME_HZ
#define FLOP_RATE     GAME_RATE
#define FLOP_CHANNELS GAME_CHANNELS
#define FLOP_SAMPLES  (FLOP_RATE / FLOP_HZ)  /* sample frames a tick */
#ifdef GAME_POINTER_W
#define FLOP_POINTER_W GAME_POINTER_W
#define FLOP_POINTER_H GAME_POINTER_H
#else
#define FLOP_POINTER_W 16
#define FLOP_POINTER_H 16
#endif
#ifdef GAME_SLOT
#define FLOP_SLOT GAME_SLOT
#else
#define FLOP_SLOT 16384
#endif
#ifdef GAME_HAPTICS
#define FLOP_HAPTICS GAME_HAPTICS
#else
#define FLOP_HAPTICS 0
#endif
#ifdef GAME_MAX_W
#define FLOP_SIZED 1
#define FLOP_MAX_W GAME_MAX_W
#define FLOP_MAX_H GAME_MAX_H
#else
#define FLOP_SIZED 0
#define FLOP_MAX_W FLOP_W
#define FLOP_MAX_H FLOP_H
#endif
#ifdef GAME_TIME
#define FLOP_TIMED GAME_TIME
#else
#define FLOP_TIMED 0
#endif
#define FLOP_BAND   16         /* rows in a band of a sized picture (flop_band) */
#define FLOP_STAGES 3          /* and its stages */
#define FLOP_BANDS(h) (((h) + FLOP_BAND - 1) / FLOP_BAND)

_Static_assert(FLOP_RATE % FLOP_HZ == 0, "a tick must hold a whole number of sample frames");
_Static_assert(FLOP_CHANNELS == 1 || FLOP_CHANNELS == 2, "the sound is mono or stereo");
_Static_assert(FLOP_POINTER_W <= 32 && FLOP_POINTER_H <= 32, "the pointer is 32 by 32 at most");
_Static_assert(FLOP_MAX_W >= FLOP_W && FLOP_MAX_H >= FLOP_H && FLOP_MAX_W <= 8192 && FLOP_MAX_H <= 8192,
               "a sized picture's most is at least its least, and 8192 at most each way");

/* ---- input: the devices as they are ---- */

/* The keyboard, by key, wherever the layout puts its letters: a key is its
   place, numbered as USB HID's keyboard page numbers it (its usage, 4 for
   the key where QWERTY has A). Bit k of flop_input.keys (keys[k / 8] >>
   (k % 8) & 1, or flop_key) is set while key k is down during the tick, and
   for one tick after a press too short to span one. Autorepeat sets
   nothing more. The names below are the ones a game is likeliest to want;
   every other usage under 256 works the same. */
#define FLOP_KEY_A         4     /* FLOP_KEY_A + n: the nth letter, to Z at 29 */
#define FLOP_KEY_LETTER(c) (FLOP_KEY_A + (c) - 'A')
#define FLOP_KEY_1         30    /* 1 to 9 at 30 to 38, then 0 */
#define FLOP_KEY_0         39
#define FLOP_KEY_ENTER     40
#define FLOP_KEY_ESCAPE    41
#define FLOP_KEY_BACKSPACE 42
#define FLOP_KEY_TAB       43
#define FLOP_KEY_SPACE     44
#define FLOP_KEY_MINUS     45
#define FLOP_KEY_EQUAL     46
#define FLOP_KEY_CAPS      57
#define FLOP_KEY_F(n)      (57 + (n))  /* F1 to F12, 58 to 69 */
#define FLOP_KEY_INSERT    73
#define FLOP_KEY_HOME      74
#define FLOP_KEY_PAGEUP    75
#define FLOP_KEY_DELETE    76
#define FLOP_KEY_END       77
#define FLOP_KEY_PAGEDOWN  78
#define FLOP_KEY_RIGHT     79
#define FLOP_KEY_LEFT      80
#define FLOP_KEY_DOWN      81
#define FLOP_KEY_UP        82
#define FLOP_KEY_KP_ENTER  88
#define FLOP_KEY_KP(n)     ((n) ? 88 + (n) : 98)   /* the keypad's 0 to 9 */
#define FLOP_KEY_LCTRL     224
#define FLOP_KEY_LSHIFT    225
#define FLOP_KEY_LALT      226
#define FLOP_KEY_LSUPER    227
#define FLOP_KEY_RCTRL     228
#define FLOP_KEY_RSHIFT    229
#define FLOP_KEY_RALT      230   /* AltGr, where the layout has one */
#define FLOP_KEY_RSUPER    231

/* What was typed since the last tick, by the keyboard's own layout, for
   the few places a player writes words: printable characters of
   Windows-1252, 8 for Backspace, 10 for Enter and 27 for Escape, in the
   order typed, autorepeat included; more than FLOP_TYPED in one tick are
   dropped. A key pressed with Alt (not AltGr) types nothing. A key that
   types is also in keys as ever. */
#define FLOP_TYPED 15

/* The mouse: bits of flop_input.mouse. The buttons are held, or pressed
   since the last tick, while the core has the mouse: captured
   (FLOP_WANT_MOUSE), or with its pointer (FLOP_WANT_POINTER). A click in a
   window that captures the mouse is the shell's, and is not sent. */
#define FLOP_MOUSE_LEFT   1u
#define FLOP_MOUSE_RIGHT  2u
#define FLOP_MOUSE_MIDDLE 4u
#define FLOP_MOUSE_AT     8u     /* x and y are where the system's pointer is, in the picture's pixels: given
                                  while the core wants a pointer (FLOP_WANT_POINTER) and the mouse is not
                                  captured; held to the picture on its border, x -1 off the window, and while
                                  a pad is in hand (base/pointer.h), when the system's pointer is hidden */
#define FLOP_MOUSE_SHOWN  16u    /* with FLOP_MOUSE_AT: the system's pointer is shown, in flop_pointer's shape,
                                  so the core draws none */
#define FLOP_MOUSE_BACK   32u    /* the side buttons, where the mouse has them: the thumb's nearer one, */
#define FLOP_MOUSE_FORWARD 64u   /* a browser's back, and the one past it, its forward */

/* A gamepad. Its first twelve bytes are XInput's XINPUT_GAMEPAD, byte
   for byte: the face buttons by place, whatever is printed on them (A the
   lowest, B the right, X the left, Y the top), sticks -32768 to 32767, +x
   right and +y UP, triggers 0 to 255, no dead zone applied. After them,
   what some pads have and others do not: which kind it is, the buttons
   past XInput's, the touch points, the battery, the maker, the motion
   sensors and the rate of the haptic waveform it plays (flop_feel). Each is zero
   where the pad or the shell does not give it. Each shell reads up to
   FLOP_PADS, each in the slot it took when it came, and sends zeros in a
   slot with none. */
#define FLOP_PAD_UP    0x0001u   /* the d-pad */
#define FLOP_PAD_DOWN  0x0002u
#define FLOP_PAD_LEFT  0x0004u
#define FLOP_PAD_RIGHT 0x0008u
#define FLOP_PAD_START 0x0010u
#define FLOP_PAD_BACK  0x0020u   /* Back, View, Select, Share: the one left of the middle */
#define FLOP_PAD_LS    0x0040u   /* the left stick, pressed */
#define FLOP_PAD_RS    0x0080u
#define FLOP_PAD_LB    0x0100u
#define FLOP_PAD_RB    0x0200u
#define FLOP_PAD_A     0x1000u
#define FLOP_PAD_B     0x2000u
#define FLOP_PAD_X     0x4000u
#define FLOP_PAD_Y     0x8000u
#define FLOP_PADS      4

#define FLOP_KIND_NONE      0  /* no pad in the slot */
#define FLOP_KIND_GENERIC   1  /* a pad as XInput has one, or one the shell knows no more of */
#define FLOP_KIND_DUALSENSE 2  /* Sony's DualSense */
#define FLOP_VENDOR_SONY      0x054c   /* flop_pad's vendor: USB's ids */
#define FLOP_VENDOR_NINTENDO  0x057e
#define FLOP_VENDOR_MICROSOFT 0x045e

#define FLOP_MORE_HOME     0x01u   /* the button in the middle: Guide, PS */
#define FLOP_MORE_TOUCHPAD 0x02u   /* the touchpad, pressed down */
#define FLOP_MORE_MUTE     0x04u
#define FLOP_MORE_TOUCH0   0x10u   /* touch point 0 is on the touchpad */
#define FLOP_MORE_TOUCH1   0x20u

#define FLOP_POWER_CHARGING 0x01u
#define FLOP_POWER_WIRED    0x02u

struct flop_pad {
    uint16_t buttons;          /* FLOP_PAD_* held, or pressed since the last tick */
    uint8_t  lt, rt;           /* the triggers */
    int16_t  lx, ly, rx, ry;   /* the sticks */
    /* the twelve bytes' end: what follows is not XInput's */
    uint8_t  kind;             /* FLOP_KIND_* */
    uint8_t  more;             /* FLOP_MORE_* held, or pressed since the last tick, and the touch points on */
    uint8_t  battery;          /* 1 to 100, percent; 0 not known */
    uint8_t  power;            /* FLOP_POWER_* */
    uint16_t haptics;          /* the haptic waveform's rate, frames a second, that this pad plays; 0 none
                                  (always 0 without GAME_HAPTICS) */
    uint16_t vendor;           /* the maker's USB vendor id, where the shell learns it (FLOP_VENDOR_*,
                                  or another's); 0 not known, as an XInput pad's */
    int16_t  gyro[3];          /* turning, degrees a second times 16: about x (+ its top tips away
                                  from the player), y (+ it turns left) and z (+ its right side drops) */
    int16_t  accel[3];         /* acceleration, g times 8192: x right, y up, z towards the player */
    uint16_t touch[2][2];      /* each touch point, x then y: 0 to 65535 across the touchpad,
                                  from its left and its top */
};

struct flop_input {
    uint8_t  keys[32];         /* bit k: the key of HID usage k is down */
    uint8_t  mouse;            /* FLOP_MOUSE_* */
    int8_t   wheel;            /* notches turned since the last tick, + away from the player */
    uint8_t  pads;             /* bit n: a pad is in slot n */
    uint8_t  ntyped;           /* characters in typed */
    char     typed[FLOP_TYPED];
    uint8_t  unseen;           /* 0 from a shell; 1 from a harness that keeps no picture of this
                                  tick, or a sized game's page catching up: the core may write
                                  no pixel (above) */
    int32_t  x, y;             /* FLOP_MOUSE_AT's */
    int32_t  dx, dy;           /* the mouse's motion since the last tick while it is captured: +x right, +y down */
    struct flop_pad pad[FLOP_PADS];
};

_Static_assert(sizeof(struct flop_pad) == 40 && sizeof(struct flop_input) == 228,
               "struct flop_input crosses from one compiler to the other, laid out alike");

static inline int flop_key(const struct flop_input *in, unsigned k)
{
    return in->keys[k >> 3 & 31] >> (k & 7) & 1;
}

/* ---- what the core asks of its shell ---- */

/* flop_want, read after any tick: bits, and the window's size, times FLOP_W by
   FLOP_H, in bits 8 to 15 (1 at least). Where the core draws its own
   pointer, the shell sends where the system's is (FLOP_MOUSE_AT), and shows
   it in flop_pointer's shape over the picture; where the core turns a view
   by the mouse, the shell captures it, while the game is in front and the
   pointer over the picture (fullscreen at once; in a window after a click
   in it, or when the core's pointer gives way to it with the pointer over
   the window), hides it, and sends its motion. Neither, and the system's
   pointer is left alone. A pad in use hides the pointer over the game,
   whatever the core wants, until the mouse moves or is pressed. The shell lets the mouse go whenever its window
   is not in front, and while it is not, calls no flop_tick: the game waits,
   silent, as it was. Alt+Enter and F11 give the player the other of the
   window and the whole screen than the core asks for, until its own
   FLOP_WANT_WINDOW changes (GAME_OWN_SCREEN leaves both keys to the core);
   in a browser, the page and the browser see to them. flop_screen tells the core the largest whole scale of a
   window that fits the screen (1 to 8), once, before flop_init. flop_icon
   gives the game's icon at a side it has (64 or 32), or 0: side by side
   pixels, row by row, each 0xAARRGGBB as four bytes, little-endian, at any
   alignment: base/icon.h finds it in the data file's ICON section, which
   pack/icon.c makes. */
#define FLOP_WANT_WINDOW  1u     /* a window, not the whole screen */
#define FLOP_WANT_POINTER 2u     /* the core draws its pointer */
#define FLOP_WANT_MOUSE   4u     /* the core turns a view by the mouse */
#define FLOP_WANT_FULL    8u     /* the web page full screen, now: on the tick a tap on the core's
                                    own button for it came (flop_touch's full), which the page asks
                                    the browser for while the tap still counts as the player's */

/* flop_feel(n, f), read after any tick for each slot with a pad in it:
   what the core asks pad n to do, each part of it for a pad that can,
   ignored by any other and by a shell that cannot. The core writes the
   whole of *f; all zeros asks for nothing, and leaves the pad as its
   shell keeps it. A shell sets what changes, and stops the motors, the
   triggers' effects and the waveform before its window goes from the
   front or the game ends.
   - heavy and light: the motors, the heavy one (the left, low and slow)
     and the light one (the right, quick), 0 to 255 each; both 0, still.
   - set: FLOP_FEEL_LEDS, and leds lights the player LEDs, bit n the nth
     from the left; FLOP_FEEL_LIGHT, and rgb (0x00RRGGBB) is the
     lightbar's colour. Without them, each is the shell's own.
   - trigger[0] and [1], the left and the right: a trigger's resistance or
     buzz as its pull goes, by kind (p as each says), and FLOP_TRIGGER_OFF,
     free. Places along the pull and strengths are 0 to 255.
   - haptic: this tick's haptic waveform, as the core makes the sound, of
     two channels, the left actuator and the right, interleaved: the
     pad's haptics rate / FLOP_HZ frames of signed 16-bit samples, or 0
     for none. It is the core's, and good until the next tick. */
#define FLOP_FEEL_LEDS  0x01u
#define FLOP_FEEL_LIGHT 0x02u

#define FLOP_TRIGGER_OFF    0      /* free */
#define FLOP_TRIGGER_RESIST 1      /* p[0] from, p[1] how hard: it resists from there on */
#define FLOP_TRIGGER_WEAPON 2      /* p[0] from, p[1] to, p[2] how hard: it resists, then gives, as a trigger's break */
#define FLOP_TRIGGER_BUZZ   3      /* p[0] from, p[1] how hard, p[2] how fast (Hz): it buzzes from there on */
#define FLOP_TRIGGER_PAD    4      /* p[0] to p[10]: the pad's own effect, as its protocol has it (a
                                      DualSense's mode byte and ten parameters) */

struct flop_trigger {
    uint8_t kind;              /* FLOP_TRIGGER_* */
    uint8_t p[11];
};

struct flop_feel {
    uint8_t  heavy, light;     /* the motors */
    uint8_t  set;              /* FLOP_FEEL_*: which of leds and rgb the core sets */
    uint8_t  leds;             /* the player LEDs, bit n lit */
    uint32_t rgb;              /* the lightbar */
    struct flop_trigger trigger[2];   /* the left, the right */
    const int16_t *haptic;     /* this tick's waveform, or 0 */
};

_Static_assert(sizeof(struct flop_trigger) == 12 && __builtin_offsetof(struct flop_feel, haptic) == 32
               && sizeof(struct flop_feel) == 32 + sizeof(void *),
               "struct flop_feel crosses from one compiler to the other, laid out alike");

/* flop_pointer writes FLOP_POINTER_W by FLOP_POINTER_H pixels of the core's
   pointer, row by row, each 0xAARRGGBB with alpha 0 or 255, its point the
   top left pixel, at the picture's scale; and returns a number that changes
   whenever the picture does. */

/* The save: one file, GAME_SAVE, kept beside the data file, of two slots of
   FLOP_SLOT bytes, 2 * FLOP_SLOT in all. The shell only moves its bytes; what
   they mean is the core's.
   - flop_keep, after flop_load and before flop_init: the whole file, for each
     copy the shell finds (beside the game, then the player's own folder);
     the core keeps the newest save it can read and offers it, and flop_init
     forgets any save made since, as it is a fresh start. A short file can
     still hold a complete first slot. The shell may then free the bytes.
     It returns 1 when this copy holds the save the core now takes, -1 when
     it holds a whole save this build refuses (another version's), 0
     otherwise: a shell that continues one copy beside a refused other
     writes where the continued one came from first, and never over the
     refused one unasked.
   - flop_save, after every tick, and once more as the program ends, with
     `quitting` set: 0, nothing to write; -1 on quit if the latest
     checkpoint could not fit (report failure and poll once with quitting
     clear to flush an earlier, complete checkpoint); or slot k (1 or 2).
     On a positive result, the FLOP_SLOT bytes at p go at (k - 1) * FLOP_SLOT
     in the file, which is made, two slots of them both, if it is not
     there. Write that slot alone: the other holds the save before, whole,
     should this write be cut short.
   - flop_saved: how the write went: 0 beside the game; 1 in the player's own
     folder, as the disk refused it (write-protected, full); -1 nowhere.
     The core should say so, on the picture. */

/* A sized picture (GAME_MAX_W and GAME_MAX_H in the manifest): the
   picture is as large as the window, so that no pixel of it is ever
   scaled up, and it is drawn on as many threads as the shell has.
   - flop_size, before a tick: the size, w by h, it and the ticks after
     draw at, from 16 by 16 to FLOP_MAX_W by FLOP_MAX_H. A window larger
     than the most is drawn at the largest size of its shape within it,
     and scaled up by the shell. FLOP_MOUSE_AT's x and y are in the
     picture's pixels at that size.
   - flop_tick then does the game's tick and works out what the picture
     holds, and writes no pixel; the shell then calls flop_band(pixels,
     band, stage) for every band, rows band * FLOP_BAND to the next band's
     or h, of stage 0, then of stage 1, up to FLOP_STAGES: on any of its
     threads, at once, in any order, each band of a stage once, and
     every band of a stage returned before any of the next begins.
     pixels holds w by h, rows packed, and a band writes its own rows
     of it and no other. The bands may be drawn again, all of them, for
     the same tick: the same pixels (a dev build's held frames).
   - The shell may begin the next tick while the last stage is still
     being drawn: flop_tick (and flop_size, at the same size) on one
     thread while the other threads draw the bands of stage
     FLOP_STAGES - 1, which are all done before stage 0 of that next
     tick begins. So nothing the last stage reads may change in a tick:
     its jobs read what is kept with them, the picture's own buffers and
     what never changes. A shell does so only when it is behind its
     clock, so a game that keeps up shows each picture as soon as ever.
   - The web page, behind its clock, does the ticks it is behind by with
     no bands but the last's, the one it shows, those before it unseen; so flop_band changes
     nothing flop_tick reads, and a game plays the same drawn or not.
   - The picture is the same however its bands are shared out: the same
     tick at the same size draws the same pixels on one thread or many.
     A harness draws at FLOP_W by FLOP_H, so that its pictures compare.
   - A game that reads its picture back across rows as it draws it (an
     outline round what was drawn) may draw it whole instead, on one
     thread (render/frame.h's RD_WHOLE): flop_band draws every row for
     band 0 of stage 0, and nothing for any other band or stage. As no
     other band writes, the rule of a band's own rows holds; the shells
     need nothing else.
   A game without them has neither function, and the shells call none. */
void        flop_size(uint32_t w, uint32_t h);
void        flop_band(uint32_t *pixels, uint32_t band, uint32_t stage);

int         flop_load(const void *data, uint32_t size);   /* 0, or non-zero if the data is damaged */
int         flop_keep(const void *file, uint32_t size);   /* 1 taken, -1 refused, 0 neither */
int         flop_save(void *p, int quitting);
void        flop_saved(int where);
void        flop_init(void);
int         flop_tick(const struct flop_input *in, uint32_t *pixels, int16_t *audio);
uint32_t    flop_want(void);
void        flop_screen(uint32_t most);
const void *flop_icon(uint32_t side);
uint32_t    flop_pointer(uint32_t *px);
uint32_t    flop_hash(void);
void        flop_feel(uint32_t pad, struct flop_feel *f);

/* ---- touch: the screen's fingers (the web shell) ---- */

/* A shell on a touch screen (web/) calls flop_touch before each tick, if
   the core defines it, with every finger on the picture's screen: each by
   an id it keeps while it touches (1 to 65535, never two at once alike),
   where it is in the picture's pixels (off the picture where the screen
   is larger than it: not held to it), and down while it touches. A finger
   lifted since the last tick is sent once more with down 0, where it
   left, so a tap too short to span a tick still comes. A core without
   flop_touch gets the first finger as the mouse instead: FLOP_MOUSE_AT
   where it is and FLOP_MOUSE_LEFT while it touches (and for one tick
   after a tap). Other shells never call it, and a core need not define
   it. full is 1 while a tap could take the page full screen: a touch
   screen, a browser that lets a page, and the page not full screen
   already; a core that draws a button for it then, and sets
   FLOP_WANT_FULL on the tick it is tapped, gives the player the whole
   screen. */
#define FLOP_TOUCHES 5

struct flop_touch {
    uint8_t n;                 /* fingers in p */
    uint8_t full;              /* 1: a tap could take the page full screen (FLOP_WANT_FULL) */
    uint8_t spare[2];          /* 0 */
    struct {
        uint16_t id;
        uint8_t  down;         /* 1 touching; 0 lifted since the last tick */
        uint8_t  spare;        /* 0 */
        int32_t  x, y;         /* in the picture's pixels */
    } p[FLOP_TOUCHES];
};

_Static_assert(sizeof(struct flop_touch) == 4 + 12 * FLOP_TOUCHES, "struct flop_touch, laid out alike everywhere");

void        flop_touch(const struct flop_touch *t);

/* GAME_TOUCH, a string in the manifest, gives a game played by keys or a
   pad on-screen controls on a touch screen (web/): a stick and buttons the
   page draws over the picture, which press the game's own keys and a
   pad's buttons and stick, so the core needs nothing more. Without it
   there are none, with flop_touch or without. Its controls, each ended by
   ";", are

     stick WHAT ['LABEL'] [at X,Y [X,Y]]
     button KEYS ['LABEL'] [at X,Y [X,Y]]
     small KEYS ['LABEL'] [at X,Y [X,Y]]

   - a stick: WHAT arrows, wasd or dpad (a pad's d-pad), or four targets
     UP,DOWN,LEFT,RIGHT ("-" for none), each pressed in eight sectors past
     a dead zone as the finger leans; or lstick or rstick, a pad's stick
     moved as far as the finger leans. The first sits at the bottom left,
     a second at the bottom right.
   - a button, and a small one (a menu's, a pause's): KEYS one target or
     several joined by "+", pressed while a finger is on it (a finger slid
     onto another button moves to it), and for a tick after a tap. The
     first button sits at the bottom right, larger, the rest round it in
     order; the small ones in a row, at the top of the screen on its side
     and above the rest upright.
   A target is a key by its KeyboardEvent.code (Space, KeyX, Enter,
   ArrowUp, ShiftLeft, ...) or a pad's button: PadA, PadB, PadX, PadY,
   PadLB, PadRB, PadLT, PadRT (a trigger pulled all the way), PadStart,
   PadBack, PadLS, PadRS, PadUp, PadDown, PadLeft, PadRight. A pad's press
   comes as a pad in the first slot no pad has, while the controls show.
   LABEL is what a button says (its first key's name without one); "at"
   puts the control's middle where the manifest says, as parts of the
   screen's width and height from its top left: upright, then on its side
   (the same if one). Fingers on the controls are theirs; the rest go to
   flop_touch, or as the mouse. They show from the start on a phone, and
   on any finger; a key, or a pad's button or stick, hides them.

     #define GAME_TOUCH "stick arrows; button Space 'Jump'; button KeyX; small Escape 'II'"
*/

/* ---- goals: what the player has done, for whatever holds the page ---- */

/* A game may tell the page that holds it what its player has done: a level
   finished, a thing found. The web shell (web/) calls flop_goal after each
   tick, if the core defines it: the name of a goal the player has reached,
   or 0 for none. The core may go on returning the name: the page tells each
   one once, until it is opened again. A core with two to tell gives one
   after one tick and the other after the next. A name is a string that
   stays as it is, of lower-case letters, digits and hyphens, 32 at most.
   - Like flop_hash it only reads the core's state, so a game plays the same
     whether it is called or not. A core that works it out from what it
     keeps anyway puts nothing in its native builds, which never call it
     and leave it out.
   - The page posts { flop: "goal", game: GAME_ID, goal: NAME } to
     window.parent: the page whose frame the game is in, or the game's own.
     What a goal gives, and whether it was reached on another day, is the
     listener's to say; it should take the message only from the frame it
     opened, and only a name it knows. */
const char *flop_goal(void);

/* ---- time: what the player heard, for a game that keeps time to its sound ---- */

/* A game with GAME_TIME 1 defines flop_time, and every shell, the harness
   too, calls it before each tick with the time of this tick and of every press and release since the last,
   each as a frame of the core's own sound: the frame the player was
   hearing then. Frames count from this tick's first (0, the first frame
   of the audio this tick will make), so they are negative: what is heard
   is behind what is made, by what the shell, the system and the device
   still hold.
   - heard: the frame coming out as the tick begins: minus the output
     latency, as far as the shell can tell (known says how far).
   - each stamp: a key (code its HID usage), a mouse button (FLOP_MOUSE_*),
     a finger (its flop_touch id) or a pad's button (kind FLOP_STAMP_PAD +
     the pad, code its FLOP_PAD_* bit), down or up, at the frame heard
     when it happened, in the order they happened; it happened before the
     tick, so at <= heard. More than FLOP_STAMPS in a tick: the rest are
     counted in lost, and only flop_input has them.
   - held: 1 where the game goes on after a while with no ticks (its
     window or page was not in front, or the page that holds the game held
     it): a song in play can come back on a count. 0 on every other tick.
   A core judges a hit by the frame of its song at stamp's at, not by the
   tick it came on: to a frame, where the tick is a 60th of a second. It is
   input like any other, integers kept with a session (dev/keep.c) and
   replayed: the same stamps give the same judgment on every machine. A
   harness playing a script, which has no times, stamps each change of
   the input at 0, heard 0, as a shell with no sound would. The player's own
   offset (speakers, a television, a wireless headset: what no shell can
   see) is the core's, measured on its calibration screen and kept in its
   save. A shell with no sound gives heard as its tick clock says (known
   FLOP_KNOWN_TICK), and a device whose presses carry no time of their
   own (a pad read at the tick) is stamped when it is read. */
#define FLOP_STAMPS 32

#define FLOP_STAMP_KEY   1
#define FLOP_STAMP_MOUSE 2
#define FLOP_STAMP_TOUCH 3
#define FLOP_STAMP_PAD   4     /* + the pad's slot, 0 to FLOP_PADS - 1 */

#define FLOP_KNOWN_TICK   0    /* no sound: heard is the tick's own clock */
#define FLOP_KNOWN_QUEUE  1    /* the shell's queue and the system's */
#define FLOP_KNOWN_DEVICE 2    /* and the device's, as the system reports it */

struct flop_stamp {
    uint8_t  kind;             /* FLOP_STAMP_* */
    uint8_t  down;             /* 1 pressed, 0 released */
    uint16_t code;
    int32_t  at;               /* the frame heard when it happened, from this tick's first */
};

struct flop_time {
    int32_t  heard;            /* the frame heard as the tick begins, from this tick's first */
    uint8_t  n;                /* stamps in s */
    uint8_t  lost;             /* stamps past FLOP_STAMPS, not in s */
    uint8_t  known;            /* FLOP_KNOWN_* */
    uint8_t  held;             /* 1 on the first tick after the shell held the game: not in front, or its page held it */
    struct flop_stamp s[FLOP_STAMPS];
};

_Static_assert(sizeof(struct flop_stamp) == 8 && sizeof(struct flop_time) == 8 + 8 * FLOP_STAMPS,
               "struct flop_time, laid out alike everywhere");

void        flop_time(const struct flop_time *t);

/* ---- a core loaded from the data file (base/image.c) ---- */

/* A shell built with FLOP_IMAGE holds no core: the data file holds it once
   for both shells, in its section CORE, and base/image.c, linked in its
   place, loads it on the first flop_load and calls each function above
   through the table at the image's first byte, in the order declared
   above (flop_load first), the System V convention on both systems (so
   Windows runs the very instructions gcc made for Linux), and then a
   sized game's flop_size and flop_band, then a timed game's flop_time
   (GAME_TIME). A game may put more entries after
   these, for its own harnesses. The shell gives image.c memory and
   the end: */
void *flop_core_alloc(uint32_t size);              /* size bytes of zeros, read and write, page-aligned; 0 if none */
int   flop_core_protect(void *p, uint32_t size);   /* read and execute only; 0 when done */
__attribute__((noreturn)) void flop_nocore(void);  /* no core to run: say so, and end */
/* For a harness: the image from a data file of its own, before flop_load:
   its table, or 0; *n, its entries. */
void *const *flop_core_image(const void *file, uint32_t size, uint32_t *n);
#define FLOP_CORE_ENTRIES (12 + 2 * FLOP_SIZED + FLOP_TIMED)

/* ---- the dev build (FLOP_DEV) ---- */

/* A shell built with FLOP_DEV has the core linked in, never ships, and
   reads and writes no save. It gives the game's dev tools what only a shell can, and calls them at the
   start, before each tick and at the end:
   - flop_dev_begin, once after flop_init; then, before the first picture,
     flop_dev_before and flop_tick at once and unseen while flop_dev_ahead says
     1 (a session being re-entered);
   - flop_dev_before, before each tick and outside its timing: the input the
     tick will get, which the tools may change, the picture as the last
     tick left it, which the tools may put back as the game alone drew it,
     how long the last flop_tick took and how many pictures the last whole
     second showed. 1 holds the game: no flop_tick this time, and silence;
     a timed game's shell (GAME_TIME) calls flop_dev_time just before it,
     with what flop_time will be given if the tick runs;
   - flop_dev_after, after each tick, or each time the game is held, before
     the picture is shown: the tools may draw over it (and put it back in
     flop_dev_before);
   - flop_dev_end, as the program ends.
   The shell's, for the tools: */
void        flop_dev_begin(void);
int         flop_dev_ahead(void);
int         flop_dev_before(struct flop_input *in, uint32_t *pixels, uint32_t ns, uint32_t fps);
void        flop_dev_after(uint32_t *pixels);
#if FLOP_TIMED
void        flop_dev_time(const struct flop_time *t);
#endif
#if FLOP_SIZED                                     /* a sized game's shell's, at its picture's size (dev/dev.c) */
int         flop_dev_before_sized(struct flop_input *in, uint32_t *pixels, uint32_t w, uint32_t h, uint32_t ns, uint32_t fps);
void        flop_dev_after_sized(uint32_t *pixels, uint32_t w, uint32_t h);
#endif
void        flop_dev_end(void);
const char *flop_dev_env(const char *name);        /* an environment variable, as UTF-8, or 0 */
const char *flop_dev_exe(void);                    /* the executable's directory, '/' at its end, as UTF-8 */
uint32_t    flop_dev_read(const char *path, void *p, uint32_t cap);                  /* a file's bytes, at most cap: how many */
int         flop_dev_write(const char *path, const void *p, uint32_t n, int append);   /* making its directories: 0, or -1 */
uint64_t    flop_dev_wall(void);                   /* seconds since 1970, UTC */
uint32_t    flop_dev_pid(void);
const void *flop_dev_data(uint32_t *size);         /* the data file as flop_load last had it */
void        flop_dev_reload(void);                 /* read the data file again, and flop_load it */

#endif
