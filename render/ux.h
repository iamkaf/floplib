/* render/ux.h: how a game's interface works, and nothing of how it looks:
   which button to show for the device in hand, a line of prompts measured
   and set, a meter that eases and trails, a wipe's timing, words broken
   into rows, a painted frame stretched. Whatever is seen, the game draws,
   in functions of its own: its letters (render/ink.h's outline faces, made
   from any TrueType font by tools/inkfont, or its own), its panels, its
   meters, its buttons, its wipe. Two games on this share no picture;
   example/ui draws one screen in three looks with nothing in common.

   Whole numbers, the same from every compiler, so a core's state may hold
   each struct here and hash it. Every place and size is in whatever unit
   the game draws in: its picture's pixels, or ink's sixteenths. Only
   ux_sign draws: it is sign.c, and needs ink.c; the rest is ux.c, and
   needs base/fix.c. What a game leaves uncalled its link drops. */

#ifndef RENDER_UX_H
#define RENDER_UX_H

#include <stdint.h>
#include "../base/hand.h"

/* ---- boxes and choices */

struct ux_box { int x, y, w, h; };
static inline int ux_in(struct ux_box b, int x, int y) { return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h; }

/* The choice `by` on from `at` among n (by 1 or -1), round from the last
   to the first, past those whose bit in `ok` is clear; `at` when no other
   may be chosen. */
static inline int ux_next(int at, int n, int by, uint32_t ok)
{
    for (int k = 0, i = at; k < n; k++)
        if (ok >> (i = (i + by + n) % n) & 1)
            return i;
    return at;
}

/* ---- buttons: what the one to press looks like on the device in hand

   ux_button says what a button is on that device, for the game to draw:
   how it is made (its body) and what is printed on it (its sign, or its
   letters). `hand` is base/hand.h's; `button` one of floplib.h's
   FLOP_PAD_ bits, base/hand.h's HAND_LT and HAND_RT, a stick leant
   (UX_LSTICK, UX_RSTICK), or the d-pad's ways, one, two opposite or all
   four, their bits together. `key` is what to show with the keys in hand:
   the name on it ("Enter", "F"), or one of UX_K_ below. */
#define UX_LSTICK 0x40000u
#define UX_RSTICK 0x80000u

#define UX_K_UP     "\001"             /* the arrow keys, */
#define UX_K_DOWN   "\002"
#define UX_K_LEFT   "\003"
#define UX_K_RIGHT  "\004"
#define UX_K_UPDOWN "\005"
#define UX_K_SIDES  "\006"
#define UX_K_ARROWS "\007"
#define UX_K_LMB    "\010"             /* and the mouse's buttons and wheel */
#define UX_K_RMB    "\011"
#define UX_K_WHEEL  "\012"

enum { UX_KEY, UX_MOUSE, UX_FACE, UX_BUMPER, UX_TRIGGER, UX_STICK, UX_DPAD, UX_SMALL };   /* bodies; UX_SMALL: Menu, Options */
enum { UX_LETTERS, UX_CROSS, UX_CIRCLE, UX_SQUARE, UX_TRIANGLE, UX_LINES, UX_PAGES,       /* signs: a face button's shape; Menu's and View's */
       UX_UP, UX_DOWN, UX_LEFT, UX_RIGHT, UX_UPDOWN, UX_SIDES, UX_WAYS,                   /* arrows */
       UX_LMB, UX_RMB, UX_WHEEL };                                                        /* a mouse, that part of it lit */
struct ux_button {
    uint8_t body, sign;
    uint8_t place;                     /* a face button: 0 the lowest, 1 the right, 2 the left, 3 the top, for a colour */
    const char *letters;               /* UX_LETTERS: "A", "R2", "Enter"; else 0 */
};
struct ux_button ux_button(int hand, uint32_t button, const char *key);

/* A sign drawn plainly (sign.c), for a game that wants no shapes of its
   own: in ink.h's sixteenths, centred, r to its reach, its strokes `width`
   wide, smooth at any size. UX_LETTERS draws nothing: letters are the game's. */
void ux_sign(int sign, int x, int y, int r, int width, uint32_t rgb, int a);

/* ---- a line of prompts: buttons with words after them

   Each ask is a button and what it does, or words alone (no button and no
   key). With a pad in hand an ask with no button is left out, and with the
   keys one with no key, so one list serves both. The game's four functions
   measure and draw; `to` is handed to them (its picture, say). x is the
   line's left, y and size what the game's own functions make of them. gap
   (between a button and its words, or words and the button after them) and
   apart (between one ask and the next) are of the size, in 256ths.
   ux_asks returns the x after; with `at`, n boxes, it says where each ask
   is, for a pointer: from x to its end, y and `size` high, 0 wide if it
   was left out. ux_asks_w only measures. */
struct ux_ask {
    uint32_t button;
    const char *key, *words;
};
struct ux_look {
    int  (*words_w)(const char *s, int size);
    void (*words)(void *to, int x, int y, const char *s, int size);
    int  (*button_w)(const struct ux_button *b, int size);
    void (*button)(void *to, int x, int y, const struct ux_button *b, int size);
    int gap, apart;
};
int ux_asks(const struct ux_look *l, void *to, int hand, const struct ux_ask *a, int n, int x, int y, int size, struct ux_box *at);
int ux_asks_w(const struct ux_look *l, int hand, const struct ux_ask *a, int n, int size);

/* ---- words in rows

   One row of s, as many whole words as are no wider than `wide` by the
   game's own measure, into row (`most` bytes; one word at least, however
   wide, cut if row can't hold it); a newline ends a row. Returns how much of s it used, the spaces
   after it too, 0 at the end: s += that for the next row. */
int ux_row(const char *s, char *row, int most, int wide, int size, int (*words_w)(const char *s, int size));

/* ---- a painted frame, stretched

   Along one side of a picture `size` pixels long, stretched to n: the
   picture's pixel for pixel d. Its first a and last b keep their size,
   `scale` times as large, and what is between them stretches: a frame's
   corners stay as painted. */
int ux_slice(int d, int n, int size, int a, int b, int scale);

/* ---- a meter's motion

   A meter is set to a value, 0 to UX_FULL. `shown` eases to it; what was
   lost stays a while as `trail`, never below shown, then drains after it;
   and a change flashes, 255 fading to 0, `way` 1 up or -1 down. The game
   draws those as it likes: a bar, a dial, a row of lamps. ux_of(v, n) is v
   as so many of n, one at least while anything is left. A pace is the
   game's own feel; 0 is UX_PACE. */
#define UX_FULL 65536
struct ux_pace {
    uint8_t ease;                      /* of 256 of the way left, that shown goes in a tick; 0 all of it at once */
    uint8_t wait;                      /* ticks before the trail drains */
    uint8_t drain;                     /* and how it goes, as ease */
    uint8_t fade;                      /* what the flash loses in a tick */
};
extern const struct ux_pace UX_PACE;   /* a quarter of the way a tick; half a second; a tenth; a quarter of a second */
struct ux_meter {
    int32_t value, shown, trail;
    uint8_t wait, flash;
    int8_t way;
};
void ux_meter_now(struct ux_meter *m, int32_t v);   /* there at once, nothing moving: a new round */
void ux_meter_set(struct ux_meter *m, int32_t v, const struct ux_pace *p);
void ux_meter_tick(struct ux_meter *m, const struct ux_pace *p);
static inline int ux_of(int32_t v, int n) { return (int)(((int64_t)v * n + UX_FULL - 1) >> 16); }

/* ---- a wipe's timing

   ux_wipe_go starts one: so many ticks to shut, to hold and to open.
   ux_wipe_tick, once a tick, returns 1 on the tick the picture is covered
   whole: the game changes its screen then. ux_wipe_shut is how much is
   covered now, 0 to UX_FULL, eased, for the game to draw as its own shape;
   w.t > w.shut once it is opening, for one that goes on the way it came. */
struct ux_wipe { uint16_t t, shut, hold, open; };   /* t 0: none */
void ux_wipe_go(struct ux_wipe *w, int shut, int hold, int open);
int  ux_wipe_tick(struct ux_wipe *w);
int32_t ux_wipe_shut(const struct ux_wipe *w);

/* ---- something landing: `amp` away at tick 0, past its place and back,
   still by tick len, as a spring let go. Before tick 0, amp. */
int ux_settle(int t, int amp, int len);

/* ---- numbers as words: n into s, w wide at least (spaces before); a time
   in ticks as M:SS.CC. Each returns s. */
char *ux_num(char *s, int32_t n, int w);
char *ux_time(char *s, uint32_t ticks);

#endif
