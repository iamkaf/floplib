/* decal.h: colour laid over what is drawn, in a sized picture: paint on
   the visible surface inside a box (decal_draw, decal_on), and flat shapes
   in the world that show through (decal_veil). Call after drawing what is
   under it and before drawing anything that must not take it. No mesh or
   depth bias needed. A listed frame (list.h) holds all three.

   decal_draw: centre p, half width r and half thickness depth in Q12 metres. Project
   along world axis 0, 1 or 2 (x, y or z). The image runs across and down
   along (z,-y), (x,z) or (x,-y), respectively. Turn it clockwise by
   turns quarter turns. Image: side by side pixels of straight 0xAARRGGBB,
   kept by the caller until the bands are done. Opacity 0 .. 256. */
#ifndef RD_DECAL_H
#define RD_DECAL_H

#include "view.h"

void decal_draw(const struct view *v, const int32_t p[3], int axis, int32_t r, int32_t depth,
                const uint32_t *image, int side, int turns, int opacity);

/* The same turned any way and stretched: across is from the image's middle
   to the middle of its right side, down to the middle of its lower one, in
   Q12 metres, each at most 128 m along each axis. They need not be square to each other, nor alike
   in length; along one line, nothing is drawn. What is no more than depth
   off their plane, either side, takes the paint. A streak on the ground
   from a to b: p half way, across half of b - a, down its half width to
   the side. */
void decal_on(const struct view *v, const int32_t p[3], const int32_t across[3], const int32_t down[3], int32_t depth,
              const uint32_t *image, int side, int opacity);

/* A flat shape of one colour, blended over each pixel where nothing nearer
   is drawn: p its corners, 3 to 8 in order round it, convex, seen from
   either side; alpha how much of the colour at each corner, 0 .. 256, even
   between them on the picture. nearer, 0 .. 1023, brings it that many
   1024ths of the way to the eye, for its depth alone: a few lay it over
   the surface it is on. Shapes with a side in common, corner for corner,
   meet with no seam. Draw the sky first (frame.h's fr_blend), and all that is
   nearer or farther: what is drawn after covers it, or is not under it. */
void decal_veil(const struct view *v, const int32_t (*p)[3], const int *alpha, int n, uint32_t rgb, int nearer);

#endif
