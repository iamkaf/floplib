/* draw.h: convex polygons with depth, lit by the place's sun and fogged
   with distance. Terrain, things and anything later go through dr_poly, so
   everything shares one clipper, one rasterizer and one depth buffer.

   The rules:
   - Call dr_begin once a frame, before drawing anything: it takes the
     sun and the draw distance from the place.
   - A vertex is a point in the eye's frame (vw_cam) with a light level and
     a fog amount, each 0 .. 255, which the polygon blends across its face.
     Take them from dr_light and dr_fog: a vertex's light is its face's for
     flat shading, or its own for smooth. The fog is blended straight
     across the picture, so a face hundreds of metres long, its middle
     near and its ends far in the haze, is hazed as its corners are:
     with DR_FOG (as models draw) a corner the clip makes at the
     picture's edge takes its own place's, but a long floor whose haze
     must be right between them is built of pieces some tens of metres
     across.
   - dr_poly draws a convex polygon of 3 .. DR_MAXN corners in the ramp
     given (place.h). It clips at VW_NEAR and at the picture's four edges,
     so any corner may be anywhere, behind the eye included.
   - With cull's bit 0 set, a polygon is drawn only from the side its
     corners go round clockwise, as the eye sees them; with DR_FLAT set,
     it has no texture, only its tones (a game's figures).
   - A ramp in place->glow is drawn at the vertices' light as given, and
     with half their fog.
   - dr_out says which of those five sides a point is beyond, a bit each
     (a sized picture's four edges are its window's, frame.h):
     a polygon whose corners all share a bit is wholly out of view, which
     a caller can test before it builds the polygon.
   - A pixel is in a polygon when its centre is; polygons that share an
     edge cover each pixel along it exactly once.
   - With look.flat, coplanar untextured faces keep the first colour
     within the projected corners' rounding error (one subpixel of slope,
     at most 1/262144 of inverse depth). Else only equal depths tie.
   - Texture plugs in to the inner loop of tri() in draw.c, where a level
     is written; an image on a face (dr_img, below) is a texture whose
     coordinates come with the corners (struct dv's u and v). */

#ifndef DRAW_H
#define DRAW_H

#include "view.h"
#include "frame.h"

#define DR_MAXN 8

/* The least half thickness (Q12 m) a thin thing d from the eye (Q12 m)
   is built with: a pixel and a quarter across on the picture. Thinner, a
   pixel's centre fell in it on one frame and not on the next, and it
   came and went in dashes as the eye moved; the rasterizer cannot keep
   it, since every pixel it gave a thin face it took from a face beside
   it. So it is kept where the thing is
   built: far beams, a room's boxes, lights in the dark. zoom:
   the view's, Q8, 256 none. */
static inline int32_t dr_floor(int32_t d, int32_t zoom)
{
    return (int32_t)((i64)d * 5 * 256 / ((i64)VW_F * 8 * (zoom > 0 ? zoom : 256)));
}
#define DR_FLAT 2                      /* dr_poly: no texture */
#define DR_OWN  4                      /* dr_poly: at its own level, never the finish's paving a step down
                                          (draw.c's pave_step): a stone laid and lit by itself */
#define DR_FOG 32                      /* dr_poly: its corners' fog is dr_fog's, so a corner the clip makes takes
                                          dr_fog at its own place, not a blend of the ends' (a long face, its ends
                                          far in the haze and its middle near, took the ends' haze where cut) */
#define DR_EMIT 8                      /* dr_poly indoors (game.h's RD_INDOOR_POLY): it gives light, at its corners'
                                          levels as given, and the room's light leaves it as it is (a shaft
                                          of light) */

#if RD_TINT
/* With DR_TINT an image carries two more light levels relative to
   green (l). Clipped and interpolated like l, stored in the texel's
   spare alpha byte after the cutout test: signed steps of 8 levels,
   -64 .. +56. Shadows can then still take the sun from all three. */
#define DR_TINT 16
#endif

struct dv {
    struct cam c;                      /* where, in the eye's frame */
    int32_t l, f;                      /* light and fog, 0 .. 255 */
    int32_t u, v;                      /* where on dr_img, Q16 of it across and down, (0, 0) its top left: read only
                                          while dr_img is set */
#if RD_TINT
    int16_t rg, bg;                    /* red and blue minus green, in light levels */
#endif
};

/* An image on a face. While dr_img is set, dr_poly draws each polygon
   with it: each pixel the texel under its centre (point-sampled, no
   filtering), perspective-correct (the coordinates divided by depth as
   fr_z is, and stepped straight a few pixels at a time), the image
   repeating beyond 0 .. 1. A texel whose alpha is below `cutoff` is not
   drawn, its depth not written (a cutout); 0 draws every one. The face is
   lit and fogged as any other, by its corners' light and fog, and shown
   in the texel's own colour (frame.h's fr_ic), not its ramp's. cull says
   which sides as for any polygon; a double-sided face is the caller's to
   light from the side seen. The image is 2^wlog texels across and 2^hlog
   down, a byte a texel naming a colour of pal, rows from the top. A game
   moves the coordinates it gives (a block of the image over, for another
   colour) to change what a face shows. dr_mark, dr_soft, dr_lay and
   dr_decal do not apply to it. */
struct dr_img {
    const uint8_t *px;
    const uint32_t *pal;               /* 0xAARRGGBB */
    uint8_t wlog, hlog, cutoff;
    uint8_t mips;                      /* how many smaller images it has in mip (below); 0 none */
    const uint32_t *mip;               /* each half the last across and down, level 1 first, 0xAARRGGBB */
#if RD_LIST
    uint32_t changed;                  /* dr_img_changed's */
#endif
};
extern const struct dr_img *dr_img;

/* Say so whenever what an image holds is not what it was: its texels, its
   colours or its mips made again in place. A GPU keeps its own copy of
   each image and takes it again only then (list.h). In a floppy's build it
   is nothing. An image that holds the same all through needs none. */
#if RD_LIST
extern uint32_t dr_img_changes;
static inline void dr_img_changed(struct dr_img *img) { img->changed = ++dr_img_changes; }
#else
static inline void dr_img_changed(struct dr_img *img) { (void)img; }
#endif

/* Smaller images, so that a face far off is not noise. An image with mips
   is drawn, where a texel of it is smaller than a pixel, from the level
   whose texel is about a pixel (the larger of a pixel's steps across and
   down, on the image), one level or the next by an ordered pattern fixed
   to the picture between them, and the level's texel the nearest, as
   level 0's is. Close, where a texel spans a pixel or more, it is level 0,
   unfiltered, as ever. dr_img_lod caps the level for the polygon being
   drawn, which its caller sets: an atlas's level past a patch's own size
   mixes its neighbours in. An image without mips draws as it always has.

   Seen at a slant (a floor far off), a pixel's step down the image is
   many times its step across, and a level chosen by the larger smears
   the image into streaks across the picture. dr_img_aniso, 1 at first
   (as above), lets an opaque image with mips be drawn from as many as
   that many texels a pixel, 2 or 4, taken along the longer step and
   averaged, from the level whose texel is that many times finer: where
   the longer step is at least twice the shorter, two, and four where it
   is four times. Close, where a texel spans a pixel or more, it is level
   0, one texel, as ever. The taps keep to dr_img_box, the polygon's patch
   of the image (u0, v0, u1, v1, in 1/65536 texel), which its caller sets
   as it sets dr_img_lod, so an atlas's neighbours stay out; at first it is
   all of the image. */
extern int dr_img_lod;
extern int dr_img_aniso;
extern uint32_t dr_img_box[4];

/* The faces' word: while dr_nbuf is set, every pixel an image is drawn on
   keeps dr_nrm, which the caller gives each polygon, in dr_nbuf beside its
   colour (frame.h's fr_ic). A game that lights the picture itself after it
   is drawn keeps each face's normal there (model.h's md_normals). */
extern uint32_t dr_nrm;
extern uint32_t *dr_nbuf;

/* The shadows (shadow.h): dr_light also leaves in dr_sun the light's
   share of the level it gave, and while sh_on is set dr_poly writes it
   into bits 24 to 31 of each word it draws (frame.h), unless its ramp
   glows; a polygon whose light did not come from dr_light takes DR_SOME.
   A caller with a share of its own sets dr_s to it (0 none, 254 water,
   255 a painted card), and back to -1, which dr_begin sets: the share as
   above. */
#define DR_SOME 64
extern int dr_decal;                   /* while set, dr_poly draws nothing: it takes the light's share off
                                          the pixels already there at its depth, within 1 / 2^dr_decal of it
                                          (shadow.h's sh_decal) */
extern int32_t dr_sun, dr_s;

/* While dr_mark is set, an untextured polygon also sets dr_mark[y * FR_W
   + x] to 1 at every pixel it writes, and widens dr_box (x0, y0, x1, y1,
   the last two past the end) to hold them, so that a caller can tell
   which pixels it drew without saving the depths before (a figure's
   rim). The caller sets dr_box empty first and clears the marks after. */
extern uint8_t *dr_mark;
extern uint8_t dr_markv;               /* what a mark is: 1, or a figure's colours (frame.h's fr_fig_ramp) */
extern int32_t dr_box[4];

/* While dr_hide is set, it holds for each 8 x 8 tile of the picture
   (FR_W / 8 a row) a depth no nearer than any pixel's in it, and a
   triangle that could not pass the depth test anywhere in the tiles it
   covers is not drawn: what it would have drawn is nothing, so the
   picture is the same, only sooner. It holds only while nothing but
   dr_poly writes depths and the tiles are no nearer than the depths
   (a city's buildings, drawn while it is kept). */
extern const int32_t *dr_hide;
/* and while it is set, each tile written in its middle row (the fifth of
   its eight) since the caller last took them is listed once:
   dr_dirty[0 .. dr_ndirty - 1], with its byte in dr_seen set, which the
   caller clears as it takes it. A tile written only in its other rows is
   not listed: its depth stays farther than the truth, which is safe. */
extern uint16_t dr_dirty[];
extern uint8_t dr_seen[];
extern int dr_ndirty;

/* A world lit by one thing on the ground: while set,
   the light of every vertex of a polygon whose ramp does not glow is what
   it gives back for the light given, at that vertex's place in the world
   (Q12 metres), outdoors. */
extern int32_t (*dr_lamp)(int32_t x, int32_t y, int32_t z, int32_t l);
extern int32_t dr_nw[3];               /* the face's normal in the world, Q14, turned to the eye, */
void dr_normal(void);                  /* once dr_lamp, asked of a face, has called this for it; */
extern int32_t dr_nat[3];              /* and its first corner in the world, as it was given: the same
                                          point every frame, where the corner dr_lamp is asked of first
                                          is whichever the clipping left */
extern int dr_nflat;                   /* and whether it is drawn DR_FLAT (a figure, a flower) */
extern uint32_t dr_npoly;              /* and which face it is: one more each face */
extern int dr_nown;                    /* set by dr_lamp's owner: its DR_FLAT faces want their normal too */

/* While dr_both is set, every polygon is drawn from both sides, whatever
   its cull says: what the check of things seen from below
   holds the picture to, so that the sky showing through
   a shape where its faces, drawn from both sides, would cover it is a
   face missing or turned the wrong way. The game never sets it. */
extern int dr_both;

/* While dr_soft is set, 9 .. 16, an untextured polygon is written only on
   that many, less 8, of the ordered pattern's every other pixel: 16 is a
   chequer, a tone step half as strong, which is how a paving's joint is
   drawn (wide and soft, chosen by eye); fewer, a joint fading out
   whole with distance. The caller sets it back to 0. */
extern int dr_soft;

/* While dr_lay is set, an untextured polygon lies on what is already
   drawn, as a shadow, a patch of light, an inlay or a joint lies on a
   floor: its colour is written only where the picture holds a surface
   within a hair of its own depth, the depth is left as it was, and it
   reaches an eighth of a pixel past its outline, so that one laid to the
   edge of what it lies on covers it to that edge. What lies on what is the order
   they are drawn in. The caller sets it back to 0. */
extern int dr_lay;

/* While dr_tex points at one, a polygon takes its texture's coordinates
   from it and not from where it lies in the world (tex.h): a road's along
   and across, which run with the road through its curves. A point p has
   u0 + (p - o) . u along and v0 + (p - o) . v across, in Q12 metres, u
   and v in Q16, each about unit length in the surface's plane (texels
   are the material's own size a metre). The map is the polygon's whole
   plane, so a strip drawn as two triangles, each with the map its three
   corners make exact, meets the next strip without a seam. mat is the
   material (tex.h's TX_), or -1 for the ramp's own. The caller sets it
   back to 0. */
struct dr_tex {
    int32_t o[3];                      /* where u0 and v0 are, Q12 metres */
    int32_t u[3], v[3];                /* the two axes, Q16 a metre a metre */
    int32_t u0, v0;                    /* the coordinates at o, Q12 metres */
    int32_t mat;
};
extern const struct dr_tex *dr_tex;

void    dr_begin(void);
int32_t dr_light(i64 nx, i64 ny, i64 nz);   /* a face's light from its outward normal, any length */
int32_t dr_fog(struct cam c);               /* fog at a point */
/* the sides of the view it is beyond, bits 0 .. 4: inline, as vw_cam is,
   asked of every corner drawn */
static inline __attribute__((always_inline)) int dr_out(struct cam c)
{
#if RD_BANDS                            /* twice over: a sized picture may be an odd number across; its window's sides (frame.h) */
    i64 x = 2 * (i64)c.r * VW_F, y = 2 * (i64)c.u * VW_F;
    i64 wl = (i64)c.a * (FR_W - 2 * fr_wx0), wr = (i64)c.a * (2 * fr_wx1 - FR_W);
    i64 ht = (i64)c.a * (FR_H - 2 * fr_wy0), hb = (i64)c.a * (2 * fr_wy1 - FR_H);
#else
    i64 x = (i64)c.r * VW_F, y = (i64)c.u * VW_F, wl = (i64)c.a * (FR_W / 2), wr = wl, ht = (i64)c.a * (FR_H / 2), hb = ht;
#endif

    return (c.a < VW_NEAR) | (wl + x < 0) << 1 | (wr - x < 0) << 2 | (ht - y < 0) << 3 | (hb + y < 0) << 4;
}
/* dr_poly for a caller that has asked dr_out of every corner already: `any`
   their sides or'd together, and not all the corners beyond one side
   (a polygon wholly out of view is the caller's to pass over); -1 asks
   them here. */
void    dr_poly_any(const struct dv *v, int n, int ramp, int cull, int any);
static inline void dr_poly(const struct dv *v, int n, int ramp, int cull) { dr_poly_any(v, n, ramp, cull, -1); }

/* What dr_poly draws a polygon with besides its corners, as one record:
   the globals above (dr_img, dr_img_box, dr_img_lod, dr_img_aniso,
   dr_decal, dr_soft, dr_lay, dr_both, dr_s, dr_sun, shadow.h's sh_on and
   dr_lamp), which dr_state_now reads. */
struct dr_state {
    const struct dr_img *img;
    uint32_t box[4];
    int lod, aniso, decal, soft, lay, both;
    int32_t s, sun;
    int on;
    int32_t (*lamp)(int32_t x, int32_t y, int32_t z, int32_t l);
};
void dr_state_now(struct dr_state *st);
/* dr_light, but for the share it leaves in *share, not dr_sun, and with
   nothing kept: an early job's, as another thread lights its own. */
int32_t dr_light_share(i64 nx, i64 ny, i64 nz, int32_t *share);

#if RD_BANDS
/* Polygons set up off the tick, in an early job (frame.h's fr_early),
   and drawn where the tick kept their place: dr_kept_init and
   dr_kept_draw in the tick, then dr_keep in the early job, polygon after
   polygon, as dr_poly would be called, with what each is drawn with in
   st, never the globals. dr_keep is dr_poly's every step but drawing it:
   0 if the polygon is out of view, else 1, and st->sun DR_SOME, as
   dr_poly leaves dr_sun. The tick draws no polygon kept so before its
   bands; with no room left in the frame (fr_more), what follows is not
   drawn. Not indoors (game.h's RD_INDOORS), and with no dr_lamp. */
struct dr_kept { void *first, *last; int lo, hi; };
void dr_kept_init(struct dr_kept *k);
void dr_kept_draw(struct dr_kept *k);
int  dr_keep(struct dr_kept *k, const struct dv *v, int n, int ramp, int cull, struct dr_state *st);
/* The polygons kept since fr_kept() was `from`, drawn nearest first (by
   each one's farthest corner):
   for less of the picture drawn over, the same picture. Each keeps its
   place in the order it was kept, and a pixel's depth's tie goes to the
   one kept first, as drawn in order. Only for what is drawn first in its
   frame, from frame.h's fr_cleared (every depth 0 but what these draw),
   all images on faces (draw.h's dr_img), none a decal, soft or laid, at
   most 65536 of them; else left in order. A world of many models, its
   chunks, takes from = fr_kept() right after fr_clear, draws them all,
   then calls this. */
void dr_near_first(uint32_t from);
#endif
extern int dr_none;                    /* a dev build's (FLOP_DEV): set, nothing rasterized, the geometry worked
                                          out alone (a check's tick before the one it looks at) */

#endif
