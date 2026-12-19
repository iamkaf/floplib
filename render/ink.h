/* render/ink.h: what a game lays over its picture, its HUD, a sized
   game's (floplib.h's GAME_MAX_W, frame.h's bands) or one of one size
   (ink_onto, below): boxes, lines and words, smooth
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
   a is how much of the colour, of 256.

   The finer work below (rules, rings, paths and the outline font's words)
   takes every x, y, width and radius in sixteenths of a unit (INK_F to
   one), so that a rule a third of a unit wide is a pixel at 1920 x 1080
   and lands between whole units. */

#ifndef INK_H
#define INK_H

#include <stdint.h>

extern int ink_w, ink_h;               /* the frame, in the ink's units */
void ink_begin(void);
/* A game of one size (no GAME_MAX_W) inks its own picture, GAME_W by
   GAME_H, a unit a pixel: ink_onto names the picture, each frame
   before the first of the rest, and each shape is then drawn onto it at
   once, over what is there. */
void ink_onto(uint32_t *px);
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

/* ---- the finer work, in sixteenths of a unit */

#define INK_F 16
/* A line, round at the ends, any width: a hairline finer than a pixel
   covers as much as its width. */
void ink_rule(int x0, int y0, int x1, int y1, int width, uint32_t rgb, int a);
/* A circle's outline, r to the middle of its stroke: smooth at any size,
   never straight pieces. A width of 2 * r or more fills it, a disc. */
void ink_ring(int x, int y, int r, int width, uint32_t rgb, int a);
/* A path of lines and quadratic curves, filled or stroked. ink_move
   starts a contour, and a new path once the last was filled or stroked,
   so a path can be filled and then stroked round its edge. The curves are
   cut into lines finer than a fifth of a pixel at the frame's size. A
   path holds INK_PATH points so cut; past that, the rest is left out. */
#define INK_PATH 2048
void ink_move(int x, int y);
void ink_to(int x, int y);
void ink_quad(int cx, int cy, int x, int y);   /* a curve to (x, y), drawn toward (cx, cy) */
void ink_close(void);                          /* back to the contour's start, for a stroke */
void ink_fill(uint32_t rgb, int a);            /* each contour closed, inside by the winding: overlaps once */
void ink_stroke(int width, uint32_t rgb, int a);   /* round at the joins and ends */
/* Words in the outline font (ink-font.h, or the game's own that
   render/game.h's RD_INK_FONT names, made by tools/inkfont from a
   TrueType font): ASCII's printable letters, and in UTF-8 the six of
   INK_EXTRA; anything else is a space. (x, y) is where the baseline
   starts, size the capitals' height. ink_track spaces the letters wider
   (sixteenths of a unit), ink_slant leans them (x per y, of 256),
   ink_wide makes them wider or narrower than their height asks (of 256,
   256 as drawn: a squash and a stretch), and
   with ink_halo_w each letter is edged in ink_halo, that wide round it,
   so that it reads on light and dark alike. */
#define INK_EXTRA "\u00b7\u2014\u2013\u2019\u00d7\u2026"   /* the middle dot, the dashes, the apostrophe, the times, the ellipsis */
extern int ink_track, ink_slant, ink_wide, ink_halo_w;
/* The words' face: the outline font above, or another made by
   tools/inkfont with a name (`inkfont FONT.ttf NAME.h NAME`), whose
   header, included once in one of the game's files after this one,
   defines `const struct ink_face NAME`. ink_use(&NAME) draws the words
   after it in that face, ink_use(0) in the first again. */
struct ink_face {
    int grid, cap;                     /* font units to a step of its grid; the capitals' height, 1000 to the em */
    const uint16_t *at;                /* where each glyph begins in glyph */
    const signed char *glyph;
};
void ink_use(const struct ink_face *f);
extern uint32_t ink_halo;
int  ink_words(int x, int y, const char *s, int size, uint32_t rgb, int a);   /* the x after */
int  ink_words_w(const char *s, int size);
void ink_words_centre(int cx, int y, const char *s, int size, uint32_t rgb, int a);
void ink_words_right(int rx, int y, const char *s, int size, uint32_t rgb, int a);

#endif
