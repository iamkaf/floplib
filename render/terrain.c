/* terrain.c: terrain_draw (scene.h). The ground as a mesh in square rings
   round the eye, a geometry clipmap: level 0 is a grid of 2 m quads RING0
   quads either side of the eye, and each level after it has quads twice
   the size, RING of them either side, with a hole where the level inside
   it lies. Past level 0 a quad is 13 to 27 pixels across wherever it is
   drawn, so the far land costs as little as the near.

   Each level's centre sits on the grid of the level outside it, so a
   level's edge runs along its outer neighbour's grid lines, and the hole
   fits it exactly. Along that edge every other corner of the inner level
   lies halfway along an outer quad's side; it takes the height halfway
   between that side's ends, and the outer quad is drawn as a fan from it
   (stitch), so the two levels share every edge and meet without a crack,
   even a pixel wide.

   The look, without textures: each corner is lit by the slope round it,
   made TILT times steeper, so that a rise reads by its shading and not
   only by its outline; hollows are darker and crests lighter; rock's
   corners are each lit a little off, so that it reads as broken beside
   smooth grass. Distance is draw.h's fog, which fades far ranges into
   the sky behind them.

   The river: each corner keeps how far it is from the water's edge
   (wd_shore), and a quad the edge crosses is cut along it first, as the
   path's is, so that the shore runs where the river does and not along
   the grid; the water is lit as the sky it mirrors, in its colours or
   the game's own (RD_WATER_RAMP), the bank as land.
   Coarser levels draw the river wider, so that it never slips between
   their corners. The path is cut on the bank only: a path that meets
   the water stops at its edge.

   The beach: a game may name how near the water the ground is rock, as
   sand (RD_BEACH); a quad that line crosses is cut along it too, so that
   a beach's edge runs as the shore does.

   The path: each corner keeps how far it is from a path's middle
   (wd_path), and a quad that the path's edge crosses is cut along it,
   the path's side drawn in RP_PATH, so that the edge runs where the path
   does and not along the grid. Coarser levels draw the path wider, so
   that it never slips between their corners, and none draws it past
   256 m. A cut is made the same way from either side of an edge, and a
   level's border is cut at the next level's width, so the cut leaves no
   crack either.

   The cost: a level is cut into blocks of B x B quads, drawn ring by ring
   outward from the eye's block, nearest level first. A block wholly out
   of view is skipped before its corners are turned to the eye. After each
   ring, `top` records how far up each column of the picture the ground
   already covers, unbroken from the bottom; a block or quad whose
   projection lies wholly inside that is hidden, and is skipped. This is
   exact: everything drawn so far lies in a square round the eye, and
   anything outside it is farther along every ray, so it could only lose
   the depth test there. It relies on the terrain drawing first in a frame
   (scene.h), so that every depth already written is its own.

   Ground a world says it covers this frame (terrain_under, scene.h) is
   skipped, quad by quad: drawn, every pixel of it would be drawn again
   (a paved avenue: a third of its garden's tick was grass under the
   paving; a ward, the grass under its floor). Only quads
   inside the world's box are asked: asked of every quad, the asking cost
   a gate more than the ward's floor saved there.

   A level is kept between frames. When the eye moves it on by a quad of
   twice its size, what it already holds is moved along and only the new
   edge is asked of the world. */

#include "game.h"
#include "draw.h"
#include "frame.h"
#if RD_BANDS
#error "terrain.c draws on the whole picture at once: a sized game (frame.h's bands) has no terrain"
#endif
#include "place.h"
#include "scene.h"

#define RING0  32                      /* level 0's quads from its centre to its edge */
#define RING   24                      /* every other level's; both multiples of B */
#define N      (2 * RING0 + 1)         /* corners along a level's side, at most */
#define BASE   (2 * FX_M)              /* a level-0 quad's side */
#define MAXL   8                       /* levels, at most */
#define B      8                       /* quads along a block's side */
#define NB     (2 * RING0 / B)         /* blocks along a level's side, at most */
#define TILT   6                       /* slopes are lit this many times steeper */
#define HOLLOW 48                      /* light per unit of curvature */

/* How far from its middle the path is drawn at each level, 1/8 m: its
   true half width near, and wider as the quads grow, so that it never
   slips between corners and breaks; none past 256 m. */
static const uint8_t width[MAXL + 1] = { 12, 18, 34 };
static const uint8_t street[MAXL + 1] = { 40, 42, 48, 56 };   /* a city's, 5 m (place.h's city) */
/* How much wider the river is drawn at each level, 1/8 m. */
static const int16_t river[MAXL + 1] = { 0, 0, 16, 48, 96, 200, 400, 400, 400 };

/* What a level keeps: it depends only on the world, the place and where
   the level is centred. Heights have a border of one corner, for the
   slopes; h[j + 1][i + 1] is corner (i, j). */
struct cache {
    int32_t h[N + 2][N + 2];           /* each corner's height, as the world gives it */
    uint8_t l[N][N];                   /* its light */
    uint8_t s[N][N];                   /* how much of that is the sun's, with the finish (draw.h) */
    uint8_t p[N][N];                   /* how far it is from a path's middle, 1/8 m */
    uint8_t g[N][N];                   /* each quad's ramp; g[j + 1][i + 1] is quad (i, j) */
    int16_t w[N][N];                   /* how far it is from a river's edge, 1/8 m: < 0 in the water */
};

static struct level {
    int32_t cx, cz;                    /* its centre, in its own quads */
    int ok;                            /* made, for that centre */
    int n;                             /* corners along its side */
    struct cache c;
    int32_t lo[NB][NB], hi[NB][NB];    /* each block's lowest and highest corner */
} lv[MAXL];

static struct cache old;               /* a level being moved along */
static struct dv cor[N][N];            /* this frame's corners, as the eye sees them */
static int16_t pf[N][N];               /* and how far inside a path's edge each is: < 0 on it */
static uint8_t out[N][N];              /* the sides of the view each is beyond */
static int32_t px[N][N], py[N][N];     /* where each lands on the picture, Q4 pixels, if ahead */
static int16_t top[FR_MAX_W];          /* each column is ground from this row down */
static int16_t top8[FR_MAX_W / 8];     /* the lowest of each 8 columns' */

void terrain_forget(void)
{
    int i;

    for (i = 0; i < MAXL; i++)
        lv[i].ok = 0;
}

#define GLOWN  (8 * FX_M)              /* lamplight is drawn on quads this size and smaller */

/* A ground kind's ramp, for the land of a quad: the water is cut from it. */
static uint8_t ramp_of(int kind)
{
    return (uint8_t)(kind == WD_ROCK ? RP_ROCK : RP_GRASS);
}

static int16_t shore(int32_t x, int32_t z)
{
    int32_t d = wd_shore(x, z) >> 9;

    return (int16_t)(d > 32000 ? 32000 : d < -32000 ? -32000 : d);
}

/* Coarser rings widen the banks. Keep the end at the edge of the bed
   on every level, including the shared corner of a stitched edge. */
static int16_t river_edge(int16_t bank, int32_t z, int width)
{
    return z <= -WD_SIZE / 2 ? bank : bank - width;
}

/* The light of a river's surface at (x, z), seen from the eye: the sky
   low over the horizon that it mirrors, brighter towards the sun's glow
   as the sky is (sky.c), and a little darker, as water is. */
static int32_t water(const struct view *v, int32_t x, int32_t z)
{
    const struct sky *k = &place->sky;
    int32_t d = (int16_t)(fx_angle(x - v->x, z - v->z) - place->sun_yaw), w = k->wide + 1;
    i64 g = (i64)k->glow * w * w / ((i64)w * w + (i64)d * d);

    return (int32_t)((k->low + g) * 13 / 16);
}

/* Corner (i, j)'s height as drawn: on the level's edge, every other
   corner halfway between its neighbours. */
static int32_t height(const struct level *L, int i, int j)
{
    const int32_t *h = &L->c.h[j + 1][i + 1];

    if ((i == 0 || i == L->n - 1) && j & 1)
        return (h[-(N + 2)] + h[N + 2]) / 2;
    if ((j == 0 || j == L->n - 1) && i & 1)
        return (h[-1] + h[1]) / 2;
    return *h;
}

static int in(int32_t k, int32_t n)
{
    return k >= 0 && k < n;
}

/* Centre level L, n corners a side, on (cx, cz), keeping what it holds
   that is still inside. */
static void make(struct level *L, int n, int32_t cx, int32_t cz, int32_t s)
{
    int32_t x0 = (cx - n / 2) * s, z0 = (cz - n / 2) * s, dx = cx - L->cx, dz = cz - L->cz;
    int i, j, bx, bz, keep = L->ok;

    old = L->c;
    L->n = n;
    for (j = 0; j < n + 2; j++)
        for (i = 0; i < n + 2; i++)
            L->c.h[j][i] = keep && in(i + dx, n + 2) && in(j + dz, n + 2) ? old.h[j + dz][i + dx]
                         : wd_height(x0 + (i - 1) * s, z0 + (j - 1) * s);
    for (j = 0; j < n; j++)
        for (i = 0; i < n; i++) {
            int k = keep && in(i + dx, n) && in(j + dz, n);
            L->c.g[j][i] = k ? old.g[j + dz][i + dx] : RD_BEACH ? RP_GRASS : ramp_of(wd_ground(x0 + i * s - s / 2, z0 + j * s - s / 2));
            L->c.w[j][i] = k ? old.w[j + dz][i + dx] : shore(x0 + i * s, z0 + j * s);
            L->c.p[j][i] = k ? old.p[j + dz][i + dx] : (uint8_t)(wd_path(x0 + i * s, z0 + j * s) >> 9);
        }
    /* Each corner lit by the slope across its neighbours and how far it
       stands above them; a corner whose quad to the south-west is rock a
       little off, by where it is, so that rock reads as broken ground. */
    for (j = 0; j < n; j++)
        for (i = 0; i < n; i++) {
            const int32_t *h = &L->c.h[j + 1][i + 1];
            i64 l;
            if (keep && in(i + dx, n) && in(j + dz, n)) {
                L->c.l[j][i] = old.l[j + dz][i + dx];
                L->c.s[j][i] = old.s[j + dz][i + dx];
                continue;
            }
            l = dr_light((i64)(h[-1] - h[1]) * TILT, 2 * s, (i64)(h[-(N + 2)] - h[N + 2]) * TILT)
              + ((i64)4 * h[0] - h[-1] - h[1] - h[-(N + 2)] - h[N + 2]) * HOLLOW / s;
            L->c.s[j][i] = (uint8_t)dr_sun;
            if (L->c.g[j][i] == RP_ROCK)
                l += (int32_t)(fx_hash((uint32_t)(x0 + i * s) >> 13, (uint32_t)(z0 + j * s) >> 13) & 63) - 32;
            if (s <= GLOWN)                    /* the lamps' pools, where quads are small enough to hold them */
                l += wd_glow(x0 + i * s, z0 + j * s);
            L->c.l[j][i] = (uint8_t)(l < 0 ? 0 : l > 255 ? 255 : l);
        }
    for (bz = 0; bz < (n - 1) / B; bz++)
        for (bx = 0; bx < (n - 1) / B; bx++) {
            int32_t lo = 0x7fffffff, hi = -0x7fffffff;
            for (j = bz * B; j <= bz * B + B; j++)
                for (i = bx * B; i <= bx * B + B; i++) {
                    int32_t h = L->c.h[j + 1][i + 1];
                    lo = h < lo ? h : lo;
                    hi = h > hi ? h : hi;
                }
            L->lo[bz][bx] = lo;
            L->hi[bz][bx] = hi;
        }
    L->cx = cx;
    L->cz = cz;
    L->ok = 1;
}

/* Where a point ahead of the eye lands, in Q4 pixels, as draw.c puts it. */
static void land(struct cam c, int32_t *x, int32_t *y)
{
    *x = FR_W * 8 + (int32_t)((i64)c.r * VW_F * 16 / c.a);
    *y = FR_H * 8 - (int32_t)((i64)c.u * VW_F * 16 / c.a);
}

/* Whether a projection from column x0 to x1 and down from row y0, all Q4
   pixels, is ground already. */
static int level_eye;                  /* the eye is level (view.h's vw_level): ground hides ground below it */
static int hidden(int32_t x0, int32_t x1, int32_t y0)
{
    int32_t k;

    if (x1 < 0 || x0 >= FR_W * 16)
        return 1;
    if (VW_ROLL && !level_eye)
        return 0;
    x0 = x0 < 0 ? 0 : x0 >> 7;
    x1 = x1 >= FR_W * 16 ? FR_W / 8 - 1 : x1 >> 7;
    for (k = x0; k <= x1; k++)
        if (top8[k] > y0 >> 4)
            return 0;
    return 1;
}

/* Raise `top` to what has been drawn. */
static void cover(void)
{
    int x;

    for (x = 0; x < FR_W; x++) {
        int t = top[x];
        while (t && fr_z[(t - 1) * FR_W + x])
            t--;
        top[x] = (int16_t)t;
        if (!(x & 7) || t > top8[x >> 3])
            top8[x >> 3] = (int16_t)t;
    }
}

/* A projection's bounds, Q4 pixels, over the points ahead of the eye, and
   the sides of the view they are all beyond (all) and any is (any). */
struct bounds { int32_t x0, x1, y0, all, any; };

static const struct bounds none = { 0x7fffffff, -0x7fffffff, 0x7fffffff, 31, 0 };

static void gather(struct bounds *b, int o, int32_t x, int32_t y)
{
    b->all &= o;
    b->any |= o;
    if (!(o & 1)) {
        b->x0 = x < b->x0 ? x : b->x0;
        b->x1 = x > b->x1 ? x : b->x1;
        b->y0 = y < b->y0 ? y : b->y0;
    }
}

/* Nothing of it shows: wholly beyond one side of the view, or hidden. */
static int unseen(const struct bounds *b)
{
    return b->all || (!(b->any & 1) && hidden(b->x0, b->x1, b->y0));
}

/* A corner as the cut takes it: as the eye sees it, how far inside a
   path's edge it is (< 0 on the path), how far from the water's (< 0 in
   it) and its light there, and where it is in the world. */
struct pv { struct dv d; int32_t f, w, lw, x, z; };

static int32_t mix(int32_t p, int32_t q, i64 t)
{
    return p + (int32_t)((q - p) * t >> 16);
}

/* Triangle t, in `ramp`, and in RP_PATH where it lies on the path: cut
   along the line where f, blended over it, is 0. An edge is cut from its
   corner first by x, then z, so that the polygons either side of it, in
   this level or the next, cut it at the same point and meet exactly. */
static void cut(const struct pv *t[3], int ramp)
{
    struct dv on[4], off[4];
    int non = 0, noff = 0, k;

    for (k = 0; k < 3; k++) {
        const struct pv *p = t[k], *q = t[k < 2 ? k + 1 : 0], *a = p, *b = q;
        if (p->f < 0)
            on[non++] = p->d;
        else
            off[noff++] = p->d;
        if ((p->f < 0) != (q->f < 0)) {
            struct dv m;
            i64 w;
            if (a->x > b->x || (a->x == b->x && a->z > b->z)) {
                a = q;
                b = p;
            }
            w = (i64)a->f * 65536 / (a->f - b->f);
            m.c.r = mix(a->d.c.r, b->d.c.r, w);
            m.c.u = mix(a->d.c.u, b->d.c.u, w);
            m.c.a = mix(a->d.c.a, b->d.c.a, w);
            m.l = mix(a->d.l, b->d.l, w);
            m.f = mix(a->d.f, b->d.f, w);
            on[non++] = m;
            off[noff++] = m;
        }
    }
    if (non >= 3)
        dr_poly(on, non, RP_PATH, 0);
    if (noff >= 3)
        dr_poly(off, noff, ramp, 0);
}

/* Land: a polygon of n corners, drawn as dr_poly would, a fan from its
   first: whole if it is all on the path or all off it, cut if not; any
   its corners' sides (dr_poly_any), or -1. */
static void land_poly(const struct pv *c, int n, int ramp, int any)
{
    struct dv d[DR_MAXN];
    int k, on = 0;

    for (k = 0; k < n; k++) {
        d[k] = c[k].d;
        on += c[k].f < 0;
    }
    if (on == 0 || on == n) {
        dr_poly_any(d, n, on ? RP_PATH : ramp, 0, any);
        return;
    }
    for (k = 1; k + 1 < n; k++) {
        const struct pv *t[3] = { c, c + k, c + k + 1 };
        cut(t, ramp);
    }
}

#if RD_BEACH > 0
/* Land, n <= 7 corners: rock where w is within RD_BEACH of the water, cut
   from the rest along that line, each edge from its corner first by x,
   then z, as cut() does. A polygon the line crosses more than twice is
   cut a triangle at a time, a fan from its first corner. */
static void shore_poly(const struct pv *c, int n, int any)
{
    const int32_t wide = RD_BEACH >> 9;
    struct pv sand[DR_MAXN], up[DR_MAXN];
    int k, ns = 0, nu = 0, near = 0, crossed = 0;

    for (k = 0; k < n; k++) {
        near += c[k].w < wide;
        crossed += (c[k].w < wide) != (c[(k + 1) % n].w < wide);
    }
    if (near == 0 || near == n) {
        land_poly(c, n, near ? RP_ROCK : RP_GRASS, any);
        return;
    }
    if (crossed > 2) {
        for (k = 1; k + 1 < n; k++) {
            const struct pv t[3] = { c[0], c[k], c[k + 1] };
            shore_poly(t, 3, -1);
        }
        return;
    }
    for (k = 0; k < n; k++) {
        const struct pv *p = c + k, *q = c + (k + 1) % n, *a = p, *b = q;
        if (p->w < wide)
            sand[ns++] = *p;
        else
            up[nu++] = *p;
        if ((p->w < wide) != (q->w < wide)) {
            struct pv m = *p;
            i64 t;
            if (a->x > b->x || (a->x == b->x && a->z > b->z)) {
                a = q;
                b = p;
            }
            t = (i64)(a->w - wide) * 65536 / (a->w - b->w);
            m.d.c.r = mix(a->d.c.r, b->d.c.r, t);
            m.d.c.u = mix(a->d.c.u, b->d.c.u, t);
            m.d.c.a = mix(a->d.c.a, b->d.c.a, t);
            m.d.l = mix(a->d.l, b->d.l, t);
            m.d.f = mix(a->d.f, b->d.f, t);
            m.f = mix(a->f, b->f, t);
            m.w = wide;
            m.x = mix(a->x, b->x, t);
            m.z = mix(a->z, b->z, t);
            sand[ns++] = m;
            up[nu++] = m;
        }
    }
    if (ns >= 3)
        land_poly(sand, ns, RP_ROCK, -1);
    if (nu >= 3)
        land_poly(up, nu, RP_GRASS, -1);
}
#define land_poly(c, n, ramp, any) shore_poly(c, n, any)
#endif

/* A polygon of n <= 5 corners: the water, where w < 0, lit as the sky,
   and the land, cut from it along the edge where w, blended, is 0; each
   edge cut from its corner first by x, then z, as cut() does. */
static void ground(const struct pv *c, int n, int ramp, int any)
{
    (void)ramp;                        /* a beach's land has no kind of its own (shore_poly) */
    struct pv wet[DR_MAXN], dry[DR_MAXN];
    struct dv d[DR_MAXN];
    int k, nw = 0, nd = 0;

    for (k = 0; k < n; k++)
        nw += c[k].w < 0;
    if (!nw) {
        land_poly(c, n, ramp, any);
        return;
    }
    nw = 0;
    for (k = 0; k < n; k++) {
        const struct pv *p = c + k, *q = c + (k + 1) % n, *a = p, *b = q;
        if (p->w < 0)
            wet[nw++] = *p;
        else
            dry[nd++] = *p;
        if ((p->w < 0) != (q->w < 0)) {
            struct pv m;
            i64 t;
            if (a->x > b->x || (a->x == b->x && a->z > b->z)) {
                a = q;
                b = p;
            }
            t = (i64)a->w * 65536 / (a->w - b->w);
            m.d.c.r = mix(a->d.c.r, b->d.c.r, t);
            m.d.c.u = mix(a->d.c.u, b->d.c.u, t);
            m.d.c.a = mix(a->d.c.a, b->d.c.a, t);
            m.d.l = mix(a->d.l, b->d.l, t);
            m.d.f = mix(a->d.f, b->d.f, t);
            m.f = mix(a->f, b->f, t);
            m.lw = mix(a->lw, b->lw, t);
            m.w = 0;
            m.x = mix(a->x, b->x, t);
            m.z = mix(a->z, b->z, t);
            wet[nw++] = m;
            dry[nd++] = m;
        }
    }
    if (nw >= 3) {
        for (k = 0; k < nw; k++) {
            d[k] = wet[k].d;
            d[k].l = wet[k].lw;
        }
        dr_poly(d, nw, RD_WATER_RAMP, RD_WATER_RAMP == RP_SKY ? 0 : DR_FLAT);
    }
    if (nd >= 3)
        land_poly(dry, nd, ramp, -1);
}

/* A quad of this level beside the hole, whose side `side` (0 west, 1
   north, 2 east, 3 south) the level inside shares: its corners c, clockwise
   from above from the south-west, and the inner level's corner halfway
   along that side, made as that level made it, so that the two levels
   share every edge and leave no crack. Drawn as a fan from that corner. */
static void stitch(const struct view *v, const struct level *L, const struct pv *c, int i, int j,
                   int side, int32_t s, int32_t wide, int32_t wet, int ramp)
{
    static const int8_t mx[4] = { 0, 1, 2, 1 }, mz[4] = { 1, 2, 1, 0 };
    int a = side, b = (side + 1) & 3, k;
    struct pv q[5];

    q[0].x = c[0].x + mx[side] * s / 2;
    q[0].z = c[0].z + mz[side] * s / 2;
    q[0].d.c = vw_cam(v, q[0].x,
                      (height(L, i + (a >> 1), j + ((a + 1) >> 1 & 1))
                       + height(L, i + (b >> 1), j + ((b + 1) >> 1 & 1))) / 2, q[0].z);
    q[0].d.f = dr_fog(q[0].d.c);
    q[0].d.l = (c[a].d.l + c[b].d.l) / 2;
    q[0].f = (wd_path(q[0].x, q[0].z) >> 9) - wide;
    q[0].w = river_edge(shore(q[0].x, q[0].z), q[0].z, wet);
    q[0].lw = water(v, q[0].x, q[0].z);
    for (k = 1; k < 5; k++)
        q[k] = c[(side + k) & 3];
    ground(q, 5, ramp, -1);
}

int (*terrain_under)(int32_t x, int32_t z, int32_t s, const int32_t *y);
int32_t terrain_box[4];
static int (*under)(int32_t x, int32_t z, int32_t s, const int32_t *y);   /* this frame's, */
static int32_t box[4];                 /* and its box */

/* Projected blocks on this level. Adjacent blocks share a row or
   column of corners. The outer row of flags stays zero. */
static uint8_t projected[NB + 2][NB + 2];
static int drew;                       /* some block of this ring was in view */

static int16_t wf[N][N];               /* how far inside the water's edge each is: < 0 in it */
static int32_t wl[N][N];               /* and the water's light there */

static int32_t min4(int32_t a, int32_t b, int32_t c, int32_t d)
{
    a = a < b ? a : b;
    c = c < d ? c : d;
    return a < c ? a : c;
}

static int32_t max4(int32_t a, int32_t b, int32_t c, int32_t d)
{
    a = a > b ? a : b;
    c = c > d ? c : d;
    return a > c ? a : c;
}

static void block(const struct view *v, const struct level *L, int bx, int bz, int32_t x0, int32_t z0,
                  int32_t s, const int32_t hole[4], int32_t wide, int32_t rim, int32_t wet, int32_t wrim)
{
    struct bounds bb = none;
    int i, j, k;

    /* The block's box, from its lowest corner to its highest. */
    for (k = 0; k < 8; k++) {
        struct cam c = vw_cam(v, x0 + (bx * B + (k & 1) * B) * s, k & 2 ? L->hi[bz][bx] : L->lo[bz][bx],
                              z0 + (bz * B + (k >> 2) * B) * s);
        int32_t x = 0, y = 0, o = dr_out(c);
        if (!(o & 1))
            land(c, &x, &y);
        gather(&bb, o, x, y);
    }
    if (unseen(&bb))
        return;
    drew = 1;
    int left = bx * B + projected[bz + 1][bx];
    int right = bx * B + B - projected[bz + 1][bx + 2];
    int bottom = bz * B + B - projected[bz + 2][bx + 1];
    projected[bz + 1][bx + 1] = 1;
    for (j = bz * B + projected[bz][bx + 1]; j <= bottom; j++)
        for (i = left; i <= right; i++) {
            struct dv *d = &cor[j][i];
            d->c = vw_cam(v, x0 + i * s, height(L, i, j), z0 + j * s);
            d->f = -1;                  /* a visible quad asks for the fog below */
            d->l = L->c.l[j][i];
            wf[j][i] = river_edge(L->c.w[j][i], z0 + j * s,
                                  i == 0 || j == 0 || i == L->n - 1 || j == L->n - 1 ? wrim : wet);
            wl[j][i] = wf[j][i] < 8 * 16 ? water(v, x0 + i * s, z0 + j * s) : 0;
            /* The path's width here, or on the level's edge the next
               level's, so that both cut the edge they share alike. */
            pf[j][i] = (int16_t)(L->c.p[j][i] - (i == 0 || j == 0 || i == L->n - 1 || j == L->n - 1 ? rim : wide));
            out[j][i] = (uint8_t)dr_out(d->c);
            if (!(out[j][i] & 1))
                land(d->c, &px[j][i], &py[j][i]);
        }
    for (j = bz * B; j < bz * B + B; j++)
        for (i = bx * B; i < bx * B + B; i++) {
            /* Quad (i, j): corners clockwise from above from the
               south-west, as the stitch takes them. */
            struct pv d[4];
            int inx = i >= hole[0] && i < hole[1], inz = j >= hole[2] && j < hole[3], side;
            int32_t sl;

            if (inx && inz)
                continue;
            /* All four corners must be beyond the same plane to reject
               the quad. A corner behind the eye has no projected bound. */
            int sw = out[j][i], nw = out[j + 1][i];
            int se = out[j][i + 1], ne = out[j + 1][i + 1];
            int sides = sw | nw | se | ne;
            if (sw & nw & se & ne)
                continue;
            if (!(sides & 1)) {
                const int32_t *x = &px[j][i], *y = &py[j][i];
                int x0 = min4(x[0], x[1], px[j + 1][i], px[j + 1][i + 1]);
                int x1 = max4(x[0], x[1], px[j + 1][i], px[j + 1][i + 1]);
                if (hidden(x0, x1, min4(y[0], y[1], py[j + 1][i], py[j + 1][i + 1])))
                    continue;
            }
            side = inz ? (i == hole[1] ? 0 : i == hole[0] - 1 ? 2 : -1)
                 : inx ? (j == hole[2] - 1 ? 1 : j == hole[3] ? 3 : -1) : -1;
            if (under && x0 + i * s >= box[0] && x0 + (i + 1) * s <= box[1] && z0 + j * s >= box[2]
                && z0 + (j + 1) * s <= box[3]) {   /* covered (scene.h): its corners as drawn */
                const int32_t y[4] = { height(L, i, j), height(L, i + 1, j), height(L, i, j + 1), height(L, i + 1, j + 1) };
                if (under(x0 + i * s, z0 + j * s, s, y))
                    continue;
            }
            for (k = 0; k < 4; k++) {
                int a = i + (k >> 1), b = j + ((k + 1) >> 1 & 1);
                struct dv *corner = &cor[b][a];
                if (corner->f < 0)
                    corner->f = dr_fog(corner->c);
                d[k].d = *corner;
                d[k].f = pf[b][a];
                d[k].w = wf[b][a];
                d[k].lw = wl[b][a];
                d[k].x = x0 + a * s;
                d[k].z = z0 + b * s;
            }
            /* A steep shore's corner far up the bank from water its quad holds: the water's light there too. */
            if (d[0].w < 0 || d[1].w < 0 || d[2].w < 0 || d[3].w < 0)
                for (k = 0; k < 4; k++)
                    if (d[k].w >= 8 * 16)
                        d[k].lw = water(v, d[k].x, d[k].z);
            dr_s = L->c.s[j][i];       /* the light's share, for the shadows (shadow.h) */
            if (place->look.flat) {
                /* The finish: rock as facets, a quad one light. */
                if (L->c.g[j + 1][i + 1] == RP_ROCK)
                    for (k = 0, sl = (d[0].d.l + d[1].d.l + d[2].d.l + d[3].d.l) / 4; k < 4; k++)
                        d[k].d.l = sl;
            }
            if (side >= 0)
                stitch(v, L, d, i, j, side, s, wide, wet, L->c.g[j + 1][i + 1]);
            else
                ground(d, 4, L->c.g[j + 1][i + 1], sides);   /* its corners' sides, gathered */
        }
}

void terrain_draw(const struct view *v)
{
    int32_t hole[4] = { 0, 0, 0, 0 };  /* the inner level's square, in this level's quads from its corner */
    i64 reach = 0;                     /* how far the levels drawn reach, at least */
    int level, i, r, bx, bz;
    int32_t keep = dr_s;               /* the finish's sun part of what is drawn after (draw.h) */

    level_eye = vw_level(v);
    under = terrain_under;             /* for this frame alone */
    terrain_under = 0;
    for (i = 0; i < 4; i++)
        box[i] = terrain_box[i];
#ifdef FLOP_DEV
    if (dr_none)
        return;
#endif

    for (i = 0; i < FR_W; i++)
        top[i] = FR_H;
    for (i = 0; i < FR_W / 8; i++)
        top8[i] = FR_H;
    for (level = 0; level < MAXL && reach <= place->far; level++) {
        struct level *L = lv + level;
        int32_t s = BASE << level, R = level ? RING : RING0, nb = 2 * R / B;
        /* The centre, on the grid of quads twice this size. */
        int32_t cx = (v->x >> (level + 14)) * 2, cz = (v->z >> (level + 14)) * 2;
        int32_t x0 = (cx - R) * s, z0 = (cz - R) * s;

        __builtin_memset(projected, 0, sizeof projected);
        if (!L->ok || L->cx != cx || L->cz != cz)
            make(L, 2 * R + 1, cx, cz, s);
        /* Ring by ring from the eye's block, which holds quad (R, R); a
           block wholly in the hole draws nothing. */
        for (r = 0; r <= nb / 2; r++) {
            drew = 0;
            for (bz = 0; bz < nb; bz++)
                for (bx = 0; bx < nb; bx++) {
                    int dx = bx - R / B, dz = bz - R / B;
                    dx = dx < 0 ? -dx : dx;
                    dz = dz < 0 ? -dz : dz;
                    if ((dx > dz ? dx : dz) == r && !(bx * B >= hole[0] && bx * B + B <= hole[1]
                                                     && bz * B >= hole[2] && bz * B + B <= hole[3]))
                        block(v, L, bx, bz, x0, z0, s, hole, (place->city ? street : width)[level],
                              (place->city ? street : width)[level + 1], river[level], river[level + 1]);
                }
            if (drew)
                cover();
        }
        /* This level, in the next level's quads, from that level's corner;
           and how far it reaches, however far the eye is from its centre. */
        hole[0] = (cx - R) / 2 - ((cx >> 1 & ~1) - RING);
        hole[1] = hole[0] + R;
        hole[2] = (cz - R) / 2 - ((cz >> 1 & ~1) - RING);
        hole[3] = hole[2] + R;
        reach = (i64)(R - 2) * s;
    }
    dr_s = keep;
}
