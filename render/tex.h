/* tex.h: generated textures on near surfaces (the art-texture study).

   A texture does not colour a pixel: it moves the level a pixel gets
   along its ramp, so the dither and the palette still do the finishing,
   and the same stone reads in any world's palette.

   The rules:
   - tex_make generates every material's tile and its smaller copies, once,
     at load; it is the only call that takes long. Calling it again gives
     the same bytes.
   - A material is chosen by the ramp a polygon is drawn in (place.h),
     through tx_of: the ground ramps, walls, roof and stones have one; the
     sky, the fog and glowing ramps have none and stay flat.
   - Nothing carries texture coordinates. draw.c takes them from where a
     pixel is in the world: the ground's from x and z; a wall's from its
     own horizontal axis and y; anything facing mostly up from x and z.
     So draw.c needs the view each frame: call tex_view after dr_begin,
     before anything is drawn. Without it the frame is drawn flat. A
     polygon drawn under draw.h's dr_tex takes them from it instead.
   - Texture is full strength up to TX_NEAR from the eye and fades to flat
     at TX_FAR, by which the smaller copies have taken it to its mean, so
     no floor's pattern stops at a line; beyond that, a polygon costs what
     it did without texture.
   - Each tile is TX_SIZE texels a side and wraps; a smaller copy halves
     it, down to one texel, each the mean of the four above it. A texel is
     0 .. 255, centred on 128, which leaves the level as it was. */

#ifndef TEX_H
#define TEX_H

#include "frame.h"
#include "view.h"

#define TX_LOG   7
#define TX_SIZE  (1 << TX_LOG)         /* 128 texels a side */
#define TX_MIPS  (TX_LOG + 1)          /* 128 .. 1 */
#define TX_BYTES (TX_SIZE * TX_SIZE * 4 / 3 + 1)
#define TX_NEAR  (30 * FX_M)           /* full strength to here */
#define TX_FAR   (160 * FX_M)          /* flat from here: by then the smallest copies have taken the pattern to its mean */

/* The ground's first, in the order of its ramps; then what stands. */
enum { TX_GRASS, TX_ROCK, TX_PATH, TX_WALL, TX_ROOF, TX_STONE, TX_COUNT };

/* One more tile, grain, which every material shows at eight times its
   own scale where a texel is bigger than a few pixels, so that what is
   right in front of the eye is not smooth. */
#define TX_GRAIN TX_COUNT

/* A city's finish (frame.h's look.flat) has no texture but on the
   ground: its squares' flagstones and its streets' slabs, two more tiles
   after the grain. tx_flat is its tx_of. */
enum { TX_FLAGS = TX_GRAIN + 1, TX_SLABS, TX_TILES };

struct tex {
    uint8_t  sh;                       /* 2^sh texels a metre */
    uint8_t  contrast;                 /* how far a texel moves the level, 0 .. 255 */
};

extern uint8_t tx_tile[TX_TILES][TX_BYTES];    /* mip 0, then 1 .. TX_LOG; then grain, then the finish's */
extern const struct tex tx_mat[TX_TILES];
extern const int8_t tx_of[FR_RAMPS];   /* each ramp's material, or -1 */
extern const int8_t tx_flat[FR_RAMPS]; /* the same, in a city's finish */
#if RD_LIST
extern uint32_t tx_made;               /* another each time tex_make is done (list.h) */
#endif
extern int tex_off;                    /* set, draw.c draws every surface without its texture: for a check that tells the pattern apart */

void tex_make(void);
void tex_view(const struct view *v);   /* in draw.c */
/* How far the eye travels this tick, Q12 metres, when it is the player's
   own and they are moving (the game sets it each frame, 0 otherwise). A
   joint narrower than twice that is on a pixel for one frame and gone
   the next, every joint of a paving at once, a great deal of flicker (of
   7,000 pixels a frame that changed and changed back
   on a city's walk, 6,600 were the paving's joints, then 12 cm wide
   under an eye that covers 10 cm a tick). The paving's joints are 25 cm
   and soft, which holds at a walk (tex.c, chosen by eye); faster
   than that (a dash), a joint the eye passes in a tick is thinned where
   the tick moves it more than a pixel, and gone at two: plain under the
   feet, as a blur would leave it, its pattern kept farther off, and all
   of it back the tick the eye slows (draw.c's span). Only the hard
   finish's paving has such joints; the other worlds' textures are as
   they were. */
extern int32_t tex_travel;

/* How far the eye moved this tick, Q12 metres in the world, set by a
   game whose eye is fast (a car's chase camera); 0, the default, leaves
   every surface as it was. A surface whose texels slide past the eye
   faster than a fraction of a texel a tick shows each pixel a new texel
   every frame, and the whole of it boils (a study for a racing game: 5%
   of the picture's pixels changing and changing back at any racing
   speed). So
   each of a surface's two texture axes is stretched, by a power of two,
   until the eye passes about a quarter of a texel along it a tick: a
   road's grain is drawn out into streaks along it at speed, as a blur
   would leave it, and kept across it. The stretch is anchored in the
   world, so polygons meet, and the grain finer than the texture goes
   while it lasts. Give it steady: the travel averaged over a few ticks,
   or a stretch on the edge of the next power of two changes, and the
   pattern with it, as the travel wavers. The finish (frame.h's
   look.flat) is left as it was. */
extern int32_t tex_motion[3];

/* Where mip level m starts in a tile. */
#define TX_MIP(m) ((TX_SIZE * TX_SIZE - (TX_SIZE * TX_SIZE >> 2 * (m))) * 4 / 3)

#endif
