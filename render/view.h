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
     every heading (the core of the planet seen to fidget, Kaf, K-0280).
     Stepped by these, every pixel is within a fraction of one
     (a check holds them to it).
   - vw_zoom narrows the view, Q8, or widens it, below 256 (a dash): above 256, vw_cam's right and up are
     that much larger and vw_ray's and vw_rays' ahead longer, so the
     picture is that much enlarged about its middle (a gun aimed). vw_set makes it 256, none; only
     the picture's view is given more, never a view the game decides by.
     It costs vw_cam nothing: its right and up turn by sines already
     scaled. */

#ifndef VIEW_H
#define VIEW_H

#include "../base/fix.h"

#define VW_F    320                    /* focal length, pixels: FR_W / 2 */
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
};

struct cam { int32_t r, u, a; };       /* a point in the eye's frame, Q12 metres */
#define VW_FINE 8                      /* vw_rays' rays are this many bits finer than vw_ray's */
struct vw_rays { i64 o[3], x[3], y[3]; };   /* the ray through pixel (0, 0), and its steps across and down */
struct dir { int32_t x, y, z; };       /* a direction in the world */

void       vw_set(struct view *v, int32_t x, int32_t y, int32_t z, uint32_t yaw, int32_t pitch);
void       vw_set_fine(struct view *v, int32_t x, int32_t y, int32_t z, uint32_t yaw8, int32_t pitch8);   /* angles in 1/256 of a unit */
void       vw_zoom(struct view *v, int32_t zoom);
/* Turn by the heading about y, then by the pitch about the right axis.
   Inline: it is asked of every corner drawn, a quarter of a million a
   tick in a city's street, and its call was a third of its cost. */
static inline __attribute__((always_inline)) struct cam vw_cam(const struct view *v, int32_t x, int32_t y, int32_t z)
{
    i64 dx = x - v->x, dy = y - v->y, dz = z - v->z;
    i64 h = (dx * v->sy22 + dz * v->cy22) >> 22;    /* ahead, along the ground */
    struct cam c;

    c.r = (int32_t)((dx * v->rcy - dz * v->rsy) >> 22);
    c.u = (int32_t)((dy * v->ucp - h * v->usp) >> 22);
    c.a = (int32_t)((dy * v->sp22 + h * v->cp22) >> 22);
    return c;
}
struct dir vw_ray(const struct view *v, int col, int row);
void       vw_rays(const struct view *v, struct vw_rays *r);
void       vw_depth_rays(const struct view *v, struct vw_rays *r); /* scale a stored camera depth along these rays */
/* a dev build's (FLOP_DEV), declared in every build: */
extern struct view vw_seen;            /* the dev build's: the view the last picture's world was drawn from, */
extern int vw_seen_own;                /* or, non-zero, one a part drew from itself and set (a check) */

#endif
