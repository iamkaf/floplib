/* render-game.h: what tests/image.c says to the renderer (render/game.h):
   floplib's own world record, and the ramps after floplib's that the
   textures' table names (render/tex.c). */

#ifndef RENDER_GAME_H
#define RENDER_GAME_H

#include "render/place.h"

extern const struct rd_place *place;
int32_t wd_height(int32_t x, int32_t z);
/* the ground, for tests/shore, which draws the terrain */
enum { WD_GRASS, WD_ROCK };
#define WD_SIZE (2048 * FX_M)
int wd_ground(int32_t x, int32_t z);
int32_t wd_path(int32_t x, int32_t z);
int32_t wd_shore(int32_t x, int32_t z);
int32_t wd_glow(int32_t x, int32_t z);
enum { RP_CROWN = RP_RING + 1, RP_UNION, RP_CLOTH, RP_COUNT };

/* the tilt-shift (frame.h's fr_tilt), which tests/bands holds and
   tests/parts times; tests/bands builds the finish without it too */
#ifndef RD_TILT
#define RD_TILT 1
#endif

#ifdef BENCH_CARDS
#include "render/shadow.h"
#define RD_CARDS grove
#define RD_NCARDS 128
#define RD_CARD_PIC trees
extern struct card_at grove[RD_NCARDS];
extern const struct card trees[];
#endif

#endif
