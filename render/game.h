/* game.h: what a game says to the renderer. Every file of render/ includes
   this first: it includes the game's own render-game.h, found on the
   include path, and gives what that leaves unsaid its default.

   What render-game.h must give:
   - `place`, the world drawn now: a pointer to a struct with the fields
     of place.h's struct rd_place, by those names (or that struct).
   - For the terrain (terrain.c) and the shadows (shadow.c), the ground:
     int32_t wd_height(int32_t x, int32_t z), its height, Q12 m;
     int wd_ground(int32_t x, int32_t z), its kind, WD_ROCK for rock;
     int32_t wd_path(int32_t x, int32_t z), how far from a path's edge,
     Q12 m, below 0 on it; int32_t wd_shore(int32_t x, int32_t z), the
     same from the water's edge, which the terrain draws up to 50 m
     wider on its far, coarse levels, so that a river never slips between
     their corners: a sea's must rise steeply from its shore, or the far
     land drowns (a height times 256 does); int32_t wd_glow(int32_t x, int32_t z),
     light the ground gives, 0 none; and WD_SIZE, the side of the region
     the ground covers, Q12 m.

   What it may give, each with its default:
   - FLOP_DEV: a dev build (dr_none, vw_seen).
   - RD_INDOORS, an expression, non-zero while the eye is in a room the
     game draws itself: dr_poly hands each polygon to
     RD_INDOOR_POLY(v, n, ramp, cull), unfogged, and no shadow is cast.
     Default 0.
   - RD_PLAIN: 1 when the game draws no image on a face (draw.h's
     dr_img), gives no polygon its own texture axes (dr_tex) and no
     travel to stretch the texture by (tex.h's tex_motion): dr_poly is
     compiled without them, and costs what it did before them; set, they
     are not read. Default 0.
   - RD_CLEAN: 1 for a clean picture, no ordered pattern on it: the soft
     finish (frame.h) shows each level as its ramp's two nearest entries
     mixed by how far it lies between them, and the fog over it mixed in
     by its amount, each in full colour; a textured span takes its two
     nearest levels of detail mixed (draw.c), where the pattern chose one;
     and a body's own shadow is cast from how much of each cell of its mask
     the outline covers (cast.c), its edge the outline's, not the cells'.
     The hard finish (look.flat) and the sky's own patterns (place.h's
     arch.dither, sky.bands) are as they were. Default 0: the pattern, and
     the code compiled as it was.
   - RD_TINT: 1 for RGB light on images (draw.h, model.h). Like
     RD_ROLL, define it in the manifest so all files see the same
     struct dv. Default 0, a single light level.
   - RD_FACE: 1 where a list (RD_LIST) keeps the faces' word with each
     polygon (draw.h's dr_nbuf), for a game that lights its picture
     itself: pass.h's fr_paint reads it back as face(p). A picture of one
     size's; read only with RD_LIST. Define it in the manifest. Default 0.
   - RD_ROLL: 1 for a view that rolls (view.h): an eye that faces any
     way, upside down included. It changes struct view, so it is defined
     where every file sees it before view.h, the game's manifest, not
     here. Default 0: the view never rolls, compiled as it was.
   - RD_HEARING and RD_HEAR_SIDE(w, n): while RD_HEARING, each face
     dr_poly is given, its n corners back in the world (int32_t [n][3],
     Q12 m), for a check of what stands where. Default none.
   - RD_DIM(struct look *): fr_look's palette changed before it is used
     (a world's colours draining). Default none.
   - RD_OWN_GIVEN: the ramps fr_own_ramp may give colours of their own,
     a bit each. Default all.
   - RD_NO_STARS(): non-zero hides the stars. Default 0.
   - RD_HUNG: 0 leaves out what hangs in the sky (sky.c: the stars, the
     bodies and the ring across it) and its code, about 6 KB before
     packing in a sized picture's build, for a game whose skies have
     none. Default 1.
   - RD_GROUND(x, z): the ground a body's shadow falls on (cast.c), a
     room's floor included. Default wd_height.
   - The shadows (shadow.c):
     RD_CASTERS, a file of rows (a header name, "x.h" or <x.h>), each
     CASTER(part, n, call), n how many
     casters the part has now and call handing caster i's solids to
     `out` if it reaches the box x0, z0 .. x1, z1 (shadow.h's
     sh_solid_fn), or LATE(part, call), a shadow the part lays itself
     after the levels: the file is included once at the top with neither
     defined, for its declarations, then once with each defined. Default
     none ("none.h").
     RD_HERE(): the world being drawn is the one the levels are made for.
     Default 1.
     RD_NO_SUN(): this world's light comes from no one direction: no
     shadows. Default 0.
     RD_SHADOWS_AHEAD(): the game makes the levels itself, ahead of the
     eye (sh_ahead): sh_tick leaves them. Default 0.
     RD_CARDS, RD_NCARDS and RD_CARD_PIC: on a city (place.h), the cards
     standing (struct card_at, shadow.h), how many, and their pictures
     (struct card), which cast. Default none.
     RD_PAINT0 and RD_PAINT1: the two ramps a card's sixteen entries are
     drawn in, 0 .. 7 and 8 .. 15, which a shadow turns to their shaded
     entries. Default RP_SKY, for a game without cards.
     RD_WATER_RAMP: the ramp a river or a sea is drawn in (wd_shore), by
     the light of the sky it mirrors. Default RP_SKY, the sky's own
     colours; another gives the water colours of its own.
     RD_WATER(g, x, y, z): on a city, a pixel of water (a share of 254),
     its word g and where it is: the game's to move and light. Default
     none.
     RD_BEACH: how near the water's edge the ground is WD_ROCK's, as a
     beach, Q12 m as wd_shore gives it: the terrain cuts its edge where it
     runs, and asks wd_ground nothing. Default 0: wd_ground says each
     quad's kind.
   - RD_TILT: 1 for the tilt-shift in a sized picture (frame.h's
     fr_tilt). Default 0: the finish compiled as it was, without its
     2.5 KB of code and the halved picture's room.
   - RD_INK_FONT: the outline font ink.c draws its words in (ink.h's
     ink_words), a header made by tools/inkfont from the game's own
     TrueType font (a header name, "x.h" or <x.h>). The game ships its
     font's notice in its own credits, and pack/credits needs no ink part
     for it. Default render/ink-font.h, Noto Serif Medium.
   - RD_SPAN(what): the work since the last mark was that name's, for a
     harness that counts. Default nothing.
   - RD_EDGES: a harness's count of how the shadows decided each pixel
     (cast.c's cs_laid ..., shadow.c's sh_why). Default off. */

#ifndef RD_GAME_H
#define RD_GAME_H

#include "render-game.h"

#ifndef RD_INDOORS
#define RD_INDOORS 0
#define RD_INDOOR_POLY(v, n, ramp, cull) ((void)0)
#endif
#ifndef RD_PLAIN
#define RD_PLAIN 0
#endif
#ifndef RD_TILT
#define RD_TILT 0
#endif
#ifndef RD_ROLL
#define RD_ROLL 0
#endif
#if defined VIEW_H && VW_ROLL != RD_ROLL
#error "RD_ROLL is defined after view.h was read: define it in the game's manifest"
#endif
#ifndef RD_CLEAN
#define RD_CLEAN 0
#endif
#ifndef RD_OWN_GIVEN
#define RD_OWN_GIVEN 0xffffffffu
#endif
#ifndef RD_NO_STARS
#define RD_NO_STARS() 0
#endif
#ifndef RD_HUNG
#define RD_HUNG 1
#endif
#ifndef RD_GROUND
#define RD_GROUND wd_height
#endif
#ifndef RD_CASTERS
#define RD_CASTERS "none.h"
#endif
#ifndef RD_HERE
#define RD_HERE() 1
#endif
#ifndef RD_NO_SUN
#define RD_NO_SUN() 0
#endif
#ifndef RD_SHADOWS_AHEAD
#define RD_SHADOWS_AHEAD() 0
#endif
#ifndef RD_CARDS
#define RD_NCARDS 0
#endif
#ifndef RD_PAINT0
#define RD_PAINT0 RP_SKY
#define RD_PAINT1 RP_SKY
#endif
#ifndef RD_WATER_RAMP
#define RD_WATER_RAMP RP_SKY
#endif
#ifndef RD_BEACH
#define RD_BEACH 0
#endif
#ifndef RD_WATER
#define RD_WATER(g, x, y, z) ((void)(g))
#endif
#ifndef RD_SPAN
#define RD_SPAN(what) ((void)0)
#endif

#endif
