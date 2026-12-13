/* decal.h: paint on the visible surface inside a box, in a sized
   picture. Call after drawing the receiving geometry and before drawing
   anything that must not take the paint. No mesh or depth bias needed.

   Centre p, half width r and half thickness depth in Q12 metres. Project
   along world axis 0, 1 or 2 (x, y or z). The image runs across and down
   along (z,-y), (x,z) or (x,-y), respectively. Turn it clockwise by
   turns quarter turns. Image: side by side pixels of straight 0xAARRGGBB,
   kept by the caller until the bands are done. Opacity 0 .. 256. */
#ifndef RD_DECAL_H
#define RD_DECAL_H

#include "view.h"

void decal_draw(const struct view *v, const int32_t p[3], int axis, int32_t r, int32_t depth,
                const uint32_t *image, int side, int turns, int opacity);

#endif
