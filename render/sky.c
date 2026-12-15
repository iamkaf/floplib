/* sky.c: sky_draw (scene.h), from the place's struct sky (place.h).

   The gradient is a level on RP_SKY for each pixel the geometry left: a
   level by elevation, plus the sun's glow, which falls off round from the
   sun's heading and up from its elevation. Each row takes one elevation,
   the pitch plus the row's angle from the picture's centre, so the bands
   lie parallel to the horizon at any pitch, as on a painted sky, and do
   not bow into a bowl as a true pinhole would draw them. The horizon row
   is the same either way. Each column takes the heading its ray has where
   it meets the horizon. Both factors of the glow are made once a frame, so
   a pixel costs one multiply.

   Stars and bodies hang at fixed directions, and land where the true
   projection puts them. Where they and the ring across the sky land is
   worked out once a frame, and they are drawn a row at a time over the
   sky the geometry left, so a sized picture (frame.h's bands) draws them
   band by band, as it draws the sky. Stars come from fx_hash of their number and the
   seed, each frame, and are never stored. Each is a single pixel on an
   entry of RP_STAR, so the dither never mixes it away.

   A ring across the sky (place.h's struct arch) is a band round the
   world, in a plane through its centre: each pixel's ray meets that plane
   once, and where it meets it within the band the band is drawn, nearer
   than the bodies and behind all the geometry. Across the band: its lit
   rim outside, panels, and struts on its inner edge.

   The sky also colours the fog: every pixel the geometry drew takes, as
   its overlay, the level the sky has behind it, so that what is far
   fades into the sky over it. Below the horizon the sky keeps the
   horizon's colour, which is what the far land under full fog shows. */

#include "game.h"
#include "frame.h"
#include "draw.h"
#include "list.h"
#include "place.h"
#include "scene.h"

static uint32_t lut[256];               /* a level to the word of its level in bands */
static uint32_t fogw[256];              /* and to what a drawn pixel takes at it (sky_draw) */
static uint8_t base[FR_MAX_H];          /* each row's level, before the glow */
static uint16_t gv[FR_MAX_H], gh[FR_MAX_W];   /* the glow's two factors, 0 .. 256 */
static uint8_t sv[4][FR_MAX_W];         /* each streak's noise along the columns */
static uint8_t cw[FR_MAX_H], cj[FR_MAX_H];   /* each row's weight in its streak of cloud, and which streak */
static uint16_t cthr[FR_MAX_H];         /* the least streak noise that covers anything in the row (cover); 256 none */
static uint32_t dw[256][2];             /* arch.dither: a level's two nearest entries' words, */
static uint8_t df[256];                 /* and how far it is from the lower to the upper */
/* arch.dither's sky: a level within 80/256 of an entry is that entry.
   The pattern's sparse dots of the other went back and forth wherever a
   thin thing, a scaffolding, crossed them as the view turned
   (a check of flicker, the ramp turned: 74 a frame of the sky's
   alone, 57 so); the gradient keeps its steps between. */
#define SNAP(f) ((f) < 80 ? 0 : (f) > 255 - 80 ? 255 : (f))
static const uint8_t bayer[16] = { 8, 136, 40, 168, 200, 72, 232, 104, 56, 184, 24, 152, 248, 120, 216, 88 };   /* frame.c's */

/* atan(t) of a Q14 t within +-1, in 1/65536 turn, to about 0.3 degree. */
static int32_t atan14(int32_t t)
{
    int32_t a = t < 0 ? -t : t;

    return (int32_t)(((i64)t * 8192 + (i64)t * 2847 * (16384 - a) / 16384) >> 14);
}

/* 256 at 0, 128 at d = k, and a long tail: the shape of a glow. */
static int32_t fall(int32_t d, int32_t k)
{
    i64 kk = (i64)k * k;

    return (int32_t)(kk * 256 / (kk + (i64)d * d + 1));
}

/* A direction (Q14, unit length) as a point a little ahead of the eye:
   where it lands, in Q4 pixels. 0 when it is behind or far off. */
static int at(const struct view *v, int32_t dx, int32_t dy, int32_t dz, int32_t *x, int32_t *y)
{
    struct cam p = vw_cam(v, v->x + dx, v->y + dy, v->z + dz);

    if (p.a < 256)
        return 0;
    *x = FR_W * 8 + (int32_t)((i64)p.r * VW_F * 16 / p.a);
    *y = FR_H * 8 - (int32_t)((i64)p.u * VW_F * 16 / p.a);
    return *x > -0x4000 && *x < 0x8000 && *y > -0x4000 && *y < 0x8000;
}

static int32_t clamp(i64 v)
{
    return v < 0 ? 0 : v > 255 ? 255 : (int32_t)v;
}

/* Smooth noise along the heading a, 0 .. 255, in cells of 1/32 turn and
   1/128 turn, so that it closes round the full turn; j picks the streak. */
static int32_t streak(uint32_t a, uint32_t j)
{
    int32_t n = 0, o, f, p, q;

    for (o = 0; o < 2; o++) {
        uint32_t m = (32u << 2 * o) - 1, i = a >> (11 - 2 * o) & m;
        f = (int32_t)(a >> (3 - 2 * o) & 255);
        f = f * f * (768 - 2 * f) >> 16;
        p = (int32_t)(fx_hash(i, j + 16 * (uint32_t)o) & 255);
        q = (int32_t)(fx_hash((i + 1) & m, j + 16 * (uint32_t)o) & 255);
        n += (p + ((q - p) * f >> 8)) >> o;
    }
    return n * 2 / 3;
}

/* How much cloud covers pixel (x, y), 0 .. 256, once the rows and columns
   are made. */
static int32_t cover(int32_t clouds, int x, int y)
{
    int32_t a = cw[y] ? ((sv[cj[y]][x] * cw[y] >> 8) - 255 + clouds) * 8 : 0;

    return a < 0 ? 0 : a > 256 ? 256 : a;
}

/* floor(sqrt(v)) for v < 2^30. */
static int32_t root(uint32_t v)
{
    uint32_t r = 0, b = 1u << 28;

    for (; b; b >>= 2)
        if (v >= r + b) {
            v -= r + b;
            r = (r >> 1) + b;
        } else
            r >>= 1;
    return (int32_t)r;
}

/* A body as it lands on the picture this frame (disc_at), drawn a row
   at a time (disc_rows): a sized picture draws each band's own rows. */
struct disc {
    int32_t cx, cy, inv, cr, sr, ist, rin, rout, lx, ly, lz, x0, x1, y0, y1, bands;
    uint32_t yaw;
    int ring;
};

static int disc_at(const struct view *v, const struct body *b, struct disc *o)
{
    int32_t cx, cy, r, ex, ey, st;
    i64 s = fx_sin((uint32_t)b->phase << 8), c = fx_cos((uint32_t)b->up);

    if (!b->size || !at(v, (int32_t)(fx_sin(b->yaw) * c >> 14), fx_sin((uint32_t)b->up),
                        (int32_t)(fx_cos(b->yaw) * c >> 14), &cx, &cy))
        return 0;
    /* The radius in Q4 pixels: size turns times 2 pi, times the focal length. */
    r = (int32_t)(((i64)b->size * VW_F * 16 * 25736 * v->zoom) >> 36);
    if (r < 16)
        return 0;
    o->cx = cx, o->cy = cy;
    o->rin = b->ring_in << 10;          /* Q14 of the radius */
    o->rout = b->ring_out << 10;
    o->cr = fx_cos((uint32_t)(b->ring_roll * 256));
    o->sr = fx_sin((uint32_t)(b->ring_roll * 256));
    st = fx_sin((uint32_t)b->ring_tilt * 64) + 512;
    o->ist = (int32_t)(((i64)1 << 28) / st);
    /* The box round the planet and its rings, an ellipse turned by the
       roll, in Q14 of the radius each way. */
    st = (int32_t)((i64)o->rout * st >> 14);
    ex = (int32_t)fx_sqrt((uint64_t)((i64)o->rout * o->rout * o->cr * o->cr + (i64)st * st * o->sr * o->sr) >> 28);
    ey = (int32_t)fx_sqrt((uint64_t)((i64)o->rout * o->rout * o->sr * o->sr + (i64)st * st * o->cr * o->cr) >> 28);
    ex = ((ex > 16384 ? ex : 16384) * (i64)r >> 18) + 2;
    ey = ((ey > 16384 ? ey : 16384) * (i64)r >> 18) + 2;
    o->x0 = (cx >> 4) - ex; o->x1 = (cx >> 4) + ex;
    o->y0 = (cy >> 4) - ey; o->y1 = (cy >> 4) + ey;
    o->x0 = o->x0 < 0 ? 0 : o->x0; o->x1 = o->x1 > FR_W ? FR_W : o->x1;
    o->y0 = o->y0 < 0 ? 0 : o->y0; o->y1 = o->y1 > FR_H ? FR_H : o->y1;
    o->inv = (int32_t)(((i64)1 << 30) / r);
    /* Towards the light, in the picture's frame: right, up, out. */
    o->lx = (int32_t)(fx_sin((uint32_t)b->light << 8) * s >> 14);
    o->ly = (int32_t)(fx_cos((uint32_t)b->light << 8) * s >> 14);
    o->lz = fx_cos((uint32_t)b->phase << 8);
    o->bands = b->bands, o->yaw = b->yaw, o->ring = b->ring_out != 0;
    return 1;
}

/* the body's rows from y0 to y1 - 1 */
static void disc_rows(const struct disc *o, int y0, int y1)
{
    int32_t x, y, cx = o->cx, cy = o->cy, inv = o->inv, cr = o->cr, sr = o->sr, ist = o->ist, rin = o->rin,
           rout = o->rout, lx = o->lx, ly = o->ly, lz = o->lz;

    y0 = y0 > o->y0 ? y0 : o->y0;
    y1 = y1 < o->y1 ? y1 : o->y1;
    for (y = y0; y < y1; y++) {
        uint32_t *g = fr_g + y * FR_W;
        const int32_t *z = fr_z + y * FR_W;
        int32_t ny = (int32_t)((i64)(cy - y * 16 - 8) * inv >> 16);    /* Q14 of the radius, up */
        for (x = o->x0; x < o->x1; x++) {
            int32_t nx = (int32_t)((i64)(x * 16 + 8 - cx) * inv >> 16), u, vv, w, l;
            i64 d2 = (i64)nx * nx + (i64)ny * ny, rr;
            if (z[x])
                continue;
            /* The rings' own frame: u along them, w across, stretched so
               that they are round. Their near half is below. */
            u = (int32_t)(((i64)nx * cr + (i64)ny * sr) >> 14);   /* a body tiny in the picture passes 32 bits */
            vv = (int32_t)(((i64)ny * cr - (i64)nx * sr) >> 14);
            w = (int32_t)((i64)vv * ist >> 14);
            rr = (i64)u * u + (i64)w * w;
            if (o->ring && rr >= (i64)rin * rin && rr < (i64)rout * rout && (w < 0 || d2 >= 1 << 28)) {
                /* Bands by radius, brighter on the side towards the light. */
                int32_t k = (int32_t)((rr - (i64)rin * rin) * 8 / ((i64)rout * rout - (i64)rin * rin));
                l = 120 + (int32_t)(fx_hash((uint32_t)k, o->yaw) & 63) - (k == 5 ? 90 : 0)
                  + (int32_t)(((i64)u * lx + (i64)w * ly) * 70 >> 28);
                g[x] = FR_WORD(RP_RING, clamp(l), RP_SKY, 0);
            } else if (d2 < 1 << 28) {
                int32_t nz = root((uint32_t)((1 << 28) - d2));
                l = (int32_t)(((i64)nx * lx + (i64)ny * ly + (i64)nz * lz) >> 14);
                if (o->bands)
                    l += fx_sin((uint32_t)(vv * o->bands)) >> 9;
                g[x] = FR_WORD(RP_BODY, clamp(16 + (i64)l * 300 / 16384), RP_SKY, 0);
            }
        }
    }
}

/* The ring across the sky, on what the geometry left. Lengths are Q14 of
   the world's radius, the eye at 0 and the world's centre straight below
   at C = (0, -1, 0); the ray through a pixel is vw_rays', which is linear
   in it. The ring is a slab: two faces in planes square to n, which holds
   the heading e and leans off upright by lat (n = cos(lat) p + sin(lat)
   up, p level and square to e), the far one through C and the near one
   `deep` nearer the eye; and the wall round its inside between them. A
   plane k from the eye along n meets the ray d at P = k d / n.d; P is on
   a face where |P - C| is within the band's half width of its radius,
   and the ray meets the inner wall where it passes the band's inner
   radius between the two planes: inside it at the near face, beyond it
   at the far. The eye sees the near face, lit, and the inner wall below
   it, in shadow. */
struct ring {
    int32_t nx, ny, nz, k, kn;          /* the normal; the far plane's distance along it, and the near one's */
    int32_t ex, ez;                     /* the heading it runs along */
};

/* Where a ray meets the two planes: |P - C| squared on the far (q0) and
   the near (qn), and the way along each (u0, un); q0 -1 where it meets
   them behind the eye or past 64 of the ray's lengths, about 80 of the
   world's radii (so the squares stay within 42 bits). */
struct hit { i64 q0, qn, u0, un; };

static inline void ring_at(const struct ring *o, i64 d0, i64 d1, i64 d2, struct hit *h)
{
    i64 dx = d0 >> 9, dy = d1 >> 9, dz = d2 >> 9;   /* about Q14 long */
    i64 s = (dx * o->nx + dy * o->ny + dz * o->nz) >> 14, f, px, py, pz;

    if ((s ^ o->k) < 0 || s == 0 || (s < 0 ? -s : s) * 64 < (o->k < 0 ? -o->k : o->k)) {
        h->q0 = h->qn = -1, h->u0 = h->un = 0;
        return;
    }
    f = ((i64)o->k << 20) / s;
    px = dx * f >> 20, py = (dy * f >> 20) + 16384, pz = dz * f >> 20;
    h->q0 = px * px + py * py + pz * pz;
    h->u0 = (px * o->ex + pz * o->ez) >> 14;
    f = ((i64)o->kn << 20) / s;
    px = dx * f >> 20, py = (dy * f >> 20) + 16384, pz = dz * f >> 20;
    h->qn = px * px + py * py + pz * pz;
    h->un = (px * o->ex + pz * o->ez) >> 14;
}

/* Which side of the band one plane's sample is, with room: -1 well inside
   its hole, 1 well outside it or off the plane, 0 near or on it. */
static inline int ring_side(i64 q, i64 lo, i64 hi, i64 room)
{
    return q < 0 || q >= hi + room ? 1 : q < lo - room ? -1 : 0;
}

#define RING_STEP 8                     /* the samples' spacing, across and down: a power of 2 */
#define RING_SH   3                     /* its log */
/* the samples across and down: a tile's far corners too where the picture ends inside one */
#define RING_GW   ((FR_W + RING_STEP - 1) / RING_STEP + 1)
#define RING_GH   ((FR_H + RING_STEP - 1) / RING_STEP + 1)

/* What arch draws a pixel of the ring with, made once a frame. */
struct band {
    i64 lo, hi, inv, rib, rinv, pc;     /* the band's inside and outside, 256 / its span, the struts' spacing,
                                           1 / it; the last panel worked out, */
    int32_t pr, pl, n, dither;          /* its row and level; the ramp's last entry; arch.dither */
    int32_t struts, seams, rows;        /* which of its fine lines this tile draws: the struts, the seams
                                           across it, the seams along it (band_fine) */
    i64 seam;                           /* a seam across its width along it: a tenth of the spacing, or a pixel */
    uint32_t at[9];                     /* each entry as the level that shows it and no other */
    uint8_t ramp;
};

/* Which strut's spacing u is in, and how far into it. */
static inline i64 strut(const struct band *b, i64 u, i64 *m)
{
    i64 c = u >= 0 ? u * b->rinv >> 32 : -((-u * b->rinv >> 32) + 1);

    *m = u - c * b->rib;
    if (*m >= b->rib)                   /* the reciprocal's rounding, put right */
        c++, *m -= b->rib;
    else if (*m < 0)
        c--, *m += b->rib;
    return c;
}

#define RING_NONE 0xffffffffu         /* band_word's word where the ray misses the ring */

/* How far a tile's hits move a pixel (the largest of across and down,
   each of a tile's RING_STEP pixels), and so which of the ring's fine
   lines it draws. A line finer than a pixel goes back and forth as the
   view turns: a strut, a quarter of its spacing, shows where that is a
   pixel or more; a seam across, a tenth of it, is drawn a pixel wide
   where it is narrower, while the panels are 4 pixels long or more; a
   seam along it, 3/256 of the band, and its edges, 8/256, where they
   are a pixel. fu and fq 0: none of them. */
static inline void band_fine(struct band *b, i64 fu, i64 fq)
{
    i64 frho = fq * b->inv >> 32;

    b->struts = fu && b->rib >= 4 * fu;
    b->seams = fu && b->rib >= 4 * fu;
    b->seam = b->rib / 10 > fu ? b->rib / 10 : fu;
    b->rows = fq ? (frho <= 3 ? 2 : frho <= 8 ? 1 : 0) : 0;
}

static inline i64 mag(i64 v)
{
    return v < 0 ? -v : v;
}

/* The word for the ring where the ray meets it (h), or RING_NONE. */
static inline uint32_t band_word(struct band *b, const struct hit *h, int x, int y)
{
    int32_t l, e;
    i64 m = 0, c;

    if (h->q0 < 0)
        return RING_NONE;
    if (h->qn >= b->lo && h->qn < b->hi) {
        /* The near face, lit: its rim outside, then panels, a strut's
           spacing long and a third of the face across, each its own tone,
           with seams between them. */
        i64 rho = (h->qn - b->lo) * b->inv >> 32;   /* 0 inner .. 255 outer */
        int32_t row = rho < 81 ? 0 : rho < 163 ? 1 : 2;
        c = b->rib ? strut(b, h->un, &m) : 0;
        if (rho >= 244)
            l = 255;
        else if ((b->rows && (rho >= 236 || rho < 6)) || (b->seams && m < b->seam)
                 || (b->rows > 1 && ((rho >= 81 && rho < 84) || (rho >= 163 && rho < 166))))
            l = 128;                    /* a seam, and the face's two edges */
        else {
            if (c != b->pc || row != b->pr) {
                uint32_t hsh = fx_hash((uint32_t)c, (uint32_t)row);
                b->pc = c, b->pr = row;
                b->pl = 184 + (int32_t)(hsh & 7) - ((hsh >> 8 & 7) == 0 ? 36 : 0);
            }
            l = b->pl;
        }
    } else if (h->qn < b->lo && h->q0 >= b->lo) {
        /* The inner wall, in shadow, with its struts; darkest just under
           the face. */
        c = b->rib ? strut(b, h->un, &m) : 0;   /* the struts, where the face's edge is */
        (void)c;
        /* its lip, the first tenth down from the face: (lo - qn) / (q0 - qn) under 24 / 256. The
           wall's and the seams' levels sit on an entry or halfway between two: a sparse dot of
           the pattern goes back and forth as the view turns (a check of flicker) */
        l = (b->lo - h->qn) * 256 < 24 * (h->q0 - h->qn) ? 0 : !b->struts ? 32 : m * 4 < b->rib ? 64 : 32;
    } else
        return RING_NONE;
    if (!b->dither)
        return FR_WORD(b->ramp, l, RP_SKY, 0);
    e = (l * b->n >> 8) + ((l * b->n & 255) > bayer[(y & 3) * 4 + (x & 3)]);   /* its two nearest entries, as the sky's */
    return b->at[e < b->n ? e : b->n];
}

/* The ring as this frame sees it (arch_at), drawn a row at a time
   (arch_rows): the rays, the ring's planes, what draws it, and the
   samples' hits and which side of the band each plane's is. */
static struct vw_rays ring_w;
static struct ring ring_o;
static struct band ring_b;
static struct hit ring_gh[(FR_MAX_H + RING_STEP - 1) / RING_STEP + 1][(FR_MAX_W + RING_STEP - 1) / RING_STEP + 1];
static int8_t ring_side_of[(FR_MAX_H + RING_STEP - 1) / RING_STEP + 1][(FR_MAX_W + RING_STEP - 1) / RING_STEP + 1];

static int arch_at(const struct view *v, const struct arch *a)
{
    struct ring o;
    struct band b;
    int32_t cl = fx_cos((uint32_t)(int32_t)a->lat & 0xffff), x, y, e, deep = a->deep * 64;
    i64 r = (i64)a->far * 64, h = (i64)a->wide * 64, lo = (r - h) * (r - h), hi = (r + h) * (r + h), span = hi - lo, room = span / 2;

    o.ex = fx_sin(a->yaw), o.ez = fx_cos(a->yaw);
    o.nx = (int32_t)((i64)cl * o.ez >> 14);
    o.ny = fx_sin((uint32_t)(int32_t)a->lat & 0xffff);
    o.nz = (int32_t)(-(i64)cl * o.ex >> 14);
    o.k = -o.ny;
    b.n = place->look.ramp[a->ramp].n - 1;
    if (!a->far || !a->wide || r <= h || !o.k || b.n < 1)
        return 0;
    if (deep > (o.k < 0 ? -o.k : o.k) / 2)
        deep = (o.k < 0 ? -o.k : o.k) / 2;   /* the near face stays well beyond the eye */
    o.kn = o.k < 0 ? o.k + deep : o.k - deep;
    b.lo = lo, b.hi = hi;
    b.inv = ((i64)256 << 32) / span;    /* across the band, by multiplying */
    b.rib = (i64)a->ribs * 16;
    b.rinv = b.rib ? ((i64)1 << 32) / b.rib : 0;   /* along it, the same */
    b.pc = INT64_MIN, b.pr = -1, b.pl = 0;
    b.dither = a->dither, b.ramp = a->ramp;
    for (e = 0; e <= b.n && e < 9; e++)
        b.at[e] = FR_WORD(a->ramp, (e * 255 + b.n / 2) / b.n, RP_SKY, 0);
    vw_rays(v, &ring_w);
    /* Samples on a grid every RING_STEP pixels. A tile whose four corners
       meet both planes well on one side of the band, by half its width,
       is passed whole; one whose four corners all meet the planes takes
       its hits between them, which change smoothly; the rest are worked
       out a pixel at a time. */
    for (y = 0; y < RING_GH; y++)
        for (x = 0; x < RING_GW; x++) {
            i64 ys = y * RING_STEP, xs = x * RING_STEP;
            int s0, s1;
            const struct vw_rays *w = &ring_w;
            ring_at(&o, w->o[0] + w->y[0] * ys + w->x[0] * xs, w->o[1] + w->y[1] * ys + w->x[1] * xs,
                    w->o[2] + w->y[2] * ys + w->x[2] * xs, &ring_gh[y][x]);
            s0 = ring_side(ring_gh[y][x].q0, lo, hi, room);
            s1 = ring_side(ring_gh[y][x].qn, lo, hi, room);
            ring_side_of[y][x] = (int8_t)(s0 == s1 ? s0 : 0);
        }
    ring_o = o, ring_b = b;
    return 1;
}

/* the ring's rows from y0 to y1 - 1, on what the geometry left */
static void arch_rows(int y0, int y1)
{
    const struct vw_rays *w = &ring_w;
    const struct ring *o = &ring_o;
    struct band b = ring_b;            /* its own: it keeps the last panel worked out */
    struct hit hh;
    int32_t x, y;

    for (y = y0; y < y1; y++) {
        uint32_t *g = fr_g + y * FR_W;
        const int32_t *z = fr_z + y * FR_W;
        int32_t ty = y >> RING_SH, fy = y & (RING_STEP - 1);
        const int8_t *s0 = ring_side_of[ty], *s1 = ring_side_of[ty + 1];
        const struct hit *h0 = ring_gh[ty], *h1 = ring_gh[ty + 1];
        i64 b0 = w->o[0] + w->y[0] * y, b1 = w->o[1] + w->y[1] * y, b2 = w->o[2] + w->y[2] * y;
        for (int x0 = 0, t = 0; x0 < FR_W; x0 += RING_STEP, t++) {
            int32_t xe = x0 + RING_STEP;
            uint32_t word;
            if (s0[t] && s0[t] == s0[t + 1] && s0[t] == s1[t] && s0[t] == s1[t + 1])
                continue;
            if (h0[t].q0 >= 0 && h0[t + 1].q0 >= 0 && h1[t].q0 >= 0 && h1[t + 1].q0 >= 0) {
                /* each, down the tile to this row (l), and its change across (d) */
                const struct hit *a0 = &h0[t], *a1 = &h0[t + 1], *c0 = &h1[t], *c1 = &h1[t + 1];
                struct hit l, d;
#define DOWN(f) l.f = a0->f + ((c0->f - a0->f) * fy >> RING_SH), d.f = a1->f + ((c1->f - a1->f) * fy >> RING_SH) - l.f
                DOWN(q0); DOWN(qn); DOWN(u0); DOWN(un);
#undef DOWN
                band_fine(&b, (mag(d.un) > mag(c0->un - a0->un) ? mag(d.un) : mag(c0->un - a0->un)) >> RING_SH,
                          (mag(d.qn) > mag(c0->qn - a0->qn) ? mag(d.qn) : mag(c0->qn - a0->qn)) >> RING_SH);
                /* across, by adding: each held RING_SH bits finer */
                l.q0 <<= RING_SH, l.qn <<= RING_SH, l.u0 <<= RING_SH, l.un <<= RING_SH;
                for (x = x0; x < xe; x++, l.q0 += d.q0, l.qn += d.qn, l.u0 += d.u0, l.un += d.un) {
                    if (z[x])
                        continue;
                    hh.q0 = l.q0 >> RING_SH, hh.qn = l.qn >> RING_SH, hh.u0 = l.u0 >> RING_SH, hh.un = l.un >> RING_SH;
                    if ((word = band_word(&b, &hh, x, y)) != RING_NONE)
                        g[x] = word;
                }
                continue;
            }
            band_fine(&b, 0, 0);               /* where the plane runs off: far, and aslant */
            for (x = x0; x < xe && x < FR_W; x++) {
                if (z[x])
                    continue;
                ring_at(o, b0 + w->x[0] * x, b1 + w->x[1] * x, b2 + w->x[2] * x, &hh);
                if ((word = band_word(&b, &hh, x, y)) != RING_NONE)
                    g[x] = word;
            }
        }
    }
}

/* What hangs in the sky this frame, worked out where it lands (on the
   game's thread, at sky_draw), and drawn a row at a time over the sky
   the geometry left: whole, or a sized picture's band by band. Stars: a
   heading, and a sine of the elevation spread evenly from 0.1 up, which
   spreads them evenly over the sky. */
static uint16_t star_x[255 * 8], star_y[255 * 8];
static uint32_t star_word[255 * 8];
static int nstar, ndisc, ring_on;
static struct disc disc[2];

static void hung(const struct view *v, const struct sky *k)
{
    nstar = 0;
    for (int i = 0; i < (RD_NO_STARS() ? 0 : k->stars * 8); i++) {   /* none while the game says so (game.h) */
        uint32_t hs = fx_hash((uint32_t)i, place->seed ^ 0x5eed);
        int32_t s = 1638 + (int32_t)((hs >> 16) * 14746 >> 16), c = root((uint32_t)((1 << 28) - s * s)), sx, sy;
        if (!at(v, fx_sin(hs) * c >> 14, s, fx_cos(hs) * c >> 14, &sx, &sy)
            || sx < 0 || sy < 0 || sx >= FR_W * 16 || sy >= FR_H * 16)
            continue;
        hs = fx_hash(hs, 7);
        star_x[nstar] = (uint16_t)(sx >> 4), star_y[nstar] = (uint16_t)(sy >> 4);
        star_word[nstar++] = FR_WORD(RP_STAR, (hs & 3) == 0 ? 255 : (hs & 3) == 1 ? 0 : 128, RP_SKY, 0);
    }
    ndisc = 0;
    for (int i = 0; i < 2; i++)
        ndisc += disc_at(v, &k->body[i], &disc[ndisc]);
    ring_on = arch_at(v, &k->arch);
}

/* the stars, the bodies and the ring on rows y0 to y1 - 1, in that order:
   a star only where the sky is dark enough and no cloud covers it */
static void hung_rows(const struct sky *k, int y0, int y1)
{
    for (int i = 0; i < nstar; i++) {
        int x = star_x[i], y = star_y[i];
        uint32_t *p = fr_g + y * FR_W + x;
        if (y < y0 || y >= y1 || fr_z[p - fr_g] || (*p & 15) != RP_SKY || (*p >> 8 & 255) >= k->dark
            || cover(k->clouds, x, y))
            continue;
        *p = star_word[i];
    }
    for (int i = 0; i < ndisc; i++)
        disc_rows(&disc[i], y0, y1);
    if (ring_on)
        arch_rows(y0, y1);
}

#if RD_BANDS
struct sky_rows {
    const struct sky *k;
    int hard, dith;
};
static void sky_job(const void *arg, uint32_t *px, int y0, int y1);
#endif

void sky_draw(const struct view *v)
{
    const struct sky *k = &place->sky;
    int32_t n = place->look.ramp[RP_SKY].n - 1, sharp = k->bands, x, y, i, hard = place->look.flat;
#ifdef FLOP_DEV
    if (dr_none)
        return;
#endif

    /* The bands: within each step between two entries, the level stays on
       one until near the middle, then crosses to the next. */
    for (i = 0; i < 256; i++) {
        int32_t p = i * (n > 0 ? n : 1), f = p & 255;
        f = clamp(((i64)(f - 128) * (16 + sharp * 4) >> 4) + 128);
        lut[i] = FR_WORD(RP_SKY, n > 0 ? clamp(((p & ~255) + f) / n) : i, RP_SKY, 0);
    }
    /* arch.dither: each level as its two nearest entries, each written as
       the level the flat finish pulls to that entry and no other, and
       which of them a pixel shows picked by the picture's own pattern. */
    if (k->arch.dither && n > 0)
        for (i = 0; i < 256; i++) {
            int32_t p = (int32_t)(lut[i] >> 8 & 255) * n, e = p >> 8;
            dw[i][0] = FR_WORD(RP_SKY, (e * 255 + n / 2) / n, RP_SKY, 0);
            dw[i][1] = FR_WORD(RP_SKY, ((e < n ? e + 1 : e) * 255 + n / 2) / n, RP_SKY, 0);
            df[i] = (uint8_t)SNAP(p & 255);
        }
    /* The sky's vertical profile stays put when only the heading moves. */
    static int last_pitch, last_up, last_top, last_low, last_climb = -1, last_high, last_cloud_up, last_clouds;
    static int last_h, last_w, last_f, last_wf;  /* and while the picture keeps its size (frame.h's bands) */
    if (last_pitch != v->pitch || last_up != place->sun_up || last_top != k->top || last_low != k->low
            || last_climb != k->climb || last_high != k->high || last_cloud_up != k->cloud_up
            || last_clouds != k->clouds || last_h != FR_H || last_f != VW_F) {
        last_h = FR_H;
        last_f = VW_F;
        last_pitch = v->pitch;
        last_up = place->sun_up;
        last_top = k->top;
        last_low = k->low;
        last_climb = k->climb;
        last_high = k->high;
        last_cloud_up = k->cloud_up;
        last_clouds = k->clouds;
        for (y = 0; y < FR_H; y++) {
            int32_t e = v->pitch + atan14((FR_H - 1 - 2 * y) * 16384 / (2 * VW_F)), d;
            e = e > 16384 ? 32768 - e : e;
            d = e >= k->climb ? 0 : e <= 0 ? 256 : 256 - e * 256 / k->climb;
            base[y] = (uint8_t)(k->top + ((k->low - k->top) * d >> 8));
            d = e - place->sun_up;
            gv[y] = (uint16_t)(d <= 0 ? 256 : fall(d, k->high));
            /* Four streaks of cloud stacked up to cloud_up, each thickest at
               its middle, thinning with height. */
            cw[y] = 0;
            if (e > 0 && e < k->cloud_up) {
                d = e * 4 * 256 / k->cloud_up;
                cj[y] = (uint8_t)(d >> 8);
                d &= 255;
                cw[y] = (uint8_t)((d < 128 ? d * 2 : 511 - d * 2) * (256 - e * 160 / k->cloud_up) >> 8);
            }
            /* noise below it covers nothing here: most of a sky of thin
               cloud is passed at one compare */
            d = cw[y] ? (256 - k->clouds <= 0 ? 0 : (((256 - k->clouds) << 8) + cw[y] - 1) / cw[y]) : 256;
            cthr[y] = (uint16_t)(d > 256 ? 256 : d);
        }
    }
    /* Headings repeat while the camera looks the same way. The glow
       also depends on the sun; streaks depend only on the heading. */
    static int ready, had_clouds;
    static uint32_t yaw, sun;
    static int32_t pitch_cos, width;
    if (!ready || yaw != v->yaw || pitch_cos != v->cp || sun != place->sun_yaw ||
        width != k->wide || (k->clouds && !had_clouds) || last_w != FR_W || last_wf != VW_F) {
        ready = 1;
        last_w = FR_W;
        last_wf = VW_F;
        yaw = v->yaw;
        pitch_cos = v->cp;
        sun = place->sun_yaw;
        width = k->wide;
        had_clouds = k->clouds;
        for (x = 0; x < FR_W; x++) {
            int32_t t = (int32_t)((i64)(2 * x - FR_W + 1) * v->cp / (2 * VW_F));
            uint32_t a = v->yaw + (uint32_t)atan14(t);
            gh[x] = (uint16_t)fall((int32_t)((a - place->sun_yaw + 0x8000) & 0xffff) - 0x8000, k->wide);
            for (i = 0; k->clouds && i < 4; i++)
                sv[i][x] = (uint8_t)streak(a & 0xffff, (uint32_t)i);
        }
    }
    /* Every pixel the geometry left takes the sky's level, and every
       other its fog's: the sky's level behind it, with half its glow. Below the
       horizon the sky keeps its colour there, which is what fully fogged
       land would show. */
    /* what a drawn pixel takes at each level: the sky's colour as its
       overlay, the level's entry as its amount (made once, not a pixel
       at a time) */
    for (i = 0; i < 256; i++)
        fogw[i] = RP_SKY << 4 | (lut[i] & 0xff00) << 16;
    int dith = k->arch.dither && n > 0;
    if (RD_HUNG)
        hung(v, k);
#if RD_LIST && RD_CLEAN
    if (fr_listing && (RD_BANDS || !hard)) {   /* what it is made of, for whoever draws the list (list.h) */
        static uint32_t row[FR_MAX_H][2], col[FR_MAX_W][2], tone[256];
        for (y = 0; y < FR_H; y++)
            row[y][0] = base[y] | (uint32_t)cw[y] << 8 | (uint32_t)cj[y] << 16, row[y][1] = (uint32_t)gv[y] * k->glow;
        for (x = 0; x < FR_W; x++)
            col[x][0] = gh[x], col[x][1] = (uint32_t)(sv[0][x] | sv[1][x] << 8 | sv[2][x] << 16) | (uint32_t)sv[3][x] << 24;
        for (i = 0; i < 256; i++)
            tone[i] = fr_list.lut[RP_SKY * 256 + (lut[i] >> 8 & 255)];
        fr_list.sky_row = row[0], fr_list.sky_col = col[0], fr_list.sky_tone = tone;
        fr_list.clouds = k->clouds, fr_list.cloud = k->cloud;
#if RD_BANDS
        fr_list.sky_seg = fr_list_seg();
#endif
        if (!dith && !(RD_HUNG && (nstar || ndisc || ring_on))) {
            fr_list.sky = 0;
            return;
        }
    }
#endif
#if RD_BANDS
    /* a sized picture's sky, a band at a time (frame.h), and what hangs in
       it on each band's rows */
    {
        struct sky_rows *r = fr_defer(sky_job, fr_wy0, fr_wy1, sizeof *r);   /* the window's rows (frame.h) */
        if (r)
            *r = (struct sky_rows){ k, hard, dith };
    }
    (void)x, (void)y;
}

static void sky_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct sky_rows *r = arg;
    const struct sky *k = r->k;
    int hard = r->hard, dith = r->dith, x, y;

    (void)px;
    for (y = y0; y < y1; y++) {
#else
    for (y = 0; y < FR_H; y++) {
#endif
        uint32_t *g = fr_g + y * FR_W;
        const int32_t *z = fr_z + y * FR_W;
        const uint8_t *row = bayer + (y & 3) * 4;
        int32_t b = base[y], h = gv[y] * k->glow, thr = cthr[y], c = thr < 256;
        const uint8_t *sx = sv[cj[y]];
        for (x = 0; x < FR_W; x++) {
            int32_t lit, l;
            if (z[x]) {
                /* (the hard finish shows no overlay: a pixel's haze is its
                   amount alone, frame.h, and nothing reads what would be
                   written here: four fifths of a city's picture left alone) */
                if (hard)
                    continue;
                /* Half the glow: the land stands dark against the sunset. */
                l = b + (h * gh[x] >> 16) / 2;
                l = l > 255 ? 255 : l;
                g[x] = (g[x] & 0xffff0f) | fogw[l];
                continue;
            }
            lit = h * gh[x] >> 16, l = b + lit;
            /* A cloud: its own level, with the glow's colour: at dusk
               darker than the sky behind it, as the banner's streaks
               across the sunset; in daylight, brighter. No level here is
               below 0. */
            if (c && sx[x] >= thr)
                l += (k->cloud + lit - l) * cover(k->clouds, x, y) >> 8;
            l = l > 255 ? 255 : l;
            g[x] = dith ? dw[l][df[l] > row[x & 3]] : lut[l];
        }
    }

    if (RD_HUNG)
#if RD_BANDS
        hung_rows(k, y0, y1);
#else
        hung_rows(k, 0, FR_H);
#endif
}
