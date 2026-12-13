/* render/ink.c: a sized game's HUD, smooth at any size (ink.h). Each shape
   is kept as a job of the bands' last stage (frame.h) and drawn a band at
   a time over the finished picture. Lengths are Q8 of a pixel; a pixel's
   share of a shape is how much of it the shape covers: exactly, for a
   box's edges; for a stroke, by how far its centre is from the stroke's
   middle, over a pixel's width. */

#include "game.h"
#include "frame.h"
#include "text.h"
#include "ink.h"
#include "../base/fix.h"

#if !RD_BANDS
#error "ink.c lays a HUD over a sized picture (floplib.h's GAME_MAX_W): a game of one size draws with text.h"
#endif

int ink_w = GAME_W, ink_h = GAME_H;
static int32_t sc = 256;               /* a unit, Q8 pixels */

void ink_begin(void)
{
    int32_t a = (int32_t)((i64)fr_w * 256 / GAME_W), b = (int32_t)((i64)fr_h * 256 / GAME_H);

    sc = a < b ? a : b;
    sc = sc < 64 ? 64 : sc;
    ink_w = (int)((i64)fr_w * 256 / sc);
    ink_h = (int)((i64)fr_h * 256 / sc);
}

static inline int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

/* rgb over pixel q, a of 256 */
static inline void put(uint32_t *q, uint32_t rgb, uint32_t a)
{
    uint32_t o = *q;
    *q = (((o & 0xff00ffu) * (256 - a) + (rgb & 0xff00ffu) * a) >> 8 & 0xff00ffu)
         | (((o & 0xff00u) * (256 - a) + (rgb & 0xff00u) * a) >> 8 & 0xff00u);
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
    b = fr_defer(box_job, (int)(Y0 >> 8), (int)((Y1 + 255) >> 8), sizeof *b);
    if (b)
        *b = (struct box){ (int32_t)X0, (int32_t)Y0, (int32_t)X1, (int32_t)Y1, rgb, (uint32_t)(a > 256 ? 256 : a) };
}

/* ---- strokes: a segment with round ends, r its half width */

/* How much of the pixel centred at (cx, cy) the stroke from (ax, ay) to
   (bx, by) covers, of 256. */
static inline int32_t stroke(int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t r, int32_t cx, int32_t cy)
{
    i64 dx = bx - ax, dy = by - ay, qx = cx - ax, qy = cy - ay, ll = dx * dx + dy * dy, t = 0;
    int32_t d, c;

    if (ll) {
        t = (qx * dx + qy * dy) * 65536 / ll;
        t = t < 0 ? 0 : t > 65536 ? 65536 : t;
    }
    qx -= dx * t >> 16;
    qy -= dy * t >> 16;
    d = (int32_t)fx_sqrt((uint64_t)(qx * qx + qy * qy));
    c = r + 128 - d;
    c = c > 2 * r ? 2 * r : c;         /* a stroke thinner than a pixel covers only its width */
    return clampi(c, 0, 256);
}

struct line {
    int32_t ax, ay, bx, by, r;
    uint32_t rgb, a;
};

static void line_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct line *l = arg;
    int32_t lo = (l->ax < l->bx ? l->ax : l->bx) - l->r - 256, hi = (l->ax > l->bx ? l->ax : l->bx) + l->r + 256;
    int xa = clampi(lo >> 8, 0, fr_w), xb = clampi(hi >> 8, 0, fr_w);

    for (int y = y0; y < y1; y++) {
        uint32_t *row = px + y * fr_w;
        for (int x = xa; x < xb; x++) {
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
    l = fr_defer(line_job, (int)(lo >> 8), (int)(hi >> 8) + 1, sizeof *l);
    if (l)
        *l = (struct line){ (int32_t)ax, (int32_t)ay, (int32_t)bx, (int32_t)by, (int32_t)r, rgb,
                            (uint32_t)(a > 256 ? 256 : a) };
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
    w = fr_defer(words_job, (int)((top - cell) >> 8), (int)((top + 8 * cell + sh) >> 8) + 1,
                 (uint32_t)(sizeof *w + (uint32_t)n));
    if (w) {
        *w = (struct words){ (int32_t)((i64)x * sc), (int32_t)top, (int32_t)cell, (int32_t)sh, rgb, tx_star, tx_shadow,
                             (uint16_t)n };
        __builtin_memcpy(w->s, s, (unsigned)n);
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
            a = (int32_t)((i64)e->a * (R - d) / R);
            put(row + x, e->rgb, (uint32_t)(a > 256 ? 256 : a));
        }
    }
}

void ink_edges(int reach, uint32_t rgb, int a)
{
    struct edges *e;

    if (a <= 0 || reach <= 0)
        return;
    e = fr_defer(edges_job, 0, fr_h, sizeof *e);
    if (e)
        *e = (struct edges){ (int32_t)((i64)reach * sc), rgb, (uint32_t)a };
}
