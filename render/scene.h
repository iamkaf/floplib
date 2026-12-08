/* scene.h: the ground and the sky, one call each, in the order a game
   makes them every frame.

   The rules:
   - Each draws through draw.h into frame.h's frame, for the view given,
     after dr_begin, and can be replaced alone.
   - The order is fixed: terrain_draw first, then whatever the game
     stands on it, then sky_draw. The terrain skips ground hidden behind
     ground it has already drawn, which holds only while every depth in
     the frame is its own; the sky must see everything else.
   - What one keeps between frames must depend only on the world and the
     place, never on the frames before: the same view draws the same
     pixels whatever came first. terrain_forget drops what the terrain
     keeps; a game calls it whenever the world or the place changes.
   - terrain_draw draws the ground out to place->far, as a mesh that grows
     coarser with distance (terrain.c), and asks the game only wd_height,
     wd_ground, wd_path, wd_shore and wd_glow (game.h).
   - sky_draw writes every pixel the others left empty (fr_z still 0), and
     gives every pixel they drew its fog's colour: the sky's behind it
     (sky.c). It may also write pixels that are not sky but look through
     to it, such as far hills on the horizon, by giving them a depth. */

#ifndef RD_SCENE_H
#define RD_SCENE_H

#include "view.h"

void terrain_draw(const struct view *v);
void terrain_forget(void);
/* A game that draws something over its own ground may say, just before
   terrain_draw, which ground it covers this frame: 1 for the quad from
   (x, z) to (x + s, z + s), its corners at heights y (x, then z, from
   the least: y[1] is x + s, y[2] z + s), drawn as two triangles, when
   every pixel of it will be drawn again, nearer, by what the game draws
   after (a paved avenue, a road, a floor). It is asked only of quads
   inside terrain_box. terrain_draw skips such a quad, and takes the hook
   for its one frame only. */
extern int (*terrain_under)(int32_t x, int32_t z, int32_t s, const int32_t *y);
extern int32_t terrain_box[4];         /* the ground it may say so of: x and z, least and most */
void sky_draw(const struct view *v);

#endif
