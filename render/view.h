/* view.h: the camera, and how the world lands on the picture.

   The rules:
   - The eye is at (x, y, z) in Q12 metres (fix.h), looking along its
     heading, yaw, and its pitch: positive looks up, kept
     within +-80 degrees. The view never rolls, so the horizon is always
     level on the picture.
   - The eye's frame is (r, u, a): right, up and ahead, in Q12 metres. A
     point ahead of the eye has a > 0.
   - Projection is a true pinhole, with VW_F the focal length in pixels:
     the picture spans 90 degrees across and 59 degrees down. A point lands
     at column FR_W/2 + r * VW_F / a and row FR_H/2 - u * VW_F / a, where a
     pixel's centre is at +0.5: pixel (0, 0) covers 0 .. 1.
   - Nothing nearer than VW_NEAR ahead is drawn; draw.h clips there.
   - vw_set fills in the sines; set a view's fields only through it.
     They are read between the sine table's entries, and vw_set_fine
     takes the angles in 1/256 of a unit (fix.h): a camera that turns
     slowly keeps its angles that fine, and its ease, so
     the picture moves a little every frame and never steps. vw_cam
     turns by them in Q22 (sy22 ..): in Q14, rounded afresh every frame
     of a slow turn, they carried edges over pixels' centres and back.
   - vw_ray gives the direction, in the world, of the ray through a
     pixel's centre: (2c - FR_W + 1, FR_H - 1 - 2r, 2 VW_F) * 64 in the
     eye's frame, so its length is in 1/128 of a pixel, under 2^17. What
     draws without geometry (the sky) starts from it.
   - vw_rays gives the rays through the pixels as a start and two steps,
     VW_FINE bits finer than vw_ray's: the ray through (c, r) is
     (o + c x + r y) >> VW_FINE. They are vw_cam's backwards, to the
     sines' own scale, so a point along one lands where vw_cam puts it. A
     picture cast a ray a pixel steps by these, never by the difference
     of two of vw_ray's: those are rounded to whole units of a ray 40960
     long, and stepped across the picture they land up to 6 pixels off
     where vw_cam puts the same point, by an amount that changes with
     every heading (the core of a planet seen to fidget).
     Stepped by these, every pixel is within a fraction of one
     (a check holds them to it).
   - vw_zoom narrows the view, Q8, or widens it, below 256 (a dash): above 256, vw_cam's right and up are
     that much larger and vw_ray's and vw_rays' ahead longer, so the
     picture is that much enlarged about its middle (a gun aimed). vw_set makes it 256, none; only
     the picture's view is given more, never a view the game decides by.
     It costs vw_cam nothing: its right and up turn by sines already
     scaled.
   - A view that rolls (game.h's RD_ROLL, which a game defines where
     every file sees it before this header: its manifest): the eye may
     face any way, upside down included, and vw_cam turns by a matrix,
     its rows the eye's right, up and ahead as world vectors, Q22.
     vw_set_axes sets it from those three (any length near one, Q30;
     made square to one another and to length one here); vw_set_fine
     sets it from a heading and a pitch as ever. vw_ray, vw_rays and
     what turns a point back (draw.c's texture, its lamp) turn by the
     same rows, backwards. The heading and pitch fields are the ahead
     row's, for what reads them; the sky's bands (sky.c) and the
     terrain's hiding of ground behind ground (terrain.c) hold only for
     a level eye (vw_level), so a game that rolls draws its own sky, and
     the terrain hides nothing while the eye leans. Without RD_ROLL
     none of it is compiled: the view is as it was, byte for byte. */

#ifndef VIEW_H
#define VIEW_H

#include "../base/fix.h"

#if defined RD_ROLL && RD_ROLL
#define VW_ROLL 1
#else
#define VW_ROLL 0
#endif

#ifdef GAME_MAX_W
extern int vw_f;                       /* a sized picture's: frame.h's fr_size sets it */
#define VW_F    vw_f
#elif defined RD_W
/* a size of the game's own (frame.h): as fr_size's, 90 degrees across at
   16 by 9 and never less either way */
#define VW_F    (RD_W / 2 < RD_H * 8 / 9 ? RD_W / 2 : RD_H * 8 / 9)
#else
#define VW_F    320                    /* focal length, pixels: FR_W / 2 */
#endif
#define VW_NEAR (FX_M / 10)            /* 10 cm */

struct view {
    int32_t x, y, z;                   /* the eye, Q12 metres */
    uint32_t yaw;                      /* 0 looks along +z, 0x4000 along +x */
    int32_t pitch;                     /* + looks up; 1/65536 of a turn */
    int32_t sy, cy, sp, cp;            /* their sines and cosines, Q14 */
    int32_t zoom;                      /* Q8: 256 none; more narrows the view, less widens it */
    int32_t sy22, cy22, sp22, cp22;    /* the same in Q22, which vw_cam turns by: in Q14, rounded afresh every frame
                                          of a slow turn, they carried edges over pixels' centres and back */
    int32_t rcy, rsy, ucp, usp;        /* cy22, sy22, cp22, sp22 times zoom: vw_cam's right and up, Q22 */
#if VW_ROLL
    int32_t m[3][3];                   /* the eye's right, up and ahead, world vectors, Q22, square and of length one */
    int32_t mz[2][3];                  /* right and up times zoom: what vw_cam turns by */
#endif
};

struct cam { int32_t r, u, a; };       /* a point in the eye's frame, Q12 metres */
#define VW_FINE 8                      /* vw_rays' rays are this many bits finer than vw_ray's */
struct vw_rays { i64 o[3], x[3], y[3]; };   /* the ray through pixel (0, 0), and its steps across and down */
struct dir { int32_t x, y, z; };       /* a direction in the world */

void       vw_set(struct view *v, int32_t x, int32_t y, int32_t z, uint32_t yaw, int32_t pitch);
void       vw_set_fine(struct view *v, int32_t x, int32_t y, int32_t z, uint32_t yaw8, int32_t pitch8);   /* angles in 1/256 of a unit */
void       vw_zoom(struct view *v, int32_t zoom);
/* The eye at (x, y, z) looking at (tx, ty, tz): vw_set_fine's heading and
   pitch worked out from them (fix.h's fx_atan2_8), so a camera can be
   given a place and what it watches, its turn kept as fine as the angles
   are. The two must lie less than 2^31 apart along each axis; a target
   straight above or below has no heading and gives 0. */
void       vw_look_at(struct view *v, int32_t x, int32_t y, int32_t z, int32_t tx, int32_t ty, int32_t tz);
#if VW_ROLL
/* The eye at (x, y, z) facing any way: its right, up and ahead, world
   vectors of length near one, Q30. Ahead is kept; up is made square to it
   and right to both. */
void       vw_set_axes(struct view *v, int32_t x, int32_t y, int32_t z, const int32_t right[3], const int32_t up[3],
                       const int32_t ahead[3]);
/* Whether the eye is level: its right lies flat and its up points up. */
static inline int vw_level(const struct view *v) { return v->m[0][1] == 0 && v->m[1][1] > 0; }
/* A point in the eye's frame (r, u, a) back into the world, less the eye:
   the rows turned backwards. r and u without the zoom. */
static inline void vw_back(const struct view *v, i64 r, i64 u, i64 a, i64 w[3])
{
    for (int k = 0; k < 3; k++)
        w[k] = (r * v->m[0][k] + u * v->m[1][k] + a * v->m[2][k]) >> 22;
}
#else
static inline int vw_level(const struct view *v) { (void)v; return 1; }
#endif
/* Turn by the heading about y, then by the pitch about the right axis
   (or, rolling, by the rows). Inline: it is asked of every corner drawn,
   a quarter of a million a tick in a city's street, and its call was a
   third of its cost. */
static inline __attribute__((always_inline)) struct cam vw_cam(const struct view *v, int32_t x, int32_t y, int32_t z)
{
    i64 dx = x - v->x, dy = y - v->y, dz = z - v->z;
#if VW_ROLL
    struct cam c;

    c.r = (int32_t)((dx * v->mz[0][0] + dy * v->mz[0][1] + dz * v->mz[0][2]) >> 22);
    c.u = (int32_t)((dx * v->mz[1][0] + dy * v->mz[1][1] + dz * v->mz[1][2]) >> 22);
    c.a = (int32_t)((dx * v->m[2][0] + dy * v->m[2][1] + dz * v->m[2][2]) >> 22);
    return c;
#else
    i64 h = (dx * v->sy22 + dz * v->cy22) >> 22;    /* ahead, along the ground */
    struct cam c;

    c.r = (int32_t)((dx * v->rcy - dz * v->rsy) >> 22);
    c.u = (int32_t)((dy * v->ucp - h * v->usp) >> 22);
    c.a = (int32_t)((dy * v->sp22 + h * v->cp22) >> 22);
    return c;
#endif
}
struct dir vw_ray(const struct view *v, int col, int row);
void       vw_rays(const struct view *v, struct vw_rays *r);
void       vw_depth_rays(const struct view *v, struct vw_rays *r); /* scale a stored camera depth along these rays */
/* a dev build's (FLOP_DEV), declared in every build: */
extern struct view vw_seen;            /* the dev build's: the view the last picture's world was drawn from, */
extern int vw_seen_own;                /* or, non-zero, one a part drew from itself and set (a check) */

#endif
