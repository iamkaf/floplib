/* frame.h: what the renderer draws into, and the finish that turns it into
   the picture.

   Nothing draws a colour. Each pixel holds a word that names a ramp (a
   short run of palette entries, dark to bright) and a level along it, plus
   an overlay, for fog: a ramp, a level along it, and how strongly it
   covers the pixel.
   The finish, fr_finish, makes every pixel one of the 16 palette entries
   by comparing those fractions with an ordered pattern fixed to the screen.
   So light, shade, fog and glow are all mixes of palette entries, and a
   new palette is a new world (the art-dither study).
   A game that asks for a clean picture (game.h's RD_CLEAN) has no
   pattern: each pixel shows its level as its ramp's two nearest entries
   mixed in full colour, and the overlay mixed over it by its amount.

   The rules:
   - The picture is FR_W x FR_H, row 0 at the top, rows packed.
   - fr_g and fr_z are the whole frame: one word and one depth per pixel.
     Make words with FR_WORD; bits 24 to 31 are the overlay's level, which
     FR_WORD leaves 0 and the sky fills in (scene.h).
   - fr_z is inverse depth, FR_ZK / ahead (ahead in Q12 metres): bigger is
     nearer, and 0 is nothing drawn, which is where the sky goes. A pixel is
     written only when its depth is bigger than fr_z's, so geometry may be
     drawn in any order; nearest first saves writes.
   - fr_clear sets fr_z to 0 before a frame. fr_g needs no clearing: the
     sky writes every pixel that geometry left.
   - fr_look takes a palette and its ramps; the frame keeps its own copy.
     Call it once before the first frame, and again whenever the look
     changes (a new world, the time of day).
   - fr_finish writes every one of FR_W * FR_H pixels as 0x00RRGGBB, into
     a buffer of the caller's own: never fr_g, fr_z, fr_ic or fr_iz, which
     it still reads after it has written pixels.
   - Ramp 0 .. FR_RAMPS - 1 with 1 .. 8 entries each; an entry is 0 .. 15.
     place.h names the ramps. Level 0 is a ramp's first entry, 255 its
     last; between two entries the pattern mixes them.
   - With look.flat (a city's finish, the architecture study), a level
     shows its nearest entry and mixes two only within a narrow step round
     the midpoint, so a face is one tone; and the overlay is not drawn:
     its amount pales the entry, in four steps, towards look.haze. Bits
     24 to 31 of a word are then the sun's part of its level until the
     light pass (shadow.c) has used them, and 0 after. */

#ifndef FRAME_H
#define FRAME_H

#include <stdint.h>

#define FR_W      640
#define FR_H      360
#define FR_RAMPS  16
#define FR_ZK     ((int64_t)1 << 38)   /* fr_z = FR_ZK / ahead */

/* ramp and overlay ramp 0 .. 15, level and overlay amount 0 .. 255; the
   overlay's level goes in bits 24 to 31 */
#define FR_WORD(ramp, level, over, amount) \
    ((uint32_t)(ramp) | (uint32_t)(over) << 4 | (uint32_t)(level) << 8 | (uint32_t)(amount) << 16)

struct look {
    uint32_t pal[16];                  /* 0x00RRGGBB */
    struct { uint8_t n, e[8]; } ramp[FR_RAMPS];   /* n entries, dark to bright */
    uint8_t  flat;                     /* the finish: 0 the pattern mixes along a ramp; 1 each
                                          level is pulled to its nearest entry, and the
                                          overlay's amount is haze: */
    uint8_t  hazemax;                  /* how far, at full fog, a colour goes towards */
    uint32_t haze;                     /* this, 0x00RRGGBB, as the nearest palette entry */
};

extern uint32_t fr_g[FR_W * FR_H];
extern int32_t fr_roll;                /* the view's lean for fr_finish, 1/65536 turn, + clockwise; 0 level */
extern int32_t  fr_z[FR_W * FR_H];

void fr_look(const struct look *l);
void fr_relook(void);                  /* the last look again: the game's dim (game.h's RD_DIM) has changed */
void fr_clear(void);
void fr_finish(uint32_t *pixels);

/* Colours of its own, for a thing that stays itself on every world. fr_own_ramp gives ramp r a second set of
   colours, n of them, 0x00RRGGBB, dark to bright, which are no palette's.
   Between fr_own_begin and fr_own_end, round what is drawn into the box
   given, every pixel drawn is the thing's own: the finish shows its level
   on ramp r's own colours (r its word's ramp), while its depth stays what
   it was drawn at, each face one tone, its nearest; the fog
   and haze over it are the world's. A ramp
   without its own colours is shown as the world's. Nothing is spent on a
   frame where nothing was drawn so. */
void fr_own_ramp(int r, const uint32_t *rgb, int n);   /* r: in the game's RD_OWN_GIVEN (game.h), or it is refused */
int  fr_own_boxing(void);              /* 1 between fr_own_begin and fr_own_end: what is drawn is its own */
void fr_own_begin(int x0, int y0, int x1, int y1);
void fr_own_end(void);
/* fr_own_begin, for what is drawn by dr_poly alone, out of doors: the box
   is taken a tile at a time, as each triangle comes to it (draw.c calls
   fr_own_touch), so only what the thing draws on is spent. A tall thing's
   box is the whole picture when it stands by the eye, and three passes
   over it were 15 M instructions of a duel's tick. */
void fr_own_lazy(int x0, int y0, int x1, int y1);
void fr_own_touch(int x0, int y0, int x1, int y1);
/* Or, for a figure that marks the pixels it draws (draw.h's dr_mark), with
   no box first: the pixels marked in mk inside box (x0, y0, x1, y1) are its
   own, as drawn. Only what it covers is spent. */
void fr_world_rim(int i, uint32_t edge);
void fr_own_marked(const uint8_t *mk, const int32_t *box);
void fr_own_take(uint8_t *mk, const int32_t *box);   /* the same, the marks cleared */
void fr_own_take_rim(uint8_t *mk, const int32_t *box, int x0, int y0, int w, int h, int dx, int every, uint32_t edge);
int  fr_owns(int x, int y);           /* 1 if pixel (x, y) is shown in its own colours as drawn so far
                                          (a window painted round them) */
int  fr_own(int r);
/* A figure's colours: a mark of 2 .. FR_FIGS - 1 in
   fr_own_marked's mk (draw.h's dr_markv) shows that pixel in figure
   colours id's four, dark to bright, its level picking the nearest, the
   fog and haze over them the world's; a mark of 1 is fr_own_ramp's, by the
   word's ramp. A game grades them by the place's light before it draws. */
#define FR_FIGS 192
#define FR_WORLD 255                  /* a mark that is the world's colours, never its own */
void fr_fig_ramp(int id, const uint32_t *rgb);                    /* 1 if ramp r has colours of its own: a room keeps it for
                                          a figure that marks what it draws, not its figures' ramp
                                          (a room's figures) */

/* Images on faces (draw.h's dr_img). Where a polygon with an image is
   drawn, its pixel keeps the image's texel in fr_ic and the depth it was
   drawn at in fr_iz, beside its word, and fr_iy0 .. fr_iy1 (the last past
   the end) hold the rows. The finish shows such a pixel, while it is still
   in front, as the texel's own colour, lit by its word's level (at level 0,
   fr_img_dark / 256 of the colour, 96 unless set; at 255 all of it), and
   fogged as every pixel is; its word's ramp is not used. A frame with no
   image costs nothing. The lean (fr_roll) moves them as it moves the
   rest. */
extern uint32_t fr_ic[FR_W * FR_H];
extern int32_t fr_iz[FR_W * FR_H];
extern int fr_iy0, fr_iy1;
void fr_img_dark(int dark);

#endif
