/* list.h: the frame as a list of triangles, for a back end that draws them
   somewhere else (a GPU).

   A build that defines RD_LIST 1 (a web build's, never a floppy's: it
   costs the core its list's memory) can be asked, frame by frame, for a
   list in place of a picture. While it is asked (fr_list_arm(1)), each
   frame from fr_clear to fr_finish keeps every polygon dr_poly would have
   filled, as it would have filled it: clipped at VW_NEAR and the
   picture's edges, culled, each corner's light and fog worked out
   (dr_light's, a lamp's, the paving's step, a glow's half fog). The
   corners are kept in the eye's frame (view.h's r, u, a), so a point
   lands at (w / 2 + r f / a, h / 2 - u f / a), and drawn again in order,
   each nearer than what is there (frame.h's fr_z), they are the picture.

   Nothing the core decides by changes: it runs every line it would have
   run but the filling. fr_z stays 0 until the sky, so a pass of a game's
   own that reads the picture back finds nothing drawn and does nothing:
   pass.h has such passes that are kept too, as `op`s done to what is drawn
   when they come (its segment says what that is) or to the finished
   picture, and as `cut`s where the triangles change where they land.
   The shadows of the light (shadow.h, cast.h) are kept too: the share of
   each polygon's level the light gives, with its corners; each body's
   shadow, an `op` with its mask; what a part lays itself, `cut`s; and
   what stands in place, a `sun` each time sh_light is called, with the
   levels it is asked of.
   sky_draw gives the sky as what it is made of, a word or two for each
   row and each column, and draws no pixel of it, unless something hangs
   in it (stars, a body, a ring). Then, or where a game draws a sky of its
   own, it is drawn as ever and finished into fr_list.sky, its top byte the
   level on RP_SKY each pixel's word has under its overlay: what a game's
   own sky lends the fog of what is drawn there. (A sized picture's own,
   frame.h's fr_sky, is given as its corners.) The pixels
   fr_finish is given are left FR_CLEAR, so what the game lays over the
   picture after it (its words, its HUD) is all that is in them, and a
   back end lays them over its own picture.

   A picture drawn outside fr_clear .. fr_finish (a camera's, which the
   game reads back) is filled as ever, listed or not.

   A sized picture's frame (frame.h's bands) is a list from fr_size on, of
   whatever size that gives it, so one with no world in it (a menu, all
   ink) is one too. Its world keeps no job: each polygon and each pass of
   the renderer's own is kept here as it comes, and a posed body is worked
   out in its place, not early. What the game draws of the world with
   jobs of its own (fr_defer, between fr_clear and fr_finish) a list
   cannot hold: it says so here instead, with one of the calls at the end
   of this file. The jobs before fr_clear are under the world, and left
   out; those after fr_finish, its ink and its own, are done as ever over
   clear pixels, by fr_band; each then keeps a pixel's top byte as fr_mix
   (pass.h) does, and `laid` says which bands hold any.

   A back end draws what `lacks` does not name. A frame that lacks
   something is missing it in the list: whoever asked for the list asks
   for pictures again (fr_list_arm(0)). */

#ifndef RD_LIST_H
#define RD_LIST_H

#include "frame.h"

#if RD_LIST
#ifndef FR_LIST_VERTS
#define FR_LIST_VERTS 131072
#endif
#ifndef FR_LIST_IMGS
#define FR_LIST_IMGS 1024
#endif
#ifndef FR_LIST_OPS
#define FR_LIST_OPS (RD_BANDS ? 4096 : 256)
#endif
#ifndef FR_LIST_CELLS
#define FR_LIST_CELLS (1 << 20)
#endif
#ifndef FR_LIST_CUTS
#define FR_LIST_CUTS 512
#endif
#ifndef RD_FACE                        /* game.h's */
#define RD_FACE 0
#endif
#define FR_CLEAR 0xff000000u           /* a pixel the game has not laid anything on: its top byte, how much of the picture shows through */

/* A corner: where, in the eye's frame (Q12 metres); w, its polygon's ramp
   and its own level and fog as fr_g has them (FR_WORD(ramp, l, 0, f)),
   and in its top byte the light's share of the level (shadow.h);
   where on its polygon's image (Q16 of it, whole repeats taken off); and
   im, which image, 1 + its place in img, or 0 for the ramp's tones, with
   the least detail it is drawn at (draw.h's dr_img_lod, 0 .. 15) from bit
   16, and its segment from bit 24. Or of a material (tex.h): where on its
   tile, in 1/256 texel; im's bits 20 to 23, 1 + which, 0 to 14, less
   draw.c's lod (struct tp), and 15, set where its texture is stretched by
   the eye's travel and has no grain. Or of what lies on what is drawn
   (FR_CUT_LAY), which reaches past its outline (draw.h's dr_lay): a corner
   goes an eighth of a pixel past its place on the picture, left if im's
   bit 0 is set, else right, and up if bit 1 is, else down; s is its depth
   there, as fr_z has it.
   Then what only some builds have, in this order; fr_list's `stride` and
   `has` say what there is, and a word more for another can be put after
   them. FR_HAS_BOX, a sized picture's, whose images are filtered (draw.c's
   img_smooth): the texels of its image that it keeps to, the first and
   the last, each across | down << 16; 0 and all ones, its image repeats.
   FR_HAS_TINT, RD_TINT's: the red's and the blue's difference from its
   level, as draw.c's difference() has them, in whole levels, a byte each:
   68 is none.
   FR_HAS_DEPTH: the last corner of each triangle (unique in a fan)
   carries its inverse depth at pixel (0, 0) and steps per column and
   row, each Q16 split into whole and fractional parts. A zero plane
   leaves depth to the back end (a laid face or fr_list_far). After them,
   taps: the most its image takes along a slant (draw.h's dr_img_aniso).
   FR_HAS_FACE, RD_FACE's: the faces' word (draw.h's dr_nrm), of a polygon
   with an image drawn while dr_nbuf was set, or 0. */
#if RD_FACE && RD_BANDS
#error "RD_FACE: a sized picture keeps no faces' word"
#endif
struct fr_lv {
    int32_t r, u, a;
    uint32_t w;
    int32_t s, t;
    uint32_t im;
#if RD_BANDS
    uint32_t lo, hi;
#endif
#if RD_TINT
    uint32_t tint;
#endif
#if RD_FACE
    uint32_t face;
#endif
    uint32_t z[3];
    uint16_t frac[3], taps;
};
#define FR_HAS_BOX  1
#define FR_HAS_TINT 2
#define FR_HAS_DEPTH 4
#define FR_HAS_FACE 8
/* An image of this frame's: draw.h's struct dr_img as it was, its texels
   and colours where the game keeps them. What it names is as it was the
   last time while `changed` is (dr_img_changed). */
struct fr_limg { const uint8_t *px; const uint32_t *pal, *mip; uint8_t wlog, hlog, cutoff, mips; uint32_t changed; };

/* A pass over what is drawn (pass.c fills it, and says what v is of each):
   on the pixels from (x0, y0) to before (x1, y1) whose triangle's segment
   is before its own; or, from `finished` on, on the finished picture, in
   order. The last five are a sized picture's. FR_OP_STAMP, FR_OP_MIST, FR_OP_VEIL
   and FR_OP_TRI blend a colour over the finished colour of what is drawn
   there, the sky too, as frame.h's fr_blend does: what is drawn after may
   cover it, and no shadow laid after darkens it.
     FR_OP_STAMP, decal.c's: img its image; v, its rays o, x and y, Q28,
       across the image, up it and through it; the eye from its middle,
       likewise; its radius, its depth, its side; turns | opacity << 2 |
       (its axis is up: rows from the bottom) << 12
     FR_OP_MIST, particle.c's: img its mask, 128 by 128 bytes; v its x, y,
       r, dx, dy, alpha, front, back and rgb
     FR_OP_VEIL: v its colour and how much of it, of 256
     FR_OP_TRI, decal.c's struct veil: v its corners from the top down, three
       x and three y in 1/256 pixel, three depths as fr_z has them, three
       alphas of 256; and rgb
     FR_OP_BEND, on the finished picture: fr_list_bend's
     FR_OP_GRADE, on the finished picture: fr_grade's struct, v[0] sat |
       contrast << 16; then top | bright << 24, low | bright_span << 24,
       high | high_span << 16, low_y | tint << 16, edge | of << 24,
       cx | cy << 16, rx | ry << 16, tall | from << 16, span | most << 16,
       warm, wx | wy << 16, wtall | wmost << 16 and wdiv, a colour's red
       its third byte and a pair's halves signed
     FR_OP_SEA, on the finished picture: fr_sea's, v the eye over the
       sheet, the ray's length ahead (vw_cam's a), how many bits the rays
       were shifted down, the rays o, x and y of vw_depth_rays, tick, clear,
       murk, cx | cy << 16 and rad, img the game's own pixels laid before
       it, as the frame's are, under it; then an FR_OP_SEA_MORE, on no pixels,
       v a, crest, trough, deep, far, glint, fleck, and the eye's x and z */
enum { FR_OP_LAY, FR_OP_SHADOW, FR_OP_DIM, FR_OP_TOWARD, FR_OP_GLOW, FR_OP_CAST,
       FR_OP_STAMP, FR_OP_MIST, FR_OP_VEIL, FR_OP_BEND, FR_OP_GRADE, FR_OP_SEA, FR_OP_SEA_MORE, FR_OP_TRI };
#define FR_OP_BLENDS(kind) (((kind) >= FR_OP_STAMP && (kind) <= FR_OP_VEIL) || (kind) == FR_OP_TRI)
/* Likewise, on the finished picture. fr_light's: v how many lamps, the light
   everywhere, red, green and blue, and `none`, its two. After it its lamps,
   two an op, v from 1 and from 9: right, up and ahead of the eye, the reach, and
   red, green and blue. And the last of a frame: the picture kept, v[0] its
   number; or the one of that number laid over this, v[1] on zoom, up and
   keep, and v[4] 1 if it is under what the game laid (fr_under). And
   fr_paint's, before all others: img its GLSL, v where its data is and how
   many words. All but the first are on no pixels of their own. */
enum { FR_OP_LIGHT = 32, FR_OP_LAMPS, FR_OP_HOLD, FR_OP_HELD, FR_OP_PAINT };
struct fr_op { int32_t kind, seg, x0, y0, x1, y1; const uint32_t *img; int32_t v[17]; };
/* From triangle corner `at` of tri on: the triangles are a hole's shape,
   not drawn but marked where they show; those after are drawn in the hole
   alone, which is cleared first; or all are drawn again, the mark gone.
   Or they lie on what is drawn before them (draw.h's dr_lay): their word
   where that is at their depth, as near as draw.c's lay_tri asks, its
   texel and depth left; or they are drawn as ever again. Or they are a
   shadow on what is drawn before their segment (draw.h's dr_decal): the
   light's share off it where it is within 1 / 2^ramp of their depth.
   Or every depth nearer than z is made z (frame.h's fr_near), for what
   comes after; what was drawn before, of a segment before seg, keeps its
   own for the passes and the shadows that came before. A shadow's cut
   has its segment in seg too. */
enum { FR_CUT_HOLE, FR_CUT_IN, FR_CUT_OUT, FR_CUT_LAY, FR_CUT_DRAW, FR_CUT_SHADE, FR_CUT_NEAR };
struct fr_cut { uint32_t at; int32_t kind, z, seg; };

/* The last picture shown, over this one when everything is laid on it: a
   sized picture's, the last thing of its frame. Either keep / 256 of it
   over the whole; or, with way 1 or -1, it is still there past an edge
   that crosses the picture, to the right of the edge or to its left: on
   row y, from edge + (h / 2 - y) / 3 pixels of the side the edge comes
   from, first `line` pixels of rgb[0], 3 `line` of rgb[1], 2 of rgb[2].
   What is then shown is kept for the next frame, w by h of its pixels.
   `last` is where the game keeps its own copy of those, `stride` words a
   row, for the frames it draws itself; held, that copy is of the last
   picture shown, which a back end that has none of its own takes. */
struct fr_fade { const uint32_t *last; int32_t stride, w, h, keep, way, edge, line; uint32_t rgb[3]; int32_t held; };

/* An FR_OP_CAST (cast.c's cs_end): img is where its mask's filled cells
   start in `cells`, a byte each, and v, from 0: each pixel's ray across the
   mask, up it and towards the light, r0, its steps right, rx, and down, ry;
   the eye, likewise; the filled cells, mu0 | mu1 << 8 | mw0 << 16 |
   mw1 << 24; and reach << 4 | csh. cast.c's shaded says what is in it. */
enum { FR_CAST_R0 = 0, FR_CAST_RX = 3, FR_CAST_RY = 6, FR_CAST_EYE = 9, FR_CAST_BOX = 12, FR_CAST_FAR };

/* What stands in place between the light and what is drawn (shadow.c's
   sh_light): its three levels' grids S, B and T, each ni across and 384
   down, another `made` when they are made again; and what its pass asks of
   a pixel (shadow.c's P and struct level):
     p[0] r0, the segment it falls on all before
     p[1] rx, eu      p[2] ry, ev      p[3] vy, up
   and for level k, p[4 + 3 k] u0, v0, csh, ni; then bu, by, lb, lw; then
   jlo, jw. */
#define FR_LIST_SUNS 4
struct fr_sun {
    const int16_t *grid[3][3];
    uint32_t made[3];
    int32_t p[13][4];
};

/* what a frame drew that a list does not hold: */
#define FR_LACKS_ROOM     1            /* a polygon past its room */
#define FR_LACKS_FINISH   2            /* the dither, the flat finish of a picture of one size or a material on it, the roll, colours of their own */
#define FR_LACKS_LAID     8            /* dr_soft */
#define FR_LACKS_READ     64           /* dr_mark, which the game reads back, or dr_nbuf in a build without RD_FACE */
#define FR_LACKS_SHADOW   128          /* a town's (place.h's city), a painted card's, a part's own by sh_area (shadow.h), or sh_light past FR_LIST_SUNS */
#define FR_LACKS_DRAWN    256          /* something that filled fr_z by itself, not through dr_poly */
#define FR_LACKS_ORDER    512          /* fr_glow or fr_paint after another pass on the finished picture */
struct fr_list {
    const struct fr_lv *v;             /* the corners, */
    const uint32_t *tri;               /* the triangles, three corners each, in the order drawn, */
    const struct fr_limg *img;         /* and the images */
    uint32_t nv, ntri, nimg;           /* how many: ntri counts corners, three a triangle */
    uint32_t lacks;                    /* FR_LACKS_ bits */
    const uint32_t *lut;               /* the clean finish's colours: [FR_RAMPS][256], 0x00RRGGBB; or while `flat`, [4] of those */
    const uint32_t *sky;               /* the sky, finished, w x h, 0xLLRRGGBB, L its level under any overlay; 0: it is all in sky_row and the rest;
                                          a sized picture's: fr_sky's corners, as frame.h has them */
    int32_t img_dark;                  /* frame.h's fr_img_dark: an image's light at level 0, of 256 */
    int32_t w, h, f;                   /* the picture's size, and VW_F */
    const struct fr_op *op;            /* the passes: */
    uint32_t nop, finished;            /* how many, and how many come before the finish */
    const struct fr_cut *cut;
    uint32_t ncut;
    int32_t listed;                    /* 1 if the last frame finished was listed */
    uint32_t seg;                      /* the triangles' segment now */
    /* sky_draw's sky, sky.c's sums with its terms by name: at (x, y), lit = h * gh >> 16, the level
       base + lit, a cloud's over it by how much it covers; behind what is drawn, the fog's
       colour, base + lit / 2; and sky_tone of the level. sky_row 0: sky_draw was not called,
       and the fog's colour is sky_tone of sky's top byte. */
    const uint32_t *sky_row;           /* h times two: base | cw << 8 | cj << 16; h */
    const uint32_t *sky_col;           /* w times two: gh; the four streaks, a byte each */
    const uint32_t *sky_tone;          /* 256 levels' colours, 0x00RRGGBB */
    int32_t clouds, cloud;
    uint32_t kept;                     /* the back end's own word, which nothing here writes: found other than
                                          it left it, the memory has been put back from another time (a kept
                                          moment), and no `changed` says what its copies of the images are */
    const uint8_t *cells;              /* the casts' masks, */
    uint32_t ncells;                   /* how many bytes */
    const struct fr_sun *sun;          /* or 0: sh_light was not called, or had no light; */
    const uint8_t *tiles;              /* tex.h's tx_tile, or 0: no material was drawn; */
    const uint8_t *mats;               /* tx_mat, two bytes each, the second its contrast; */
    uint32_t tiles_made;               /* and another when tex_make has made the tiles again */
    uint32_t nsun;                     /* sun's: how many, FR_LIST_SUNS at most, all of the same levels */
    uint32_t stride, has;              /* a corner's bytes, and its FR_HAS_ bits */
    /* a sized picture's; 0, but empty, for any other: */
    int32_t sized;                     /* 1 it is one: its images are filtered, its edges smoothed; */
    int32_t empty;                     /* 1 no world was drawn, and what the game laid is all there is */
    int32_t wx0, wy0, wx1, wy1;        /* the window, black round it (frame.h's fr_window) */
    int32_t tilted, top, bottom, fall, most, sat;   /* frame.c's struct tilted and the saturation, while tilted is 1 */
    const uint8_t *laid;               /* a byte a band of FR_BAND rows: 0, all its pixels are FR_CLEAR; or 0, for all of them */
    int32_t fades;                     /* 1 fade is this frame's */
    struct fr_fade fade;
    uint32_t sky_seg;                  /* the segment now when sky_draw was called: what was blended over before has
                                          for its fog's colour the sky's ramp at its share of the light (a word's
                                          bits 24 to 31), as no sky had given it its own */
    int32_t flat;                      /* 1 the flat finish (frame.h's struct look): a fog f is e = (3 f + 128) >> 8
                                          steps of three, a ramp's colour lut[e]'s, with no sky in it; an image's
                                          goes e hazemax / 3 of 255 of the way to haze, cut to whole ones */
    uint32_t haze, hazemax;
    uint32_t tones[2];                 /* and how many entries each ramp has, four bits each: a shadow there takes whole
                                          steps of its 255 / (n - 1), at least one (shadow.c's share) */
    int32_t sky_over;                  /* fr_sky's ramp over the sky */
};
extern struct fr_list fr_list;
extern int fr_listing;                 /* set from fr_clear to fr_finish of a listed frame */
void fr_list_arm(int on);              /* list the frames from the next fr_clear on (1), or draw them (0) */
/* draw.c's, while fr_listing: room for a polygon's n corners, its
   triangles made, FR_CUT_DRAW, or FR_CUT_LAY or FR_CUT_SHADE on what is
   drawn, or 0; and an image's place in im's terms */
struct dr_img;
struct fr_lv *fr_list_poly(int n, int kind);
uint32_t fr_list_img(const struct dr_img *img);
/* pass.c's: a pass kept, to be filled, or 0 with no room; a cut, and the last one taken back */
struct fr_op *fr_list_op(int kind, int x0, int y0, int x1, int y1);
uint32_t fr_list_seg(void);            /* what is drawn from here on is apart from all before: its segment */
uint8_t *fr_list_cells(uint32_t n);    /* cast.c's: room for n of a mask's cells, or 0 */
void fr_list_cut(int kind);
void fr_list_uncut(void);
#if RD_BANDS
/* ---- a sized game's own, in a listed frame, in place of jobs it would
   have kept ----

   While fr_listing (the world's, between fr_clear and fr_finish): */
/* the pixels from (x0, y0) to before (x1, y1), behind all else: w their
   word (FR_WORD), over the sky and over nothing that is there already */
void fr_list_far(int x0, int y0, int x1, int y1, uint32_t w);
/* all that is drawn, the sky too, a / 256 of the way to rgb, and farther
   off than anything drawn after */
void fr_list_veil(uint32_t rgb, int a);
/* While fr_list.listed, after fr_finish, before anything is laid on it:
   the picture bent by a ring widening from (x, y), of radius r, its band
   `width` pixels inside it. Each pixel behind the depth z takes the
   colour of one farther out on its row, also behind it: where the row
   crosses the band from s to e from the middle, the pixel d from the
   middle that of d + (d - s) (e - d) / (1 + 2 (e - s)), at most width / 6
   out. */
void fr_list_bend(int x, int y, int r, int width, int32_t z);
/* last of all */
void fr_list_fade(const struct fr_fade *f);
#endif
#endif

#endif
