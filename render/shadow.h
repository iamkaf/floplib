/* shadow.h: every shadow in the game, by one rule (Kaf, K-0650: "Just make
   all the shadows in the game consistent"):

     Everything that stands out of doors casts its own shape from its
     place's one light, the sun's heading from at least SH_UP degrees up,
     and where that shape falls it takes off the share of the light that
     the light gives there, the same tone for a house, a tree, a stone, a
     person and a creature.

   Not indoors (a room the game lights itself: game.h's RD_INDOORS), by
   night, nor on a world lit from the ground: a light no direction
   stands for (game.h's RD_NO_SUN).

   How (shadow.c says more):
   - The share: dr_light leaves in dr_sun what of a face's level the
     light gives (the hard finish's sun part, or the soft finish's Lambert
     term for the light at SH_UP or higher), and while sh_on is set
     dr_poly writes it into bits 24 to 31 of every word it draws (frame.h)
     that does not glow. sh_dark takes it off a pixel: the one way any
     shadow darkens.
   - What stands in place: three levels of cast heights round the player
     (made a share a tick, sh_tick),
     laid along the light (the architecture study's grid, once a
     city's alone), made from every caster the game names (game.h's RD_CASTERS), each a list
     of frustums, and the ground. sh_light, after everything is drawn and
     before the sky, takes the share off every pixel something stands
     between it and the light, and leaves bits 24 to 31 at 0.
   - What moves (people, creatures): its outline cast into a
     mask each frame as it is drawn (cast.h), the same light, sh_dark.
   - What a part works out itself (a shadow laid on a floor as a shape):
     sh_decal, its outline in the world on what it falls on; at the pass
     it takes the light's share off what is drawn there, at that depth.
   - sh_at says whether a point is in the levels' shadow, for what draws
     its own shade (a city's painted cards).
   - sh_again: the casters changed (a world arrived, a thing fell); the
     levels are made again round the player.
*/

#ifndef SHADOW_H
#define SHADOW_H

#include "view.h"

#ifndef DV
#define DV(name, v) (v)                /* a game's dev build may make it a number it tunes */
#endif
#define SH_UP DV(SH_UP, 35)            /* degrees: every shadow is cast from a light at least this high */

/* A frustum that casts: centre o of its foot, its local x and z axes in
   the world (Q14), half sizes bx, bz at its foot y0 and tx, tz at y0 + h,
   Q12 metres. */
typedef void sh_solid_fn(const int32_t o[3], const int32_t ax[3], const int32_t az[3], int32_t bx, int32_t bz,
                         int32_t tx, int32_t tz, int32_t y0, int32_t h);

/* Outside a city (where it marks water), a pixel's share of 254 says
   it shades itself from the levels, as plants that cast do
   (their cards stand inside the frustums they cast as): the pass
   leaves it, and what moves (a person's shadow, cast.h) takes DR_SOME's
   share off it, as off every other plant. */
#define SH_SELF 254

extern int sh_off;                     /* for a check: no shadows drawn, a city's water moved still */
extern int sh_on;                      /* this frame's light pass will run: dr_poly marks the share */
void sh_dir(int32_t d[3]);             /* towards the light, Q14: the sun's heading, at least SH_UP up */
void sh_dark(uint32_t *g);             /* a pixel in shadow: its share of the light off (SH_SELF's too) */
void sh_begin(void);                   /* after dr_begin, in the world's drawing: whether this frame is lit, out of doors */
void sh_tick(int32_t x, int32_t z);    /* each tick: the levels made round where the player stands, a share a tick */
void sh_again(void);
void sh_refresh(void);                 /* changed scenery in the same world: swap each level once remade */
void sh_prepare_landing(int32_t x, int32_t z);
void sh_touchdown(void);
void sh_cost(int32_t units);           /* a caster's own work, in cells written, for a tick's share (a CASTER row) */
int  sh_here(void);                    /* the levels are being made for the world the game is on (a CASTER row) */
void sh_decal(const int32_t (*w)[3], int n);   /* a shadow a part lays itself, n <= DR_MAXN corners in the world */
void sh_decal_now(const struct view *v, const int32_t (*w)[3], int n);   /* the same, laid at once on what is drawn so far */
struct sh_axis {
    i64 eye, low, high, start, right, down;
};
void sh_axis(struct sh_axis *a, const struct vw_rays *r, i64 x, i64 z,
             int32_t nx, int32_t nz, i64 low, i64 high);
void sh_area(int (*fn)(int x, int y), const struct sh_axis *axes, int n); /* in a LATE row: pixel (x, y) in a part's own shadow, fn 1; 0 not; 2 not lit (shadow.c's tiles) */
void sh_make(void);                    /* the light and an empty set of levels, for the place now */
int  sh_follow(int32_t x, int32_t z);
int  sh_at(int32_t x, int32_t y, int32_t z);
int  sh_ahead(int32_t x, int32_t z, int32_t budget);   /* the levels made round (x, z) as sh_follow makes them at once, a share a call: 1 once all are */
uint32_t sh_hash(uint32_t h);          /* the levels, hashed on from h: a harness's */
/* A card (game.h's RD_CARDS): a picture that stands upright at a point
   on the ground and faces the eye, its height Q12 m, which casts as a slab
   square to the light, its silhouette column by column. */
struct card { uint16_t w, h; const uint8_t *px; };   /* 255: clear */
struct card_at { int32_t x, y, z, h; uint8_t pic, flip; };

extern const uint8_t shadow_dim[16];   /* a painted picture's entry in shadow, by its entry in the sun */
void sh_light(const struct view *v);

#endif
