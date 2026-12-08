/* cast.h: a body's own shadow, cast by the world's sun on whatever the
   view has drawn (cast.c).

   - cs_begin readies the mask for a body whose feet are at (x, y, z),
     its middle `mid` over them and nothing of it higher than `top`
     (Q12 m), px pixels tall on the picture (its mask is the coarser the
     smaller it is); 0 when there is no light to cast it.
   - cs_fill takes each of its outlines in the world, n corners (8 at
     most, convex), as fg_body_trace hands them on. In the clean picture
     (game.h's RD_CLEAN) the mask holds how much of each cell the outlines
     cover, so its edge is the outline's own, not the cells' staircase.
   - cs_end casts it: the sun's share off every pixel the body hides from
     the sun, as a city's shadows take it, or on a world without
     them the same share of its light. Call it after what the shadow
     falls on is drawn and before the body itself is.
   - The light and the tone are every shadow's (shadow.h): a sun lower
     than SH_UP casts as if it stood at SH_UP, and nothing is cast out of
     the world's drawing before its light pass (sh_on).
*/

#ifndef CAST_H
#define CAST_H

#include "view.h"

int  cs_begin(int32_t x, int32_t y, int32_t z, int32_t mid, int32_t top, int32_t px);
void cs_fill(int32_t (*w)[3], int n);
void cs_end(const struct view *v);
void cs_flat(const struct view *v);    /* or, for what stands on level ground: cs_ground for cs_fill, */
void cs_ground(int32_t (*w)[3], int n);   /* each outline laid on the ground at once, and no cs_end, */
void cs_flat_end(void);                /* but cs_flat_end after the last: where the ground is no one plane the
                                          outlines went to the mask, and it casts them */
void cs_rays(const struct view *v, uint32_t sun_yaw, int32_t up, int col, int row, i64 *got, int32_t (*m)[3]);

#endif
