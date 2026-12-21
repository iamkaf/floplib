/* render/ink.c: a game's HUD, smooth at any size (ink.h). In a sized
   game each shape is kept as a job of the bands' last stage (frame.h) and
   drawn a band at a time over the finished picture; in a game of one
   size, at once onto its picture. Lengths are Q8 of a pixel; a pixel's
   share of a shape is how much of it the shape covers: exactly, for a
   box's edges; for a stroke, by how far its centre is from the stroke's
   middle, over a pixel's width. */

#include "game.h"
#include "frame.h"
#include "text.h"
#include "ink.h"
#include "../base/fix.h"

static inline int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

int ink_w = GAME_W, ink_h = GAME_H;
static int32_t sc = 256;               /* a unit, Q8 pixels */

#if RD_BANDS
/* each shape a job of the bands' last stage: kept, filled in, then done
   a band at a time after the picture is finished */
static void *keep(fr_job *fn, int lo, int hi, uint32_t size) { return fr_defer(fn, lo, hi, size); }
static void kept(void) {}
#else
/* A picture of one size (GAME_W by GAME_H, a unit a pixel): each shape
   is drawn at once onto ink_onto's picture, over what is there, once its
   job is filled in. */
typedef void fr_job(const void *arg, uint32_t *px, int y0, int y1);
static const int fr_w = GAME_W, fr_h = GAME_H;
static uint32_t *onto;
static fr_job *now_fn;
static int now_lo, now_hi;
static uint64_t now_arg[65536 / 8];    /* a job's arg, as fr_defer copies it: 65535 bytes at most */

static void *keep(fr_job *fn, int lo, int hi, uint32_t size)
{
    if (!onto || size > sizeof now_arg)
        return 0;
    now_fn = fn, now_lo = clampi(lo, 0, fr_h), now_hi = clampi(hi, 0, fr_h);
    return now_arg;
}

static void kept(void)
{
    if (now_fn && now_lo < now_hi)
        now_fn(now_arg, onto, now_lo, now_hi);
    now_fn = 0;
}

void ink_onto(uint32_t *px)
{
    onto = px;
    ink_begin();
}
#endif

void ink_begin(void)
{
    int32_t a = (int32_t)((i64)fr_w * 256 / GAME_W), b = (int32_t)((i64)fr_h * 256 / GAME_H);

    sc = a < b ? a : b;
    sc = sc < 64 ? 64 : sc;
    ink_w = (int)((i64)fr_w * 256 / sc);
    ink_h = (int)((i64)fr_h * 256 / sc);
}


/* rgb over pixel q, a of 256 */
static inline void put(uint32_t *q, uint32_t rgb, uint32_t a)
{
    uint32_t o = *q;
    *q = (((o & 0xff00ffu) * (256 - a) + (rgb & 0xff00ffu) * a) >> 8 & 0xff00ffu)
         | (((o & 0xff00u) * (256 - a) + (rgb & 0xff00u) * a) >> 8 & 0xff00u)
         | (RD_LIST ? (o >> 24) * (256 - a) >> 8 << 24 : 0);   /* what shows through it, in a listed frame (list.h) */
}

/* ---- boxes */

struct box {
    int32_t x0, y0, x1, y1;            /* Q8 pixels */
    uint32_t rgb, a;
};

static inline int32_t overlap(int32_t p, int32_t a, int32_t b)   /* of pixel p (Q8, 256 wide) within a .. b */
{
    int32_t lo = p > a ? p : a, hi = p + 256 < b ? p + 256 : b;
    return hi > lo ? hi - lo : 0;
}

static void box_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct box *b = arg;
    int xa = clampi(b->x0 >> 8, 0, fr_w), xb = clampi((b->x1 + 255) >> 8, 0, fr_w);

    for (int y = y0; y < y1; y++) {
        int32_t cy = overlap(y * 256, b->y0, b->y1);
        uint32_t *row = px + y * fr_w;
        if (!cy)
            continue;
        for (int x = xa; x < xb; x++)
            put(row + x, b->rgb, b->a * (uint32_t)(overlap(x * 256, b->x0, b->x1) * cy >> 8) >> 8);
    }
}

void ink_box(int x0, int y0, int x1, int y1, uint32_t rgb, int a)
{
    struct box *b;
    i64 X0 = (i64)x0 * sc, Y0 = (i64)y0 * sc, X1 = (i64)x1 * sc, Y1 = (i64)y1 * sc;

    if (X1 <= X0 || Y1 <= Y0 || a <= 0 || X1 <= 0 || Y1 <= 0 || X0 >= fr_w * 256 || Y0 >= fr_h * 256)
        return;
    X0 = X0 < 0 ? 0 : X0, Y0 = Y0 < 0 ? 0 : Y0;
    X1 = X1 > fr_w * 256 ? fr_w * 256 : X1, Y1 = Y1 > fr_h * 256 ? fr_h * 256 : Y1;
    b = keep(box_job, (int)(Y0 >> 8), (int)((Y1 + 255) >> 8), sizeof *b);
    if (b)
        *b = (struct box){ (int32_t)X0, (int32_t)Y0, (int32_t)X1, (int32_t)Y1, rgb, (uint32_t)(a > 256 ? 256 : a) }, kept();
}

/* ---- strokes: a segment with round ends, r its half width */

/* How much of the pixel centred at (cx, cy) the stroke from (ax, ay) to
   (bx, by) covers, of 256. */
static inline int32_t stroke(int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t r, int32_t cx, int32_t cy)
{
    i64 dx = bx - ax, dy = by - ay, qx = cx - ax, qy = cy - ay, ll = dx * dx + dy * dy, t = 0, R = r + 128, d2;
    int32_t d, c;

    if (ll) {
        i64 cr = qx * dy - qy * dx;    /* the distance to the stroke's line, times its length: past R, nothing */
        if ((unsigned __int128)((__int128)cr * cr) >= (unsigned __int128)((__int128)R * R * ll))
            return 0;
        t = (qx * dx + qy * dy) * 65536 / ll;
        t = t < 0 ? 0 : t > 65536 ? 65536 : t;
    }
    qx -= dx * t >> 16;
    qy -= dy * t >> 16;
    d2 = qx * qx + qy * qy;
    if (d2 >= R * R)
        return 0;
    if (r >= 128 && d2 <= (r - 128) * (i64)(r - 128))
        return 256;                    /* wholly inside: no root needed */
    d = (int32_t)fx_sqrt((uint64_t)d2);
    c = r + 128 - d;
    c = c > 2 * r ? 2 * r : c;         /* a stroke thinner than a pixel covers only its width */
    return clampi(c, 0, 256);
}

struct line {
    int32_t ax, ay, bx, by, r;
    uint32_t rgb, a;
};

/* A row of a stroke visits only the pixels where the row crosses the
   stroke's reach from its line (stroke's first test), a pixel wider each
   side: a long slanting stroke's box is mostly empty. */
static void line_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct line *l = arg;
    int32_t lo = (l->ax < l->bx ? l->ax : l->bx) - l->r - 256, hi = (l->ax > l->bx ? l->ax : l->bx) + l->r + 256;
    int xa = clampi(lo >> 8, 0, fr_w), xb = clampi(hi >> 8, 0, fr_w);
    i64 dx = (i64)l->bx - l->ax, dy = (i64)l->by - l->ay;
    i64 reach = dy ? ((i64)l->r + 128) * ((i64)fx_sqrt((uint64_t)(dx * dx + dy * dy)) + 1) : 0;   /* the reach times the length, or over */

    for (int y = y0; y < y1; y++) {
        uint32_t *row = px + y * fr_w;
        int x0 = xa, x1 = xb;
        if (dy) {
            i64 q = ((i64)y * 256 + 128 - l->ay) * dx, e0 = (q - reach) / dy, e1 = (q + reach) / dy, t;
            if (e0 > e1)
                t = e0, e0 = e1, e1 = t;
            e0 = (((i64)l->ax + e0) >> 8) - 1, e1 = (((i64)l->ax + e1) >> 8) + 2;
            x0 = e0 > xa ? (int)(e0 < xb ? e0 : xb) : xa;
            x1 = e1 < xb ? (int)(e1 > xa ? e1 : xa) : xb;
        }
        for (int x = x0; x < x1; x++) {
            int32_t c = stroke(l->ax, l->ay, l->bx, l->by, l->r, x * 256 + 128, y * 256 + 128);
            if (c)
                put(row + x, l->rgb, l->a * (uint32_t)c >> 8);
        }
    }
}

void ink_line(int x0, int y0, int x1, int y1, int width, uint32_t rgb, int a)
{
    struct line *l;
    i64 ax = (i64)x0 * sc, ay = (i64)y0 * sc, bx = (i64)x1 * sc, by = (i64)y1 * sc, r = (i64)width * sc / 2;
    i64 lo = (ay < by ? ay : by) - r - 256, hi = (ay > by ? ay : by) + r + 256;

    if (a <= 0 || width <= 0 || lo >= (i64)fr_h * 256 || hi <= 0)
        return;
    if (ax < -(1 << 22) || ax > 1 << 22 || bx < -(1 << 22) || bx > 1 << 22 || ay < -(1 << 22) || ay > 1 << 22
        || by < -(1 << 22) || by > 1 << 22)
        return;                        /* far off the frame */
    l = keep(line_job, (int)(lo >> 8), (int)(hi >> 8) + 1, sizeof *l);
    if (l)
        *l = (struct line){ (int32_t)ax, (int32_t)ay, (int32_t)bx, (int32_t)by, (int32_t)r, rgb,
                            (uint32_t)(a > 256 ? 256 : a) }, kept();
}

void ink_dot(int x, int y, int width, uint32_t rgb, int a)
{
    ink_line(x, y, x, y, width, rgb, a);
}

/* ---- words */

/* A letter's strokes, in its cells (x and y of 5 by 7): each pixel of the
   font joined to the one right of it and the one below; to one
   diagonally beside it where neither pixel between them is set, so that
   a curve is a curve; and a pixel joined to none, a dot. */
#define STROKES 40
static int strokes(const uint8_t *g, int8_t (*s)[4])
{
    int n = 0;
    uint8_t joined[7] = { 0 };
#define AT(c, r) ((unsigned)(c) < 5 && (unsigned)(r) < 7 && (g[r] >> (4 - (c)) & 1))
#define JOIN(c0, r0, c1, r1)                                                                                      \
    do {                                                                                                           \
        if (n < STROKES)                                                                                           \
            s[n][0] = (int8_t)(c0), s[n][1] = (int8_t)(r0), s[n][2] = (int8_t)(c1), s[n++][3] = (int8_t)(r1);       \
        joined[r0] |= (uint8_t)(1 << (c0)), joined[r1] |= (uint8_t)(1 << (c1));                                    \
    } while (0)
    for (int r = 0; r < 7; r++)
        for (int c = 0; c < 5; c++) {
            if (!AT(c, r))
                continue;
            if (AT(c + 1, r))
                JOIN(c, r, c + 1, r);
            if (AT(c, r + 1))
                JOIN(c, r, c, r + 1);
            if (AT(c + 1, r + 1) && !AT(c + 1, r) && !AT(c, r + 1))
                JOIN(c, r, c + 1, r + 1);
            if (AT(c - 1, r + 1) && !AT(c - 1, r) && !AT(c, r + 1))
                JOIN(c, r, c - 1, r + 1);
        }
    for (int r = 0; r < 7; r++)
        for (int c = 0; c < 5; c++)
            if (AT(c, r) && !(joined[r] >> c & 1) && n < STROKES)
                s[n][0] = s[n][2] = (int8_t)c, s[n][1] = s[n][3] = (int8_t)r, n++;
#undef AT
#undef JOIN
    return n;
}

struct words {
    int32_t x, y, cell, shadow;        /* Q8 pixels: the first letter's corner, a cell, the shadow's offset */
    uint32_t rgb, star, dark;
    uint16_t n;
    char s[];
};

#define GLYPH_W 1024                   /* the widest letter drawn, in pixels */

static void words_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct words *w = arg;
    int32_t cell = w->cell, r = cell / 2, pad = r + 256;
    uint8_t cover[2][GLYPH_W];         /* a row's: the shadow's, and the letter's */

    for (int k = 0; k < w->n; k++) {
        const uint8_t *g = tx_glyph(w->s[k]);
        int8_t s[STROKES][4];
        int n, xa, xb;
        int32_t gx = w->x + k * 6 * cell;
        uint32_t col = w->s[k] == '*' && w->star ? w->star : w->rgb;
        if (!g)
            continue;
        n = strokes(g, s);
        xa = clampi((gx - pad) >> 8, 0, fr_w);
        xb = clampi((gx + 5 * cell + w->shadow + pad) >> 8, 0, fr_w);
        xb = xb > xa + GLYPH_W ? xa + GLYPH_W : xb;
        if (xa >= xb)
            continue;
        for (int y = y0; y < y1; y++) {
            uint32_t *row = px + y * fr_w;
            int32_t cy = y * 256 + 128;
            __builtin_memset(cover, 0, sizeof cover);
            for (int p = 0; p < 2; p++) {
                int32_t o = p ? 0 : w->shadow;
                if (!p && !o)
                    continue;
                for (int i = 0; i < n; i++) {
                    int32_t ax = gx + o + s[i][0] * cell + cell / 2, ay = w->y + o + s[i][1] * cell + cell / 2;
                    int32_t bx = gx + o + s[i][2] * cell + cell / 2, by = w->y + o + s[i][3] * cell + cell / 2;
                    int sx0, sx1;
                    if (cy < (ay < by ? ay : by) - r - 256 || cy > (ay > by ? ay : by) + r + 256)
                        continue;
                    sx0 = clampi(((ax < bx ? ax : bx) - r - 256) >> 8, xa, xb);
                    sx1 = clampi(((ax > bx ? ax : bx) + r + 256) >> 8, xa, xb);
                    for (int x = sx0; x < sx1; x++) {
                        int32_t c = stroke(ax, ay, bx, by, r, x * 256 + 128, cy);
                        uint8_t *q = &cover[p][x - xa];
                        *q = (uint8_t)(c > *q ? (c > 255 ? 255 : c) : *q);
                    }
                }
            }
            for (int x = xa; x < xb; x++) {
                uint32_t a = cover[0][x - xa], b = cover[1][x - xa];
                if (a)
                    put(row + x, w->dark, a + (a >> 7));
                if (b)
                    put(row + x, col, b + (b >> 7));
            }
        }
    }
}

int ink_text(int x, int y, const char *s, int scale, uint32_t rgb)
{
    struct words *w;
    int n = 0;
    i64 cell = (i64)scale * sc, top = (i64)y * sc, sh = (i64)((scale + 1) / 2) * sc;

    while (s[n])
        n++;
    if (!n || scale <= 0 || cell * 6 > 256 * GLYPH_W)
        return x + n * 6 * scale;
    w = keep(words_job, (int)((top - cell) >> 8), (int)((top + 8 * cell + sh) >> 8) + 1,
                 (uint32_t)(sizeof *w + (uint32_t)n));
    if (w) {
        *w = (struct words){ (int32_t)((i64)x * sc), (int32_t)top, (int32_t)cell, (int32_t)sh, rgb, tx_star, tx_shadow,
                             (uint16_t)n };
        __builtin_memcpy(w->s, s, (unsigned)n);
        kept();
    }
    return x + n * 6 * scale;
}

void ink_centre(int cx, int y, const char *s, int scale, uint32_t rgb)
{
    ink_text(cx - tx_width(s, scale) / 2, y, s, scale, rgb);
}

void ink_right(int rx, int y, const char *s, int scale, uint32_t rgb)
{
    ink_text(rx - tx_width(s, scale), y, s, scale, rgb);
}

/* ---- the edges */

struct edges {
    int32_t reach;                     /* Q8 pixels */
    uint32_t rgb, a;
};

static void edges_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct edges *e = arg;
    int32_t R = e->reach;

    for (int y = y0; y < y1; y++) {
        uint32_t *row = px + y * fr_w;
        int32_t ey = y < fr_h / 2 ? y * 256 + 128 : (fr_h - 1 - y) * 256 + 128;
        int band = ey < R;             /* the whole row, or only its ends */
        int xr = clampi((R + 255) >> 8, 0, fr_w);
        for (int x = 0; x < fr_w; x++) {
            int32_t ex, d, a;
            if (!band && x == xr && fr_w - xr > x)
                x = fr_w - xr;
            ex = x < fr_w / 2 ? x * 256 + 128 : (fr_w - 1 - x) * 256 + 128;
            d = ex < ey ? ex : ey;
            if (d >= R)
                continue;
            a = (int32_t)(e->a * (uint32_t)(R - d) / (uint32_t)R);   /* in 32 bits: the amount under 2^12, the reach 2^18 */
            put(row + x, e->rgb, (uint32_t)(a > 256 ? 256 : a));
        }
    }
}

void ink_edges(int reach, uint32_t rgb, int a)
{
    struct edges *e;

    if (a <= 0 || reach <= 0)
        return;
    e = keep(edges_job, 0, fr_h, sizeof *e);
    if (e)
        *e = (struct edges){ (int32_t)((i64)reach * sc), rgb, (uint32_t)a }, kept();
}

/* ---- toward one side */

#define SIDE_GRID 32                   /* its share worked out this many pixels apart, smooth between */
#define SIDE_COLS ((RD_BANDS ? FR_MAX_W : GAME_W) / SIDE_GRID + 2)   /* a one-size picture may be wider than the renderer's */

struct side {
    int32_t reach;                     /* Q8 pixels */
    uint32_t rgb, a;
    int32_t dx, dy;                    /* the way, Q12, of length 4096 */
};

/* the side's share at pixel (x, y), of 256: the cosine to the fourth of
   the way there from the middle, the frame squared off, none past a quarter turn */
static int32_t side_share(const struct side *s, int x, int y)
{
    i64 nx = (i64)(2 * x - fr_w) * 4096 / fr_w, ny = (i64)(2 * y - fr_h) * 4096 / fr_h;
    i64 dot = nx * s->dx + ny * s->dy, n2 = nx * nx + ny * ny;   /* Q24 */
    i64 c2;

    if (dot <= 0 || !n2)
        return 0;
    c2 = (dot >> 6) * (dot >> 6) / n2 >> 4;                      /* the cosine squared, Q8 */
    return (int32_t)(c2 * c2 >> 8);
}

static void side_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct side *s = arg;
    int32_t R = s->reach, top[SIDE_COLS], bot[SIDE_COLS];
    int cols = fr_w / SIDE_GRID + 2, row = -1;

    for (int y = y0; y < y1; y++) {
        uint32_t *line = px + y * fr_w;
        int32_t ey = y < fr_h / 2 ? y * 256 + 128 : (fr_h - 1 - y) * 256 + 128;
        int band = ey < R;             /* the whole row, or only its ends */
        int xr = clampi((R + 255) >> 8, 0, fr_w), j = y / SIDE_GRID, fy = y - j * SIDE_GRID;
        if (j != row) {
            for (int k = 0; k < cols; k++)
                top[k] = side_share(s, k * SIDE_GRID, j * SIDE_GRID), bot[k] = side_share(s, k * SIDE_GRID, (j + 1) * SIDE_GRID);
            row = j;
        }
        for (int x = 0; x < fr_w; x++) {
            int32_t ex, d, w, a;
            int k = x / SIDE_GRID, fx = x - k * SIDE_GRID;
            if (!band && x >= xr && x < fr_w - xr)   /* the row's middle, out of reach */
                x = fr_w - xr, k = x / SIDE_GRID, fx = x - k * SIDE_GRID;
            if (!(top[k] | top[k + 1] | bot[k] | bot[k + 1])) {   /* a cell turned from the side: none of it */
                x = k * SIDE_GRID + SIDE_GRID - 1;
                continue;
            }
            ex = x < fr_w / 2 ? x * 256 + 128 : (fr_w - 1 - x) * 256 + 128;
            d = ex < ey ? ex : ey;
            if (d >= R)
                continue;
            w = ((top[k] * (SIDE_GRID - fx) + top[k + 1] * fx) * (SIDE_GRID - fy) +
                 (bot[k] * (SIDE_GRID - fx) + bot[k + 1] * fx) * fy) / (SIDE_GRID * SIDE_GRID);
            a = (int32_t)((i64)s->a * w >> 8);
            a = (int32_t)((uint32_t)a * (uint32_t)(R - d) / (uint32_t)R);   /* both under 2^16 and 2^18: in 32 bits */
            if (a > 0)
                put(line + x, s->rgb, (uint32_t)(a > 256 ? 256 : a));
        }
    }
}

void ink_side(int reach, uint32_t rgb, int a, int dx, int dy)
{
    struct side *s;
    uint32_t len = fx_sqrt((uint64_t)((i64)dx * dx + (i64)dy * dy));

    if (a <= 0 || reach <= 0 || !len)
        return;
    s = keep(side_job, 0, fr_h, sizeof *s);
    if (s)
        *s = (struct side){ (int32_t)((i64)reach * sc), rgb, (uint32_t)a, (int32_t)((i64)dx * 4096 / len), (int32_t)((i64)dy * 4096 / len) }, kept();
}


/* ---- the finer work: sixteenths of a unit, sc / INK_F of a Q8 pixel each */

static inline int32_t fine(int v) { return (int32_t)((i64)v * sc / INK_F); }   /* to Q8 pixels */

static int far_off(i64 v) { return v < -(1 << 22) || v > 1 << 22; }

void ink_rule(int x0, int y0, int x1, int y1, int width, uint32_t rgb, int a)
{
    struct line *l;
    i64 ax = fine(x0), ay = fine(y0), bx = fine(x1), by = fine(y1), r = fine(width) / 2;
    i64 lo = (ay < by ? ay : by) - r - 256, hi = (ay > by ? ay : by) + r + 256;

    if (a <= 0 || width <= 0 || lo >= (i64)fr_h * 256 || hi <= 0 || far_off(ax) || far_off(bx) || far_off(ay) || far_off(by))
        return;
    r = r < 1 ? 1 : r;
    l = keep(line_job, (int)(lo >> 8), (int)(hi >> 8) + 1, sizeof *l);
    if (l)
        *l = (struct line){ (int32_t)ax, (int32_t)ay, (int32_t)bx, (int32_t)by, (int32_t)r, rgb, (uint32_t)(a > 256 ? 256 : a) }, kept();
}

/* ---- rings: how far each pixel's centre is from the circle, exactly */

struct ring {
    int32_t x, y, r, w;                /* Q8 pixels: the centre, the radius to the stroke's middle, half its width */
    uint32_t rgb, a;
};

static void ring_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct ring *g = arg;
    int32_t out = g->r + g->w, in = g->r - g->w;   /* the outline's outer and inner circles */
    int32_t reach = out + 256, hole = in - 256;     /* the rows' reach, and what is surely inside the hole */
    /* the squared distances a pixel's centre lies between to be wholly
       covered: its share is 256 within out - 128 and, round a hole, past in + 128 */
    i64 solid_out = out >= 128 ? (i64)(out - 128) * (out - 128) : -1, solid_in = in > 0 ? (i64)(in + 128) * (in + 128) : 0;

    for (int y = y0; y < y1; y++) {
        uint32_t *row = px + y * fr_w;
        i64 dy = y * 256 + 128 - g->y, ro = (i64)reach * reach - dy * dy, ri = hole > 0 ? (i64)hole * hole - dy * dy : -1;
        int32_t h;
        int xa, xb, ia = fr_w, ib = fr_w;
        if (ro <= 0)
            continue;
        h = (int32_t)fx_sqrt((uint64_t)ro);
        xa = clampi((g->x - h) >> 8, 0, fr_w), xb = clampi((g->x + h + 255) >> 8, 0, fr_w);
        if (ri > 0) {                  /* the hole: pixels wholly inside it are skipped */
            h = (int32_t)fx_sqrt((uint64_t)ri);
            ia = clampi((g->x - h + 255) >> 8, xa, xb), ib = clampi((g->x + h) >> 8, xa, xb);
        }
        for (int x = xa; x < xb; x++) {
            i64 dx, d2;
            int32_t d, c;
            if (x == ia && ib > ia)
                x = ib;
            if (x >= xb)
                break;
            dx = x * 256 + 128 - g->x;
            d2 = dx * dx + dy * dy;
            if (d2 >= solid_in && d2 <= solid_out) {   /* wholly within the stroke: no root needed */
                put(row + x, g->rgb, g->a);
                continue;
            }
            d = (int32_t)fx_sqrt((uint64_t)d2);
            c = clampi(out + 128 - d, 0, 256) - (in > 0 ? clampi(in + 128 - d, 0, 256) : 0);
            if (c > 0)
                put(row + x, g->rgb, g->a * (uint32_t)c >> 8);
        }
    }
}

void ink_ring(int x, int y, int r, int width, uint32_t rgb, int a)
{
    struct ring *g;
    i64 cx = fine(x), cy = fine(y), R = fine(r), w = fine(width) / 2;

    if (a <= 0 || width <= 0 || r < 0 || far_off(cx) || far_off(cy) || R > 1 << 20)
        return;
    w = w < 1 ? 1 : w;
    g = keep(ring_job, (int)((cy - R - w - 256) >> 8), (int)((cy + R + w + 256) >> 8) + 1, sizeof *g);
    if (g)
        *g = (struct ring){ (int32_t)cx, (int32_t)cy, (int32_t)R, (int32_t)w, rgb, (uint32_t)(a > 256 ? 256 : a) }, kept();
}

/* ---- areas: each pixel's share of a shape, the area of it inside, from
   each edge's signed area laid into a row and summed along it (as font
   rasterizers do). acc[i] gains what edge pieces in this row add to
   pixel i and every pixel right of it; the sum along the row is then the
   shape's share, Q16. Each piece adds exactly its height, so a closed
   shape sums to nothing past its right side. */

/* one edge's piece within a row: from x0 at its top to x1 at its bottom,
   Q8 pixels from the row's left, d its height (Q8, its sign the winding) */
static void cell(int32_t *acc, int32_t x0, int32_t x1, int32_t d)
{
    int32_t D = d * 256, lo = x0 < x1 ? x0 : x1, hi = x0 < x1 ? x1 : x0;
    int i0 = lo >> 8, i1 = (hi + 255) >> 8;

    if (i1 <= i0 + 1) {
        int32_t xm = ((x0 + x1) >> 1) - i0 * 256, p = (int32_t)((i64)D * (256 - xm) >> 8);
        acc[i0] += p, acc[i0 + 1] += D - p;
        return;
    }
    {
        i64 W = hi - lo, f0 = lo - i0 * 256, f1 = hi - (i1 - 1) * 256;
        i64 a0 = (256 - f0) * (256 - f0) * 128 / W, am = f1 * f1 * 128 / W, s = ((i64)65536 << 8) / W;
        i64 a1 = s * (384 - f0) >> 8, given = 0, p;
        p = D * a0 >> 16, acc[i0] += (int32_t)p, given += p;
        if (i1 > i0 + 2) {
            p = D * (a1 - a0) >> 16, acc[i0 + 1] += (int32_t)p, given += p;
            p = D * s >> 16;
            for (int i = i0 + 2; i < i1 - 1; i++)
                acc[i] += (int32_t)p, given += p;
        }
        p = D * am >> 16, acc[i1] += (int32_t)p, given += p;
        acc[i1 - 1] += (int32_t)(D - given);   /* the rest, so the piece adds exactly D */
    }
}

/* every edge's pieces in the row from y (Q8, its top) to y + 256, within
   the W (Q8) from ox; e: x0 y0 x1 y1, Q8 pixels. What lies left of ox is
   laid at ox, which is what it adds to every pixel of the row there. */
static void row_area(int32_t *acc, int32_t ox, int32_t W, const int32_t (*e)[4], int n, int32_t y)
{
    for (int i = 0; i < n; i++) {
        int32_t ax = e[i][0], ay = e[i][1], bx = e[i][2], by = e[i][3], dir = 1, ys, ye, xs, xe;
        if (ay == by)
            continue;
        if (ay > by)
            ax = e[i][2], ay = e[i][3], bx = e[i][0], by = e[i][1], dir = -1;
        if (by <= y || ay >= y + 256)
            continue;
        ys = ay > y ? ay : y, ye = by < y + 256 ? by : y + 256;
        xs = ax + (int32_t)((i64)(bx - ax) * (ys - ay) / (by - ay)) - ox;
        xe = ax + (int32_t)((i64)(bx - ax) * (ye - ay) / (by - ay)) - ox;
        if (xs >= W && xe >= W)
            continue;
        cell(acc, clampi(xs, 0, W), clampi(xe, 0, W), (ye - ys) * dir);
    }
}

/* the cover of every segment of e within r of each pixel's centre, the
   largest, into cover: w pixels of the row cy (Q8) from ox (Q8, whole) */
static void row_stroke(uint8_t *cover, int32_t ox, int w, const int32_t (*e)[4], int n, int32_t r, int32_t cy)
{
    for (int i = 0; i < n; i++) {
        int32_t ax = e[i][0] - ox, ay = e[i][1], bx = e[i][2] - ox, by = e[i][3];
        int sx0, sx1;
        if (cy < (ay < by ? ay : by) - r - 256 || cy > (ay > by ? ay : by) + r + 256)
            continue;
        sx0 = clampi(((ax < bx ? ax : bx) - r - 256) >> 8, 0, w);
        sx1 = clampi(((ax > bx ? ax : bx) + r + 256 + 255) >> 8, 0, w);
        for (int x = sx0; x < sx1; x++) {
            int32_t c = stroke(ax, ay, bx, by, r, x * 256 + 128, cy);
            if (c > cover[x])
                cover[x] = (uint8_t)(c > 255 ? 255 : c);
        }
    }
}

/* ---- paths */

/* a pen: where it is, and where its lines go (a path's points, or a letter's edges) */
struct pen {
    int32_t x, y;                      /* Q8 pixels */
    void (*to)(struct pen *, int32_t, int32_t);
    int n, max;
    int32_t (*e)[4];
};

static int32_t path[INK_PATH][2];      /* Q8 pixels */
static uint16_t starts[INK_PATH / 2];  /* where each contour begins */
static int npath, ncont, drawn;

static void path_to(struct pen *p, int32_t x, int32_t y)
{
    if (npath < INK_PATH)
        path[npath][0] = x, path[npath++][1] = y;
    p->x = x, p->y = y;
}

static struct pen pen = { 0, 0, path_to, 0, 0, 0 };
static void path_point(int32_t x, int32_t y) { path_to(&pen, x, y); }

void ink_move(int x, int y)
{
    if (drawn)
        npath = ncont = drawn = 0;
    if (ncont < INK_PATH / 2)
        starts[ncont++] = (uint16_t)npath;
    path_point(fine(x), fine(y));
}

void ink_to(int x, int y)
{
    if (ncont)
        path_point(fine(x), fine(y));
}

/* a quadratic from p0 through toward c to p1, Q8 pixels, cut into lines within a fifth of a pixel */
static int cuts(int32_t x0, int32_t y0, int32_t cx, int32_t cy, int32_t x1, int32_t y1)
{
    i64 dx = x0 - 2 * (i64)cx + x1, dy = y0 - 2 * (i64)cy + y1;
    uint32_t dev = fx_sqrt((uint64_t)(dx * dx + dy * dy)) / 4;   /* how far the curve strays from its chord */
    int n = (int)fx_sqrt((uint64_t)dev * 4 / 51) + 1;            /* dev / n^2 within 51 / 256 of a pixel */
    return n > 64 ? 64 : n;
}

static void quad_points(struct pen *p, int32_t cx, int32_t cy, int32_t x, int32_t y)
{
    int32_t x0 = p->x, y0 = p->y;
    int n = cuts(x0, y0, cx, cy, x, y);
    for (int i = 1; i <= n; i++) {
        i64 t = (i64)i * 65536 / n, u = 65536 - t;
        p->to(p, (int32_t)((u * u / 65536 * x0 + 2 * (u * t / 65536) * cx + t * t / 65536 * x) / 65536),
           (int32_t)((u * u / 65536 * y0 + 2 * (u * t / 65536) * cy + t * t / 65536 * y) / 65536));
    }
}

void ink_quad(int cx, int cy, int x, int y)
{
    if (ncont)
        quad_points(&pen, fine(cx), fine(cy), fine(x), fine(y));
}

void ink_close(void)
{
    if (ncont && npath > starts[ncont - 1])
        path_point(path[starts[ncont - 1]][0], path[starts[ncont - 1]][1]);
}

/* A shape, kept as a job: edges, filled by their area, stroked r wide
   round, or filled and edged in another colour r round (a letter). */
enum { FILL, STROKE, EDGED };
struct shape {
    int32_t x0, x1;                    /* its columns, whole pixels */
    int32_t r;                         /* a stroke's or an edge's half width, Q8 */
    uint32_t kind, rgb, edge, a, n;
    int32_t e[][4];                    /* edges, Q8 pixels */
};

#define CHUNK 256                      /* a row is done this many pixels at a time, so a job's frame stays small */

static void shape_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct shape *s = arg;
    const int32_t (*e)[4] = (const int32_t (*)[4])s->e;
    int32_t acc[CHUNK + 2];
    uint8_t cover[CHUNK];

    for (int y = y0; y < y1; y++)
        for (int c0 = s->x0; c0 < s->x1; c0 += CHUNK) {
            uint32_t *row = px + y * fr_w + c0;
            int w = s->x1 - c0 < CHUNK ? s->x1 - c0 : CHUNK, sum = 0;
            if (s->kind != FILL) {
                __builtin_memset(cover, 0, sizeof cover);
                row_stroke(cover, c0 * 256, w, e, (int)s->n, s->r, y * 256 + 128);
            }
            if (s->kind != STROKE) {
                __builtin_memset(acc, 0, sizeof acc);
                row_area(acc, c0 * 256, w * 256, e, (int)s->n, y * 256);
            }
            for (int x = 0; x < w; x++) {
                int32_t c = 0, k;
                if (s->kind != STROKE)
                    sum += acc[x], c = (sum < 0 ? -sum : sum) >> 8, c = c > 256 ? 256 : c;
                if (s->kind != FILL && (k = cover[x] + (cover[x] >> 7)) > (s->kind == EDGED ? c : 0))
                    put(row + x, s->kind == EDGED ? s->edge : s->rgb, s->a * (uint32_t)k >> 8);
                if (s->kind != STROKE && c)
                    put(row + x, s->rgb, s->a * (uint32_t)c >> 8);
            }
        }
}

/* edges as a job: the rows and columns they reach, r round them */
static void shape_job_of(const int32_t (*e)[4], int n, uint32_t kind, int32_t r, uint32_t rgb, uint32_t edge, int a)
{
    struct shape *s;
    int32_t lx = 1 << 30, ly = 1 << 30, hx = -(1 << 30), hy = -(1 << 30);
    int x0, x1, y0, y1;

    if (a <= 0 || n <= 0 || sizeof *s + (unsigned)n * 16 > 65535)
        return;
    for (int i = 0; i < n; i++)
        for (int j = 0; j < 4; j += 2) {
            lx = e[i][j] < lx ? e[i][j] : lx, hx = e[i][j] > hx ? e[i][j] : hx;
            ly = e[i][j + 1] < ly ? e[i][j + 1] : ly, hy = e[i][j + 1] > hy ? e[i][j + 1] : hy;
        }
    if (far_off(lx) || far_off(hx) || far_off(ly) || far_off(hy))
        return;
    x0 = clampi((lx - r - 256) >> 8, 0, fr_w), x1 = clampi((hx + r + 256 + 255) >> 8, 0, fr_w);
    y0 = clampi((ly - r - 256) >> 8, 0, fr_h), y1 = clampi((hy + r + 256 + 255) >> 8, 0, fr_h);
    if (x0 >= x1 || y0 >= y1)
        return;
    s = keep(shape_job, y0, y1, (uint32_t)(sizeof *s + (unsigned)n * 16));
    if (!s)
        return;
    *s = (struct shape){ x0, x1, r, kind, rgb, edge, (uint32_t)(a > 256 ? 256 : a), (uint32_t)n };
    __builtin_memcpy(s->e, e, (unsigned)n * 16);
    kept();
}

/* the path's edges: a fill closes each contour, a stroke follows it as drawn (a contour of one point, a dot) */
static int32_t edges_buf[INK_PATH + INK_PATH / 2][4];

static void shape(uint32_t kind, int32_t r, uint32_t rgb, int a)
{
    int n = 0;

    drawn = 1;
    for (int c = 0; c < ncont; c++) {
        int a0 = starts[c], b0 = c + 1 < ncont ? starts[c + 1] : npath;
        for (int i = a0; i < b0; i++) {
            int j = i + 1;
            if (j == b0) {
                if (kind == STROKE ? b0 - a0 != 1 : b0 - a0 < 2)
                    continue;
                j = kind == STROKE ? i : a0;
            }
            edges_buf[n][0] = path[i][0], edges_buf[n][1] = path[i][1];
            edges_buf[n][2] = path[j][0], edges_buf[n++][3] = path[j][1];
        }
    }
    shape_job_of((const int32_t (*)[4])edges_buf, n, kind, r, rgb, 0, a);
}

void ink_fill(uint32_t rgb, int a) { shape(FILL, 0, rgb, a); }

void ink_stroke(int width, uint32_t rgb, int a)
{
    int32_t r = fine(width) / 2;
    shape(STROKE, r < 1 ? 1 : r, rgb, a);
}

/* ---- the outline font's words */

#ifdef RD_INK_FONT
#include RD_INK_FONT                    /* the game's own (game.h) */
#else
#include "ink-font.h"
#endif

int ink_track, ink_slant, ink_wide = 256, ink_halo_w;
uint32_t ink_halo;

static const struct ink_face first = { INK_GRID, INK_CAP, ink_glyph_at, ink_glyph };
static const struct ink_face *face = &first;

void ink_use(const struct ink_face *f) { face = f ? f : &first; }

/* the next letter of s, UTF-8, as the font's glyph: ASCII's from 0, INK_EXTRA's after; a space for any other */
static int next_glyph(const char **s)
{
    static const uint16_t extra[] = { 0xb7, 0x2014, 0x2013, 0x2019, 0xd7, 0x2026 };
    const uint8_t *p = (const uint8_t *)*s;
    uint32_t c = *p++;
    if (c >= 0xc0) {
        int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1;
        c &= 0x3fu >> more;
        while (more-- && (*p & 0xc0) == 0x80)
            c = c << 6 | (*p++ & 0x3f);
    }
    *s = (const char *)p;
    if (c >= 32 && c < 127)
        return (int)c - 32;
    for (int i = 0; i < 6; i++)
        if (c == extra[i])
            return 95 + i;
    return 0;
}

static int wide_of(void) { return ink_wide < 16 ? 16 : ink_wide > 1024 ? 1024 : ink_wide; }   /* a sixteenth to four times */

static int advance_of(int g) { return (uint8_t)face->glyph[face->at[g]] | (uint8_t)face->glyph[face->at[g] + 1] << 8; }

int ink_words_w(const char *s, int size)
{
    i64 w = 0;
    int n = 0;
    while (*s)
        w += advance_of(next_glyph(&s)), n++;
    return (int)(w * face->grid * size * wide_of() / (face->cap * 256)) + (n > 1 ? (n - 1) * ink_track : 0);
}

/* a letter's lines, as edges from where the pen was */
static void edge_to(struct pen *p, int32_t x, int32_t y)
{
    if (p->n < p->max)
        p->e[p->n][0] = p->x, p->e[p->n][1] = p->y, p->e[p->n][2] = x, p->e[p->n++][3] = y;
    p->x = x, p->y = y;
}

/* glyph g's outline at (ox, oy), Q8 pixels; k, font units to Q8 pixels,
   Q16; wide, x per x of 256; slant, x per y of 256: its curves cut into
   lines, its edges into e */
static int outline(int g, int32_t ox, int32_t oy, int32_t k, int32_t wide, int32_t slant, int32_t (*e)[4], int max)
{
    const signed char *p = face->glyph + face->at[g] + 2;
    i64 grid = face->grid;
    int nc = (uint8_t)*p++;
    struct pen pn = { 0, 0, edge_to, 0, max, e };
#define FX(X, Y) (ox + (int32_t)(((i64)(X) * grid * wide + (i64)(Y) * grid * slant) * k >> 24))
#define FY(Y) (oy - (int32_t)((i64)(Y) * grid * k >> 16))
    for (int c = 0; c < nc; c++) {
        int n = (uint8_t)*p++;
        const uint8_t *on = (const uint8_t *)p;
        int x, y, cx = 0, cy = 0, off = 0;
        int32_t fx0, fy0;
        p += (n + 7) / 8;
        x = (int16_t)(uint16_t)((uint8_t)p[0] | (uint8_t)p[1] << 8), y = (int16_t)(uint16_t)((uint8_t)p[2] | (uint8_t)p[3] << 8);
        p += 4;
        fx0 = pn.x = FX(x, y), fy0 = pn.y = FY(y);
        for (int i = 1; i < n; i++) {
            int nx = x + p[0], ny = y + p[1], isOn = on[i >> 3] >> (i & 7) & 1;
            p += 2;
            if (isOn) {
                if (off)
                    quad_points(&pn, FX(cx, cy), FY(cy), FX(nx, ny), FY(ny)), off = 0;
                else
                    edge_to(&pn, FX(nx, ny), FY(ny));
            } else {
                if (off) {             /* two off the curve: the point between them is on it */
                    int mx = (cx + nx) / 2, my = (cy + ny) / 2;
                    quad_points(&pn, FX(cx, cy), FY(cy), FX(mx, my), FY(my));
                }
                cx = nx, cy = ny, off = 1;
            }
            x = nx, y = ny;
        }
        if (off)                       /* back to the start */
            quad_points(&pn, FX(cx, cy), FY(cy), fx0, fy0);
        else
            edge_to(&pn, fx0, fy0);
    }
#undef FX
#undef FY
    return pn.n;
}

/* Each letter is a shape of its own, its outline cut into lines here, as
   it is asked for, and kept with its job. */
int ink_words(int x, int y, const char *s, int size, uint32_t rgb, int a)
{
    int after = x + ink_words_w(s, size);
    i64 k = (i64)fine(size) * 65536 / face->cap, em = k * 1000 >> 16, r = ink_halo_w > 0 ? fine(ink_halo_w) : 0;
    i64 gx = fine(x), base = fine(y), track = fine(ink_track);
    int wide = wide_of();

    if (size <= 0 || a <= 0 || em > 1 << 18 || far_off(gx) || far_off(base))
        return after;
    if (base + em / 2 + r + 256 < 0 || base - em * 11 / 10 - r - 256 > (i64)fr_h * 256)
        return after;                  /* above or below the frame */
    while (*s) {
        int g = next_glyph(&s), n;
        i64 adv = (i64)advance_of(g) * face->grid * k * wide >> 24;
        if (g && gx + adv + em / 2 + r > 0 && gx - em / 2 - r < (i64)fr_w * 256) {
            n = outline(g, (int32_t)gx, (int32_t)base, (int32_t)k, wide, ink_slant, edges_buf, INK_PATH);
            shape_job_of((const int32_t (*)[4])edges_buf, n, r ? EDGED : FILL, (int32_t)r, rgb, ink_halo, a);
        }
        gx += adv + track;
    }
    return after;
}

void ink_words_centre(int cx, int y, const char *s, int size, uint32_t rgb, int a)
{
    ink_words(cx - ink_words_w(s, size) / 2, y, s, size, rgb, a);
}

void ink_words_right(int rx, int y, const char *s, int size, uint32_t rgb, int a)
{
    ink_words(rx - ink_words_w(s, size), y, s, size, rgb, a);
}
