/* draw.c: clip, project and fill polygons (draw.h), with texture near
   the eye (tex.h). */

/* At -O2, by gcc, not a core's -Os: every polygon of
   every drawn tick passes here, and under -Os gcc's code ran 17% longer in
   dr_poly_any than clang's in a town; at -O2 it is faster than both.
   Clang, which compiles the core for
   the checks' second opinion and the web, does not read it. */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "game.h"
#include "../base/sse.h"
#include "draw.h"
#include "frame.h"
#include "place.h"
#include "tex.h"
#include "shadow.h"
#include "list.h"

/* An image on a face (dr_img), a polygon's own texture axes (dr_tex) and
   the eye's travel (tex_motion), unless the game says it draws none of
   them (game.h's RD_PLAIN): compiled in, a game that drew none of them
   paid 1 to 2 M a tick for them in its towns (floplib 7578bb9), in the
   registers of dr_poly_any, which every polygon, triangle, row and texel
   passes through. */
#define MORE (!RD_PLAIN)

static int32_t sun[3];                 /* towards the sun, Q14, unit length */
static int32_t cast[3];                /* towards the light every shadow is cast from (shadow.h), Q14 */
static int32_t far;
static uint32_t lit_frame = 1;         /* dr_light's: which frame its kept lights are of */
static int flat;                       /* a city's finish (frame.h's look.flat) */
static int32_t pave_step(int ramp);
static int32_t pave_tab[FR_RAMPS];     /* pave_step of each ramp, this frame */
int32_t dr_sun, dr_s;
const struct dr_img *dr_img;
#if RD_LIST
uint32_t dr_img_changes;
#endif
int dr_img_lod = 15;
int dr_img_aniso = 1;
uint32_t dr_img_box[4] = { 0, 0, 0xffffffffu, 0xffffffffu };
uint32_t dr_nrm;
uint32_t *dr_nbuf;
int dr_decal;
int dr_soft;
int dr_lay;
int dr_both;
const struct dr_tex *dr_tex;
uint8_t *dr_mark;
uint8_t dr_markv = 1;
int32_t dr_box[4];
const int32_t *dr_hide;
uint16_t dr_dirty[(FR_MAX_W / 8) * (FR_MAX_H / 8)];
uint8_t dr_seen[(FR_MAX_W / 8) * (FR_MAX_H / 8)];
int dr_ndirty;
int32_t (*dr_lamp)(int32_t x, int32_t y, int32_t z, int32_t l);
int32_t dr_nw[3];
int32_t dr_nat[3];
int dr_nflat;
uint32_t dr_npoly;
int dr_nown;

/* Row y from x to xe, written: its tiles listed (draw.h). */
static void dirty(int y, int x, int xe)
{
    int t = (y >> 3) * (FR_W / 8) + (x >> 3), e = (y >> 3) * (FR_W / 8) + ((xe - 1) >> 3);

    for (; t <= e; t++)
        if (!dr_seen[t]) {
            dr_seen[t] = 1;
            dr_dirty[dr_ndirty++] = (uint16_t)t;
        }
}

/* This frame's view, for texture: what turns a point in the eye's frame
   back into the world. */
static struct view vw;
static int seen;                       /* tex_view was called this frame */
static i64 ky, kp;                     /* sy22^2 + cy22^2 and sp22^2 + cp22^2, Q44, over 2^22: one, nearly, Q22 */

void tex_view(const struct view *v)
{
    vw = *v;
    ky = ((i64)v->sy22 * v->sy22 + (i64)v->cy22 * v->cy22) >> 22;
    kp = ((i64)v->sp22 * v->sp22 + (i64)v->cp22 * v->cp22) >> 22;
    seen = 1;
}

/* vw_cam backwards: from the eye's frame to the world, less the eye. The
   sines are within 0.002 of the truth, so each turn is divided by its own
   scale; otherwise texture would slide across a wall as the view turns.
   By vw_cam's own sines, Q22: by Q14's, rounded otherwise every frame of
   a slow turn, the ground's pattern slid to and fro under the eye. */
static void unturn(i64 r, i64 u, i64 a, i64 w[3])
{
    if (vw.zoom != 256) {              /* the view narrowed, or widened: its right and up back to the world's */
        r = r * 256 / vw.zoom;
        u = u * 256 / vw.zoom;
    }
#if VW_ROLL
    vw_back(&vw, r, u, a, w);          /* its rows are of length one */
#else
    i64 h = (a * vw.cp22 - u * vw.sp22) / kp;

    w[1] = (u * vw.cp22 + a * vw.sp22) / kp;
    w[0] = (r * vw.cy22 + h * vw.sy22) / ky;
    w[2] = (h * vw.cy22 - r * vw.sy22) / ky;
#endif
}

void dr_begin(void)
{
    int32_t c = fx_cos((uint32_t)place->sun_up);

    sun[0] = (int32_t)((i64)fx_sin(place->sun_yaw) * c >> 14);
    sun[1] = fx_sin((uint32_t)place->sun_up);
    sun[2] = (int32_t)((i64)fx_cos(place->sun_yaw) * c >> 14);
    far = place->far;
    flat = place->look.flat;
    {                                  /* the paving's step, each ramp's, for the frame (pave_step) */
        int r;
        for (r = 0; r < FR_RAMPS; r++)
            pave_tab[r] = pave_step(r);
    }
    lit_frame++;                       /* the light may be another: no face's is kept (dr_light) */
    seen = 0;
    dr_s = -1;
    dr_sun = DR_SOME;
    sh_dir(cast);
    sh_on = 0;                         /* the world's drawing sets it after (sh_begin) */
}

/* A face's light is its normal's and the place's, and a street's faces
   have a few normals between them (a city's boxes, a stair's treads): the
   last asked are kept for the frame, by the normal as given, each with
   the light's share it left in dr_sun. dr_begin forgets them. */
#define LIT 64
static struct { i64 n[3]; int32_t l, sun; uint32_t frame; } lit_kept[LIT];
static int32_t light(i64 nx, i64 ny, i64 nz, int32_t *share);

int32_t dr_light(i64 nx, i64 ny, i64 nz)
{
    uint32_t h = ((uint32_t)nx * 0x9e3779b1u ^ (uint32_t)ny * 0x85ebca6bu ^ (uint32_t)nz * 0xc2b2ae35u) >> 26;

    _Static_assert(LIT == 1 << 6, "h is six bits");
    if (RD_INDOORS)                    /* indoors the game lights it (game.h) */
        return 128;
    if (lit_kept[h].frame != lit_frame || lit_kept[h].n[0] != nx || lit_kept[h].n[1] != ny || lit_kept[h].n[2] != nz) {
        lit_kept[h].n[0] = nx;
        lit_kept[h].n[1] = ny;
        lit_kept[h].n[2] = nz;
        lit_kept[h].frame = lit_frame;
        lit_kept[h].sun = dr_sun;      /* as it was, where light() leaves it (a normal of no length) */
        lit_kept[h].l = light(nx, ny, nz, &lit_kept[h].sun);
    }
    dr_sun = lit_kept[h].sun;
    return lit_kept[h].l;
}

int32_t dr_light_share(i64 nx, i64 ny, i64 nz, int32_t *share)
{
    return RD_INDOORS ? 128 : light(nx, ny, nz, share);
}

static int32_t light(i64 nx, i64 ny, i64 nz, int32_t *share)
{
    i64 d, len, m = nx < 0 ? -nx : nx;

    /* Each halved until none passes 30000, as dividing by two that many
       times does: a face's normal can be 2^40, and halving it a step at
       a time was most of what lighting it cost. */
    m = ny > m ? ny : -ny > m ? -ny : m;
    m = nz > m ? nz : -nz > m ? -nz : m;
    if (m > 30000) {
        int k = 49 - __builtin_clzll((uint64_t)m);   /* m >> k is 2^14 .. 2^15 - 1 */
        k += m >> k > 30000;
        nx = nx < 0 ? -(-nx >> k) : nx >> k;
        ny = ny < 0 ? -(-ny >> k) : ny >> k;
        nz = nz < 0 ? -(-nz >> k) : nz >> k;
    }
    if (flat) {
        /* A city's hard light: out of the sun a face takes its level
           from the sky alone, 0 facing down, 64 a wall, 128 facing up; the
           sun adds 191 to a face turned well towards it and 128 to one
           turned partly away, so a lit side is one of two flat tones, and
           less only where it grazes. */
        i64 sky, sn;
        len = fx_len(nx, ny, nz);
        *share = 0;
        if (!len)
            return place->shade;
        sky = place->shade * (len + ny) / (2 * len);
        d = (nx * sun[0] + ny * sun[1] + nz * sun[2]) / len;
        sn = d <= 0 ? 0 : d >= 7000 ? 191 : d >= 2000 ? 128 : d * 128 / 2000;
        sn = sky + sn > 255 ? 255 - sky : sn;
        *share = (int32_t)sn;
        return (int32_t)(sky + sn);
    }
    len = fx_sqrt((uint64_t)(nx * nx + ny * ny + nz * nz));
    if (!len)
        return place->shade;
    /* The sky lights what faces up: a wall gets half the shade a field
       does, a ceiling none. The sun adds by Lambert's law. */
    d = (nx * sun[0] + ny * sun[1] + nz * sun[2]) / len;    /* Q14 */
    d = d < 0 ? 0 : d;
    {
        /* the share a shadow takes (shadow.h): what the light gives a
           face, as it would from the height every shadow is cast from */
        i64 sky = place->shade * (len + ny) / (2 * len), c = (nx * cast[0] + ny * cast[1] + nz * cast[2]) / len;
        i64 l = sky + (d * (255 - place->shade) >> 14);
        c = c < 0 ? 0 : c * (255 - place->shade) >> 14;
        c = c > l ? l : c;
        *share = (int32_t)(c > 253 ? 253 : c);
        return (int32_t)l;
    }
}

/* Fog by the square of the distance: what is near stays clear, and each
   range farther off is fogged more than the one before it, so that they
   stand apart. */
int32_t dr_fog(struct cam c)
{
    i64 d = fx_len_inline(c.r, c.u, c.a), t = RD_INDOORS ? 0 : d * 255 / far;

    if (RD_INDOORS)
        return 0;
    /* The finish: haze, half at place->haze, so that what is far is paler
       than what is near. */
    if (flat)
        return (int32_t)(d * 255 / (d + place->haze));
    return t > 255 ? 255 : (int32_t)(t * t / 255);
}

/* Where a corner lands on the picture: SUB bits under a pixel. In 16ths
   (Q4), a corner rounded afresh every frame of a slow turn, and with it
   the planes of depth, light and texture drawn through it, which moved
   to and fro by up to a 32nd of a pixel: an edge, or a paving's joint
   running along the turn, that lay at a pixel's centre went over, back
   and over again, frame after frame (a city's blinks). In 256ths
   (Q8) it is sixteen times less. */
#define SUB  8
#define ONE  (1 << SUB)
#define HALF (1 << (SUB - 1))
#define TO16 (65536 / ONE)             /* from SUB bits to Q16 */

/* A projected corner: SUB pixels, inverse depth (fr_z's), light and fog
   in Q16, and texture coordinates, in 1/256 texel, times the inverse
   depth over 256, so that they stay straight in perspective. */
struct sv {
    int32_t x, y, z, l, f;
#if RD_TINT
    int32_t rg, bg;
#endif
    i64 s, t;
};

/* A textured polygon: its material's tile, and what picks a texel's
   level of detail. */
struct tp {
    const struct dr_img *img;          /* an image on the face (dr_img), and nothing below but coordinates; or 0 */
    const uint8_t *tile;
    int32_t contrast;
    int32_t lod;                       /* Q8, doubled: see texture() */
    int32_t lal;                       /* Q8: texels a pixel along the slope, less 2 lg8(depth) */
    int32_t joint;                     /* Q2: log2 of a joint's width in texels, in the finish */
    int32_t gone;                      /* Q2: log2 of the texels the eye travels this tick (tex.h's tex_travel);
                                          far below any level where it stands */
    int32_t step;                      /* the finish: a step of its ramp, which a lighter stone stands above
                                          the paving (pave_step) */
    uint32_t ou, ov;                   /* an image's first corner in Q16 texels. Otherwise, where the
                                          texture's coordinates start, a whole tile under its first
                                          corner: added back, a stone's name (span's piece) is the world's, mod
                                          2^32. Without, it was the corner's: a turn that took the corner, cut at
                                          the picture's edge, over a tile's edge renamed every stone of the face,
                                          and a fifth of them went up a step or down, frame by frame (a city's
                                          blinks and steady walk) */
    uint32_t eu, ev;                   /* the eye in the same coordinates, */
    int32_t dd, sh;                    /* and its distance from the face, Q12 metres; 2^sh texels a metre */
    int32_t ku, kv;                    /* log2 of how far each axis is stretched by the eye's travel (tex.h's
                                          tex_motion); 0 without */
    int grid;                          /* spans on the picture's grid: tex_motion is set */
};

/* What a polygon is drawn with besides its corners, read where its
   pixels are written. A sized picture draws a polygon later, a band at a
   time (frame.h's bands), so it keeps its own copy of each with the
   polygon, and the band's rows, by0 .. by1 - 1; every other picture
   reads the globals as they are. Marks, the hiding tiles and the faces'
   word (dr_mark, dr_hide, dr_nbuf) are not kept: a sized picture has
   none. */
#if RD_BANDS
struct mode { int decal, soft, lod, aniso; uint32_t box[4]; uint16_t seq, ord; };   /* seq: its place, ord set (dr_near_first) */
#define MODE_ARG , const struct mode *md, int by0, int by1
#define MODE_PASS , md, by0, by1
#define M_DECAL (md->decal)
#define M_SOFT  (md->soft)
#define M_LOD   (md->lod)
#define M_ANISO (md->aniso)
#define M_BOX   (md->box)
#define M_MARK  ((uint8_t *)0)
#define M_HIDE  ((const int32_t *)0)
#define M_NBUF  ((uint32_t *)0)
#else
#define MODE_ARG
#define MODE_PASS
#define M_DECAL dr_decal
#define M_SOFT  dr_soft
#define M_LOD   dr_img_lod
#define M_ANISO dr_img_aniso
#define M_BOX   dr_img_box
#define M_MARK  dr_mark
#define M_HIDE  dr_hide
#define M_NBUF  dr_nbuf
#endif

/* log2, in Q2, of x, from its top three bits. Below 4 it has fewer, and
   is still answered (0 as 1 is): a span asks it of a depth that has
   wrapped (tri's z), which may be any number at all. */
static int32_t lg4(uint32_t x)
{
    int k = 31 - __builtin_clz(x | 1);

    return k * 4 + (int32_t)((k < 2 ? x << (2 - k) : x >> (k - 2)) & 3);
}

/* The same in Q8, from its top nine bits, straight between powers of
   two. What a span decides by its depth (its level of detail, how far a
   joint has thinned) moved in quarter octaves of lg4's: the depth under
   a span that crossed one, as a step or a slow turn carries it, changed
   a whole span at once, or a fifth of a floor's stones together (the
   city's steady walk and blinks); by lg8 each span and stone crosses
   at its own depth. */
static int32_t lg8(uint32_t x)
{
    int k = 31 - __builtin_clz(x | 1);

    return k * 256 + (int32_t)((k < 8 ? x << (8 - k) : x >> (k - 8)) & 255);
}

/* How far a stone of the finish's paving has thinned (span's thin, Q8),
   by its own distance from the eye: the piece of 64 texels whose corner
   is (pu, pv), in the face's coordinates (1/256 texel, from tp->ou, ov).
   By the span's, a stone metres long was cut along a row of the picture
   where its share ran out, a line across the floor (a check of floors,
   the steel garden); by its own, it goes whole, and its edges are its own.
   For the far tone of a stone, past its joints; a pale stone's step goes
   by spans, which by stones flickered as the eye walked (an
   avenue: 157 a frame, where by spans 130). */
static int32_t piece_thin(const struct tp *tp, uint32_t pu, uint32_t pv)
{
    i64 du = (int32_t)(pu + 0x2000u - tp->eu), dv = (int32_t)(pv + 0x2000u - tp->ev);
    i64 d = (i64)fx_sqrt((uint64_t)(du * du + dv * dv)) * 16 >> tp->sh;   /* Q12 metres along the face */

    d = fx_len(d, tp->dd, 0);
    return 2 * lg8((uint32_t)(d > 1 ? (d < 0x7fffffff ? d : 0x7fffffff) : 1)) + tp->lal;
}

/* Where each level of detail starts in a tile. */
static const uint16_t mip[TX_MIPS] = {
    TX_MIP(0), TX_MIP(1), TX_MIP(2), TX_MIP(3), TX_MIP(4), TX_MIP(5), TX_MIP(6), TX_MIP(7),
};
_Static_assert(TX_MIPS == 8, "one start for each level of detail");

/* The picture's ordered pattern (frame.c's): its entries 8 .. 15 are every
   other pixel, a chequer, which is how a joint is drawn; fewer of them, a
   joint fading. */
static const uint8_t bayer4[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

/* In the finish a joint darkens its stone by one entry of the ramp (a
   ramp of it is five, 64 levels apart), whatever the light on it: past
   this darkening a texel is a joint. Fainter, a joint would show in the
   light and vanish in the shade, and stop at a line across the floor
   where the light crosses a level (a road's). */
#define JOINT_DARK 24

/* In the finish a stone paler than the paving round it (its texel this
   much over the paving's) is drawn a whole step of the ramp above it (a
   stone nearer the paving's tone by its own few levels, as ever), and
   the paving itself a step below its light (dr_poly's pave_step), so that
   there is a step above it to be drawn in. A stone a little paler was a
   level or two over its paving and showed only where the light put the
   paving just under a step: in a shadow, and not in full light, where
   the paving was the ramp's last step already, and the tiles stopped at
   the shadow's edge, an awkward seam across a path. */
#define STONE_PALE 12

/* The finish's joints end where one is about a pixel wide along the slope
   (Q2 log2 of texels a pixel: tp->joint, the joint's own width); any
   thinner falls between rows and crawls. They thin away over the
   octave and a half before it, and each stone's tone over the two after. */

/* A span of a row from x to xe, textured: exact every SPAN pixels, and
   straight between, which the eye cannot tell from exact (the art-texture study).
   Inverse depth and its step stay in Q16 until the comparison. Rounding
   the step to a whole depth unit let a farther face win across a long row.
   Light and fog also step in Q16, by dl and df. */
#define SPAN 8
#define ZI(z) ((int32_t)(uint32_t)((uint64_t)(z) >> 16))

static void span(const struct tp *tp, uint32_t *g, int32_t *zb, int x, int xe, int y, uint32_t base,
                 uint32_t l, uint32_t f, i64 s, i64 t, uint32_t dl, uint32_t df, i64 ds, i64 dt, i64 zq, i64 zqx)
{
    /* s and t wrap: only their place in the tile counts, and a wall
       kilometres long passes 64 bits. */
    uint64_t S = (uint64_t)s, T = (uint64_t)t;
    int32_t a = (int32_t)(FR_ZK / ((int32_t)(zq >> 16) > 0 ? (int32_t)(zq >> 16) : 1));
    uint32_t u = (uint32_t)(S * (uint64_t)a >> 30), v = (uint32_t)(T * (uint64_t)a >> 30);   /* only their low bits are read */
    int behind = 0;                    /* the pieces before were passed over: a, u and v to work out again */

    while (x < xe) {
        int n = xe - x < SPAN ? xe - x : SPAN, k;
        /* With the eye's travel (tex_motion), spans on the picture's own
           grid of SPAN: from a polygon's edge, which moves every frame, a
           pixel's span, its sample and its share of the pattern (the level
           of detail's, the stretch's) moved with it, and the texture
           flickered under a steady eye. */
        if (MORE && tp->grid && n > SPAN - (x & (SPAN - 1)))
            n = SPAN - (x & (SPAN - 1));
        /* A piece wholly behind what is drawn writes nothing: passed
           over before its texture is worked out (the ground behind the
           city's buildings, 1.6 M of the day's turn on the high field),
           and a, u and v worked out again where drawing starts, as the
           piece before it would have left them. */
        for (k = 0; k < n && ZI(zq + zqx * k) <= zb[x + k]; k++)
            ;
        if (k == n) {
            x += n;
            l += dl * (uint32_t)n;
            f += df * (uint32_t)n;
            S += (uint64_t)ds * (uint64_t)n;
            T += (uint64_t)dt * (uint64_t)n;
            zq += zqx * n;
            behind = 1;
            continue;
        }
        if (behind) {
            int32_t z0 = zq >> 16 < 1 << 12 ? 1 << 12 : zq >> 16 > 0x7fffffff ? 0x7fffffff : (int32_t)(zq >> 16);
            a = (int32_t)(FR_ZK / z0);
            u = (uint32_t)(S * (uint64_t)a >> 30);
            v = (uint32_t)(T * (uint64_t)a >> 30);
            behind = 0;
        }
        /* The span's end lies up to half a pixel past the triangle, so
           its depth may run past what any corner has: keep it within 16 km. */
        i64 zq1 = zq + zqx * n;
        int32_t z1 = zq1 >> 16 < 1 << 12 ? 1 << 12 : zq1 >> 16 > 0x7fffffff ? 0x7fffffff : (int32_t)(zq1 >> 16);
        int32_t a1 = (int32_t)(FR_ZK / z1), mid = (a + a1) >> 1;
        uint32_t u1 = (uint32_t)((S + (uint64_t)ds * (uint64_t)n) * (uint64_t)a1 >> 30);
        uint32_t v1 = (uint32_t)((T + (uint64_t)dt * (uint64_t)n) * (uint64_t)a1 >> 30);
        int32_t du = (int32_t)(u1 - u) / n, dv = (int32_t)(v1 - v) / n, lod, lod8, amp, fine, m, sh, r, w, keep, tone, jd = 8;
        int32_t pale = tp->step ? STONE_PALE : 1 << 30;   /* no paving a step down, no stone a step up */
        const uint8_t *tex;

        /* The level of detail whose texel fills about a pixel, in Q8 (lod8)
           and Q2, and the strength: full to TX_NEAR, none at TX_FAR. */
        lod8 = (3 * lg8((uint32_t)mid) + tp->lod) >> 1;
        lod = lod8 >> 6;
        /* Grain, where a texel spans more than two pixels: half strength
           by the time it spans four. */
        fine = lod > -4 || flat ? 0 : lod < -8 ? 128 : (-4 - lod) * 32;   /* the finish has none */
        lod8 = lod8 < 0 ? 0 : lod8 > 256 * TX_LOG ? 256 * TX_LOG : lod8;
        amp = mid < TX_NEAR ? 256 : mid >= TX_FAR ? 0 : (TX_FAR - mid) * (256 * 256 / ((TX_FAR - TX_NEAR) >> 8)) >> 16;
        /* The finish: a joint that falls between rows of pixels breaks
           into dashes that pop as the eye walks (a floor that
           glitched as one walked it), and a fainter one is no joint
           at all, every level being its nearest entry. So as a joint
           (two texels) thins from three pixels along the slope to far
           under one, the floor keeps its pattern piece by piece, each
           sixteen texels of it at a distance of its own, as a dither
           anchored in the world that does not crawl: the pattern thins
           away over six doublings of distance, and never stops at a line (a floor's tiles that ended a
           few metres out looked drawn only under the player's feet). */
        keep = 256;
        tone = 256;
        if (flat) {                    /* full strength to TX_FAR: a weaker texture is no texture here until it
                                          snaps off; by then the smaller copies have taken it to its mean */
            int32_t thin = 2 * lg8((uint32_t)mid) + tp->lal;   /* Q8 */
            int32_t end = tp->joint * 64;
            /* how many pixels a joint travels this tick, along the slope, Q2 log2 (gone is half a
               joint's measure: a tick's travel in texels, doubled) */
            int32_t fast = (tp->gone - 4) * 64 - thin;
            /* the paving a step below its light (tp->step) over two and a quarter doublings of
               distance: over one and a half, its joints, shown by the step, ended in a few metres,
               a line (a check of floors) */
            keep = tp->step ? (thin <= end - 9 * 64 ? 256 : thin >= end ? 0 : (end - thin) * 256 / (9 * 64))
                            : (thin <= end - 6 * 64 ? 256 : thin >= end ? 0 : (end - thin) * 256 / (6 * 64));
            tone = thin <= end ? 256 : thin >= end + 8 * 64 ? 0 : (end + 8 * 64 - thin) / 2;
            /* A joint the eye passes faster than its own width a tick,
               where that is more than a pixel, is drawn on fewer of its
               pixels, as a blur would leave it: every fourth pixel, not
               every other, and the stones' tones kept. A sprint covers
               two thirds of a joint a tick and leaves it whole. Taken
               away at half its width a tick, the paving under a sprint
               was one flat white, the tiles gone at a sprint and back
               the moment it ended, which was harsh to watch. */
            if (tp->gone >= tp->joint + 4 && fast > 0)
                jd = 4;
            amp = amp && tone ? 256 : 0;
        }
        amp *= tp->contrast;
        /* The level of detail is the span's, nudged by the pattern so
           that between two levels each takes its share of spans: the
           ordered pattern's sixteen, so that as the depth under a row
           moves a little, a span here and there changes, not every other
           one along it at once (in quarters of a level, by a 2 x 2) */
#if RD_CLEAN
        /* The clean picture (game.h's RD_CLEAN), on the soft finish: the
           span's two nearest levels, each texel the two mixed by how far
           the span lies between them, where the pattern gave some spans
           one and some the other. */
        int32_t fr = 0, sh1 = 0, r1 = 0, w1 = 0;
        const uint8_t *tex1 = 0;
        if (!flat) {
            m = lod8 >> 8;
            m = m > TX_LOG ? TX_LOG : m;
            fr = m < TX_LOG ? lod8 & 255 : 0;
            sh1 = 9 + m - (m == TX_LOG);
            r1 = TX_LOG - (sh1 - 8);
            w1 = (1 << r1) - 1;
            tex1 = tp->tile + mip[sh1 - 8];
        } else
            m = (lod8 + bayer4[(y & 3) * 4 + (x / SPAN & 3)] * 12 + 6) >> 8;
#define TEXEL ((tex[((v >> sh & w) << r) + (u >> sh & w)] * (256 - fr) + tex1[((v >> sh1 & w1) << r1) + (u >> sh1 & w1)] * fr) >> 8)
#else
        m = (lod8 + bayer4[(y & 3) * 4 + (x / SPAN & 3)] * 12 + 6) >> 8;
#define TEXEL tex[((v >> sh & w) << r) + (u >> sh & w)]
#endif
        m = m > TX_LOG ? TX_LOG : m;
        sh = 8 + m;
        r = TX_LOG - m;
        w = (1 << r) - 1;
        tex = tp->tile + mip[m];
        if (MORE && (tp->ku | tp->kv)) {   /* each axis stretched by the eye's travel along it (tex.h's tex_motion):
                                          its coordinate and step shifted down, from where the tile's
                                          coordinates start, so that the stretch is anchored in the world (the
                                          span ends by setting u and v afresh); and no grain, eight times finer,
                                          which would still pass several of its texels a tick */
            u = (u + tp->ou) >> tp->ku, du >>= tp->ku;
            v = (v + tp->ov) >> tp->kv, dv >>= tp->kv;
            fine = 0;
        }
        if (!amp)                      /* faded out: the surface's own tone, no texel read */
            for (k = 0; k < n; k++, x++, zq += zqx, l += dl, f += df, u += (uint32_t)du, v += (uint32_t)dv) {
                if (ZI(zq) <= zb[x])
                    continue;
                zb[x] = ZI(zq);
                g[x] = base | (l >> 16 & 255) << 8 | (uint32_t)(f >> 16 & 255) << 16;
            }
        else if (fine)
            for (k = 0; k < n; k++, x++, zq += zqx, l += dl, f += df, u += (uint32_t)du, v += (uint32_t)dv) {
                int32_t lv, c;
                if (ZI(zq) <= zb[x])
                    continue;
                zb[x] = ZI(zq);
                lv = (int32_t)(l >> 16 & 255);
                c = TEXEL - 128;
                c += (tx_tile[TX_GRAIN][(v >> 5 & (TX_SIZE - 1)) << TX_LOG | (u >> 5 & (TX_SIZE - 1))] - 128) * fine >> 8;
                lv += (c * amp >> 16) * (lv + 64) >> 8;
                lv = lv < 0 ? 0 : lv > 255 ? 255 : lv;
                g[x] = base | (uint32_t)lv << 8 | (uint32_t)(f >> 16 & 255) << 16;
            }
        else if (keep < 256) {         /* the finish thinning: a joint fades out whole, the pixels it darkens fewer
                                          by the picture's ordered pattern as it thins towards a pixel wide, from
                                          every other one to none, so that its tone closes on the slab's all along
                                          it; kept or dropped by pieces, it was dots that came and went as the eye
                                          walked (a town's middle distance). Past it, each stone's own tone from
                                          the copy three smaller, which nothing thin is left in to crawl, itself
                                          thinning away by larger pieces. */
            int mb = m + 3 > TX_LOG ? TX_LOG : m + 3, shb = 8 + mb, rb = TX_LOG - mb, wb = (1 << rb) - 1;
            const uint8_t *texb = tp->tile + mip[mb];
            const uint8_t *by = bayer4 + (y & 3) * 4;
            uint32_t wast = 0xffffffffu, most = 8 + (uint32_t)keep * (uint32_t)jd / 256;   /* of the pattern's 16, 8 .. 15 are every other pixel */
            int toned = 0, hv = 0;
            for (k = 0; k < n; k++, x++, zq += zqx, l += dl, f += df, u += (uint32_t)du, v += (uint32_t)dv) {
                int32_t lv, c = 0;
                uint32_t piece;
                if (ZI(zq) <= zb[x])
                    continue;
                zb[x] = ZI(zq);
                lv = (int32_t)(l >> 16 & 255);
                if (keep)
                    c = tex[((v >> sh & w) << r) + (u >> sh & w)] - 128;
                else {
                    piece = ((u + tp->ou) >> 14 & 0xffff) | ((v + tp->ov) >> 14 & 0xffff) << 16;
                    if (piece != wast) {
                        int32_t th = piece_thin(tp, ((u + tp->ou) & ~0x3fffu) - tp->ou, ((v + tp->ov) & ~0x3fffu) - tp->ov), e = tp->joint * 64;
                        int32_t own = th <= e ? 256 : th >= e + 8 * 64 ? 0 : (e + 8 * 64 - th) / 2;   /* its own tone */
                        wast = piece;
                        toned = (int32_t)(((piece & 0xffff) * 0x7f4au ^ (piece >> 16) * 0xc2b3u) >> 5 & 255) < own;
                    }
                    if (toned)
                        c = texb[((v >> shb & wb) << rb) + (u >> shb & wb)] - 128;
                }
                if (c) {
                    int32_t dl2 = (c * amp >> 16) * (lv + 64) >> 8;
                    if (dl2 > pale && keep) {   /* a pale stone a step up while its joints last, piece by piece as they
                                                   thin: a piece of the paving a stone's size, its own share, anchored
                                                   in the world */
                        piece = ((u + tp->ou) >> 14 & 0xffff) | ((v + tp->ov) >> 14 & 0xffff) << 16;
                        if (piece != wast) {
                            wast = piece;
                            hv = (int32_t)(((piece & 0xffff) * 0x7f4au ^ (piece >> 16) * 0xc2b3u) >> 5 & 255);
                        }
                        lv += hv < keep ? tp->step : dl2;
                    } else if (dl2 >= -JOINT_DARK)
                        lv += dl2;
                    else if (keep && by[x & 3] >= 8 && by[x & 3] < most)   /* a joint, as below, and fading */
                        lv -= 64;
                    lv = lv < 0 ? 0 : lv > 255 ? 255 : lv;
                }
                g[x] = base | (uint32_t)lv << 8 | (uint32_t)(f >> 16 & 255) << 16;
            }
        }
        else if (!flat)                /* the same, without the grain */
            for (k = 0; k < n; k++, x++, zq += zqx, l += dl, f += df, u += (uint32_t)du, v += (uint32_t)dv) {
                int32_t lv, c;
                if (ZI(zq) <= zb[x])
                    continue;
                zb[x] = ZI(zq);
                lv = (int32_t)(l >> 16 & 255);
                c = TEXEL - 128;
                lv += (c * amp >> 16) * (lv + 64) >> 8;
                lv = lv < 0 ? 0 : lv > 255 ? 255 : lv;
                g[x] = base | (uint32_t)lv << 8 | (uint32_t)(f >> 16 & 255) << 16;
            }
        else {                         /* and the finish's */
            /* the joint's pixels of this row, a bit each of x & 3: the chequer, or at jd 4 every fourth */
            uint32_t jrow = jd == 8 ? (y & 1 ? 0xa : 0x5) : (y & 1 ? 0 : 0x5);
            int32_t step = tp->step;
            for (k = 0; k < n; k++, x++, zq += zqx, l += dl, f += df, u += (uint32_t)du, v += (uint32_t)dv) {
                int32_t lv, c, dl2;
                if (ZI(zq) <= zb[x])
                    continue;
                zb[x] = ZI(zq);
                lv = (int32_t)(l >> 16 & 255);
                c = tex[((v >> sh & w) << r) + (u >> sh & w)] - 128;
                dl2 = (c * amp >> 16) * (lv + 64) >> 8;
                /* a joint: one entry darker whatever the light, on every
                   other pixel, so that it is a soft band and not a line
                   (chosen over the paving as it was and over joints that
                   fade at a walk) */
                lv += dl2 < -JOINT_DARK ? (jrow >> (x & 3) & 1 ? -64 : 0) : dl2 > pale ? step : dl2;
                lv = lv < 0 ? 0 : lv > 255 ? 255 : lv;
                g[x] = base | (uint32_t)lv << 8 | (uint32_t)(f >> 16 & 255) << 16;
            }
        }
        u = u1;
        v = v1;
        S += (uint64_t)ds * (uint64_t)n;
        T += (uint64_t)dt * (uint64_t)n;
        a = a1;
    }
#undef TEXEL
}

/* Keep the offset signed until the tap is inside the patch. The full
   coordinate range means the texture repeats, so let that tap wrap. */
static uint32_t tap(uint32_t at, int32_t offset, uint32_t lo, uint32_t hi)
{
    i64 x = (i64)at + offset;

    if (!lo && hi == 0xffffffffu)
        return (uint32_t)x;
    return x < lo ? lo : x > hi ? hi : (uint32_t)x;
}

/* Recover a signed Q16 texel coordinate. Dividing by inverse depth
   directly keeps exact texel boundaries exact. Multiplying by depth
   rounded to Q12 could put even a whole repeat in the preceding texel.
   Split off the whole part when scaling the numerator would overflow. */
static i64 image_uv(i64 s, i64 zq)
{
    i64 z = zq >> 16, whole = 0;

    z = z < 1 ? 1 : z > 0x7fffffff ? 0x7fffffff : z;
    if (s >= ((i64)1 << 47) || s <= -((i64)1 << 47)) {
        whole = (s / z) % ((i64)1 << 32);
        s %= z;
    }
    s *= 65536;
    return whole * 65536 + (s < 0 ? -1 - ((-1 - s) / z) : s / z);
}

/* A step held to 32 bits, as a level is chosen from it: 32768 texels a
   pixel is past every level, and the squares of two such steps fit 64
   bits. Within the range, the step as it is. */
static i64 clamp32(i64 d)
{
    return d > INT32_MAX ? INT32_MAX : d < INT32_MIN ? INT32_MIN : d;
}

#if RD_BANDS
extern uint8_t fr_irow[];              /* frame.c's: each row's own, so that each band keeps its own */
static void image_row(int y)
{
    fr_irow[y] = 1;
}
#else
static void image_row(int y)
{
    fr_iy0 = y < fr_iy0 ? y : fr_iy0;
    fr_iy1 = y + 1 > fr_iy1 ? y + 1 : fr_iy1;
}
#endif

/* The two differences ride together in a 64-bit step. The low
   half is positive throughout the row (bias 64), so a negative
   step there borrows back exactly what its sign extension took.
   Round only at the pixel, with four levels added at the corner. */
#if RD_TINT
static int32_t difference(int d)
{
    return ((d < -64 ? -64 : d > 56 ? 56 : d) + 68) << 16;
}

static uint64_t pair(int32_t r, int32_t b)
{
    return ((uint64_t)r << 32) + (uint64_t)(i64)b;
}

static inline uint32_t tinted(uint32_t c, uint64_t tint)
{
    uint32_t bits = ((uint32_t)(tint >> 23) & 0xf0000000) | ((uint32_t)(tint << 5) & 0x0f000000);
    return (c & 0xffffff) | (bits ^ 0x88000000u);
}
#define TINT_ARG , uint64_t tint, uint64_t step
#define TINT_PASS , tint, step
#define TINT_STEP , tint += step
#define TINT_WIDE , uint64_t *tint, uint64_t step
#define TINT_AT , &tint, step
#else
#define TINT_ARG
#define TINT_PASS
#define TINT_STEP
#define TINT_WIDE
#define TINT_AT
#define tinted(c, tint) (c)
#endif

/* A row of an image on a face (dr_img): span()'s steps, a texel each
   pixel, its colour kept beside the word (frame.h's fr_ic), a cutout's
   clear texels passed over. dsy, dty and zqy are s's, t's and zq's steps a
   row, which say how far a pixel's step down the picture goes on the image
   (its mips: draw.h). */
#if !RD_BANDS
static void img_span(const struct tp *tp, uint32_t *g, int32_t *zb, int x, int xe, int y, uint32_t base,
                     uint32_t l, uint32_t f, i64 s, i64 t, uint32_t dl, uint32_t df, i64 ds, i64 dt, i64 zq, i64 zqx,
                     i64 dsy, i64 dty, i64 zqy TINT_ARG MODE_ARG)
{
#if RD_BANDS
    (void)by0, (void)by1;
#endif
    const struct dr_img *im = tp->img;
    uint64_t S = (uint64_t)s, T = (uint64_t)t;
    uint32_t wm = (1u << im->wlog) - 1, hm = (1u << im->hlog) - 1;
    uint32_t *ic = fr_ic + y * FR_W, *nb = M_NBUF ? M_NBUF + y * FR_W : 0, nrm = dr_nrm;
    int32_t *iz = fr_iz + y * FR_W;
    int any = 0, top = im->mips < M_LOD ? im->mips : M_LOD;
    i64 u0 = image_uv(s, zq), v0 = image_uv(t, zq);
    const uint8_t *by = bayer4 + (y & 3) * 4;
    int repeat = !M_BOX[0] && !M_BOX[1] && M_BOX[2] == 0xffffffffu && M_BOX[3] == 0xffffffffu;

    top = top < 0 ? 0 : top;
    while (x < xe) {
        int n = xe - x < SPAN ? xe - x : SPAN, k;
        i64 zq1 = zq + zqx * n;
        /* A span can run through more than 32768 texels. Take the
           difference before wrapping, then wrap only the samples. */
        i64 u1 = image_uv((i64)(S + (uint64_t)ds * n), zq1);
        i64 v1 = image_uv((i64)(T + (uint64_t)dt * n), zq1);
        /* The steps a pixel, Q16 texels. The samples step in 32 bits,
           which drops only whole repeats; the level is chosen from the
           whole step, held to 32 bits (clamp32()), past every level's. */
        i64 du = (u1 - u0) / n, dv = (v1 - v0) / n;
        int32_t ou[4], ov[4];
        int nt = 1, shift = 0, lq = 0;
        uint32_t u = tp->ou + (uint32_t)u0, v = tp->ov + (uint32_t)v0;
        const uint32_t *lv[2] = { 0, 0 };
        if (top) {
            /* the level whose texel is about a pixel, Q4: from the larger of a pixel's steps across and down, on
               the image, Q16 texels; a row down worked out at the span's start */
            i64 zd = zq + zqy;
            i64 dux = clamp32(du), dvx = clamp32(dv);
            i64 duy = clamp32(image_uv((i64)(S + (uint64_t)dsy), zd) - u0);
            i64 dvy = clamp32(image_uv((i64)(T + (uint64_t)dty), zd) - v0);
            uint64_t rx = (uint64_t)(dux * dux) + (uint64_t)(dvx * dvx);
            uint64_t ry = (uint64_t)(duy * duy) + (uint64_t)(dvy * dvy);
            uint64_t r = rx > ry ? rx : ry, rs = rx > ry ? ry : rx;
            if (M_ANISO > 1 && !im->cutoff && r >> 34 && r >> 2 >= rs) {
                /* Two or four taps along the longer step. Each is
                   centred on its share of the step, in quarters or eighths. */
                i64 au = rx > ry ? dux : duy, av = rx > ry ? dvx : dvy;
                shift = M_ANISO > 2 && r >> 36 && r >> 4 >= rs ? 2 : 1;
                nt = 1 << shift;
                r >>= 2 * shift;       /* the squared step at the finer level */
                for (int t = 0; t < nt; t++) {
                    int o = 2 * t + 1 - nt;
                    ou[t] = (int32_t)(au * o >> (shift + 1)), ov[t] = (int32_t)(av * o >> (shift + 1));
                }
            }
            if (r >> 32) {             /* a texel smaller than a pixel: log2 of the step, Q4, less level 0's */
                int e = 63 - __builtin_clzll(r);
                lq = ((e << 4 | (int32_t)(r >> (e - 4) & 15)) >> 1) - (16 << 4);
                lq = lq > top << 4 ? top << 4 : lq;
                if (lq > 0) {          /* the two levels it lies between, L and L + 1: where each starts in mip */
                    const uint32_t *m = im->mip;
                    int L = lq >> 4;
                    for (int i = 1; i < L; i++)
                        m += ((wm + 1) >> i) * ((hm + 1) >> i);
                    lv[0] = m;
                    lv[1] = !L ? m : L < top ? m + ((wm + 1) >> L) * ((hm + 1) >> L) : m;
                }
            }
        }
        for (k = 0; k < n; k++, x++, zq += zqx, l += dl, f += df, u += (uint32_t)du, v += (uint32_t)dv TINT_STEP) {
            uint32_t c;
            int L;
            if (ZI(zq) <= zb[x])
                continue;
            /* lq is capped at 16 * top. Even the largest threshold,
               15, cannot carry an integral level into the next. */
            L = (lq + by[x & 3]) >> 4;
            if (shift) {               /* an opaque image at a slant: the taps' mean */
                const uint32_t *m = L ? lv[L > lq >> 4] : 0;
                /* Two or four taps need ten bits a channel. Add red
                   and blue together, with space for the rounding bit. */
                uint32_t rb = 0x10001u << (shift - 1), green = 0x100u << (shift - 1);
                /* On a repeating mip the masks alone wrap each tap.
                   Keep the signed clamps for atlas patches. */
                if (repeat && L) {
                    for (int t = 0; t < nt; t++) {
                        uint32_t tu = u + (uint32_t)ou[t], tv = v + (uint32_t)ov[t];
                        uint32_t q = m[((tv >> 16 & hm) >> L) << (im->wlog - L) | ((tu >> 16 & wm) >> L)];
                        rb += q & 0xff00ff, green += q & 0xff00;
                    }
                } else {
                    for (int t = 0; t < nt; t++) {
                        uint32_t tu = tap(u, ou[t], M_BOX[0], M_BOX[2]);
                        uint32_t tv = tap(v, ov[t], M_BOX[1], M_BOX[3]);
                        uint32_t q = L ? m[(tv >> (16 + L) & hm >> L) << (im->wlog - L) | (tu >> (16 + L) & wm >> L)]
                                       : im->pal[im->px[(tv >> 16 & hm) << im->wlog | (tu >> 16 & wm)]];
                        rb += q & 0xff00ff, green += q & 0xff00;
                    }
                }
                c = 0xff000000u | (rb >> shift & 0xff00ff) | (green >> shift & 0xff00);
            } else if (!L)
                c = im->pal[im->px[(v >> 16 & hm) << im->wlog | (u >> 16 & wm)]];
            else {
                const uint32_t *m = lv[L > lq >> 4];   /* the level above the one below, or that one */
                c = m[((v >> 16 & hm) >> L) << (im->wlog - L) | ((u >> 16 & wm) >> L)];
            }
            if (c >> 24 < im->cutoff)
                continue;
            zb[x] = ZI(zq);
            g[x] = base | (l >> 16 & 255) << 8 | (f >> 16 & 255) << 16;
            ic[x] = tinted(c, tint);
            iz[x] = ZI(zq);
            if (nb)
                nb[x] = nrm;
            any = 1;
        }
        u0 = u1;
        v0 = v1;
        S += (uint64_t)ds * n;
        T += (uint64_t)dt * n;
    }
    if (any)
        image_row(y);
}

#endif

#if RD_BANDS
/* A sized picture's image on a face (frame.h's bands): img_span()'s
   steps and levels, each texel filtered. A texel is the four nearest at
   its level, mixed by where the pixel's centre falls between them; and
   where a texel is smaller than a pixel, the two levels it lies between,
   each so, mixed by where between them it lies (trilinear), so a face far
   off neither shimmers nor changes level in a pattern. Where a texel is
   larger than a pixel, the art's own colours are mixed by contour (below):
   flat art stays flat and its edges sharp, as the art was drawn, and
   smooth, never the texels' steps. Seen at a slant, two or four such
   taps along the longer step, as img_span() takes them. The taps keep to the
   polygon's patch (dr_img_box) as img_span()'s do, or repeat. */
static inline uint32_t lerp2(uint32_t a, uint32_t b, uint32_t k)   /* k of 256 of b, all four bytes */
{
    return (((a & 0xff00ffu) * (256 - k) + (b & 0xff00ffu) * k) >> 8 & 0xff00ffu)
           | ((((a >> 8) & 0xff00ffu) * (256 - k) + ((b >> 8) & 0xff00ffu) * k) & 0xff00ff00u);
}

/* Four texels of the art itself (level 0), mixed for a pixel whose centre
   falls fx, fy of 256 between them, k Q8 the pixels a texel spans: each
   colour weighs what bilinear gives the texels of it, and the two that
   weigh most are mixed, all of the change within the pixel where they
   weigh the same. So where a texel spans pixels, an edge in the art is
   a line, smooth and sharp, along where bilinear would blur it, never the
   texels' steps; where it spans one, the mix is bilinear's. */
static inline uint32_t contour(uint32_t c00, uint32_t c10, uint32_t c01, uint32_t c11, uint32_t fx, uint32_t fy, i64 k)
{
    /* A straight edge: the two weights sum to 65536 and the smaller
       is exactly the distance along one axis, in 256ths. Keep the
       same choice of the heavier colour before rounding. */
    if ((c00 == c10 && c01 == c11) || (c00 == c01 && c10 == c11)) {
        i64 t = c00 == c10 ? fy : fx;
        int flip = t > 128;
        t = (((flip ? 256 - t : t) - 128) * k >> 8) + 128;
        return lerp2(flip ? c11 : c00, flip ? c00 : c11, (uint32_t)(t < 0 ? 0 : t));
    }
    /* Each corner's weight, and each colour's: the weights of its corners,
       from which corners are alike, with masks rather than branches. */
    uint32_t w0 = (256 - fx) * (256 - fy), w1 = fx * (256 - fy), w2 = (256 - fx) * fy, w3 = fx * fy;
    uint32_t e01 = -(uint32_t)(c00 == c10), e02 = -(uint32_t)(c00 == c01), e03 = -(uint32_t)(c00 == c11);
    uint32_t e12 = -(uint32_t)(c10 == c01), e13 = -(uint32_t)(c10 == c11), e23 = -(uint32_t)(c01 == c11);
    uint32_t a0 = w0 + (e01 & w1) + (e02 & w2) + (e03 & w3), a1 = w1 + (e01 & w0) + (e12 & w2) + (e13 & w3);
    uint32_t a2 = w2 + (e02 & w0) + (e12 & w1) + (e23 & w3), a3 = w3 + (e03 & w0) + (e13 & w1) + (e23 & w2);
    /* the heaviest colour, the first corner of equals; then the heaviest of another */
    uint32_t ca = c00, wa = a0, cb = 0, wb = 0;
    int other = 0;
    if (a1 > wa) ca = c10, wa = a1;
    if (a2 > wa) ca = c01, wa = a2;
    if (a3 > wa) ca = c11, wa = a3;
    if (c00 != ca) cb = c00, wb = a0, other = 1;
    if (c10 != ca && (!other || a1 > wb)) cb = c10, wb = a1, other = 1;
    if (c01 != ca && (!other || a2 > wb)) cb = c01, wb = a2, other = 1;
    if (c11 != ca && (!other || a3 > wb)) cb = c11, wb = a3, other = 1;
    if (!other)
        return ca;
    /* towards b, of 256: at most half; of two colours alone the weights
       sum to all 65536, and the divide is a shift (both under 2^17: 32 bits) */
    i64 t = wa + wb == 65536 ? wb >> 8 : (i64)((wb << 8) / (wa + wb));
    t = ((t - 128) * k >> 8) + 128;
    return lerp2(ca, cb, (uint32_t)(t < 0 ? 0 : t));
}

/* One level's measures, worked out once a span: where its texels are
   (level 0's are the art's own, through its palette), its masks and row,
   and the patch held to at this level. */
struct lvl {
    const uint32_t *m;
    int L, wl;
    uint32_t wm, hm;
    i64 lx, hx, ly, hy;
};

static inline void lvl_of(struct lvl *o, const struct dr_img *im, const uint32_t *m, int L, const uint32_t *box)
{
    o->m = m, o->L = L, o->wl = im->wlog - L;
    o->wm = ((1u << im->wlog) - 1) >> L, o->hm = ((1u << im->hlog) - 1) >> L;
    o->lx = box[0] >> (16 + L), o->hx = box[2] >> (16 + L), o->ly = box[1] >> (16 + L), o->hy = box[3] >> (16 + L);
}

/* One level's texel at (u, v), Q16 texels of level 0, its four nearest
   mixed; k the pixels a level 0 texel spans, the less of across and
   down, Q8. */
static inline __attribute__((always_inline)) uint32_t bilinear(const struct lvl *o, const uint32_t *pal, const uint8_t *px,
                                                               uint32_t u, uint32_t v, int repeat, int32_t k)
{
    int L = o->L, wl = o->wl;
    uint32_t wm = o->wm, hm = o->hm, x0, x1, y0, y1;
    i64 uu = (i64)(u >> L) - 32768, vv = (i64)(v >> L) - 32768;   /* the texels' centres at half */
    uint32_t fx = (uint32_t)(uu >> 8) & 255, fy = (uint32_t)(vv >> 8) & 255;
    if (repeat) {
        x0 = (uint32_t)(uu >> 16) & wm, x1 = (x0 + 1) & wm;
        y0 = (uint32_t)(vv >> 16) & hm, y1 = (y0 + 1) & hm;
    } else {                           /* held to the patch at this level */
        i64 lx = o->lx, hx = o->hx, ly = o->ly, hy = o->hy;
        i64 a = uu >> 16, b = vv >> 16;
        x0 = (uint32_t)(a < lx ? lx : a > hx ? hx : a) & wm;
        x1 = (uint32_t)(a + 1 < lx ? lx : a + 1 > hx ? hx : a + 1) & wm;
        y0 = (uint32_t)(b < ly ? ly : b > hy ? hy : b) & hm;
        y1 = (uint32_t)(b + 1 < ly ? ly : b + 1 > hy ? hy : b + 1) & hm;
    }
    uint32_t c00, c10, c01, c11;
    if (!L) {
        c00 = pal[px[y0 << wl | x0]], c10 = pal[px[y0 << wl | x1]];
        c01 = pal[px[y1 << wl | x0]], c11 = pal[px[y1 << wl | x1]];
        if (c00 == c10 && c00 == c01 && c00 == c11)
            return c00;
        return contour(c00, c10, c01, c11, fx, fy, k);
    }
    const uint32_t *m = o->m;
    c00 = m[y0 << wl | x0], c10 = m[y0 << wl | x1], c01 = m[y1 << wl | x0], c11 = m[y1 << wl | x1];
    return lerp2(lerp2(c00, c10, fx), lerp2(c01, c11, fx), fy);
}

static void img_smooth(const struct tp *tp, uint32_t *g, int32_t *zb, int x, int xe, int y, uint32_t base,
                       uint32_t l, uint32_t f, i64 s, i64 t, uint32_t dl, uint32_t df, i64 ds, i64 dt, i64 zq, i64 zqx,
                       i64 dsy, i64 dty, i64 zqy TINT_ARG MODE_ARG)
{
    const struct dr_img *im = tp->img;
    uint64_t S = (uint64_t)s, T = (uint64_t)t;
    uint32_t wm = (1u << im->wlog) - 1, hm = (1u << im->hlog) - 1;
    uint32_t *ic = fr_ic + y * FR_W;
    int32_t *iz = fr_iz + y * FR_W;
    int any = 0, top = im->mips < M_LOD ? im->mips : M_LOD;
    i64 u0 = 0, v0 = 0;
    int behind = 1;
    int repeat = !M_BOX[0] && !M_BOX[1] && M_BOX[2] == 0xffffffffu && M_BOX[3] == 0xffffffffu;
    const uint32_t *lev[16];           /* where each level starts in mip */
    /* drawn out of order (dr_near_first): a depth's tie is won by the
       polygon that was kept first, as drawn in order; one behind is never
       a tie */
    uint16_t *od = md->ord ? fr_ord + y * FR_W : 0, sq = md->seq;
    i64 tie = od ? 1 : 0;

    (void)by0, (void)by1;
    top = top < 0 ? 0 : top > 15 ? 15 : top;
    lev[0] = 0;
    for (int i = 1; i <= top; i++)
        lev[i] = i == 1 ? im->mip : lev[i - 1] + ((wm + 1) >> (i - 1)) * ((hm + 1) >> (i - 1));
    while (x < xe) {
        int n = xe - x < SPAN ? xe - x : SPAN, k;
        /* Hidden spans need neither perspective divides nor mip
           selection. Restart at exactly the same span boundary. */
        for (k = 0; k < n && ZI(zq + zqx * k) + tie <= zb[x + k]; k++)
            ;
        if (k == n) {
            x += n;
            l += dl * n;
            f += df * n;
#if RD_TINT
            tint += step * n;
#endif
            S += (uint64_t)ds * n;
            T += (uint64_t)dt * n;
            zq += zqx * n;
            behind = 1;
            continue;
        }
        if (behind) {
            u0 = image_uv((i64)S, zq);
            v0 = image_uv((i64)T, zq);
            behind = 0;
        }
        i64 zq1 = zq + zqx * n;
        i64 u1 = image_uv((i64)(S + (uint64_t)ds * n), zq1);
        i64 v1 = image_uv((i64)(T + (uint64_t)dt * n), zq1);
        i64 du = (u1 - u0) / n, dv = (v1 - v0) / n;
        int32_t ou[4] = { 0 }, ov[4] = { 0 };
        int nt = 1, shift = 0, lq = 0, L, fr;
        uint32_t u = tp->ou + (uint32_t)u0, v = tp->ov + (uint32_t)v0;
        i64 zd = zq + zqy;
        i64 dux = clamp32(du), dvx = clamp32(dv);
        i64 duy = clamp32(image_uv((i64)(S + (uint64_t)dsy), zd) - u0);
        i64 dvy = clamp32(image_uv((i64)(T + (uint64_t)dty), zd) - v0);
        /* the pixels a texel spans across (u) and down (v), Q8: by the larger of a pixel's steps along each */
        i64 au = dux < 0 ? -dux : dux, bu = duy < 0 ? -duy : duy, av = dvx < 0 ? -dvx : dvx, bv = dvy < 0 ? -dvy : dvy;
        i64 su = au > bu ? au : bu, sv = av > bv ? av : bv;
        int32_t ku = su < 256 ? 1 << 16 : (int32_t)(((i64)1 << 24) / su);
        int32_t kv = sv < 256 ? 1 << 16 : (int32_t)(((i64)1 << 24) / sv);
        ku = ku < 256 ? 256 : ku, kv = kv < 256 ? 256 : kv;
        if (top) {
            uint64_t rx = (uint64_t)(dux * dux) + (uint64_t)(dvx * dvx);
            uint64_t ry = (uint64_t)(duy * duy) + (uint64_t)(dvy * dvy);
            uint64_t r = rx > ry ? rx : ry, rs = rx > ry ? ry : rx;
            if (M_ANISO > 1 && !im->cutoff && r >> 34 && r >> 2 >= rs) {
                i64 au = rx > ry ? dux : duy, av = rx > ry ? dvx : dvy;
                shift = M_ANISO > 2 && r >> 36 && r >> 4 >= rs ? 2 : 1;
                nt = 1 << shift;
                r >>= 2 * shift;
                for (int q = 0; q < nt; q++) {
                    int o = 2 * q + 1 - nt;
                    ou[q] = (int32_t)(au * o >> (shift + 1)), ov[q] = (int32_t)(av * o >> (shift + 1));
                }
            }
            if (r >> 32) {
                int e = 63 - __builtin_clzll(r);
                lq = ((e << 4 | (int32_t)(r >> (e - 4) & 15)) >> 1) - (16 << 4);
                lq = lq < 0 ? 0 : lq > top << 4 ? top << 4 : lq;
            }
        }
        L = lq >> 4, fr = (lq & 15) << 4;   /* the level below, and how far towards the next, of 256 */
        if (L >= top)
            fr = 0;
        /* what every pixel of the span reads, read once: the stores below
           could be to it, as far as the compiler knows */
        struct lvl l0, l1;
        const uint32_t *pal = im->pal, b0 = M_BOX[0], b1 = M_BOX[1], b2 = M_BOX[2], b3 = M_BOX[3];
        const uint8_t *ipx = im->px;
        int32_t kk = ku < kv ? ku : kv;
        lvl_of(&l0, im, lev[L], L, M_BOX);
        if (fr)
            lvl_of(&l1, im, lev[L + 1], L + 1, M_BOX);
        for (k = 0; k < n; k++, x++, zq += zqx, l += dl, f += df, u += (uint32_t)du, v += (uint32_t)dv TINT_STEP) {
            uint32_t c;
            if (ZI(zq) <= zb[x] && !(od && ZI(zq) == zb[x] && sq < od[x]))
                continue;
            if (nt == 1) {
                c = bilinear(&l0, pal, ipx, u, v, repeat, kk);
                if (fr)
                    c = lerp2(c, bilinear(&l1, pal, ipx, u, v, repeat, kk), (uint32_t)fr);
            } else {                   /* at a slant: the taps' mean, each as above */
                uint32_t rb = 0x10001u << (shift - 1), green = 0x100u << (shift - 1);
                for (int q = 0; q < nt; q++) {
                    uint32_t tu = repeat ? u + (uint32_t)ou[q] : tap(u, ou[q], b0, b2);
                    uint32_t tv = repeat ? v + (uint32_t)ov[q] : tap(v, ov[q], b1, b3);
                    uint32_t qc = bilinear(&l0, pal, ipx, tu, tv, repeat, kk);
                    if (fr)
                        qc = lerp2(qc, bilinear(&l1, pal, ipx, tu, tv, repeat, kk), (uint32_t)fr);
                    rb += qc & 0xff00ff, green += qc & 0xff00;
                }
                c = 0xff000000u | (rb >> shift & 0xff00ff) | (green >> shift & 0xff00);
            }
            if (c >> 24 < im->cutoff)
                continue;
            zb[x] = ZI(zq);
            g[x] = base | (l >> 16 & 255) << 8 | (f >> 16 & 255) << 16;
            ic[x] = tinted(c, tint);
            iz[x] = ZI(zq);
            if (od)
                od[x] = sq;
            any = 1;
        }
        u0 = u1;
        v0 = v1;
        S += (uint64_t)ds * n;
        T += (uint64_t)dt * n;
    }
    if (any)
        image_row(y);
}
#define IMG_SPAN img_smooth
#else
#define IMG_SPAN img_span
#endif

/* An untextured row of FILL4 pixels or more, x .. xe - 1: each nearer
   than what is there written, its word base | light << 8 | fog << 16.
   Four at a time: four that all lie behind what is drawn (much of what
   the high field's stair tests, from above it) cost a comparison, and
   four with any in front a write of all four, each the word or depth it
   had where it is not nearer, so the picture is the one a pixel at a
   time made. Shorter rows, most of a city's, cost less a pixel at a time. */
#define FILL4 24
static inline __attribute__((always_inline)) void fill(uint32_t *g, int32_t *zb, int x, int xe, uint32_t base,
                                                       uint64_t z, uint64_t dz, uint32_t l, uint32_t dl, uint32_t f,
                                                       uint32_t df, int32_t tie)
{
    if (xe - x >= 4) {
        /* Two pairs of Q16 depths, shifted up so their whole parts are
           the high words. Keep their fractions across groups of four. */
        typedef uint64_t pair __attribute__((vector_size(16)));
        typedef int32_t words __attribute__((vector_size(16)));
        pair ze = { z << 16, (z + 2 * dz) << 16 }, zo = ze + (dz << 16);
        __m128i vl = _mm_setr_epi32((int)l, (int)(l + dl), (int)(l + 2 * dl), (int)(l + 3 * dl));
        __m128i vf = _mm_setr_epi32((int)f, (int)(f + df), (int)(f + 2 * df), (int)(f + 3 * df));
        __m128i sl = _mm_set1_epi32((int)(4 * dl)), sf = _mm_set1_epi32((int)(4 * df));
        __m128i mb = _mm_set1_epi32((int)base), m8 = _mm_set1_epi32(0xff00), m16 = _mm_set1_epi32(0xff0000);
        for (; x + 4 <= xe; x += 4, z += 4 * dz, l += 4 * dl, f += 4 * df) {
            __m128i vz = (__m128i)__builtin_shufflevector((words)ze, (words)zo, 1, 5, 3, 7);
            __m128i old = _mm_loadu_si128((const __m128i *)(zb + x)), in = _mm_cmpgt_epi32(vz, _mm_add_epi32(old, _mm_set1_epi32(tie)));
            if (_mm_movemask_epi8(in)) {
                __m128i w = _mm_or_si128(mb, _mm_or_si128(_mm_and_si128(_mm_srli_epi32(vl, 8), m8), _mm_and_si128(vf, m16)));
                __m128i og = _mm_loadu_si128((const __m128i *)(g + x));
                _mm_storeu_si128((__m128i *)(zb + x), _mm_or_si128(_mm_and_si128(in, vz), _mm_andnot_si128(in, old)));
                _mm_storeu_si128((__m128i *)(g + x), _mm_or_si128(_mm_and_si128(in, w), _mm_andnot_si128(in, og)));
            }
            ze += dz << 18;
            zo += dz << 18;
            vl = _mm_add_epi32(vl, sl);
            vf = _mm_add_epi32(vf, sf);
        }
    }
    for (; x < xe; x++, z += dz, l += dl, f += df)
        if (ZI(z) > zb[x] + tie) {
            zb[x] = ZI(z);
            g[x] = base | (l >> 16 & 255) << 8 | (f >> 16 & 255) << 16;
        }
}

/* Whether p is in what drawing an image's faces writes: a texel or a colour
   there may change from a pixel to the next, so is read at each. */
static int in_picture(const void *p)
{
#define IN(a) ((uintptr_t)p - (uintptr_t)(a) < sizeof (a))
    return IN(fr_ic) || IN(fr_g) || IN(fr_z) || IN(fr_iz)
#if RD_BANDS
        || IN(fr_ord)
#endif
        ;
#undef IN
}

/* The same of one plain colour (a material with no texture), x .. xe - 1:
   its depth is the image's too, and its colour is kept beside its word with
   the light's tint in it. od, where the row is drawn out of order
   (img_smooth), wins a depth's tie for the polygon kept first, sq. It gives
   where it stopped, the last three left to the caller, and moves what
   steps on to there. */
static inline __attribute__((always_inline)) int fill_plain(int y, int x, int xe, uint32_t base, uint32_t col, uint64_t *z, uint64_t dz,
                                                            uint32_t *l, uint32_t dl, uint32_t *f, uint32_t df, uint16_t *od, uint32_t sq,
                                                            int *any TINT_WIDE)
{
    typedef uint64_t pair_ __attribute__((vector_size(16)));
    typedef int32_t words __attribute__((vector_size(16)));
    uint32_t *g = fr_g + y * FR_W, *ic = fr_ic + y * FR_W;
    int32_t *zb = fr_z + y * FR_W, *iz = fr_iz + y * FR_W;
    pair_ ze = { *z << 16, (*z + 2 * dz) << 16 }, zo = ze + (dz << 16);
    __m128i vl = _mm_setr_epi32((int)*l, (int)(*l + dl), (int)(*l + 2 * dl), (int)(*l + 3 * dl));
    __m128i vf = _mm_setr_epi32((int)*f, (int)(*f + df), (int)(*f + 2 * df), (int)(*f + 3 * df));
    const __m128i sl = _mm_set1_epi32((int)(4 * dl)), sf = _mm_set1_epi32((int)(4 * df));
    const __m128i mb = _mm_set1_epi32((int)base), m8 = _mm_set1_epi32(0xff00), m16 = _mm_set1_epi32(0xff0000);
#if RD_TINT
    pair_ te = { *tint, *tint + 2 * step }, to = te + step;
    const __m128i plain = _mm_set1_epi32((int)((col & 0xffffff) ^ 0x88000000u));
#else
    const __m128i c = _mm_set1_epi32((int)col);
#endif
    const int from = x;

    for (; x + 4 <= xe; x += 4) {
        const __m128i vz = (__m128i)__builtin_shufflevector((words)ze, (words)zo, 1, 5, 3, 7);
        const __m128i old = _mm_loadu_si128((const __m128i *)(zb + x));
        __m128i in = _mm_cmpgt_epi32(vz, old);
        if (od) {
            const __m128i was = _mm_setr_epi32(od[x], od[x + 1], od[x + 2], od[x + 3]);
            in = _mm_or_si128(in, _mm_and_si128(_mm_cmpeq_epi32(vz, old), _mm_cmpgt_epi32(was, _mm_set1_epi32((int)sq))));
        }
        const int which = _mm_movemask_epi8(in);
        if (which) {
            const __m128i w = _mm_or_si128(mb, _mm_or_si128(_mm_and_si128(_mm_srli_epi32(vl, 8), m8), _mm_and_si128(vf, m16)));
#if RD_TINT                             /* tinted()'s, a pair at a time */
            const pair_ be = (te >> 23 & 0xf0000000u) | (te << 5 & 0x0f000000u), bo = (to >> 23 & 0xf0000000u) | (to << 5 & 0x0f000000u);
            const __m128i c = (__m128i)__builtin_shufflevector((words)be, (words)bo, 0, 4, 2, 6) ^ plain;
#endif
#define PUT(p, v) _mm_storeu_si128((__m128i *)((p) + x), which == 0xffff ? (v) \
        : _mm_or_si128(_mm_and_si128(in, v), _mm_andnot_si128(in, _mm_loadu_si128((const __m128i *)((p) + x)))))
            PUT(zb, vz);
            PUT(iz, vz);
            PUT(g, w);
            PUT(ic, c);
#undef PUT
            for (int k = 0; od && k < 4; k++)
                if (which >> 4 * k & 1)
                    od[x + k] = (uint16_t)sq;
            *any = 1;
        }
        ze += dz << 18, zo += dz << 18;
        vl = _mm_add_epi32(vl, sl), vf = _mm_add_epi32(vf, sf);
#if RD_TINT
        te += 4 * step, to += 4 * step;
#endif
    }
    *z += dz * (uint32_t)(x - from), *l += dl * (uint32_t)(x - from), *f += df * (uint32_t)(x - from);
#if RD_TINT
    *tint += step * (uint32_t)(x - from);
#endif
    return x;
}

/* Walk an edge in Q40 pixels, rounding its step down, including for
   negative slopes. This keeps exact centre ties on the same side as
   ceil(x - 1/2). The error in FR_H rows is under (FR_H + 1) / 2^40
   pixels, less than the smallest nonzero gap to a centre, 1/(dy * ONE)
   for endpoints in SUB bits. Q16 drifted across centres on long edges. */
#define EDGE_ONE ((i64)1 << 40)
struct edge { i64 x, dx; };

static void edge(struct edge *e, const struct sv *p, const struct sv *q, int y)
{
    i64 dx = q->x - p->x, dy = q->y - p->y;
    i64 offset = y * ONE + HALF - p->y;    /* 0 .. dy - 1 */

    e->dx = (dx * EDGE_ONE - (dx < 0 ? dy - 1 : 0)) / dy;
    e->x = p->x * (EDGE_ONE / ONE) + ((offset * e->dx) >> SUB);
}

/* First pixel with its centre on or to the right of the edge. */
static int32_t column(i64 x)
{
    return (int32_t)((x + EDGE_ONE / 2 - 1) >> 40);
}

/* How far past its outline a face laid on another (dr_lay) is written,
   in SUB: an eighth of a pixel. A shadow or a patch of light is cut to the
   edges of the slab or tread it lies on, and where it ends partway along
   one, that corner of its own rounds on the picture to either side of
   the slab's edge: a pixel of the slab just inside its edge was the
   shadow's on one frame and the bare stone's on the next, a bright dot
   that came and went at every step's edge as the camera moved, on every
   stair. A corner rounds by under a sixteenth of a pixel; reaching
   an eighth past it, the laid face covers the slab to its edge, and what
   is past the edge is not at the slab's depth, and is left alone. */
#define LAY_REACH (ONE / 8)

/* Where edge p to q (p above) crosses the height y (SUB, between them), in
   Q16 pixels. */
static i64 along(const struct sv *p, const struct sv *q, i64 y)
{
    i64 dy = q->y - p->y;

    return (i64)p->x * TO16 + (dy ? (y - p->y) * (q->x - p->x) * TO16 / dy : 0);
}

/* Row y's span of the triangle a, b, c (a top, c bottom) grown by r (SUB)
   every way: the least and most x it has at any height within r of the
   row's centre line, less and more r, in Q16 pixels. left: 1 when the
   long edge, a to c, is the left one. 0 if the row misses it. */
static int reach(const struct sv *a, const struct sv *b, const struct sv *c, int left, int y, int r, i64 *xa, i64 *xb)
{
    i64 y0 = y * ONE + HALF - r, y1 = y * ONE + HALF + r, l0, l1, s0, s1, lo, hi;

    y0 = y0 < a->y ? a->y : y0;
    y1 = y1 > c->y ? c->y : y1;
    if (y0 > y1)
        return 0;
    l0 = along(a, c, y0);
    l1 = along(a, c, y1);
    s0 = y0 < b->y ? along(a, b, y0) : along(b, c, y0);
    s1 = y1 < b->y ? along(a, b, y1) : along(b, c, y1);
    if (left) {
        lo = l0 < l1 ? l0 : l1;
        hi = s0 > s1 ? s0 : s1;
        hi = y0 < b->y && b->y < y1 && (i64)b->x * TO16 > hi ? (i64)b->x * TO16 : hi;   /* its corner between */
    } else {
        lo = s0 < s1 ? s0 : s1;
        lo = y0 < b->y && b->y < y1 && (i64)b->x * TO16 < lo ? (i64)b->x * TO16 : lo;
        hi = l0 > l1 ? l0 : l1;
    }
    *xa = lo - (i64)r * TO16;
    *xb = hi + (i64)r * TO16;
    return 1;
}

/* Whether a triangle could write no pixel, against dr_hide (draw.h).
   Only centres inside are drawn. The Q16 gradients lose less than one
   depth unit over the whole picture, so the nearest corner bounds them
   with one unit to spare. */
static int hidden(const struct sv *a, const struct sv *b, const struct sv *c)
{
    int32_t x0 = a->x, x1 = a->x, y0 = a->y, y1 = c->y, tx, ty, t0, t1, u0, u1;
    i64 most = a->z;

    x0 = b->x < x0 ? b->x : x0; x0 = c->x < x0 ? c->x : x0;
    x1 = b->x > x1 ? b->x : x1; x1 = c->x > x1 ? c->x : x1;
    most = b->z > most ? b->z : most;
    most = c->z > most ? c->z : most;
    most++;
    /* the pixels whose centres may lie inside: rows and columns */
    t0 = x0 >> SUB; t1 = x1 >> SUB;
    u0 = y0 >> SUB; u1 = y1 >> SUB;
    t0 = t0 < 0 ? 0 : t0; t1 = t1 >= FR_W ? FR_W - 1 : t1;
    u0 = u0 < 0 ? 0 : u0; u1 = u1 >= FR_H ? FR_H - 1 : u1;
    if (t0 > t1 || u0 > u1)
        return 0;
    for (ty = u0 >> 3; ty <= u1 >> 3; ty++)
        for (tx = t0 >> 3; tx <= t1 >> 3; tx++)
            if (dr_hide[ty * (FR_W / 8) + tx] < most)
                return 0;
    return 1;
}

/* A gradient a pixel in Q16, num / area: in one division where num has
   room for sixteen more bits, as nearly every triangle's has; else num /
   area cut short and its remainder carried down. A sliver can have an
   enormous step. Keep its low 48 + SUB bits for the initial products
   rather than clipping either slope and tilting the plane. */
static inline __attribute__((always_inline)) i64 fine_grad(i64 num, i64 area)
{
    i64 q;

    if (num < (i64)1 << 46 && num > -((i64)1 << 46))
        return (num * 65536 / area) % ((i64)1 << (48 + SUB));
    q = num / area;
    return q % ((i64)1 << (32 + SUB)) * 65536 + (num - q * area) * 65536 / area;
}

/* num / area a pixel (num over SUB-bit lengths, area in their squares),
   cut short and its remainder carried: num * ONE passes 64 bits where a
   texture's coordinate across a long face does. */
static inline __attribute__((always_inline)) i64 per_px(i64 num, i64 area)
{
    i64 q = num / area;

    return q * ONE + (num - q * area) * ONE / area;
}

/* A texture coordinate's step a pixel, (p d - q e) / area, per_px's: p and
   q its differences along two edges, d and e lengths across them. Near
   the eye p and q carry the inverse depth, and on a face that repeats its
   image many times their products with the lengths pass 64 bits. Then p
   and q are taken k bits short, so each product stays under 2^62, and the
   step is k bits up: k bits of a coordinate that large are far below a
   texel. Every other face's step is as before. */
static i64 uv_grad(i64 p, i64 d, i64 q, i64 e, i64 area)
{
    uint64_t m = (uint64_t)(p < 0 ? -p : p) | (uint64_t)(q < 0 ? -q : q);
    uint64_t n = (uint64_t)(d < 0 ? -d : d) | (uint64_t)(e < 0 ? -e : e);
    int k = m && n ? 66 - __builtin_clzll(m) - __builtin_clzll(n) : 0;

    if (k <= 0)
        return per_px(p * d - q * e, area);
    return per_px((p >> k) * d - (q >> k) * e, area) * ((i64)1 << k);
}

/* One triangle, a row at a time. The attributes are planes over the
   picture, so only the two edges are walked; a pixel is in when its centre
   is, which makes edges shared by two triangles exact. */
static void tri(const struct sv *a, const struct sv *b, const struct sv *c, uint32_t base,
                const struct tp *tp MODE_ARG)
{
    const struct sv *t;
    struct edge L, S = { 0, 0 };
    i64 area, dx1, dy1, dx2, dy2, hx[2] = { 0, 0 }, hy[2] = { 0, 0 }, zx, zy;
    uint64_t kz;
    int32_t gx[4], gy[4];
    int y, mid, end;
    const struct dr_img *solid = MORE && tp && tp->img && !tp->img->wlog && !tp->img->hlog ? tp->img : 0;
    const int plain = solid && !M_NBUF && !in_picture(solid->px) && !in_picture(solid->pal + solid->px[0]);

    if (b->y < a->y) { t = a; a = b; b = t; }
    if (c->y < b->y) { t = b; b = c; c = t; }
    if (b->y < a->y) { t = a; a = b; b = t; }
    dx1 = b->x - a->x; dy1 = b->y - a->y;
    dx2 = c->x - a->x; dy2 = c->y - a->y;
    area = dx1 * dy2 - dx2 * dy1;
    if (area == 0)
        return;
    /* The rows whose centres lie from a down to b, and from b to c: none,
       and it is done before anything is worked out (a sliver, or a far
       face under a pixel, which crowds are mostly). */
    y = (a->y + HALF - 1) >> SUB;
    mid = (b->y + HALF - 1) >> SUB;
    end = (c->y + HALF - 1) >> SUB;
    y = y < 0 ? 0 : y;
#if RD_BANDS
    y = y < by0 ? by0 : y;             /* the band's rows: every row's sums are worked out at it, never walked to it */
    end = end > by1 ? by1 : end;
#endif
    mid = mid < y ? y : mid > FR_H ? FR_H : mid;
    end = end > FR_H ? FR_H : end;
    if (y >= end)
        return;
#if !RD_BANDS
    if (fr_own_boxing()) {             /* its own colours' box, taken where this is drawn (frame.h's fr_own_lazy) */
        int32_t x0 = a->x, x1 = a->x;
        x0 = b->x < x0 ? b->x : x0; x0 = c->x < x0 ? c->x : x0;
        x1 = b->x > x1 ? b->x : x1; x1 = c->x > x1 ? c->x : x1;
        fr_own_touch(x0 >> SUB, y, (x1 >> SUB) + 2, end);
    }
#endif
    if (M_HIDE && hidden(a, b, c))
        return;
    zx = fine_grad(((i64)(b->z - a->z) * dy2 - (i64)(c->z - a->z) * dy1) * ONE, area);
    zy = fine_grad(((i64)(c->z - a->z) * dx1 - (i64)(b->z - a->z) * dx2) * ONE, area);
    /* Depth at column zero. Outside a sliver the products can wrap, but
       the low 48 bits after the shift still hold the depth at each centre. */
    kz = ((uint64_t)a->z << 16) + (((uint64_t)zx * (HALF - a->x) + (uint64_t)zy * (y * ONE + HALF - a->y)) >> SUB);
#define GRAD(i, A)                                                               \
    gx[i] = (int32_t)(((i64)(b->A - a->A) * dy2 - (i64)(c->A - a->A) * dy1) * ONE / area); \
    gy[i] = (int32_t)(((i64)(c->A - a->A) * dx1 - (i64)(b->A - a->A) * dx2) * ONE / area)
    GRAD(0, l);
    GRAD(1, f);
#if RD_TINT
    if (tp && tp->img) {
        GRAD(2, rg);
        GRAD(3, bg);
    } else
        gx[2] = gy[2] = gx[3] = gy[3] = 0;
#endif
#undef GRAD
    if (tp && !solid) {
        hx[0] = uv_grad(b->s - a->s, dy2, c->s - a->s, dy1, area);
        hy[0] = uv_grad(c->s - a->s, dx1, b->s - a->s, dx2, area);
        hx[1] = uv_grad(b->t - a->t, dy2, c->t - a->t, dy1, area);
        hy[1] = uv_grad(c->t - a->t, dx1, b->t - a->t, dx2, area);
    }

    edge(&L, a, c, y);
    if (y < mid)
        edge(&S, a, b, y);
    if (!tp) {
        /* Untextured: an attribute at a row's first pixel x is a's plus
           (ONE gx x + k) >> SUB, k = gx (HALF - ax) + gy ey, which is the
           same sum as gx ex + gy ey. ONE gx x is a multiple of ONE, so
           that is gx x + (k >> SUB), and k >> SUB steps by gy a row: in 32
           bits, where the sum wraps as the 64-bit one's low half does. */
        uint32_t kl = (uint32_t)(((i64)gx[0] * (HALF - a->x) + (i64)gy[0] * (y * ONE + HALF - a->y)) >> SUB) + (uint32_t)a->l;
        uint32_t kf = (uint32_t)(((i64)gx[1] * (HALF - a->x) + (i64)gy[1] * (y * ONE + HALF - a->y)) >> SUB) + (uint32_t)a->f;
        uint64_t dz = (uint64_t)zx;
        uint32_t dl = (uint32_t)gx[0], df = (uint32_t)gx[1];
        uint32_t sl = (uint32_t)gy[0], sf = (uint32_t)gy[1];
        uint32_t *g = fr_g + y * FR_W;
        int32_t *zb = fr_z + y * FR_W;
        uint8_t *mark = M_MARK;
        int list = M_HIDE != 0, soft = M_SOFT;
        int32_t tie = 0;

        /* The flat finish puts trim in the plane of a wall. Its smaller
           triangles round their projected corners independently. On a
           slope that can change which colour wins every frame of a turn.
           Treat up to one subpixel of depth change as a tie, bounded by
           one part in 2^18 (one camera unit at 64 m). Keep the full
           depth, and the ordinary strict test on front-facing planes. */
        if (flat) {
            int32_t least = a->z < b->z ? a->z : b->z;
            int32_t limit = (least < c->z ? least : c->z) >> 18;
            i64 error = ((zx < 0 ? -zx : zx) + (zy < 0 ? -zy : zy)) >> (16 + SUB);
            tie = error < limit ? (int32_t)error : limit;
        }

        for (; y < end; y++, L.x += L.dx, S.x += S.dx, g += FR_W, zb += FR_W, kz += (uint64_t)zy, kl += sl, kf += sf) {
            i64 xa = L.x, xb, ex;
            int32_t x, xe;
            uint64_t z;
            uint32_t l, f;

            if (y == mid)
                edge(&S, b, c, y);
            xb = S.x;
            if (xa > xb) { ex = xa; xa = xb; xb = ex; }
            x = column(xa);
            xe = column(xb);
            x = x < 0 ? 0 : x;
            xe = xe > FR_W ? FR_W : xe;
            if (x >= xe)
                continue;
            if (list && (y & 7) == 4)
                dirty(y, x, xe);
            z = kz + dz * (uint32_t)x;
            l = kl + dl * (uint32_t)x;
            f = kf + df * (uint32_t)x;
            if (M_DECAL) {             /* a shadow laid on what is drawn there (shadow.h's sh_decal) */
                for (; x < xe; x++, z += dz) {
                    int32_t d = ZI(z) - zb[x], t = zb[x] >> M_DECAL;
                    if (zb[x] && d < t && d > -t)
                        sh_dark(g + x);
                }
                continue;
            }
            if (mark) {
                uint8_t *mk = mark + y * FR_W;
                dr_box[0] = x < dr_box[0] ? x : dr_box[0];
                dr_box[1] = y < dr_box[1] ? y : dr_box[1];
                dr_box[2] = xe > dr_box[2] ? xe : dr_box[2];
                dr_box[3] = y + 1 > dr_box[3] ? y + 1 : dr_box[3];
                for (; x < xe; x++, z += dz, l += dl, f += df)
                    if (ZI(z) > zb[x] + tie) {
                        zb[x] = ZI(z);
                        g[x] = base | (l >> 16 & 255) << 8 | (f >> 16 & 255) << 16;
                        mk[x] = dr_markv;
                    }
                continue;
            }
            if (soft) {                /* on some of every other pixel (draw.h's dr_soft) */
                const uint8_t *by = bayer4 + (y & 3) * 4;
                for (; x < xe; x++, z += dz, l += dl, f += df)
                    if (ZI(z) > zb[x] + tie && by[x & 3] >= 8 && by[x & 3] < soft) {
                        zb[x] = ZI(z);
                        g[x] = base | (l >> 16 & 255) << 8 | (f >> 16 & 255) << 16;
                    }
                continue;
            }
            if (xe - x >= FILL4) {
                fill(g, zb, x, xe, base, z, dz, l, dl, f, df, tie);
                continue;
            }
            if (!dl) {                 /* one light over the face, as a flat face's is: its part of the word */
                uint32_t w = base | (l >> 16 & 255) << 8;   /* worked out once for the row */
                if (!df) {             /* and one fog: the word itself */
                    w |= (f >> 16 & 255) << 16;
                    for (; x < xe; x++, z += dz)
                        if (ZI(z) > zb[x] + tie) {
                            zb[x] = ZI(z);
                            g[x] = w;
                        }
                    continue;
                }
                for (; x < xe; x++, z += dz, f += df)
                    if (ZI(z) > zb[x] + tie) {
                        zb[x] = ZI(z);
                        g[x] = w | (f >> 16 & 255) << 16;
                    }
                continue;
            }
            for (; x < xe; x++, z += dz, l += dl, f += df)
                if (ZI(z) > zb[x] + tie) {
                    zb[x] = ZI(z);
                    g[x] = base | (l >> 16 & 255) << 8 | (f >> 16 & 255) << 16;
                }
        }
        return;
    }
    for (; y < end; y++, L.x += L.dx, S.x += S.dx, kz += (uint64_t)zy) {
        i64 xa = L.x, xb, ex, ey;
        int32_t x, xe;
        uint32_t l, f;                 /* they wrap: past the edge of a sliver near the eye, where
                                          the gradients are huge, they run beyond 32 bits */

        if (y == mid)
            edge(&S, b, c, y);
        xb = S.x;
        if (xa > xb) { ex = xa; xa = xb; xb = ex; }
        x = column(xa);
        xe = column(xb);
        x = x < 0 ? 0 : x;
        xe = xe > FR_W ? FR_W : xe;
        if (x >= xe)
            continue;
        if (M_HIDE && (y & 7) == 4)
            dirty(y, x, xe);
        ex = x * ONE + HALF - a->x;
        ey = y * ONE + HALF - a->y;
        l = (uint32_t)a->l + (uint32_t)((gx[0] * ex + gy[0] * ey) >> SUB);
        f = (uint32_t)a->f + (uint32_t)((gx[1] * ex + gy[1] * ey) >> SUB);
#if RD_TINT
        uint64_t tint = pair((uint32_t)a->rg + (uint32_t)((gx[2] * ex + gy[2] * ey) >> SUB),
                             (uint32_t)a->bg + (uint32_t)((gx[3] * ex + gy[3] * ey) >> SUB));
        uint64_t step = pair(gx[2], gx[3]);
#endif
        /* A material without a texture is an image of one texel. It
           still has its own colour, depth and normal, but no coordinates
           to interpolate and divide by inverse depth. */
        if (solid) {
            uint64_t z = kz + (uint64_t)zx * x;
            int i = y * FR_W + x, any = 0;
#if RD_BANDS
            uint16_t *od = md->ord ? fr_ord : 0, sq = md->seq;   /* drawn out of order: img_smooth's ties */
#else
            uint16_t *od = 0, sq = 0;
#endif

            if (plain && xe - x >= 4 && solid->pal[solid->px[0]] >> 24 >= solid->cutoff) {
                const int at = fill_plain(y, x, xe, base, solid->pal[solid->px[0]], &z, (uint64_t)zx, &l, (uint32_t)gx[0], &f, (uint32_t)gx[1],
                                          od ? od + y * FR_W : 0, sq, &any TINT_AT);
                i += at - x, x = at;
            }
            for (; x < xe; x++, i++, z += (uint64_t)zx, l += gx[0], f += gx[1] TINT_STEP)
                if (ZI(z) > fr_z[i] || (od && ZI(z) == fr_z[i] && sq < od[i])) {
                    /* The texel at each pixel drawn, as img_span() reads
                       it: the same picture even if what is drawn changes it. */
                    uint32_t col = solid->pal[solid->px[0]];
                    if (col >> 24 < solid->cutoff)
                        continue;
                    fr_z[i] = fr_iz[i] = ZI(z);
                    fr_g[i] = base | (l >> 16 & 255) << 8 | (f & 0xff0000);
                    fr_ic[i] = tinted(col, tint);
                    if (M_NBUF)
                        M_NBUF[i] = dr_nrm;
                    if (od)
                        od[i] = sq;
                    any = 1;
                }
            if (any)
                image_row(y);
            continue;
        }
        /* s and t's gradients four bits short: near the eye a face's
           coordinates carry its inverse depth, and times SUB-bit lengths
           they passed 64 bits */
        {
            i64 s0 = a->s + (((hx[0] >> 4) * ex + (hy[0] >> 4) * ey) >> (SUB - 4));
            i64 t0 = a->t + (((hx[1] >> 4) * ex + (hy[1] >> 4) * ey) >> (SUB - 4));
            i64 zq = (i64)((kz + (uint64_t)zx * x) & 0xffffffffffffu);
            if (MORE && tp->img)
                IMG_SPAN(tp, fr_g + y * FR_W, fr_z + y * FR_W, x, xe, y, base, l, f, s0, t0, gx[0], gx[1], hx[0], hx[1], zq, zx,
                         hy[0], hy[1], zy TINT_PASS MODE_PASS);
            else
                span(tp, fr_g + y * FR_W, fr_z + y * FR_W, x, xe, y, base, l, f, s0, t0, gx[0], gx[1], hx[0], hx[1], zq, zx);
        }
    }
}

/* A laid face's triangle (dr_lay), untextured: its colour where the
   picture holds a surface within tol of its depth, which it steps in Q16,
   and within LAY_REACH of its outline (reach()). Kept apart from tri(),
   which every other triangle takes as it was. */
static void lay_tri(const struct sv *a, const struct sv *b, const struct sv *c, uint32_t base MODE_ARG)
{
    const struct sv *t;
    i64 area, dx1, dy1, dx2, dy2, zx, zy, tol;
    int32_t gx[2], gy[2], zm;
    int y, end, left, soft = M_SOFT;

    if (b->y < a->y) { t = a; a = b; b = t; }
    if (c->y < b->y) { t = b; b = c; c = t; }
    if (b->y < a->y) { t = a; a = b; b = t; }
    dx1 = b->x - a->x; dy1 = b->y - a->y;
    dx2 = c->x - a->x; dy2 = c->y - a->y;
    area = dx1 * dy2 - dx2 * dy1;
    if (area == 0)
        return;
    left = area > 0;                   /* the long edge, a to c, is the left one */
    y = (a->y - LAY_REACH + HALF - 1) >> SUB;
    end = (c->y + LAY_REACH + HALF) >> SUB;
    y = y < 0 ? 0 : y;
    end = end > FR_H ? FR_H : end;
#if RD_BANDS
    y = y < by0 ? by0 : y;
    end = end > by1 ? by1 : end;
#endif
    if (y >= end)
        return;
#if !RD_BANDS
    if (fr_own_boxing()) {
        int32_t x0 = a->x, x1 = a->x;
        x0 = b->x < x0 ? b->x : x0; x0 = c->x < x0 ? c->x : x0;
        x1 = b->x > x1 ? b->x : x1; x1 = c->x > x1 ? c->x : x1;
        fr_own_touch((x0 - LAY_REACH) >> SUB, y, ((x1 + LAY_REACH) >> SUB) + 2, end);
    }
#endif
    zx = fine_grad(((i64)(b->z - a->z) * dy2 - (i64)(c->z - a->z) * dy1) * ONE, area);
    zy = fine_grad(((i64)(c->z - a->z) * dx1 - (i64)(b->z - a->z) * dx2) * ONE, area);
    /* Bound extrapolation beyond the outline of a nearly edge-on face
       as before. Keep the allowance for the underlying surface's depth
       and the two sets of projected corners rounding separately. */
    const i64 limit = (i64)1 << 47;
    zx = zx < -limit ? -limit : zx > limit ? limit : zx;
    zy = zy < -limit ? -limit : zy > limit ? limit : zy;
    zm = a->z > b->z ? a->z : b->z;
    zm = c->z > zm ? c->z : zm;
    tol = (((zx < 0 ? -zx : zx) + (zy < 0 ? -zy : zy)) >> 18) + (zm >> 13) + 16 + (FR_W + FR_H) / 2;
#define GRAD(i, A)                                                               \
    gx[i] = (int32_t)(((i64)(b->A - a->A) * dy2 - (i64)(c->A - a->A) * dy1) * ONE / area); \
    gy[i] = (int32_t)(((i64)(c->A - a->A) * dx1 - (i64)(b->A - a->A) * dx2) * ONE / area)
    GRAD(0, l);
    GRAD(1, f);
#undef GRAD
    {
        /* zx and zy are Q16 and may pass 2^40 (a sliver's): times SUB-bit lengths four of their bits short */
        uint64_t kz = (uint64_t)(((zx >> 4) * (HALF - a->x) + (zy >> 4) * (y * ONE + HALF - a->y)) >> (SUB - 4)) + ((uint64_t)(uint32_t)a->z << 16);
        uint32_t kl = (uint32_t)(((i64)gx[0] * (HALF - a->x) + (i64)gy[0] * (y * ONE + HALF - a->y)) >> SUB) + (uint32_t)a->l;
        uint32_t kf = (uint32_t)(((i64)gx[1] * (HALF - a->x) + (i64)gy[1] * (y * ONE + HALF - a->y)) >> SUB) + (uint32_t)a->f;
        uint32_t dl = (uint32_t)gx[0], df = (uint32_t)gx[1], sl = (uint32_t)gy[0], sf = (uint32_t)gy[1];
        uint32_t *g = fr_g + y * FR_W;
        int32_t *zb = fr_z + y * FR_W;

        for (; y < end; y++, g += FR_W, zb += FR_W, kz += (uint64_t)zy, kl += sl, kf += sf) {
            const uint8_t *by = bayer4 + (y & 3) * 4;
            i64 xa, xb;
            int32_t x, xe;
            uint64_t z;
            uint32_t l, f;
            if (!reach(a, b, c, left, y, LAY_REACH, &xa, &xb))
                continue;
            x = (int32_t)((xa + 32767) >> 16);
            xe = (int32_t)((xb + 32767) >> 16);
            x = x < 0 ? 0 : x;
            xe = xe > FR_W ? FR_W : xe;
            if (x >= xe)
                continue;
            if (M_HIDE && (y & 7) == 4)
                dirty(y, x, xe);
            l = kl + dl * (uint32_t)x;
            f = kf + df * (uint32_t)x;
            for (z = kz + (uint64_t)zx * (uint64_t)x; x < xe; x++, z += (uint64_t)zx, l += dl, f += df) {
                i64 d = (i64)ZI(z) - zb[x];
                if (zb[x] && d <= tol && d >= -tol && (!soft || (by[x & 3] >= 8 && by[x & 3] < soft)))
                    g[x] = base | (l >> 16 & 255) << 8 | (f >> 16 & 255) << 16;
            }
        }
    }
}

/* How far inside each of the five planes of the view a point is: ahead of
   VW_NEAR, and within the left, right, top and bottom edges. */
static i64 inside(struct cam c, int k)
{
    switch (k) {
    case 0:  return c.a - VW_NEAR;
#if RD_BANDS                            /* twice over: a sized picture may be an odd number across; the window's edges */
    case 1:  return (i64)c.a * (FR_W - 2 * fr_wx0) + 2 * (i64)c.r * VW_F;
    case 2:  return (i64)c.a * (2 * fr_wx1 - FR_W) - 2 * (i64)c.r * VW_F;
    case 3:  return (i64)c.a * (FR_H - 2 * fr_wy0) - 2 * (i64)c.u * VW_F;
    default: return (i64)c.a * (2 * fr_wy1 - FR_H) + 2 * (i64)c.u * VW_F;
#else
    case 1:  return (i64)c.a * (FR_W / 2) + (i64)c.r * VW_F;
    case 2:  return (i64)c.a * (FR_W / 2) - (i64)c.r * VW_F;
    case 3:  return (i64)c.a * (FR_H / 2) - (i64)c.u * VW_F;
    default: return (i64)c.a * (FR_H / 2) + (i64)c.u * VW_F;
#endif
    }
}

/* p to q by t, Q16 of the way. Image coordinates can lie more than 2^31
   apart, so the difference is taken in 64 bits; the result, between p and
   q, fits. */
static int32_t mix(int32_t p, int32_t q, i64 t)
{
    return (int32_t)(p + (((i64)q - p) * t >> 16));
}

/* The normal, in the world and turned to the eye, of the face being drawn
   (dr_nw): across its first three corners, unturned as the corners are.
   Worked out only when dr_lamp asks, so a world whose lamp does not care
   how a face turns pays nothing for it. */
static const struct dv *normal_of;

void dr_normal(void)
{
    const struct dv *in = normal_of;
    i64 e1[3] = { in[1].c.r - in[0].c.r, in[1].c.u - in[0].c.u, in[1].c.a - in[0].c.a };
    i64 e2[3] = { in[2].c.r - in[0].c.r, in[2].c.u - in[0].c.u, in[2].c.a - in[0].c.a };
    i64 c[3], big, len, h;
    int i;

    for (i = 0; i < 3; i++)
        while (e1[i] > (1 << 20) || e1[i] < -(1 << 20) || e2[i] > (1 << 20) || e2[i] < -(1 << 20))
            e1[0] >>= 1, e1[1] >>= 1, e1[2] >>= 1, e2[0] >>= 1, e2[1] >>= 1, e2[2] >>= 1;
    c[0] = e1[1] * e2[2] - e1[2] * e2[1];
    c[1] = e1[2] * e2[0] - e1[0] * e2[2];
    c[2] = e1[0] * e2[1] - e1[1] * e2[0];
    if (c[0] * in[0].c.r + c[1] * in[0].c.u + c[2] * in[0].c.a > 0)
        c[0] = -c[0], c[1] = -c[1], c[2] = -c[2];
    /* The cross product is a normal in projected camera coordinates.
       Transpose the right/up lens scale to recover its direction in metres. */
    if (vw.zoom != 256) {
        c[0] = c[0] * vw.zoom / 256;
        c[1] = c[1] * vw.zoom / 256;
    }
    big = c[0] < 0 ? -c[0] : c[0];
    big = big > (c[1] < 0 ? -c[1] : c[1]) ? big : (c[1] < 0 ? -c[1] : c[1]);
    big = big > (c[2] < 0 ? -c[2] : c[2]) ? big : (c[2] < 0 ? -c[2] : c[2]);
    while (big > (1 << 24))
        c[0] >>= 1, c[1] >>= 1, c[2] >>= 1, big >>= 1;
    len = fx_sqrt((uint64_t)(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]));
    if (len) {
        c[0] = c[0] * 16384 / len, c[1] = c[1] * 16384 / len, c[2] = c[2] * 16384 / len;
#if VW_ROLL
        {
            i64 w[3];
            (void)h;
            vw_back(&vw, c[0], c[1], c[2], w);
            dr_nw[0] = (int32_t)w[0], dr_nw[1] = (int32_t)w[1], dr_nw[2] = (int32_t)w[2];
        }
#else
        h = (c[2] * vw.cp22 - c[1] * vw.sp22) >> 22;   /* vw_cam's own sines, Q22 */
        dr_nw[1] = (int32_t)((c[1] * vw.cp22 + c[2] * vw.sp22) >> 22);
        dr_nw[0] = (int32_t)((c[0] * vw.cy22 + h * vw.sy22) >> 22);
        dr_nw[2] = (int32_t)((h * vw.cy22 - c[0] * vw.sy22) >> 22);
#endif
    } else
        dr_nw[0] = dr_nw[2] = 0, dr_nw[1] = 16384;
    {                                  /* and where its first corner is, whatever is clipped off it after */
        i64 w[3];
        unturn(in[0].c.r, in[0].c.u, in[0].c.a, w);
        dr_nat[0] = vw.x + (int32_t)w[0];
        dr_nat[1] = vw.y + (int32_t)w[1];
        dr_nat[2] = vw.z + (int32_t)w[2];
    }
}

/* A polygon's texture, if it has one and comes within TX_FAR: its
   corners' texture coordinates, from where they are in the world, along
   two axes that lie in its plane. The ground's are x and z; a wall's, its
   own horizontal and y. */
int tex_off;                           /* tex.h: for a check, every surface drawn without its texture */

/* In the finish, the paving (a ramp the finish lays a pattern on): a step
   of its ramp, which the paving is drawn below its light and a paler
   stone of it at (STONE_PALE); else 0. Every face of it, near or far,
   patterned or not, so that no line shows where the pattern ends. */
static int32_t pave_step(int ramp)
{
    int n;

    if (!flat || (ramp & (FR_RAMPS - 1)) != RP_PATH)
        return 0;
    n = place->look.ramp[ramp & (FR_RAMPS - 1)].n;
    return n < 2 ? 0 : 255 / (n - 1);
}
int32_t tex_travel;
int32_t tex_motion[3];

/* log2 of how far the eye's travel along an axis g (Q16) must stretch it
   to pass about a quarter of a texel a tick, a whole number, the nearest:
   one stretch for the whole polygon, which a pixel keeps from frame to
   frame (a stretch dithered over the picture, as the level of detail is,
   gave the same pixel another pattern each time its share moved; a
   quarter and not a half, since a pixel may still pass a texel boundary
   on a tick). 0 when it need not. */
static int32_t stretch(const i64 *g, int sh)
{
    i64 t = ((i64)tex_motion[0] * g[0] + (i64)tex_motion[1] * g[1] + (i64)tex_motion[2] * g[2]) >> 16;   /* Q12 m */
    int32_t k;

    t = t < 0 ? -t : t;
    t = t << sh >> 2;                  /* four times it, in 1/256 texel */
    if (t <= 256)
        return 0;
    k = (lg8((uint32_t)(t < 0xffffffff ? t : 0xffffffff)) - 8 * 256 + 128) >> 8;
    return k > 10 ? 10 : k;
}

/* A point's coordinate along the axis g (Q16) from k at o, in 1/256
   texel of a material of 2^sh texels a metre: Q12 metres times Q16 over
   2^(20 - sh). */
static i64 axis(const i64 *g, i64 k, const i64 *o, i64 x, i64 y, i64 z, int sh)
{
    return ((x - o[0]) * g[0] + (y - o[1]) * g[1] + (z - o[2]) * g[2] + (k << 16)) >> (20 - sh);
}

static const struct tp *texture(struct tp *tp, const struct dv *v, int n, int ramp, struct sv *s)
{
    const struct dr_tex *dt = MORE ? dr_tex : 0;
    int i, m = dt && dt->mat >= 0 ? (int)dt->mat : (flat ? tx_flat : tx_of)[ramp & (FR_RAMPS - 1)], sh;
    int32_t near = TX_FAR;
    i64 w[DR_MAXN + 5][3], nx = 0, ny = 0, nz = 0, d, len, os, ot;
    /* The axes, Q16 a metre a metre, and where they start: the ground's x
       and z; a wall's its own horizontal and up; or the caller's (dr_tex). */
    i64 gu[3] = { 65536, 0, 0 }, gv[3] = { 0, 0, 65536 }, o[3] = { 0, 0, 0 }, u0 = 0, v0 = 0;

    if (flat == 2 && ramp == RP_GRASS && !dt)
        m = TX_SLABS;                  /* finish 2: the open ground paved as the streets are */
    if (!seen || m < 0 || tex_off)
        return 0;
    for (i = 0; i < n; i++)
        near = v[i].c.a < near ? v[i].c.a : near;
    if (near >= TX_FAR)
        return 0;
    for (i = 0; i < n; i++)
        unturn(v[i].c.r, v[i].c.u, v[i].c.a, w[i]);
    /* The plane's normal, by Newell's method, and its distance from the
       eye, which says how obliquely the eye sees it. */
    for (i = 0; i < n; i++) {
        const i64 *p = w[i], *q = w[i + 1 < n ? i + 1 : 0];
        nx += (p[1] - q[1]) * (p[2] + q[2]);
        ny += (p[2] - q[2]) * (p[0] + q[0]);
        nz += (p[0] - q[0]) * (p[1] + q[1]);
    }
    while (nx > 16384 || nx < -16384 || ny > 16384 || ny < -16384 || nz > 16384 || nz < -16384) {
        nx /= 2;
        ny /= 2;
        nz /= 2;
    }
    len = fx_sqrt((uint64_t)(nx * nx + ny * ny + nz * nz));
    if (!len)
        return 0;
    d = (nx * w[0][0] + ny * w[0][1] + nz * w[0][2]) / len;
    d = d < 0 ? -d : d;
    d = d < 64 ? 64 : d;
    len = fx_sqrt((uint64_t)(nx * nx + nz * nz));
    if (dt)
        for (i = 0; i < 3; i++)
            gu[i] = dt->u[i], gv[i] = dt->v[i], o[i] = dt->o[i], u0 = dt->u0, v0 = dt->v0;
    else if (m >= TX_WALL && m < TX_COUNT && len > (ny < 0 ? -ny : ny)) {   /* a wall: its own horizontal, and up */
        gu[0] = nz * 16384 / len * 4;
        gu[2] = -nx * 16384 / len * 4;
        gv[1] = 65536;
        gv[2] = 0;
    }
    sh = tx_mat[m].sh;
    tp->tile = tx_tile[m];
    tp->contrast = tx_mat[m].contrast;
    /* A pixel at depth a covers a 2^sh / (VW_F FX_M) texels across, and
       a / d times that along the slope: the level of detail is log2
       of the mean of the two, 1.5 log2 a - 0.5 log2 d + sh - 20.3, in Q2,
       and one level sharper, which keeps masonry crisp at 20 m without
       crawling; in Q8. span() adds 3 lg8(a) and halves. */
    tp->lod = 2 * (4 * sh - 81 - 4) * 64 - lg8((uint32_t)d);
    /* Along the slope a pixel covers a / d times as much: 4 sh + 2 lg4(a)
       - lg4(d) - 81, in Q8; span() adds 2 lg8(a). */
    tp->lal = (4 * sh - 81) * 64 - lg8((uint32_t)d);
    /* the finish: all of it past where its pattern has thinned away (span's
       keep) is the surface's own tone, drawn as an untextured face */
    tp->joint = m == TX_SLABS ? 12 : 4;  /* tex.c's seams: the slabs' eight texels across, the flags' two */
    tp->step = pave_tab[ramp & (FR_RAMPS - 1)];
    {
        uint32_t t = (uint32_t)tex_travel << sh >> 4;   /* in 1/256 texel */
        tp->gone = t < 128 ? -1000 : lg4(t) - 32 + 4;   /* a joint is passed, as the eye sees it, at half its width a tick */
    }
    tp->ku = tp->kv = 0;
    tp->grid = MORE && !flat && (tex_motion[0] | tex_motion[1] | tex_motion[2]);
    if (tp->grid) {
        tp->ku = stretch(gu, sh);
        tp->kv = stretch(gv, sh);
    }
    if (flat && 2 * lg8((uint32_t)(near > 1 ? near : 1)) + tp->lal >= (tp->joint + 8) * 64)
        return 0;
    /* In 1/256 texel, from a whole tile below the first corner, so that
       they stay small. */
    os = axis(gu, u0, o, vw.x + w[0][0], vw.y + w[0][1], vw.z + w[0][2], sh) & -(i64)(TX_SIZE << 8);
    ot = axis(gv, v0, o, vw.x + w[0][0], vw.y + w[0][1], vw.z + w[0][2], sh) & -(i64)(TX_SIZE << 8);
    tp->ou = (uint32_t)os;             /* where they start, for the stones' names (span's piece) */
    tp->ov = (uint32_t)ot;
    tp->eu = (uint32_t)(axis(gu, u0, o, vw.x, vw.y, vw.z, sh) - os);   /* the eye's, for a stone's distance */
    tp->ev = (uint32_t)(axis(gv, v0, o, vw.x, vw.y, vw.z, sh) - ot);
    tp->dd = (int32_t)d;
    tp->sh = sh;
    for (i = 0; i < n; i++) {
        s[i].s = (axis(gu, u0, o, vw.x + w[i][0], vw.y + w[i][1], vw.z + w[i][2], sh) - os) * s[i].z >> 8;
        s[i].t = (axis(gv, v0, o, vw.x + w[i][0], vw.y + w[i][1], vw.z + w[i][2], sh) - ot) * s[i].z >> 8;
#if RD_LIST
        if (fr_listing) {              /* as they are, not over the depth; a stretched axis from where the stretch is anchored (span) */
            const i64 wrap = ((i64)TX_SIZE << 8 << 10) - 1;
            s[i].s = (axis(gu, u0, o, vw.x + w[i][0], vw.y + w[i][1], vw.z + w[i][2], sh) - os + (tp->ku ? os & wrap : 0)) >> tp->ku;
            s[i].t = (axis(gv, v0, o, vw.x + w[i][0], vw.y + w[i][1], vw.z + w[i][2], sh) - ot + (tp->kv ? ot & wrap : 0)) >> tp->kv;
        }
#endif
    }
    return tp;
}

#ifdef FLOP_DEV
int dr_none;
#endif

#if RD_BANDS
/* A polygon kept for the bands: what it is drawn with, its corners, and
   its texture's tile after them if it has one. */
struct pjob {
    struct mode md;
    uint32_t base;
    int16_t n;
    uint8_t lay, tp;
    struct sv s[];
};

static void poly_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct pjob *p = arg;
    const struct tp *tp = p->tp ? (const struct tp *)(p->s + p->n) : 0;
    (void)px;
    for (int i = 1; i + 1 < p->n; i++)
        if (p->lay)
            lay_tri(p->s, p->s + i, p->s + i + 1, p->base, &p->md, y0, y1);
        else
            tri(p->s, p->s + i, p->s + i + 1, p->base, tp, &p->md, y0, y1);
}
#endif

#if RD_LIST
static uint32_t share(const struct dr_state *st, int ramp);

/* A laid polygon's corners grown by LAY_REACH every way, as reach() grows
   its triangles, that is by a square: a corner goes to the square's that
   is farthest out along each of its two edges, and to those between, so
   it is in it once or more. at: whose corner each is; by: which of the
   square's, bit 0 left, bit 1 up. How many. slope: how the depth goes
   across the picture and down it, Q16 a pixel, by the largest of its
   triangles, held as lay_tri holds it. */
#define GROWN (3 * (DR_MAXN + 5))
static int grown(const struct sv *s, int n, uint8_t *at, uint8_t *by, i64 slope[2])
{
    static const uint8_t side[4] = { 0, 1, 3, 2 };   /* round the square */
    const i64 limit = (i64)1 << 47;
    i64 area = 0, most = 0;
    int q[DR_MAXN + 5], m = 0, was = 0, i, k;

    for (i = 0; i < n; i++) {
        const struct sv *a = s + i, *b = s + (i + 1 < n ? i + 1 : 0);
        area += (i64)a->x * b->y - (i64)b->x * a->y;
    }
    slope[0] = slope[1] = 0;
    for (i = 1; i + 1 < n; i++) {
        const i64 dx1 = s[i].x - s->x, dy1 = s[i].y - s->y, dx2 = s[i + 1].x - s->x, dy2 = s[i + 1].y - s->y, own = dx1 * dy2 - dx2 * dy1;
        const i64 dz1 = s[i].z - s->z, dz2 = s[i + 1].z - s->z;
        if ((own < 0 ? -own : own) <= most)
            continue;
        most = own < 0 ? -own : own;
        slope[0] = fine_grad((dz1 * dy2 - dz2 * dy1) * ONE, own);
        slope[1] = fine_grad((dz2 * dx1 - dz1 * dx2) * ONE, own);
    }
    for (k = 0; k < 2; k++)
        slope[k] = slope[k] < -limit ? -limit : slope[k] > limit ? limit : slope[k];
    for (k = 0; k < 2 * n; k++) {      /* each edge's, one of no length its neighbour's */
        const struct sv *a = s + k % n, *b = s + (k + 1) % n;
        const int32_t dx = area > 0 ? b->x - a->x : a->x - b->x, dy = area > 0 ? b->y - a->y : a->y - b->y;
        if (dx || dy)
            was = dy < 0 ? (dx > 0 ? 2 : 1) : (dx > 0 ? 3 : 0);
        q[k % n] = was;
    }
    for (i = 0; i < n; i++) {
        const int to = q[i], turn = area > 0 ? 1 : 3;
        k = q[i ? i - 1 : n - 1];
        if (((to - k) * turn & 3) == 3)   /* back by a rounding */
            k = to;
        at[m] = (uint8_t)i, by[m++] = side[k];
        while (k != to)
            k = (k + turn) & 3, at[m] = (uint8_t)i, by[m++] = side[k];
    }
    return m;
}

/* tri's plane before a back end rounds corners to its raster grid.
   Use the same topmost corner as tri: fine_grad truncates, so the
   corner the plane starts at matters even for a tie. */
static void list_depth(struct fr_lv *o, const struct sv *a, const struct sv *b, const struct sv *c)
{
    const struct sv *t;
    if (b->y < a->y) { t = a; a = b; b = t; }
    if (c->y < b->y) { t = b; b = c; c = t; }
    if (b->y < a->y) { t = a; a = b; b = t; }
    const i64 dx1 = b->x - a->x, dy1 = b->y - a->y, dx2 = c->x - a->x, dy2 = c->y - a->y;
    const i64 area = dx1 * dy2 - dx2 * dy1;
    if (!area)
        return;
    const uint64_t zx = fine_grad(((i64)(b->z - a->z) * dy2 - (i64)(c->z - a->z) * dy1) * ONE, area);
    const uint64_t zy = fine_grad(((i64)(c->z - a->z) * dx1 - (i64)(b->z - a->z) * dx2) * ONE, area);
    const uint64_t kz = ((uint64_t)a->z << 16) + ((zx * (HALF - a->x) + zy * (HALF - a->y)) >> SUB);
    const uint64_t plane[] = { kz, zx, zy };
    for (int i = 0; i < 3; i++) {
        o->z[i] = (uint32_t)(plane[i] >> 16);
        o->frac[i] = (uint16_t)plane[i];
    }
}

/* The polygon set up, v and s its corners, kept in the frame's list
   (list.h). An image's coordinates keep their place in the repeat the
   first corner lies in: whole repeats change no texel. A material's are
   texture()'s. */
static void list_poly(const struct dv *v, const struct sv *s, int n, int ramp, const struct dr_state *st, const struct tp *tx)
{
    const struct dr_img *img = MORE ? st->img : 0;
    struct fr_lv *o;

    fr_list.lacks |= (!img && st->soft ? FR_LACKS_LAID : 0)
        | (dr_mark || (dr_nbuf && !RD_FACE) ? FR_LACKS_READ : 0)
        | (st->on && share(st, ramp) == 255 ? FR_LACKS_SHADOW : 0) | (tx && !img && flat ? FR_LACKS_FINISH : 0);
    const int shade = st->decal && !img && !st->lay, lay = st->lay && !img;
    uint8_t at[GROWN], by[GROWN];
    i64 slope[2];
    const int m = lay ? grown(s, n, at, by, slope) : n;
    if (!(o = fr_list_poly(m, shade ? FR_CUT_SHADE : lay ? FR_CUT_LAY : FR_CUT_DRAW)))
        return;
    uint32_t im = img ? fr_list_img(img) | (uint32_t)(st->lod < 0 ? 0 : st->lod > 15 ? 15 : st->lod) << 16 : 0;
    if (tx && !img) {
        const uint32_t which = (uint32_t)(tx->tile - tx_tile[0]) / TX_BYTES;
        im = (uint32_t)-tx->lod | (uint32_t)(tx->ku | tx->kv ? 1 : 0) << 15 | (which + 1) << 20;
        fr_list.tiles = tx_tile[0], fr_list.mats = &tx_mat[0].sh, fr_list.tiles_made = tx_made;
    }
    im |= fr_list.seg << 24;
    const uint32_t lit = shade ? 0 : share(st, ramp) << 24;
    ramp = shade ? st->decal : ramp;
#if RD_BANDS                            /* dr_img_box, in whole texels, its coordinates as they are; or all of it, its image repeats */
    const int all = !st->box[0] && !st->box[1] && st->box[2] == 0xffffffffu && st->box[3] == 0xffffffffu;
#else
    const int all = 1;
#endif
    const int32_t u = img && all ? v->u & ~0xffff : 0, t = img && all ? v->v & ~0xffff : 0;
    for (int k = 0; k < m; k++) {
        const int i = lay ? at[k] : k;
        o[k] = (struct fr_lv){ .r = v[i].c.r, .u = v[i].c.u, .a = v[i].c.a < VW_NEAR ? VW_NEAR : v[i].c.a,
                               .w = FR_WORD(ramp, s[i].l >> 16, 0, s[i].f >> 16) | lit, .s = img ? v[i].u - u : tx ? (int32_t)s[i].s : 0,
                               .t = img ? v[i].v - t : tx ? (int32_t)s[i].t : 0, .im = im };
        if (!lay && k >= 2)
            list_depth(o + k, s, s + k - 1, s + k);
        if (lay) {
            const i64 z = s[i].z + ((slope[0] * (by[k] & 1 ? -LAY_REACH : LAY_REACH) + slope[1] * (by[k] & 2 ? -LAY_REACH : LAY_REACH)) >> (16 + SUB));
            o[k].s = (int32_t)(z < 1 ? 1 : z > 0x7fffffff ? 0x7fffffff : z), o[k].im |= by[k];
        }
#if RD_BANDS
        if (img) {
            o[k].lo = all ? 0 : st->box[0] >> 16 | st->box[1] >> 16 << 16;
            o[k].hi = all ? 0xffffffffu : st->box[2] >> 16 | st->box[3] >> 16 << 16;
        }
#endif
#if RD_TINT
        o[k].tint = (uint32_t)s[i].rg >> 16 | (uint32_t)s[i].bg >> 16 << 8;
#endif
#if RD_FACE
        o[k].face = img && dr_nbuf ? dr_nrm : 0;
#endif
        o[k].taps = img && st->aniso > 1 && !img->cutoff ? (uint16_t)(st->aniso > 2 ? 4 : 2) : 1;
    }
}
#endif

/* A polygon clipped to the view, projected, culled and set up to fill:
   its corners in s and its texture's tile in tp (*tx, or 0 for none);
   with what it is drawn with read from st, never the globals, so an
   early job may set one up (dr_keep) while another thread does the same.
   0 if nothing of it is left to draw. */
static int setup(const struct dv *in, int n, int ramp, int cull, int any, const struct dr_state *st,
                 struct sv *s, struct tp *tp, const struct tp **tx)
{
    struct dv buf[2][DR_MAXN + 5];
    const struct dv *v = in;
    int i, k, m, glow = place->glow >> ramp & 1;
    int32_t below;                     /* the paving a step below its light (pave_step) */
    i64 area = 0;

    /* Sutherland and Hodgman, one plane at a time, for the planes some
       corner is outside. */
    for (unsigned planes = (unsigned)any & 31; planes; planes &= planes - 1) {
        k = __builtin_ctz(planes);
        struct dv *o = v == buf[0] ? buf[1] : buf[0];
        for (m = 0, i = 0; i < n; i++) {
            const struct dv *p = v + i, *q = v + (i + 1 < n ? i + 1 : 0);
            i64 dp = inside(p->c, k), dq = inside(q->c, k);
            if (dp >= 0)
                o[m++] = *p;
            if ((dp >= 0) != (dq >= 0)) {
                /* From the corner inside, so that two polygons sharing the
                   edge, which go along it opposite ways, cut it at the
                   same point. */
                const struct dv *w = dp >= 0 ? p : q, *x = dp >= 0 ? q : p;
                i64 dw = dp >= 0 ? dp : dq, t = (dw << 16) / (dp >= 0 ? dp - dq : dq - dp);
                o[m].c.r = mix(w->c.r, x->c.r, t);
                o[m].c.u = mix(w->c.u, x->c.u, t);
                o[m].c.a = mix(w->c.a, x->c.a, t);
                o[m].l = mix(w->l, x->l, t);
                if (MORE && st->img) {
                    o[m].u = mix(w->u, x->u, t);
                    o[m].v = mix(w->v, x->v, t);
#if RD_TINT
                    if (cull & DR_TINT) {
                        o[m].rg = (int16_t)mix(w->rg, x->rg, t);
                        o[m].bg = (int16_t)mix(w->bg, x->bg, t);
                    }
#endif
                }
                o[m].f = cull & DR_FOG ? dr_fog(o[m].c) : mix(w->f, x->f, t);
                m++;
            }
        }
        if (m < 3)
            return 0;
        v = o;
        n = m;
    }
    below = glow || (cull & DR_OWN) ? 0 : pave_tab[ramp & (FR_RAMPS - 1)];
    for (i = 0; i < n; i++) {
        int32_t a = v[i].c.a < VW_NEAR ? VW_NEAR : v[i].c.a, l = v[i].l, f = v[i].f;
        s[i].x = FR_W * HALF + (int32_t)((i64)v[i].c.r * VW_F * ONE / a);
        s[i].y = FR_H * HALF - (int32_t)((i64)v[i].c.u * VW_F * ONE / a);
        s[i].z = (int32_t)(FR_ZK / a);
        f = glow ? f / 2 : f;
        if (st->lamp && seen && !glow) {   /* back into the world: unturn() without its scale */
            i64 cr = v[i].c.r, cu = v[i].c.u;
            if (vw.zoom != 256)
                cr = cr * 256 / vw.zoom, cu = cu * 256 / vw.zoom;
#if VW_ROLL
            i64 w[3];
            vw_back(&vw, cr, cu, v[i].c.a, w);
            l = st->lamp(vw.x + (int32_t)w[0], vw.y + (int32_t)w[1], vw.z + (int32_t)w[2], l);
#else
            i64 h = ((i64)v[i].c.a * vw.cp22 - cu * vw.sp22) >> 22;   /* vw_cam's own sines, Q22 */
            l = st->lamp(vw.x + (int32_t)((cr * vw.cy22 + h * vw.sy22) >> 22), vw.y + (int32_t)((cu * vw.cp22 + (i64)v[i].c.a * vw.sp22) >> 22),
                         vw.z + (int32_t)((h * vw.cy22 - cr * vw.sy22) >> 22), l);
#endif
        }
        l -= below;
        /* Half a step up, so that rounding across the face never takes a
           level below 0 or above 255. */
#if RD_TINT
        s[i].rg = difference(st->img && (cull & DR_TINT) ? v[i].rg : 0);
        s[i].bg = difference(st->img && (cull & DR_TINT) ? v[i].bg : 0);
#endif
        s[i].l = (l < 0 ? 0 : l > 255 ? 255 : l) << 16 | 0x8000;
        s[i].f = (f < 0 ? 0 : f > 255 ? 255 : f) << 16 | 0x8000;
    }
    if ((cull & 1) && !st->both) {
        for (i = 0; i < n; i++) {
            const struct sv *p = s + i, *q = s + (i + 1 < n ? i + 1 : 0);
            area += (i64)p->x * q->y - (i64)q->x * p->y;
        }
        if (area <= 0)
            return 0;
    }
    tp->img = 0;
    if (MORE && st->img) {
        /* Interpolate offsets from one corner. Translating every UV by
           whole repeats now leaves the planes unchanged, even on a slope.
           Add the origin back in Q16 texels when taking each sample. */
        i64 w = (i64)1 << st->img->wlog, h = (i64)1 << st->img->hlog;

        tp->img = st->img;
        tp->ou = (uint32_t)(v->u * w);
        tp->ov = (uint32_t)(v->v * h);
        *tx = tp;
        for (i = 0; i < n; i++) {
            s[i].s = ((((i64)v[i].u - v->u) * w) >> 8) * s[i].z >> 8;
            s[i].t = ((((i64)v[i].v - v->v) * h) >> 8) * s[i].z >> 8;
        }
    } else
        *tx = glow || (cull & DR_FLAT) || st->decal || st->lay ? 0 : texture(tp, v, n, ramp, s);
#if RD_LIST
    if (fr_listing)                    /* kept for a back end of its own (list.h), not filled */
        list_poly(v, s, n, ramp, st, *tx);
#endif
    return n;
}

/* the light's share, for the shadows (shadow.h): the caller's, or while
   they are on, what dr_light last gave, unless it glows */
static uint32_t share(const struct dr_state *st, int ramp)
{
    return (uint32_t)(st->s >= 0 ? st->s : st->on && !(place->glow >> ramp & 1) ? st->sun : 0);
}

void dr_state_now(struct dr_state *st)
{
    *st = (struct dr_state){ dr_img, { dr_img_box[0], dr_img_box[1], dr_img_box[2], dr_img_box[3] }, dr_img_lod, dr_img_aniso,
                             dr_decal, dr_soft, dr_lay, dr_both, dr_s, dr_sun, sh_on, dr_lamp };
}

#if RD_BANDS
/* the rows a polygon's job reaches, before they are held to the picture */
static void rows(const struct sv *s, int n, int *lo, int *hi)
{
    int32_t a = s[0].y, b = s[0].y;
    for (int i = 1; i < n; i++)
        a = s[i].y < a ? s[i].y : a, b = s[i].y > b ? s[i].y : b;
    *lo = (a - LAY_REACH) >> SUB, *hi = ((b + LAY_REACH) >> SUB) + 2;
}

static uint32_t pjob_size(int n, const struct tp *tx)
{
    return (uint32_t)(sizeof(struct pjob) + n * sizeof(struct sv) + (tx ? sizeof *tx : 0));
}

static void pjob_fill(struct pjob *p, const struct sv *s, int n, const struct tp *tx, int ramp, const struct dr_state *st)
{
    p->md = (struct mode){ st->decal, st->soft, st->lod, st->aniso, { st->box[0], st->box[1], st->box[2], st->box[3] }, 0, 0 };
    p->base = FR_WORD(ramp, 0, RP_SKY, 0) | share(st, ramp) << 24;
    p->n = (int16_t)n;
    p->lay = st->lay && !tx && !(MORE && st->img);
    p->tp = tx != 0;
    __builtin_memcpy(p->s, s, n * sizeof *s);
    if (tx)
        __builtin_memcpy(p->s + n, tx, sizeof *tx);
}
#endif

void dr_poly_any(const struct dv *in, int n, int ramp, int cull, int any)
{
    struct sv s[DR_MAXN + 5];
    struct tp tp;
    const struct tp *tx;
    struct dr_state st;
    int i, m, glow = place->glow >> ramp & 1, all = 31;

#ifdef FLOP_DEV
    if (dr_none)
        return;
#endif
#ifdef RD_HEAR_SIDE
    if (seen && RD_HEARING) {          /* its corners back in the world, for the game's check (game.h), indoors too */
        int32_t w[DR_MAXN][3];
        i64 t[3];
        for (i = 0; i < n && i < DR_MAXN; i++) {
            unturn(in[i].c.r, in[i].c.u, in[i].c.a, t);
            w[i][0] = vw.x + (int32_t)t[0], w[i][1] = vw.y + (int32_t)t[1], w[i][2] = vw.z + (int32_t)t[2];
        }
        RD_HEAR_SIDE((const int32_t (*)[3])w, i);
    }
#endif
    if (RD_INDOORS) {
        RD_INDOOR_POLY(in, n, ramp, cull);
        return;
    }
    if (any < 0) {                     /* dr_poly: the corners' sides not asked yet */
        for (any = 0, i = 0; i < n; i++) {
            m = dr_out(in[i].c);
            any |= m;
            all &= m;
        }
        if (all)
            return;
    }
    dr_nflat = cull & DR_FLAT;
    if (dr_lamp && seen && !glow && n >= 3 && (!dr_nflat || dr_nown)) {
        normal_of = in;                /* its normal is worked out if dr_lamp asks (dr_normal) */
        dr_npoly++;
    }
    dr_state_now(&st);
    n = setup(in, n, ramp, cull, any, &st, s, &tp, &tx);
    if (!n)
        return;
#if RD_LIST
    if (fr_listing) {                  /* kept by setup (list.h) */
        dr_sun = DR_SOME;
        return;
    }
#endif
#if RD_BANDS
    {
        /* kept, with all it is drawn with, and drawn a band at a time */
        int lo, hi;
        rows(s, n, &lo, &hi);
        struct pjob *p = fr_defer(poly_job, lo, hi, pjob_size(n, tx));
        if (p)
            pjob_fill(p, s, n, tx, ramp, &st);
    }
#else
    {
        uint32_t base = FR_WORD(ramp, 0, RP_SKY, 0) | share(&st, ramp) << 24;
        for (i = 1; i + 1 < n; i++)
            if (dr_lay && !tx && !(MORE && dr_img))
                lay_tri(s, s + i, s + i + 1, base);
            else
                tri(s, s + i, s + i + 1, base, tx);
    }
#endif
    dr_sun = DR_SOME;
}

#if RD_BANDS
/* ---- polygons kept by an early job (draw.h's dr_keep) ---- */

/* A kept polygon: the rows its job reaches, held to the picture, and its
   size, before its job's arg; kept in chunks taken from the frame's room
   (frame.h's fr_more), each after the last. */
struct kept_poly { uint16_t lo, hi; uint32_t size; };
struct chunk { struct chunk *next; uint32_t used, room; };
#define CHUNK (32 << 10)

int dr_keep(struct dr_kept *k, const struct dv *in, int n, int ramp, int cull, struct dr_state *st)
{
    struct sv s[DR_MAXN + 5];
    struct tp tp;
    const struct tp *tx;
    int i, any = 0, all = 31, lo, hi;

    for (i = 0; i < n; i++) {
        int m = dr_out(in[i].c);
        any |= m;
        all &= m;
    }
    if (all)
        return 0;
    n = setup(in, n, ramp, cull, any, st, s, &tp, &tx);
    if (!n)
        return 0;
    rows(s, n, &lo, &hi);
    lo = lo < 0 ? 0 : lo;
    hi = hi > fr_h ? fr_h : hi;
    if (lo < hi) {
        uint32_t size = (pjob_size(n, tx) + 7) & ~7u, need = (uint32_t)sizeof(struct kept_poly) + size;
        struct chunk *c = k->last;
        if (!c || c->used + need > c->room) {
            uint32_t room = need > CHUNK ? need : CHUNK;
            struct chunk *d = fr_more((uint32_t)sizeof *d + room);
            if (!d)
                goto none;
            d->next = 0, d->used = 0, d->room = room;
            if (c)
                c->next = d;
            else
                k->first = d;
            k->last = c = d;
        }
        struct kept_poly *e = (struct kept_poly *)((uint8_t *)(c + 1) + c->used);
        e->lo = (uint16_t)lo, e->hi = (uint16_t)hi, e->size = size;
        pjob_fill((struct pjob *)(e + 1), s, n, tx, ramp, st);
        c->used += need;
        k->lo = lo < k->lo ? lo : k->lo;
        k->hi = hi > k->hi ? hi : k->hi;
    }
none:
    st->sun = DR_SOME;
    return 1;
}

static void kept_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct dr_kept *k = *(struct dr_kept *const *)arg;
    if (k->lo >= y1 || k->hi <= y0)
        return;
    for (const struct chunk *c = k->first; c; c = c->next)
        for (uint32_t at = 0; at < c->used;) {
            const struct kept_poly *e = (const struct kept_poly *)((const uint8_t *)(c + 1) + at);
            if (e->lo < y1 && e->hi > y0)
                poly_job(e + 1, px, e->lo > y0 ? e->lo : y0, e->hi < y1 ? e->hi : y1);
            at += (uint32_t)sizeof *e + e->size;
        }
}

/* The polygons kept since `from`, nearest first (draw.h). */
void dr_near_first(uint32_t from)
{
    static uint16_t key[1 << 16];
    uint32_t n = fr_kept() - from, i;

    if (from != fr_cleared() || fr_kept() < from || n < 2 || n > 1u << 16)
        return;
    for (i = 0; i < n; i++) {
        fr_job *fn;
        const struct pjob *p = fr_kept_arg(from + i, &fn);
        if (fn != poly_job || p->lay || !p->tp || p->md.decal || p->md.soft)
            return;                    /* only images on faces have the ties kept: drawn in order */
        /* by its farthest corner: a panel laid over a larger one is
           drawn first, where by the nearest it would be the larger */
        int32_t z = p->s[0].z;
        for (int j = 1; j < p->n; j++)
            z = p->s[j].z < z ? p->s[j].z : z;
        uint32_t u = z < 1 ? 1 : (uint32_t)z;
        int e = 31 - __builtin_clz(u);   /* that corner's inverse depth, 128 steps an octave */
        key[i] = (uint16_t)(e << 7 | ((e >= 7 ? u >> (e - 7) : u << (7 - e)) & 127));
    }
    for (i = 0; i < n; i++) {
        fr_job *fn;
        struct pjob *p = fr_kept_arg(from + i, &fn);
        p->md.seq = (uint16_t)i, p->md.ord = 1;
    }
    fr_order(from, key);
}

void dr_kept_init(struct dr_kept *k)
{
    k->first = k->last = 0;
    k->lo = 1 << 30, k->hi = 0;
}

void dr_kept_draw(struct dr_kept *k)
{
    struct dr_kept **a = fr_defer(kept_job, 0, fr_h, sizeof *a);
    if (a)
        *a = k;
}
#endif
