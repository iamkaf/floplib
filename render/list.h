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
   sky_draw gives the sky as what it is made of, a word or two for each
   row and each column, and draws no pixel of it, unless something hangs
   in it (stars, a body, a ring). Then, or where a game draws a sky of its
   own, it is drawn as ever and finished into fr_list.sky, its top byte the
   level on RP_SKY each pixel's word has under its overlay: what a game's
   own sky lends the fog of what is drawn there. The pixels
   fr_finish is given are left FR_CLEAR, so what the game lays over the
   picture after it (its words, its HUD) is all that is in them, and a
   back end lays them over its own picture.

   A picture drawn outside fr_clear .. fr_finish (a camera's, which the
   game reads back) is filled as ever, listed or not.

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
#define FR_LIST_OPS 256
#endif
#ifndef FR_LIST_CUTS
#define FR_LIST_CUTS 128
#endif
#define FR_CLEAR 0xff000000u           /* a pixel the game has not laid anything on: its top byte, how much of the picture shows through */

/* A corner: where, in the eye's frame (Q12 metres); w, its polygon's ramp
   and its own level and fog as fr_g has them (FR_WORD(ramp, l, 0, f));
   where on its polygon's image (Q16 of it, whole repeats taken off); and
   im, which image, 1 + its place in img, or 0 for the ramp's tones, with
   the least detail it is drawn at (draw.h's dr_img_lod, 0 .. 15) from bit
   16, and its segment from bit 24. */
struct fr_lv { int32_t r, u, a; uint32_t w; int32_t s, t; uint32_t im; };
/* An image of this frame's: draw.h's struct dr_img as it was, its texels
   and colours where the game keeps them. What it names is as it was the
   last time while `changed` is (dr_img_changed). */
struct fr_limg { const uint8_t *px; const uint32_t *pal, *mip; uint8_t wlog, hlog, cutoff, mips; uint32_t changed; };

/* A pass over what is drawn (pass.c fills it, and says what v is of each):
   on the pixels from (x0, y0) to before (x1, y1) whose triangle's segment
   is before its own; or, from `finished` on, on the finished picture, in
   order. */
enum { FR_OP_LAY, FR_OP_SHADOW, FR_OP_DIM, FR_OP_TOWARD, FR_OP_GLOW };
struct fr_op { int32_t kind, seg, x0, y0, x1, y1; const uint32_t *img; int32_t v[17]; };
/* From triangle corner `at` of tri on: the triangles are a hole's shape,
   not drawn but marked where they show; those after are drawn in the hole
   alone, which is cleared first; or all are drawn again, the mark gone.
   Or they lie on what is drawn before them (draw.h's dr_lay): their word
   where that is at their depth, as near as draw.c's lay_tri asks, its
   texel and depth left; or they are drawn as ever again. */
enum { FR_CUT_HOLE, FR_CUT_IN, FR_CUT_OUT, FR_CUT_LAY, FR_CUT_DRAW };
struct fr_cut { uint32_t at; int32_t kind; };

/* what a frame drew that a list does not hold: */
#define FR_LACKS_ROOM     1            /* a polygon past its room */
#define FR_LACKS_FINISH   2            /* the dither, the flat finish, the roll, colours of their own */
#define FR_LACKS_MATERIAL 4            /* tex.h's materials */
#define FR_LACKS_LAID     8            /* dr_decal, dr_soft */
#define FR_LACKS_SLANT    16           /* dr_img_aniso's taps */
#define FR_LACKS_TINT     32           /* DR_TINT */
#define FR_LACKS_READ     64           /* dr_mark or dr_nbuf, which the game reads back */
#define FR_LACKS_SHADOW   128          /* shadow.h's, on what was drawn */
#define FR_LACKS_DRAWN    256          /* something that filled fr_z by itself, not through dr_poly */
struct fr_list {
    const struct fr_lv *v;             /* the corners, */
    const uint32_t *tri;               /* the triangles, three corners each, in the order drawn, */
    const struct fr_limg *img;         /* and the images */
    uint32_t nv, ntri, nimg;           /* how many: ntri counts corners, three a triangle */
    uint32_t lacks;                    /* FR_LACKS_ bits */
    const uint32_t *lut;               /* the clean finish's colours: [FR_RAMPS][256], 0x00RRGGBB */
    const uint32_t *sky;               /* the sky, finished, w x h, 0xLLRRGGBB, L its level under any overlay; 0: it is all in sky_row and the rest */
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
};
extern struct fr_list fr_list;
extern int fr_listing;                 /* set from fr_clear to fr_finish of a listed frame */
void fr_list_arm(int on);              /* list the frames from the next fr_clear on (1), or draw them (0) */
/* draw.c's, while fr_listing: room for a polygon's n corners, its
   triangles made, lying on what is drawn (lay) or not, or 0; and an image's place in im's terms */
struct dr_img;
struct fr_lv *fr_list_poly(int n, int lay);
uint32_t fr_list_img(const struct dr_img *img);
/* pass.c's: a pass kept, to be filled, or 0 with no room; a cut, and the last one taken back */
struct fr_op *fr_list_op(int kind, int x0, int y0, int x1, int y1);
void fr_list_cut(int kind);
void fr_list_uncut(void);
#endif

#endif
