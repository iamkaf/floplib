/* render-game.h: what tests/image.c says to the renderer (render/game.h):
   floplib's own world record, and the ramps after floplib's that the
   textures' table names (render/tex.c). */

#ifndef RENDER_GAME_H
#define RENDER_GAME_H

#include "render/place.h"

extern const struct rd_place *place;
int32_t wd_height(int32_t x, int32_t z);
enum { RP_CROWN = RP_RING + 1, RP_UNION, RP_CLOTH, RP_COUNT };

#endif
