/* render-game.h: what tests/web/shade.c says to the renderer (render/game.h). */
#ifndef RENDER_GAME_H
#define RENDER_GAME_H

#include "render/place.h"

extern const struct rd_place *place;
int32_t wd_height(int32_t x, int32_t z);
#define RD_CASTERS "casters.h"

#endif
