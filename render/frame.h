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
   - The picture is FR_W x FR_H, row 0 at the top, rows packed: 640 x 360,
     or RD_W x RD_H where the manifest defines them, or for a sized
     picture, as large as the window (the bands, below, or drawn whole,
     RD_WHOLE).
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

#if defined GAME_MAX_W && defined RD_WHOLE && RD_WHOLE
/* A sized picture drawn whole (RD_WHOLE 1 with floplib.h's GAME_MAX_W):
   as large as the window, fr_w by fr_h, up to FR_MAX_W by FR_MAX_H, set
   by fr_size before a frame, and drawn as a picture of the game's own
   size is, all at once, with no bands: a game whose passes read the
   picture back across its rows (an outline round what was drawn) draws
   it whole in flop_band's band 0 of stage 0, and nothing in the others.
   Every buffer below is the most's size; a frame uses its first
   fr_w * fr_h, rows packed. */
#define RD_BANDS  0
#define FR_MAX_W  GAME_MAX_W
#define FR_MAX_H  GAME_MAX_H
extern int fr_w, fr_h;
#define FR_W      fr_w
#define FR_H      fr_h
void fr_size(int w, int h);
#elif defined GAME_MAX_W
/* A sized picture (floplib.h's GAME_MAX_W): the picture is the window's
   own size, fr_w by fr_h, up to FR_MAX_W by FR_MAX_H, and what the game
   draws is kept and drawn a band at a time on the shell's threads (the
   bands, below). Every buffer below is the most's size; a frame uses its
   first fr_w * fr_h, rows packed. */
#define RD_BANDS  1
#define FR_MAX_W  GAME_MAX_W
#define FR_MAX_H  GAME_MAX_H
extern int fr_w, fr_h;
#define FR_W      fr_w
#define FR_H      fr_h
#elif defined RD_W
/* a size of the game's own, RD_W x RD_H, which its manifest defines with
   GAME_W and GAME_H the same (a phone's upright picture): drawn as a sized
   picture's of that size is */
#define RD_BANDS  0
#define FR_W      RD_W
#define FR_H      RD_H
#define FR_MAX_W  FR_W
#define FR_MAX_H  FR_H
#else
#define RD_BANDS  0
#define FR_W      640
#define FR_H      360
#define FR_MAX_W  FR_W
#define FR_MAX_H  FR_H
#endif
#define FR_RAMPS  16
#ifndef RD_LIST                        /* 1: a frame can be kept as a list, for a GPU (list.h), in a build that is on no floppy */
#define RD_LIST   0
#endif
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

extern uint32_t fr_g[FR_MAX_W * FR_MAX_H];
extern int32_t fr_roll;                /* the view's lean for fr_finish, 1/65536 turn, + clockwise; 0 level */
extern int32_t  fr_z[FR_MAX_W * FR_MAX_H];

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

/* Images on faces (draw.h's dr_img).
   With RD_TINT the texel alpha byte holds the light differences
   (draw.h), 0 for neutral light. Where an image is
   drawn, its pixel keeps the image's texel in fr_ic and the depth it was
   drawn at in fr_iz, beside its word, and fr_iy0 .. fr_iy1 (the last past
   the end) hold the rows. The finish shows such a pixel, while it is still
   in front, as the texel's own colour, lit by its word's level (at level 0,
   fr_img_dark / 256 of the colour, 96 unless set; at 255 all of it), and
   fogged as every pixel is; its word's ramp is not used. A frame with no
   image costs nothing. The lean (fr_roll) moves them as it moves the
   rest. */
extern uint32_t fr_ic[FR_MAX_W * FR_MAX_H];
extern int32_t fr_iz[FR_MAX_W * FR_MAX_H];
extern int fr_iy0, fr_iy1;
void fr_img_dark(int dark);
int fr_img_dark_now(void);              /* what it was set to */

/* Every depth nearer than z made z (fr_z's measure): what is drawn next
   lies over everything nearer than that (a gun in hand, over the wall
   it is held against). */
void fr_near(int32_t z);

#if RD_BANDS
/* The bands (a sized picture's). Nothing the game draws touches a pixel
   while it draws: each polygon, each pass (fr_clear, the sky, a body's
   shadow, the finish) is kept, in order, as a job, and flop_band does
   the jobs a band at a time, FR_BAND rows, on as many threads as the
   shell has. A job writes only its band's rows and reads no other row
   of what is still being drawn, so the picture is the same however the
   bands are shared out. The rules:
   - fr_size, before anything is drawn, sets the frame's size, which
     makes VW_F (view.h): the view spans at least 90 degrees across and
     59 down, more across a window wider than 16 by 9, more down a
     taller one.
   - fr_defer keeps a job: fn(arg, px, y0, y1), for the rows y0 .. y1 - 1
     of each band that meets lo .. hi - 1, px the shell's picture. The
     arg is copied (size bytes, 0 to 65535); the copy is returned, or 0
     when the frame has no room left, and the job is then not done.
   - fr_early keeps a job done before every other: fn(arg, px, y0, y1)
     once, on one band, any band, its rows no matter. It is work the tick
     would otherwise do alone, shared out over the threads: what it
     writes is its arg's copy, or memory that copy points to, which
     the jobs read after (a body's shadow's mask, cast.c). The arg is
     copied (size bytes); the copy is returned, or 0 when the frame has
     no room left. A frame drawn again does its early jobs again: each
     does the same work again.
   - fr_stage: every job kept after it waits for every band of every job
     before it (floplib.h's stages). Stage 0 is the early jobs. The
     world is stage 1; fr_finish ends it: the picture is finished into a
     buffer of the frame's own, and stage 2 smooths its edges into px
     (an edge's steps blended along it, FXAA's way, in whole numbers);
     what the game lays over the picture after that (its HUD, ink.h) is
     not smoothed.
   - fr_band(px, band, stage) is flop_band's: it does that band's jobs
     of the stage. fr_size starts a frame: it forgets the jobs of the
     frame before the last, and keeps the next frame's jobs apart from
     the last one's, whose last stage may still be drawn while the next
     tick runs (floplib.h). So a job of the last stage (the smoothing,
     and what is laid over it) reads only its arg's copy, the picture's
     buffers and what never changes, never what a tick changes.
   What reads the picture back while the game draws has no band to read:
   marks (dr_mark), the hiding tiles (dr_hide), colours of their own
   (fr_own_*), the levels' shadows (shadow.c's pass), the roll (fr_roll),
   the stars, the sun and moon and the arch are not drawn. */
#define FR_BAND 16
typedef void fr_job(const void *arg, uint32_t *px, int y0, int y1);
void  fr_size(int w, int h);
void *fr_defer(fr_job *fn, int lo, int hi, uint32_t size);
void *fr_early(fr_job *fn, uint32_t size);
/* From an early job, on any thread: size bytes more of the frame's room
   (8-aligned), for the jobs after to read; 0 when the frame has no room
   left (and fr_dropped counts it). */
void *fr_more(uint32_t size);
void  fr_stage(void);
void  fr_band(uint32_t *px, int band, int stage);
/* The window: the part of the picture the world is drawn in this frame,
   the pixels fr_wx0 .. fr_wx1 - 1 across and fr_wy0 .. fr_wy1 - 1 down;
   the whole picture unless fr_window sets it after fr_size (each frame).
   Polygons are clipped to it as they are to the picture's edges (draw.h's
   dr_out), and the sky, the finish and its smoothing do only its pixels.
   What lies outside it is left as the frame before had it, for the game
   to cover: a scope's black, round its glass, so the world is drawn only
   where it is seen. */
extern int fr_wx0, fr_wy0, fr_wx1, fr_wy1;
void  fr_window(int x0, int y0, int x1, int y1);
/* The jobs kept, for the renderer's own reordering (draw.h's
   dr_near_first): fr_kept is how many this frame has kept so far;
   fr_kept_arg, job i's arg, and its function in *fn; fr_cleared, what
   fr_kept was right after fr_clear's job was kept (every depth 0 then),
   or ~0u when this frame has none; and
   fr_order puts the jobs from `from` on in the order of key (one each, in
   the order they were kept, 0 .. FR_KEYS - 1), the largest first, those alike in the order
   they were. fr_ord is a pixel's place in that order, for its depth's
   ties (draw.c). */
#define FR_KEYS 4096
uint32_t fr_kept(void);
void *fr_kept_arg(uint32_t i, fr_job **fn);
uint32_t fr_cleared(void);
void  fr_order(uint32_t from, const uint16_t *key);
extern uint16_t fr_ord[FR_MAX_W * FR_MAX_H];
/* Inside a band job before fr_finish, blend rgb over the pixel at i
   (alpha 0 .. 256). Draw the sky first if painting over it: a painted
   sky pixel takes depth 1. fr_colour samples the clean ramp, level 0 .. 255. */
void fr_blend(int i, uint32_t rgb, unsigned alpha);
/* fr_blend, the same, but a pixel blended over already in this frame
   (smoke over smoke) mixed here, with no call: its colour is kept at full
   light, unfogged, which gives it back as it is (fr_lit_same), and its
   row is marked. For a job that blends many layers. */
extern int fr_lit_same;
static inline __attribute__((always_inline)) void fr_blend_fast(int i, uint32_t rgb, unsigned alpha)
{
    uint32_t c = fr_ic[i];
    if (fr_g[i] == FR_WORD(0, 255, 0, 0) && fr_iz[i] && fr_iz[i] == fr_z[i] && fr_lit_same && !(c >> 24))
        fr_ic[i] = (((c & 0xff00ffu) * (256 - alpha) + (rgb & 0xff00ffu) * alpha) >> 8 & 0xff00ffu)
                 | (((c & 0xff00u) * (256 - alpha) + (rgb & 0xff00u) * alpha) >> 8 & 0xff00u);
    else
        fr_blend(i, rgb, alpha);
}
uint32_t fr_colour(int ramp, int level);
/* A sky of the game's own, in place of sky.h's, for one that is not the
   same along its rows (a view that rolls): after the world, before
   fr_finish. It is given at corners FR_SKY pixels apart, and every pixel
   between takes the mean of the four round it by how near each is. What is
   returned, for the game to fill before its tick ends, is (fr_w + FR_SKY -
   1) / FR_SKY + 1 corners a row, (fr_h + FR_SKY - 1) / FR_SKY + 1 rows of
   them, each

     level | amount << 8 | glow << 16 | fog << 24

   : the sky's level there on the ramp RP_SKY; how much of the ramp `over`
   lies over it, and at what level; and the level on RP_SKY that what is
   drawn there fades into. What is small and sharp (a sun's disc, a star) is
   drawn as any far thing is. A listed frame (list.h) holds it. Not with
   the flat finish. */
#define FR_SKY 16
uint32_t *fr_sky(int over);
extern uint32_t fr_dropped;            /* jobs a frame had no room for, since the start: a harness's */
/* The tilt-shift: a miniature's look, as a lens tilted on a model is. A
   band of rows across the picture stays sharp; above it and below it
   the picture blurs, more the farther from the band, to the whole blur
   a fall beyond it; and every pixel's colour is pushed from its
   lightness by sat (256 as drawn, more brighter colours, 0 grey). Each
   measure is in 1/65536 of the picture's height, from its top, so a look
   holds at every size: top and bottom bound the sharp band, fall is how
   far past them the blur grows (0: all at once) and blur is the whole
   blur's radius (819, 9 pixels of 720), at most 40 pixels. The rules:
   - A game that tilts defines RD_TILT 1 in its render-game.h (game.h).
   - fr_tilt, after fr_size and before fr_finish, sets this frame's
     (fr_size turns it off each frame, as it does the window); 0 turns it
     off. The game moves the band with what it follows.
   - It is done in fr_finish's stages, a band at a time like the rest:
     stage 1 finishes the picture, each colour saturated as it is worked
     out (once for a run of one word), and halves it, each pair of rows
     into one of 2 x 2 pixels' sums; stage 2 blurs the halved rows a band
     of the picture needs, a box as wide as the radius at each row both
     ways, and spreads them back over it, in place of the smoothing where
     the blur is whole, mixed into the smoothed picture where it is
     growing. The HUD (ink.h) lies over it all, untouched. In
     tests/parts' scene it adds about 2 ms of one thread to a frame at
     1280 x 720 and 4 at 1920 x 1080, shared over the threads as the
     bands are (tests/parts --time).
   - A frame drawn in a window (fr_window) is not tilted: what lies
     outside the window is an earlier frame's. */
struct fr_tilt {
    int32_t top, bottom;               /* the sharp band, rows top .. bottom, 0 .. 65536 */
    int32_t fall;                      /* how far past it the blur grows to the whole */
    int32_t blur;                      /* the whole blur's radius */
    int32_t sat;                       /* saturation: 256 as drawn, 294 a seventh more */
};
void fr_tilt(const struct fr_tilt *t);
#endif

#endif
