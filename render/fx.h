/* fx.h: effects from a table (fx.c): fire, smoke, sparks and trails, for
   any game, made as effects files (FORMAT.md, "Effects"), which tools/fx
   compiles to the rows fx_load reads, and drawn by the renderer with the
   shapes of particle.h.

   A game loads its rows once (fx_load) and gives a pool its memory
   (fx_init). Then it starts an effect on a mount (fx_start), says where the
   mount is before each tick (fx_move), stops it when it is over (fx_stop),
   calls fx_tick 60 times a second, and fx_draw between dr_begin and the
   finish, with the rest of its world:

       struct fx_mount m = FX_STILL;
       m.at[0] = x, m.at[1] = y, m.at[2] = z;
       torch = fx_start(&pool, EFFECT_TORCH, &m, 0, 1000);

   A mount is where it is, how it is turned and how it goes, and what the
   game says of the effect: its tint and how much of it there is. `at` and
   `turn` are md_draw's place and basis (model.h), so what md_attach gives
   for a part puts an effect on the same socket; the file's x is glTF's,
   turned round as a model's is. Its velocity is the game's to say, at the
   start too: nothing is worked out from where it was. One that stands
   still is moved no more.

   A tick (1/60 s, whatever FLOP_HZ is), in order:
   - every particle takes its rise, then its drag, and moves by its own
     velocity and its share of the wind;
   - it ages. One whose life is over becomes its next kind there, as it was
     going, or ends; one whose age has come round leaves its child there, at
     rest;
   - each running effect gives its births, at its mount. What is born in a
     tick is drawn once where it was born before it moves.

   Births are counted, not timed: `amount`, in thousandths, is added up for
   each, and each whole one is born. Chance comes from the effect's seed
   and the play's number, the emitter and the birth's number, and a child's
   from its parent's and its age, so the same play is the same every time.
   A birth takes the mount's tint as it is then, a child too, and keeps it.

   A streak is drawn back along the way its particle goes in the world, the
   wind's share too; one of a kind whose motion is its own, along that less
   what is left of its mount's velocity: what it took at birth, or its
   parent did that became it, by every drag since; on its mount, the
   mount's now. Sparks off a thing that flies fast fly from it on the
   picture so, and not all one way. Where they go is the same.

   A ribbon's knots, one emitter's or those one particle leaves, are one
   strip, each joined to the one before it that is alive. An emitter's
   breaks, its next knot beginning another, when the amount is 0 and at
   the loop's end, unless it runs the whole loop.

   A mount that goes fast goes metres in a tick. So where an emitter's strip
   would be unbroken, whatever its kind, the births of one tick spread back
   along the mount's way since the last, the last of them at the mount, less
   what they inherit of its velocity. A burst's do not, nor a local
   emitter's: puffs apart from a moving mount are bursts.

   By the eye a particle would fill the picture, and a spark be a plank. So
   each is drawn no wider than a share of the picture's height, whatever
   the zoom: `most`, in the pool, the game's to set after fx_init, one for
   streaks, one for ribbons, and one for balls, glows and shards. A
   streak's ends and a ribbon's knots are each held to it by themselves,
   and a length is never changed. Nothing is drawn wider than it is far.

   Each particle is drawn in a colour of its own, as an image of one texel
   (draw.h's dr_img), so not in a build without images on faces. What fades
   thins into the fog's colour, as particle.h's does. Integers only, the
   same from every compiler; nothing allocates or reads a clock. A pool is
   the drawing's, not the game's, as particle.h's is. A game that does not
   call this has none of it. */

#ifndef RD_FX_H
#define RD_FX_H

#include <stdint.h>
#include "../base/fix.h"
#include "draw.h"
#include "view.h"

enum { FX_BALL, FX_GLOW, FX_STREAK, FX_SHARD, FX_RIBBON, FX_SHAPES };
enum { FX_LINEAR, FX_EARLY, FX_LATE };

/* The most a table may have, each at most 255; a game with more defines
   them where fx.c sees them too (its manifest). */
#ifndef FX_KINDS
#define FX_KINDS 64
#endif
#ifndef FX_EFFECTS
#define FX_EFFECTS 64
#endif
#ifndef FX_EMITS                       /* emitters in all its effects, up to 32767, */
#define FX_EMITS 128
#endif
#ifndef FX_EACH                        /* and in one */
#define FX_EACH 8
#endif
#ifndef FX_RUNS                        /* and effects playing at once, each until its last particle ends */
#define FX_RUNS 32
#endif

struct fx_kind {
    uint8_t shape, grow, ncol, tint;   /* tint: bit i, colour i is the game's */
    uint8_t own;                       /* a streak's line leaves out its mount's velocity */
    uint32_t col[4];                   /* 0x00RRGGBB */
    uint16_t life[2], r[2];            /* ticks, least and most; mm, at birth and at its end */
    uint16_t vary, fade, drag, wind;   /* thousandths */
    uint16_t stretch, every;           /* ticks */
    int16_t rise, next, child;         /* mm/s^2; the kinds it becomes and leaves, or -1 */
};

struct fx_emit {
    uint8_t kind, local;
    uint16_t at, span, every, count, spread, inherit, speed[2];   /* ticks; births; degrees; thousandths; mm/s */
    int16_t off[3], area[3], dir[3];   /* mm, the renderer's frame; dir Q14, length one */
};

struct fx_table {
    int nkinds, neffects;
    struct fx_kind kind[FX_KINDS];
    struct { uint16_t loop, seed, first, n; } effect[FX_EFFECTS];
    struct fx_emit emit[FX_EMITS];
};

struct fx_mount {
    int32_t at[3];                     /* Q12 m */
    int32_t turn[3][3];                /* its right, up and ahead, the columns, Q14, as world vectors */
    int32_t v[3];                      /* Q16 m/s */
    uint32_t tint;                     /* 0x00RRGGBB */
    int32_t amount;                    /* 0 .. 1000 */
};
#define FX_STILL { { 0 }, { { FX_ONE, 0, 0 }, { 0, FX_ONE, 0 }, { 0, 0, FX_ONE } }, { 0 }, 0xffffff, 1000 }

struct fx_bit {
    i64 p[3], v[3];                    /* where, 1/FX_FINE mm, and how it goes, that a tick; a local one's in its mount's frame */
    uint32_t key;                      /* its chance */
    uint32_t tint, rgb;                /* rgb: its colour as last drawn, img's one texel */
    uint32_t size;                     /* Q16: its chance's and its parents' */
    int32_t lent[3];                   /* Q16 m/s: what is left in v of a mount's velocity; a local one's is its mount's m.v */
    struct dr_img img;
    uint16_t age, life;                /* ticks; life 0: free */
    uint16_t turn;
    int16_t spin, run;
    int16_t older, newer;              /* a knot's neighbours in its strip, or -1 */
    int16_t owner, tail;               /* whose strip the newest knot ends (fx.c's ends), or -1; the newest knot it left itself */
    uint8_t kind, seed, local, odd;    /* odd: the tick it was born, its last bit */
};
#define FX_FINE 921600                 /* so that 1 mm/s^2 for a tick, 1/3600 mm, is 256 */

struct fx_run {
    uint8_t on, going, effect, play;   /* on: taken, until its last particle ends; going: its emitters run */
    int32_t size;                      /* thousandths */
    uint32_t tick, seed;
    int32_t alive;
    struct fx_mount m;
    struct { uint32_t credit, births; int16_t tail, joined; } e[FX_EACH];   /* joined: its next births go on from its last */
};

enum { FX_MOST_STREAK, FX_MOST_RIBBON, FX_MOST_BALL, FX_MOSTS };

struct fx_pool {
    const struct fx_table *t;
    struct fx_bit *bit;                /* the game's memory, n of them */
    int n, next;
    uint32_t tick;
    int32_t wind[3];                   /* Q16 m/s, the world's: the game's to set */
    uint16_t most[FX_MOSTS];           /* the widest drawn, thousandths of the picture's height: the game's to set;
                                          fx_init's are 25, 70, 500; what flies by the
                                          eye fast looks better with less: 8, 14, 400 */
    struct fx_run run[FX_RUNS];
    uint32_t born, lost;               /* births so far, and particles ended early for room */
    uint32_t drawn;                    /* polygons fx_draw drew, last time */
};

int  fx_load(struct fx_table *t, const uint8_t *rows, int n);   /* 0, or -1: damaged, or more than the table holds */
void fx_init(struct fx_pool *f, const struct fx_table *t, struct fx_bit *bit, int n);   /* n: up to 32767 */
/* Effect e on a mount, its first births in the next fx_tick: what names it
   to the calls below, or -1 if there is no such effect or no room. play:
   a number of the game's, a play the same for the same one and not alike
   for others. size: thousandths, 0 .. 100000; 1000 as it was made. */
int  fx_start(struct fx_pool *f, int e, const struct fx_mount *m, uint32_t play, int size);
/* These do nothing once it is over, so a game may keep a name too long. */
void fx_move(struct fx_pool *f, int run, const struct fx_mount *m);
void fx_stop(struct fx_pool *f, int run);   /* no more births of its emitters; what lives goes on, its mount too */
int  fx_on(const struct fx_pool *f, int run);   /* 1 until its last particle ends */
void fx_tick(struct fx_pool *f);
int  fx_live(const struct fx_pool *f);      /* particles alive */
/* Every particle the view sees, none farther than far (Q12 m). ramp: any
   of the place's that does not glow (place.h), for its light and fog. */
void fx_draw(struct fx_pool *f, const struct view *v, int32_t far, int ramp);

#endif
