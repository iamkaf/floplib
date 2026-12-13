/* render/ink.h: what a sized game (floplib.h's GAME_MAX_W, frame.h's
   bands) lays over its picture, its HUD: boxes, lines and words, smooth
   at whatever size the picture is, each edge blended by how much of a
   pixel it covers, never a block of pixels made bigger.

   Every x, y and width is in the ink's units: the game's own picture
   (GAME_W by GAME_H) scaled, square, to fit the frame, so that a HUD laid
   out for that picture stays its size and shape on any. The frame is
   ink_w by ink_h of them (ink_begin sets both): GAME_W by GAME_H at the
   game's own shape, wider in a wider window, taller in a taller. A HUD
   keeps to an edge by these: ink_w - 24 is 24 units in from the right.

   ink_begin, after fr_finish and before the first of the rest, starts the
   frame's ink; each of the rest is kept as a job of the bands' last
   stage, drawn after the edges are smoothed, in the order it was asked.
   a is how much of the colour, of 256. */

#ifndef INK_H
#define INK_H

#include <stdint.h>

extern int ink_w, ink_h;               /* the frame, in the ink's units */
void ink_begin(void);
void ink_box(int x0, int y0, int x1, int y1, uint32_t rgb, int a);   /* x0 .. x1, y0 .. y1 */
void ink_line(int x0, int y0, int x1, int y1, int width, uint32_t rgb, int a);   /* round at the ends */
void ink_dot(int x, int y, int width, uint32_t rgb, int a);   /* a round dot, width across, centred */
/* Words in text.h's font, each letter 6 * scale across and 7 * scale
   high, its strokes drawn smooth through the font's pixels (text.h's
   tx_glyph), with text.h's tx_shadow down and right of them, and '*' in
   tx_star when that is set. */
int  ink_text(int x, int y, const char *s, int scale, uint32_t rgb);   /* the x after */
void ink_centre(int cx, int y, const char *s, int scale, uint32_t rgb);
void ink_right(int rx, int y, const char *s, int scale, uint32_t rgb);
/* Colour in from the frame's edges: a at the edge, none `reach` in. */
void ink_edges(int reach, uint32_t rgb, int a);
/* The same toward one side: a where the way (dx, dy) from the frame's
   middle meets its edge, x right and y down, and less round from there,
   as the cosine to the fourth, none a quarter turn away. The frame is
   taken as square for the way, so each side spans a quarter turn. */
void ink_side(int reach, uint32_t rgb, int a, int dx, int dy);

#endif
