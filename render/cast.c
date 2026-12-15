/* cast.c: a body's own shadow, cast by the world's sun (cast.h).

   The body's outline, as the game poses it (a figure's
   shapes traced), is filled into a mask in the plane square to the sun:
   a picture of the body as the sun sees it. Then every pixel the view
   drew in the box the shadow can reach is taken back into the world by
   its depth, and is shadow when the mask holds it and the body stands
   between it and the sun. So the shadow falls on whatever is there, the
   ground, a wall, a step, a person, and walks as they walk. A low sun
   casts it as if it stood at SH_UP, as every shadow is cast, and it takes
   the light's share off a pixel as every shadow does (shadow.h's rule:
   every shadow in a game alike).
   What moves is cast here a frame at a time; what stands, by shadow.c.
   A sized picture keeps the outlines, and its mask is filled by the
   bands, before the world is drawn (frame.h's fr_early), on as many
   threads as the shell has: the same mask, out of the tick. */

#include "game.h"
#include "cast.h"
#include "shadow.h"
#include "draw.h"
#include "frame.h"
#include "list.h"
#include "place.h"

#define MW   256                       /* the mask: cells across, */
#define MH   256                       /* and up, */
static int csh = 6;                    /* each 2^csh of Q12: 1.6 cm for a body near, coarser for one far */
#define CSH  csh
#define CELL (1 << csh)
#define REACH (FX_M * 40)              /* the farthest its shadow is looked for */

static int32_t ox, oy, oz;             /* the body's feet */
static int32_t top;                    /* how high over them it reaches */
static int32_t L[3], E1[3], E2[3];     /* towards the sun, and the mask's across and up, Q14 */
static int32_t c1, c2;                 /* the mask's middle, in its own measure, Q12 */
static int32_t reach;                  /* how far from the body, away from the sun, its shadow can lie */
static int on;                         /* cs_begin found a sun to cast it */

/* A point of the world in the mask's cells, Q4 of a cell. */
static void cell(const int32_t *w, int32_t *u, int32_t *v)
{
    i64 dx = w[0] - ox, dy = w[1] - oy, dz = w[2] - oz;

    *u = (int32_t)(((dx * E1[0] + dy * E1[1] + dz * E1[2]) >> 14) - c1) * 16 / CELL + MW * 8;
    *v = (int32_t)(((dx * E2[0] + dy * E2[1] + dz * E2[2]) >> 14) - c2) * 16 / CELL + MH * 8;
}

/* One outline, as the sun sees it: filled, row by row. In the clean
   picture (game.h's RD_CLEAN) each cell holds how much of it the outlines
   cover, of FULL, from four rows across it and the part of a cell at each
   row's ends, added up (so outlines that meet along an edge, a model's
   triangles, fill it between them): a pixel reads the mask's middle
   level, between the cells, on the outline's own edge, not on the cells'
   steps, which a low sun stretches over a pixel or two of the ground, and
   which the dither hid. */
#if RD_CLEAN
#define FULL 255
#else
#define FULL 1
#endif

/* Some of the mask: its cells from (cu, cw), cn across and ch up, every
   cell an outline can fill among them; and the cells the outlines filled,
   a box round them. */
struct region {
    uint8_t *m;
    int32_t cu, cw, cn, ch;
    int32_t mu0, mu1, mw0, mw1;
};
#define AT(r, x, y) (r)->m[((y) - (r)->cw) * (r)->cn + ((x) - (r)->cu)]

static void row_box(struct region *r, int32_t x0, int32_t x1, int32_t y)
{
    r->mu0 = x0 < r->mu0 ? x0 : r->mu0;
    r->mu1 = x1 > r->mu1 ? x1 : r->mu1;
    r->mw0 = y < r->mw0 ? y : r->mw0;
    r->mw1 = y > r->mw1 ? y : r->mw1;
}

/* Where the outline crosses the row at yc (Q4 of a cell): its two ends, x0 > x1 when it does not. */
static void span(const int32_t *u, const int32_t *v, int n, int32_t yc, int32_t *x0, int32_t *x1)
{
    int32_t i, j, a, b, x;

    *x0 = 1 << 30, *x1 = -(1 << 30);
    for (i = 0; i < n; i++) {
        j = i + 1 < n ? i + 1 : 0;
        a = v[i];
        b = v[j];
        if ((a <= yc && b > yc) || (b <= yc && a > yc)) {
            x = u[i] + (int32_t)((i64)(u[j] - u[i]) * (yc - a) / (b - a));
            *x0 = x < *x0 ? x : *x0;
            *x1 = x > *x1 ? x : *x1;
        }
    }
}

/* One outline, its corners in the mask's cells (Q4), filled into r. */
static void fill(struct region *r, const int32_t *u, const int32_t *v, int n)
{
    int32_t lo = 1 << 30, hi = -(1 << 30), y, i, x;

    for (i = 0; i < n; i++) {
        lo = v[i] < lo ? v[i] : lo;
        hi = v[i] > hi ? v[i] : hi;
    }
#if RD_CLEAN
    lo = lo < 0 ? 0 : lo >> 4;
    hi = hi >= MH * 16 ? MH - 1 : hi >> 4;
    for (y = lo; y <= hi; y++) {
        uint8_t got[MW];               /* this row's cover, of 64: four rows of 16 */
        int32_t s0[4], s1[4], a = MW, b = -1, k;
        for (k = 0; k < 4; k++) {
            span(u, v, n, y * 16 + 2 + k * 4, s0 + k, s1 + k);
            s0[k] = s0[k] < 0 ? 0 : s0[k];
            s1[k] = s1[k] > MW * 16 ? MW * 16 : s1[k];
            if (s0[k] < s1[k]) {
                a = s0[k] >> 4 < a ? s0[k] >> 4 : a;
                b = (s1[k] - 1) >> 4 > b ? (s1[k] - 1) >> 4 : b;
            }
        }
        if (b < a)
            continue;
        for (x = a; x <= b; x++)
            got[x] = 0;
        for (k = 0; k < 4; k++)
            for (x = s0[k] >> 4; s0[k] < s1[k] && x <= (s1[k] - 1) >> 4; x++)
                got[x] = (uint8_t)(got[x] + (x * 16 + 16 < s1[k] ? x * 16 + 16 : s1[k]) - (x * 16 > s0[k] ? x * 16 : s0[k]));
        for (x = a; x <= b; x++) {
            int32_t m = AT(r, x, y) + (got[x] * FULL + 32) / 64;
            AT(r, x, y) = (uint8_t)(m > FULL ? FULL : m);
        }
        row_box(r, a, b, y);
    }
#else
    lo = lo < 0 ? 0 : (lo + 15) >> 4;
    hi = hi >= MH * 16 ? MH - 1 : hi >> 4;
    for (y = lo; y <= hi; y++) {
        int32_t x0, x1;
        span(u, v, n, y * 16 + 8, &x0, &x1);
        x0 = x0 < 0 ? 0 : (x0 + 8) >> 4;
        x1 = x1 >= MW * 16 ? MW - 1 : (x1 - 8) >> 4;
        for (x = x0; x <= x1; x++)
            AT(r, x, y) = 1;
        if (x0 <= x1)
            row_box(r, x0, x1, y);
    }
#endif
}

#if RD_BANDS
/* The body's outlines kept for the bands, each its count of corners and
   then their u and v (Q4 of a cell); and a box round every corner. */
#define KEPT (1 << 16)
static int32_t kept[KEPT];
static uint32_t nkept;
static int32_t ku0, ku1, kv0, kv1;
#else
static uint8_t mask[MH][MW];
static struct region whole = { &mask[0][0], 0, 0, MW, MH, 1 << 20, -1, 1 << 20, -1 };
#endif

void cs_fill(int32_t (*w)[3], int n)
{
    int32_t u[DR_MAXN], v[DR_MAXN], i;

    n = n > DR_MAXN ? DR_MAXN : n;
    for (i = 0; i < n; i++)
        cell(w[i], u + i, v + i);
#if RD_BANDS
    if (nkept + 1 + 2 * (uint32_t)n > KEPT) {
        fr_dropped++;                  /* more than a body holds: the outline is not cast */
        return;
    }
    kept[nkept++] = n;
    for (i = 0; i < n; i++) {
        kept[nkept + i] = u[i], kept[nkept + n + i] = v[i];
        ku0 = u[i] < ku0 ? u[i] : ku0, ku1 = u[i] > ku1 ? u[i] : ku1;
        kv0 = v[i] < kv0 ? v[i] : kv0, kv1 = v[i] > kv1 ? v[i] : kv1;
    }
    nkept += 2 * (uint32_t)n;
#else
    fill(&whole, u, v, n);
#endif
}

/* A body as its mask is laid: its feet, the mask's frame and middle, its
   cells' size, how far its shadow reaches, and the cells filled. */
struct caster {
    int32_t ox, oy, oz, L[3], E1[3], E2[3], c1, c2, csh, reach;
    int32_t mu0, mu1, mw0, mw1;
};

static struct caster this_caster(int32_t mu0, int32_t mu1, int32_t mw0, int32_t mw1)
{
    struct caster b = { ox, oy, oz, { L[0], L[1], L[2] }, { E1[0], E1[1], E1[2] }, { E2[0], E2[1], E2[2] },
                      c1, c2, csh, reach, mu0, mu1, mw0, mw1 };
    return b;
}

/* The box on the picture that the shadow can reach: the corners of what
   the outlines filled in the mask, at the body and as far as `reach` away
   from the sun, projected, an edge that passes behind the eye cut where
   it does. */
static int box(const struct view *v, const struct caster *o, int *bx, int *by, int *ex, int *ey)
{
    struct cam c[8];
    int32_t p[3], x0 = FR_W, y0 = FR_H, x1 = -1, y1 = -1;
    int i, j, k;
    static const uint8_t edge[12][2] = { { 0, 1 }, { 1, 3 }, { 3, 2 }, { 2, 0 }, { 4, 5 }, { 5, 7 }, { 7, 6 },
                                         { 6, 4 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };

    for (i = 0; i < 8; i++) {
        /* round the cells the outlines filled, a cell more each side */
        int32_t cl = 1 << o->csh;
        int32_t s1 = o->c1 + ((i & 1 ? o->mu1 + 2 : o->mu0 - 1) - MW / 2) * cl;
        int32_t s2 = o->c2 + ((i & 2 ? o->mw1 + 2 : o->mw0 - 1) - MH / 2) * cl;
        int32_t back = i & 4 ? o->reach : 0;
        for (k = 0; k < 3; k++)
            p[k] = (int32_t)(((i64)o->E1[k] * s1 + (i64)o->E2[k] * s2 - (i64)o->L[k] * back) >> 14);
        c[i] = vw_cam(v, o->ox + p[0], o->oy + p[1], o->oz + p[2]);
    }
    for (i = 0; i < 12; i++) {
        struct cam a = c[edge[i][0]], b = c[edge[i][1]], q[2];
        int n = 0;
        if (a.a >= VW_NEAR)
            q[n++] = a;
        if (b.a >= VW_NEAR)
            q[n++] = b;
        if ((a.a >= VW_NEAR) != (b.a >= VW_NEAR)) {
            i64 t = (i64)(VW_NEAR - a.a) * 65536 / (b.a - a.a);
            q[n].r = a.r + (int32_t)((b.r - a.r) * t >> 16);
            q[n].u = a.u + (int32_t)((b.u - a.u) * t >> 16);
            q[n++].a = VW_NEAR;
        }
        for (j = 0; j < n; j++) {
            i64 sx = FR_W / 2 + (i64)q[j].r * VW_F / q[j].a, sy = FR_H / 2 - (i64)q[j].u * VW_F / q[j].a;
            x0 = sx < x0 ? (int32_t)(sx < 0 ? 0 : sx) : x0;
            x1 = sx > x1 ? (int32_t)(sx >= FR_W ? FR_W - 1 : sx) : x1;
            y0 = sy < y0 ? (int32_t)(sy < 0 ? 0 : sy) : y0;
            y1 = sy > y1 ? (int32_t)(sy >= FR_H ? FR_H - 1 : sy) : y1;
        }
    }
    *bx = x0;
    *by = y0;
    *ex = x1;
    *ey = y1;
    return x1 >= x0 && y1 >= y0;
}

/* Whether pixel (i, j) is in the shadow: back into the world by its
   depth, held by the mask, and with the body between it and the sun.
   2 it is; 1 it is not, but it is near the outline's box of cells; 0 it
   is nowhere near. Everything it asks of the body is in a struct cast,
   so that a sized picture can keep it for its bands (frame.h). */
struct cast {
    i64 r0[3], rx[3], ry[3];           /* each pixel's ray in the mask's measure and towards the sun */
    i64 e[3];                          /* the eye, likewise */
    int32_t csh, reach, mu0, mu1, mw0, mw1;
    int32_t bx, by, ex, ey;            /* box() */
    int32_t cu, cw, cn, ch;            /* the mask's cells kept: from (cu, cw), cn across and ch up */
    const uint8_t *mask;               /* its rows, each cn; or the whole mask, MW a row */
    int ok;                            /* a sized picture's: its mask filled, and something in it (fill_job) */
};

static int shaded(const struct cast *c, int i, int j)
{
    int32_t zz = fr_z[j * FR_W + i], u, w, fu, fw, sh = c->csh, cl = 1 << sh;
    i64 a, s1, s2, t;
    const uint8_t *m0, *m1;

    if (!zz)
        return 0;
    a = FR_ZK / zz;
    /* the ray's ahead is 2 VW_F * 64 (vw_rays) */
    s1 = c->e[0] + (a * (c->r0[0] + c->ry[0] * j + c->rx[0] * i)) / ((i64)2 * VW_F * 64 << VW_FINE) + (MW / 2 << sh) - cl / 2;
    u = (int32_t)(s1 >> sh);
    if (u < c->mu0 - 3 || u > c->mu1 + 3)
        return 0;
    s2 = c->e[1] + (a * (c->r0[1] + c->ry[1] * j + c->rx[1] * i)) / ((i64)2 * VW_F * 64 << VW_FINE) + (MH / 2 << sh) - cl / 2;
    w = (int32_t)(s2 >> sh);
    if (w < c->mw0 - 3 || w > c->mw1 + 3)
        return 0;
    t = c->e[2] + (a * (c->r0[2] + c->ry[2] * j + c->rx[2] * i)) / ((i64)2 * VW_F * 64 << VW_FINE);
    if (t > FX_M || t < -c->reach - FX_M)
        return 0;
    if (t > FX_M / 4 || t < -c->reach || (uint32_t)u >= MW - 1 || (uint32_t)w >= MH - 1)
        return 1;                      /* on the sun's side of the body, or past it */
    /* the four cells round it, weighed: its edge is smooth, not a cell's
       steps, however near the eye */
    fu = (int32_t)(s1 & (cl - 1));
    fw = (int32_t)(s2 & (cl - 1));
    m0 = c->mask + (w - c->cw) * c->cn + (u - c->cu);
    m1 = m0 + c->cn;
    return 1 + ((m0[0] * (cl - fu) + m0[1] * fu) * (cl - fw) + (m1[0] * (cl - fu) + m1[1] * fu) * fw
                >= FULL * cl * cl / 2);
}

/* Pixel (i, j) in the shadow: the light's share taken off it, as every
   shadow takes it (shadow.h's sh_dark). */
static void shade(int i, int j)
{
    if (fr_z[j * FR_W + i])
        sh_dark(fr_g + j * FR_W + i);
}

/* The shadow cast on rows y0 .. y1 - 1 of the picture. Every fourth pixel
   each way first. A block of four by four whose corners agree, on one
   surface (their depths close), is all shadow or all not; any other is
   asked pixel by pixel. A block's corners are taken within the rows, so
   that a band reads none of another's (the last row stands for the rows
   past it). */
static void cast_rows(const struct cast *c, int ry0, int ry1)
{
    uint8_t in[2][FR_MAX_W / 4 + 2];   /* a row of corners and the next, in turn: under a page of stack */
    int gx0 = c->bx >> 2, gy0 = c->by >> 2, gx1 = (c->ex >> 2) + 1, gy1 = (c->ey >> 2) + 1, gx, gy, x, yy;
    int last = ry1 - 1;

    gy0 = gy0 < ry0 >> 2 ? ry0 >> 2 : gy0;
    gy1 = gy1 > (last >> 2) + 1 ? (last >> 2) + 1 : gy1;
    gx1 = gx1 > FR_W / 4 ? FR_W / 4 : gx1;
    gy1 = gy1 > FR_H / 4 ? FR_H / 4 : gy1;
    if (gy1 < gy0)
        return;
#define ROW(gy) ((gy) * 4 < last ? (gy) * 4 : last)
#define IN(gy, gx) in[(gy) & 1][gx]
    for (gx = gx0; gx <= gx1; gx++)
        IN(gy0, gx) = (uint8_t)shaded(c, gx * 4 < FR_W ? gx * 4 : FR_W - 1, ROW(gy0));
    for (gy = gy0; gy < gy1; gy++) {
        for (gx = gx0; gx <= gx1; gx++)
            IN(gy + 1, gx) = (uint8_t)shaded(c, gx * 4 < FR_W ? gx * 4 : FR_W - 1, ROW(gy + 1));
        for (gx = gx0; gx < gx1; gx++) {
            int x0 = gx * 4, y0 = gy * 4, x1 = x0 + 4 < FR_W ? x0 + 4 : FR_W - 1, y1 = ROW(gy + 1);
            int a = IN(gy, gx), b = IN(gy, gx + 1), cc = IN(gy + 1, gx), d = IN(gy + 1, gx + 1), n, same;
            int32_t z0, z1, z2, z3, lo, hi;
            if (y0 >= ry1)
                continue;
            z0 = fr_z[y0 * FR_W + x0], z1 = fr_z[y0 * FR_W + x1], z2 = fr_z[y1 * FR_W + x0], z3 = fr_z[y1 * FR_W + x1];
            lo = z0 < z1 ? z0 : z1, hi = z0 > z1 ? z0 : z1;
            lo = z2 < lo ? z2 : lo;
            lo = z3 < lo ? z3 : lo;
            hi = z2 > hi ? z2 : hi;
            hi = z3 > hi ? z3 : hi;
            if (!(a | b | cc | d))
                continue;              /* nowhere near the body's outline */
            n = (a == 2) + (b == 2) + (cc == 2) + (d == 2);
            same = lo > 0 && hi - lo <= lo >> 3;
            if (!n && same)
                continue;              /* one surface, out of the shadow */
            for (yy = y0 < ry0 ? ry0 : y0; yy < y0 + 4 && yy < ry1; yy++)
                for (x = x0; x < x0 + 4 && x < FR_W; x++)
                    if ((n == 4 && same) || shaded(c, x, yy) == 2)
                        shade(x, yy);
        }
    }
#undef ROW
#undef IN
}

#if RD_LIST
/* The cast kept in the frame's list (list.h), with the mask's filled cells:
   those round them are clear. */
static void list_cast(const struct cast *c)
{
    const int32_t n = c->mu1 - c->mu0 + 1, h = c->mw1 - c->mw0 + 1;
    const int x1 = c->ex < (FR_W & ~3) ? c->ex + 1 : FR_W & ~3, y1 = c->ey < (FR_H & ~3) ? c->ey + 1 : FR_H & ~3;   /* whole blocks, as cast_rows does */
    struct fr_op *o = c->bx < x1 && c->by < y1 ? fr_list_op(FR_OP_CAST, c->bx, c->by, x1, y1) : 0;
    uint8_t *to = o ? fr_list_cells((uint32_t)(n * h)) : 0;

    if (!to)
        return;
    for (int32_t j = 0; j < h; j++)
        __builtin_memcpy(to + j * n, c->mask + (c->mw0 + j - c->cw) * c->cn + c->mu0 - c->cu, (uint32_t)n);
    o->img = (const uint32_t *)(uintptr_t)(to - fr_list.cells);
    for (int k = 0; k < 3; k++)
        o->v[FR_CAST_R0 + k] = (int32_t)c->r0[k], o->v[FR_CAST_RX + k] = (int32_t)c->rx[k],
        o->v[FR_CAST_RY + k] = (int32_t)c->ry[k], o->v[FR_CAST_EYE + k] = (int32_t)c->e[k];
    o->v[FR_CAST_BOX] = (int32_t)((uint32_t)c->mu0 | (uint32_t)c->mu1 << 8 | (uint32_t)c->mw0 << 16 | (uint32_t)c->mw1 << 24);
    o->v[FR_CAST_FAR] = c->reach << 4 | c->csh;
}
#endif

#if RD_BANDS
static void cast_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct cast *c = arg;
    (void)px;
    if (c->ok)
        cast_rows(c, y0, y1);
}

/* A body's mask, filled on a band before the world is drawn: its
   outlines, then the cells they filled and the box on the picture its
   shadow reaches, for its cast_job. The cells it may fill are cleared
   first, so the bands drawn again fill it the same. */
struct early {
    struct cast *c;
    struct view v;
    struct caster b;
    struct region r;
    uint32_t n;                        /* the outlines kept, after it: then the cells */
};

static void fill_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct early *e = arg;
    const int32_t *k = (const int32_t *)(e + 1);
    struct region r = e->r;
    struct caster b = e->b;
    struct cast *c = e->c;
    uint32_t i;
    int bx, by, ex, ey;

    (void)px, (void)y0, (void)y1;
    __builtin_memset(r.m, 0, (uint32_t)(r.cn * r.ch));
    for (i = 0; i < e->n; i += 1 + 2 * (uint32_t)k[i])
        fill(&r, k + i + 1, k + i + 1 + k[i], k[i]);
    c->ok = 0;
    if (r.mu1 < 0)
        return;
    b.mu0 = r.mu0, b.mu1 = r.mu1, b.mw0 = r.mw0, b.mw1 = r.mw1;
    if (!box(&e->v, &b, &bx, &by, &ex, &ey))
        return;
    c->mu0 = r.mu0, c->mu1 = r.mu1, c->mw0 = r.mw0, c->mw1 = r.mw1;
    c->bx = bx, c->by = by, c->ex = ex, c->ey = ey;
    c->ok = 1;
}
#endif

/* The frame of the mask: towards the sun (L), and across, level and
   square to it (E1), and up, square to both (E2), Q14. */
static void sun_frame(uint32_t sun_yaw, int32_t up)
{
    int32_t cs = fx_cos((uint32_t)up), len, k;

    L[0] = (int32_t)((i64)fx_sin(sun_yaw) * cs >> 14);
    L[1] = fx_sin((uint32_t)up);
    L[2] = (int32_t)((i64)fx_cos(sun_yaw) * cs >> 14);
    len = fx_len(L[2], 0, L[0]);
    E1[0] = (int32_t)((i64)L[2] * FX_ONE / len);
    E1[1] = 0;
    E1[2] = (int32_t)((i64)-L[0] * FX_ONE / len);
    E2[0] = (int32_t)(((i64)E1[1] * L[2] - (i64)E1[2] * L[1]) >> 14);
    E2[1] = (int32_t)(((i64)E1[2] * L[0] - (i64)E1[0] * L[2]) >> 14);
    E2[2] = (int32_t)(((i64)E1[0] * L[1] - (i64)E1[1] * L[0]) >> 14);
    if (E2[1] < 0)
        for (k = 0; k < 3; k++)
            E2[k] = -E2[k];
}

/* Each pixel's ray in the mask's frame, VW_FINE finer than vw_ray's: the
   ray through (i, j) is r0 + i rx + j ry (view.h's vw_rays). */
static void rays_in(const struct view *v, i64 *r0, i64 *rx, i64 *ry)
{
    const int32_t *ax[3] = { E1, E2, L };
    struct vw_rays w;
    int k;

    vw_depth_rays(v, &w);
    for (k = 0; k < 3; k++) {
        const int32_t *m = ax[k];
        r0[k] = (w.o[0] * m[0] + w.o[1] * m[1] + w.o[2] * m[2]) >> 14;
        rx[k] = (w.x[0] * m[0] + w.x[1] * m[1] + w.x[2] * m[2]) >> 14;
        ry[k] = (w.y[0] * m[0] + w.y[1] * m[1] + w.y[2] * m[2]) >> 14;
    }
}

/* A body's outline laid on the ground at its feet along the light, at
   once (shadow.h's sh_decal_now): the cheap way, for people, whose
   shadows fall on the ground they stand on. cs_flat names the view and
   finds the ground under the shadow as a plane: its height under the
   feet, where the head's shadow ends, and half a metre to each side of
   its middle. Laid level at the feet, a shadow on a slope ran into the
   rising ground or hung over the falling, where nothing drawn was at
   its depth, and broke off (on broken ground and on
   hills: the renderer's second read, finding 9). Where those heights
   and the middle's are no one plane (a kerb, a step, a fire's stones),
   or one too steep, the outlines go to the depth mask instead and
   cs_flat_end casts them on what is drawn (cs_end): exact, and dear
   (2.5 M a tick in a crowded ward, had every body gone that way). */
static const struct view *flatv;
static int32_t ga, gb;                 /* the ground's rise along x and z, Q14: 0 level */
static int32_t base;                   /* the ground's height under the feet, or the feet's, off it */
static int masked;                     /* the ground is no one plane: the outlines go to the mask */
#ifdef RD_EDGES
long cs_laid, cs_off_level, cs_off_plane, cs_masked;   /* for a check of the shadows' edges: corners laid, those
                                                         off the ground by more than the decal takes, laid level
                                                         at the feet (as before) and on the plane, and those cast
                                                         by the mask */
#endif

void cs_flat(const struct view *v)
{
    int32_t sx = (int32_t)((i64)top * L[0] / (L[1] > 1 ? L[1] : 1));   /* where the head's shadow falls, */
    int32_t sz = (int32_t)((i64)top * L[2] / (L[1] > 1 ? L[1] : 1));   /* from the feet towards the sun */
    int32_t d = fx_len(sx, 0, sz), r = FX_M / 2, mx = ox - sx / 2, mz = oz - sz / 2;
    int32_t ex = (int32_t)((i64)r * E1[0] >> 14), ez = (int32_t)((i64)r * E1[2] >> 14), g0, gt, gl, gr, gm, sa, sc, bow, side;

    flatv = v;
    ga = gb = 0;
    masked = 0;
    base = oy;
    g0 = RD_GROUND(ox, oz);
    if (oy - g0 > FX_M / 4)
        return;                        /* feet on something over the ground (a deck, a bed): level there */
    base = g0;                         /* on the ground under the feet, stood or sat, or over what has sunk */
    if (d < FX_M / 4)
        return;                        /* a short shadow: level */
    gt = RD_GROUND(ox - sx, oz - sz);
    gl = RD_GROUND(mx - ex, mz - ez);
    gr = RD_GROUND(mx + ex, mz + ez);
    sa = (int32_t)((i64)(gt - g0) * 16384 / d);   /* the rise away from the sun, */
    sc = (int32_t)((i64)(gr - gl) * 16384 / (2 * r));   /* and across it, along E1 */
    gm = RD_GROUND(mx, mz);
    bow = gm - (g0 + gt) / 2;          /* the middle off the line from the feet to the end, */
    side = (gl + gr) / 2 - gm;         /* and off the line across it */
    if (bow > FX_M * 6 / 100 || bow < -FX_M * 6 / 100 || side > FX_M * 6 / 100 || side < -FX_M * 6 / 100
        || sa > 12288 || sa < -12288 || sc > 12288 || sc < -12288) {
        masked = 1;
        return;
    }
    ga = (int32_t)((i64)sa * -sx / d + ((i64)sc * E1[0] >> 14));
    gb = (int32_t)((i64)sa * -sz / d + ((i64)sc * E1[2] >> 14));
    if ((ga < 0 ? -ga : ga) + (gb < 0 ? -gb : gb) < 16384 / 64)
        ga = gb = 0;                   /* level enough */
}

void cs_flat_end(void)
{
    if (masked)
        cs_end(flatv);
    masked = 0;
}

void cs_ground(int32_t (*w)[3], int n)
{
    int32_t q[DR_MAXN][3], k;
    int32_t den = L[1] - (int32_t)(((i64)ga * L[0] + (i64)gb * L[2]) >> 14);

    n = n > DR_MAXN ? DR_MAXN : n;
#ifdef RD_EDGES
    cs_masked += masked ? n : 0;
#endif
    if (masked) {
        cs_fill(w, n);
        return;
    }
    den = den < 2048 ? 2048 : den;
    for (k = 0; k < n; k++) {
        /* how far up the light, Q12: a multiply, as a negative shifted
           left is undefined; to the plane */
        i64 t = (i64)(w[k][1] - base - (int32_t)(((i64)ga * (w[k][0] - ox) + (i64)gb * (w[k][2] - oz)) >> 14)) * 16384 / den;
        q[k][0] = w[k][0] - (int32_t)(t * L[0] >> 14);
        q[k][2] = w[k][2] - (int32_t)(t * L[2] >> 14);
        q[k][1] = base + FX_M / 50 + (int32_t)(((i64)ga * (q[k][0] - ox) + (i64)gb * (q[k][2] - oz)) >> 14);
#ifdef RD_EDGES
        {
            i64 tl = (i64)(w[k][1] - oy) * 16384 / (L[1] > 1 ? L[1] : 1);
            int32_t lx = w[k][0] - (int32_t)(tl * L[0] >> 14), lz = w[k][2] - (int32_t)(tl * L[2] >> 14);
            /* off by more than the decal takes (a 32nd of the inverse
               depth): along the eye's ray to it, the ground is that much
               nearer or farther when it is a 32nd of the eye's height
               over the point off it */
            i64 hl = oy + FX_M / 50 - RD_GROUND(lx, lz), hp = q[k][1] - RD_GROUND(q[k][0], q[k][2]);
            i64 el = flatv->y - (oy + FX_M / 50), ep = flatv->y - q[k][1];
            cs_laid++;
            cs_off_level += (hl < 0 ? -hl : hl) * 32 > (el < 0 ? -el : el);
            cs_off_plane += (hp < 0 ? -hp : hp) * 32 > (ep < 0 ? -ep : ep);
        }
#endif
    }
    sh_decal_now(flatv, (const int32_t (*)[3])q, n);
}

/* For a check of the rays: the ray the shadow casts through
   pixel (col, row) of v, in its frame, and the frame, for a sun at the
   given heading and height. */
void cs_rays(const struct view *v, uint32_t sun_yaw, int32_t up, int col, int row, i64 *got, int32_t (*m)[3])
{
    i64 r0[3], rx[3], ry[3];
    int32_t was[9];
    int k;

    for (k = 0; k < 3; k++)
        was[k] = L[k], was[3 + k] = E1[k], was[6 + k] = E2[k];
    sun_frame(sun_yaw, up);
    rays_in(v, r0, rx, ry);
    for (k = 0; k < 3; k++) {
        got[k] = r0[k] + ry[k] * row + rx[k] * col;
        m[0][k] = E1[k], m[1][k] = E2[k], m[2][k] = L[k];
    }
    for (k = 0; k < 3; k++)
        L[k] = was[k], E1[k] = was[3 + k], E2[k] = was[6 + k];
}

int cs_begin(int32_t x, int32_t y, int32_t z, int32_t mid, int32_t high, int32_t px)
{
    int32_t up = place->sun_up < SH_UP * 65536 / 360 ? SH_UP * 65536 / 360 : place->sun_up;
    int32_t i, j;

    on = 0;
    if (!sh_on || sh_off)
        return 0;                      /* no light to cast it, indoors, or past the pass (shadow.h) */
    ox = x;
    oy = y;
    oz = z;
    top = high;
    /* a cell of the mask about a fifth of a pixel of the body, or finer */
    csh = px > 160 ? 6 : px > 70 ? 7 : px > 30 ? 8 : 9;
    sun_frame(place->sun_yaw, up);     /* the one light, from at least SH_UP (shadow.h) */
    c1 = 0;
    c2 = (int32_t)((i64)mid * E2[1] >> 14);
    /* as far as the light goes down from its top to half a metre under its
       feet, at most REACH: a step down, not a flight */
    reach = (int32_t)((i64)(top + FX_M / 2) * FX_ONE / (L[1] > 1 ? L[1] : 1));
    reach = reach > REACH ? REACH : reach;
#if RD_BANDS
    (void)i, (void)j;
    nkept = 0;
    ku0 = kv0 = 1 << 30, ku1 = kv1 = -(1 << 30);
#else
    for (j = whole.mw0; j <= whole.mw1; j++)   /* what the last body filled */
        for (i = whole.mu0; i <= whole.mu1; i++)
            mask[j][i] = 0;
    whole.mu0 = whole.mw0 = 1 << 20;
    whole.mu1 = whole.mw1 = -1;
#endif
    on = 1;
    return 1;
}

void cs_end(const struct view *v)
{
    int k;
    int bx, by, ex, ey;
    struct cast c0, *c = &c0;
    struct caster b;

#if RD_BANDS
    /* every cell an outline can fill: round its corners, within the mask */
    int32_t u0 = (ku0 < 0 ? 0 : ku0 >= MW * 16 ? MW * 16 - 1 : ku0) >> 4, u1 = (ku1 < 0 ? 0 : ku1 >= MW * 16 ? MW * 16 - 1 : ku1) >> 4;
    int32_t w0 = (kv0 < 0 ? 0 : kv0 >= MH * 16 ? MH * 16 - 1 : kv0) >> 4, w1 = (kv1 < 0 ? 0 : kv1 >= MH * 16 ? MH * 16 - 1 : kv1) >> 4;
    if (!on || !nkept)
        return;
    b = this_caster(u0, u1, w0, w1);     /* the box they reach, as far as or farther than the filled cells' */
#else
    if (!on || whole.mu1 < 0)
        return;
    b = this_caster(whole.mu0, whole.mu1, whole.mw0, whole.mw1);
#endif
    on = 0;
    if (!box(v, &b, &bx, &by, &ex, &ey))
        return;
    rays_in(v, c->r0, c->rx, c->ry);
    {
        const int32_t *ax[3] = { E1, E2, L };
        for (k = 0; k < 3; k++) {
            const int32_t *m = ax[k];
            c->e[k] = ((i64)(v->x - ox) * m[0] + (i64)(v->y - oy) * m[1] + (i64)(v->z - oz) * m[2]) >> 14;
        }
        c->e[0] -= c1;
        c->e[1] -= c2;
    }
    c->csh = csh, c->reach = reach, c->mu0 = b.mu0, c->mu1 = b.mu1, c->mw0 = b.mw0, c->mw1 = b.mw1;
    c->bx = bx, c->by = by, c->ex = ex, c->ey = ey;
#if RD_BANDS
    {
        /* kept for the bands: the cells the outlines can fill, and the
           cells round them that shaded() can read, which are clear */
        int32_t cu = u0 - 3 < 0 ? 0 : u0 - 3, cw = w0 - 3 < 0 ? 0 : w0 - 3;
        int32_t cn = (u1 + 5 > MW ? MW : u1 + 5) - cu, ch = (w1 + 5 > MH ? MH : w1 + 5) - cw;
#if RD_LIST
        static struct cast now;        /* a listed frame's is filled here and now, in the room an early job's would have */
        struct cast *p = fr_listing ? &now : fr_defer(cast_job, by, ey + 1, sizeof *p);
#else
        struct cast *p = fr_defer(cast_job, by, ey + 1, sizeof *p);
#endif
        struct early *e;
        if (!p)
            return;
#define SIZE (uint32_t)(sizeof *e + nkept * sizeof *kept + (uint32_t)(cn * ch))
#if RD_LIST
        e = fr_listing ? fr_more(SIZE) : fr_early(fill_job, SIZE);
#else
        e = fr_early(fill_job, SIZE);
#endif
#undef SIZE
        *p = *c;
        p->cu = cu, p->cw = cw, p->cn = cn, p->ch = ch;
        p->ok = 0;
        if (!e)
            return;
        e->c = p, e->v = *v, e->b = b, e->n = nkept;
        __builtin_memcpy(e + 1, kept, nkept * sizeof *kept);
        e->r.m = (uint8_t *)((int32_t *)(e + 1) + nkept);
        e->r.cu = cu, e->r.cw = cw, e->r.cn = cn, e->r.ch = ch;
        e->r.mu0 = e->r.mw0 = 1 << 20, e->r.mu1 = e->r.mw1 = -1;
        p->mask = e->r.m;
#if RD_LIST
        if (fr_listing) {
            fill_job(e, 0, 0, 0);
            if (p->ok)
                list_cast(p);
        }
#endif
    }
#else
    c->cu = 0, c->cw = 0, c->cn = MW, c->ch = MH;
    c->mask = &mask[0][0];
    c->ok = 1;
#if RD_LIST
    if (fr_listing) {
        list_cast(c);
        return;
    }
#endif
    cast_rows(c, 0, FR_H);
#endif
}
