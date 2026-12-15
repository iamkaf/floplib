/* particle.h: particles (particle.c): fire, smoke, sparks, debris and trails, for any
   game, drawn by the renderer as the eye sees them.

   A game names its kinds of particle in a table (struct pt_kind): how
   long one lives, how big it is at its birth and at its end, how bright,
   on which ramp (place.h), how it moves (drag, a rise or a fall, the
   wind), and what it becomes and leaves behind. It keeps a pool (struct
   pt_pool, its own memory), puts particles in it (pt_burst, pt_line), moves
   them once a tick (pt_tick) and draws them (pt_draw) between dr_begin and
   the finish, with the rest of its world, so they meet its geometry in the
   depth buffer.

   Integers only, and the same from every compiler; nothing in it reads a
   clock or allocates. A pool is the drawing's, not the game's: a game that
   keeps it outside the state it hashes stays the same game whether it is
   drawn or not.

   The shapes, each facing the eye:
   - PT_BALL: a lumpy ball of flat facets, a ring of them round a middle
     pushed toward the eye (two rings when it is large on the picture, a
     flat polygon when it is a few pixels), each facet lit by the place's
     sun as a face is (dr_light): smoke, cloud, dust. Its level is the
     kind's at its age times the facet's light.
   - PT_GLOW: the same ball lit from inside: its middle at the kind's level
     and its rim darker, unshaded by the sun: fire, a flash, a fireball.
     Put it on a ramp the place makes glow (place.h's glow) to keep it from
     the fog.
   - PT_SPARK: a streak along its way, as long as it goes in a tick and a
     half: a spark, a tracer's splash, a falling ember.
   - PT_SHARD: a flat triangle tumbling as it goes: debris.
   - PT_RIBBON: a strip from where it was put to its other end (pt_line):
     a contrail, a wingtip's vapour, a smoke trail laid tick by tick, each
     piece joined to the last.
   - PT_MIST (sized pictures): a soft particle using the pool's mist
     mask. Set pool.mist after pt_init to a 128 x 128 opacity map, 0 ..
     255, clear outside the inscribed circle. Keep it through the bands.
     Draw the sky before pt_draw. The particle takes the last colour
     on the ramp, l0 and l1 set opacity. It fades against geometry and
     does not obscure later drawing.

   Its life: a particle's age goes from 0 to its life; its radius from r0
   to r1 (with `bloom`, most of the growth comes early, as a fireball's
   does); its level from l0 to l1; past `fade` of its life it thins into
   the sky behind it, its fog going to full (the sky's colour where the
   eye sees it), so it is gone without a pop. A ball or a ribbon the eye
   comes near shrinks away (from 8 radii to 3, a ribbon's from 24 half
   widths to 8) rather than fill the picture. A kind with `next` becomes
   that kind when it ends, where it is and as it goes (a fireball into
   smoke); one with `trail` leaves one of that kind every `every` ticks
   (a burning shard's smoke). Each particle varies its life and size by up
   to `vary` / 256 either way, and starts turned its own way. */

#ifndef RD_PARTICLE_H
#define RD_PARTICLE_H

#include <stdint.h>
#include "../base/fix.h"
#include "view.h"

enum { PT_BALL, PT_GLOW, PT_SPARK, PT_SHARD, PT_RIBBON, PT_MIST,
       PT_GIVEN,                       /* a ball whose radius its caller has limited by the eye (fx.c): as PT_BALL, never shrunk here */
       PT_CLEAR };                     /* a glow whose rim keeps nine tenths of its middle's level (fx.c's): as PT_GLOW, which halves it */

struct pt_kind {
    uint8_t shape;                     /* PT_* */
    uint8_t ramp;                      /* the place's ramp it is drawn on */
    uint8_t l0, l1;                    /* its level at birth and at its end, 0 .. 255 */
    uint16_t life;                     /* ticks */
    uint8_t vary;                      /* its life and size vary by this / 256, either way */
    uint8_t fade;                      /* from this / 256 of its life it thins into the sky; 0 never */
    int32_t r0, r1;                    /* its radius at birth and at its end, Q12 m (a streak's or a strip's half width) */
    uint8_t bloom;                     /* 0 it grows evenly; 1 most of it early (an ease out) */
    uint8_t wind;                      /* 1: the pool's wind carries it */
    int8_t next;                       /* the kind it becomes at its end, or -1 */
    int8_t trail;                      /* the kind it leaves behind, or -1 */
    uint8_t every;                     /* ticks between, for trail */
    uint8_t spare;
    int32_t drag;                      /* Q16 of its speed kept each tick: 65536 none */
    int32_t rise;                      /* Q16 m/s added to its upward speed each tick; negative falls */
};

struct pt_bit {
    int32_t p[3];                      /* where, Q12 m */
    int32_t v[3];                      /* how it goes, Q16 m/s */
    int32_t e[3];                      /* a ribbon's other end, Q12 m */
    uint16_t age, life;                /* ticks; life 0: free */
    uint16_t turn;                     /* how it is turned on the picture, 1/65536 */
    int16_t spin;                      /* how it turns a tick */
    uint16_t size;                     /* Q8: 256 the kind's own */
    uint8_t kind, seed;
};

struct pt_pool {
    struct pt_bit *bit;                /* the game's memory, n of them */
    int n;
    const struct pt_kind *kind;        /* the game's table */
    int nkinds;
    uint32_t seed;                     /* the pool's own, for what varies */
    int32_t wind[3];                   /* Q16 m/s */
    int next;                          /* where pt_add looks first */
    const uint8_t *mist;               /* PT_MIST mask, or 0 to omit */
    uint32_t drawn;                    /* polygons pt_draw drew, last time */
};

void pt_init(struct pt_pool *f, struct pt_bit *bit, int n, const struct pt_kind *kind, int nkinds, uint32_t seed);
void pt_clear(struct pt_pool *f);      /* every particle gone */
/* One particle of kind k at p, going v (Q16 m/s, or 0), its size Q8 (256
   the kind's own): its slot, or -1 if k is no kind. A full pool gives the
   oldest by its life's share. */
int  pt_add(struct pt_pool *f, int k, const int32_t p[3], const int32_t v[3], int size);
/* n of kind k round p: each going v and up to `spread` (Q16 m/s) more
   any way, from up to `scatter` (Q12 m) away */
void pt_burst(struct pt_pool *f, int k, const int32_t p[3], const int32_t v[3], int n, int32_t spread, int32_t scatter,
              int size);
/* A ribbon of kind k from a to b, going v (or 0) */
int  pt_line(struct pt_pool *f, int k, const int32_t a[3], const int32_t b[3], const int32_t v[3], int size);
void pt_tick(struct pt_pool *f);       /* once a tick: each moves, ages, becomes, leaves its trail, ends */
int  pt_live(const struct pt_pool *f); /* how many are alive */
/* Draws every particle the view sees, through dr_poly (draw.h): between
   dr_begin and the finish, with the place's sun and fog. far (Q12 m): none
   farther is drawn. */
void pt_draw(struct pt_pool *f, const struct view *v, int32_t far);
uint32_t pt_digest(const struct pt_pool *f, uint32_t h);   /* the particles, hashed: a test's */

#endif
