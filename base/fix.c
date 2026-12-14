/* fix.c: the shared integer math (fix.h). */

#include "fix.h"

/* Bhaskara's approximation: 16p / (5 * 2048^2 - 4p) with
   p = t (2048 - t) over the half turn t in 0 .. 2048. It takes only
   2048 values, worked out once and then looked up: a division a call
   was the most of what a steel flower's petals cost in a garden of them. */
int32_t fx_sin(uint32_t a)
{
    static int16_t sine[4096];
    static int made;
    uint32_t t;

    if (!made) {
        for (t = 0; t < 2048; t++) {
            i64 p = (i64)t * (2048 - t);
            sine[t] = (int16_t)((p << 18) / (5 * 2048 * 2048 - 4 * p));
            sine[t + 2048] = -sine[t];
        }
        made = 1;
    }
    return sine[(a & 0xffff) >> 4];
}

int32_t fx_cos(uint32_t a)
{
    return fx_sin(a + 0x4000);
}

/* fx_turn: the series for sine and cosine in Q30, over an eighth of a
   turn at most (x <= pi/4, so the terms after x^9 / 9! and x^10 / 10! are
   below 2^-30), and the rest of the turn by its symmetries. */
void fx_turn(uint32_t a, int32_t *s, int32_t *c)
{
    uint32_t q = (a & 0xffff) >> 14, t = a & 0x3fff, u = t > 0x2000 ? 0x4000 - t : t;
    i64 x = (i64)u * 6746518852ll >> 16, x2 = x * x >> 30, sn = x, cs = 1ll << 30, ts = x, tc = 1ll << 30;   /* 2 pi, Q30 */
    int32_t si, co, k;

    for (k = 1; k <= 5; k++) {
        ts = -(ts * x2 >> 30) / ((2 * k) * (2 * k + 1));
        tc = -(tc * x2 >> 30) / ((2 * k - 1) * (2 * k));
        sn += ts, cs += tc;
    }
    si = (int32_t)((sn + (1 << 15)) >> 16), co = (int32_t)((cs + (1 << 15)) >> 16);
    if (t > 0x2000)                    /* past an eighth: the other's */
        k = si, si = co, co = k;
    switch (q) {
    case 0:  *s = si, *c = co; break;
    case 1:  *s = co, *c = -si; break;
    case 2:  *s = -si, *c = -co; break;
    default: *s = -co, *c = si; break;
    }
}

/* fx_sin between its table's entries, a in 1/256 of a unit: the table
   steps every 16 units (1/4096 of a turn, over half a pixel across the
   picture), so a camera turned slowly by fx_sin stood still for frames
   and then jumped: things on the picture visibly moved in steps. */
int32_t fx_sin8(uint32_t a)
{
    uint32_t u = a >> 8 & 0xfff0;
    int32_t s0 = fx_sin(u), s1 = fx_sin(u + 16);

    return s0 + ((s1 - s0) * (int32_t)(a & 0xfff) >> 12);
}

/* The same in Q22, for the view's own turn (view.h's vw_cam): in Q14 it
   is rounded afresh every frame of a turn, and every edge a turn carries
   over a pixel's centre went over, back and over again (a city's
   blinks). Between the entries it is straight, so it moves smoothly. */
int32_t fx_sin22(uint32_t a)
{
    uint32_t u = a >> 8 & 0xfff0;
    int32_t s0 = fx_sin(u), s1 = fx_sin(u + 16);

    return s0 * 256 + ((s1 - s0) * (int32_t)(a & 0xfff) >> 4);
}

/* atan(2^-i) in 1/2^32 of a turn: the steps CORDIC turns by, eight bits
   finer than the answer so that their roundings do not add up to one */
static const uint32_t atan_step[31] = {
    536870912u, 316933406u, 167458907u, 85004756u, 42667331u, 21354465u, 10679838u, 5340245u,
    2670163u, 1335087u, 667544u, 333772u, 166886u, 83443u, 41722u, 20861u,
    10430u, 5215u, 2608u, 1304u, 652u, 326u, 163u, 81u,
    41u, 20u, 10u, 5u, 3u, 1u, 1u,
};

uint32_t fx_atan2_8(i64 y, i64 x)
{
    /* (x, y) turned onto +x by ever smaller known angles, each a shift and
       an add, the angle the sum of the turns; first onto the right half,
       and scaled to about 2^40 so that the shifts lose nothing that
       counts. */
    uint32_t a = 0;
    i64 m;

    if (x == 0 && y == 0)
        return 0;
    if (x < 0)
        x = -x, y = -y, a = 0x80000000u;
    m = x > (y < 0 ? -y : y) ? x : (y < 0 ? -y : y);
    while (m < (i64)1 << 39)
        x *= 2, y *= 2, m *= 2;
    while (m >= (i64)1 << 41)
        x >>= 1, y >>= 1, m >>= 1;
    for (int i = 0; i < 31; i++) {
        i64 nx;
        if (y > 0)
            nx = x + (y >> i), y -= x >> i, a += atan_step[i];
        else
            nx = x - (y >> i), y += x >> i, a -= atan_step[i];
        x = nx;
    }
    return (a + 128) >> 8;
}

uint32_t fx_sqrt(uint64_t v)
{
    /* Newton's, on integers, from a power of two above the root, which it
       comes down to the root from, rounded down: about five rounds where
       finding it a bit at a time took thirty-two, the same root for every
       value (200 million values compared), and a fifth of
       making a world was square roots. */
    uint64_t x, y;

    if (v < 2)
        return (uint32_t)v;
#ifdef __wasm__
    /* In WebAssembly, where a 64-bit division is slow and f64.sqrt is the
       standard's, correctly rounded: from its root of v as a double, within
       one of the true one, a step either way gives the very root rounded
       down that Newton's does (tests/web holds them alike). */
    x = (uint64_t)__builtin_sqrt((double)v);
    if (x > 0xffffffffu)
        x = 0xffffffffu;
    while (x * x > v)
        x--;
    while (x < 0xffffffffu && (x + 1) * (x + 1) <= v)
        x++;
    return (uint32_t)x;
#endif
    x = (uint64_t)1 << ((65 - __builtin_clzll(v)) / 2);
    for (;;) {
        y = (x + v / x) >> 1;
        if (y >= x)
            return (uint32_t)x;
        x = y;
    }
}

uint32_t fx_hash(uint32_t x, uint32_t y)
{
    uint32_t h = x * 0x9e3779b1u ^ y * 0x85ebca77u;
    h = (h ^ h >> 15) * 0x2c1b3c6du;
    h = (h ^ h >> 12) * 0x297a2d39u;
    return h ^ h >> 15;
}

int32_t fx_len(i64 x, i64 y, i64 z)
{
    return fx_len_inline(x, y, z);
}

/* The heading of (x, z), found by halving: from the half turn it lies in,
   step towards it, each step half the last, by which side of the heading
   so far it is on. Within 32 of the truth, from fx_sin's own error. */
uint32_t fx_angle(i64 x, i64 z)
{
    /* The first two decisions test only the axes. A zero cross
       takes the lower angle, just as it does in the remaining steps. */
    uint32_t axis = (z < 0 ? x >= 0 : x > 0) ? 0x4000 : 0xc000;
    uint32_t a = axis + ((axis == 0x4000 ? z < 0 : z > 0) ? 0x2000 : 0u - 0x2000), step;

    for (step = 0x1000; step >= 16; step >>= 1)
        a += x * fx_cos(a) - z * fx_sin(a) > 0 ? step : 0u - step;
    /* The last four steps begin at a table boundary. Moving up by
       eight stays in the same bin for all four. Moving down puts the
       remaining three in the bin immediately below. */
    if (x * fx_cos(a) - z * fx_sin(a) > 0)
        a += 15;
    else if (x * fx_cos(a - 16) - z * fx_sin(a - 16) > 0)
        a -= 1;
    else
        a -= 15;
    return a & 0xffff;
}

/* fx_angle to the nearest 1/65536 of a turn, for where an eye looks: its
   heading, and what is left of the angle from there, the cross over the
   dot of the two (small enough to be its own tangent). fx_angle's last
   steps fall within fx_sin's own error, so as a scene's eye glided a
   centimetre a tick towards an aim far off, its heading went back and
   forth by 16 (half a pixel) on alternate ticks, and the whole picture
   with it; measured from either of those two, the
   heading is the same to within one. */
static uint32_t angle_fine(i64 x, i64 z, i64 per)
{
    uint32_t a;
    i64 s, c, cross, dot, d;

    while (x >= (i64)1 << 31 || x <= -((i64)1 << 31) || z >= (i64)1 << 31 || z <= -((i64)1 << 31))
        x /= 2, z /= 2;
    /* The sine table rounds down to multiples of 16. The residual below
       is relative to that sampled angle, including on the last step into
       the player's exact view at the end of a camera move. */
    a = fx_angle(x, z) & ~15u;
    s = fx_sin(a), c = fx_cos(a);
    cross = x * c - z * s;
    dot = x * s + z * c;
    if (dot <= 0)
        return a * (uint32_t)per;
    d = cross * 10430 * per;           /* 65536 / 2 pi: radians to turns; what is left is within 48 units,
                                          a two-hundredth of the length, so this is under 2^60 */
    d = (d >= 0 ? d + dot / 2 : d - dot / 2) / dot;
    return a * (uint32_t)per + (uint32_t)d;
}

uint32_t fx_angle_fine(i64 x, i64 z)
{
    return angle_fine(x, z, 1) & 0xffff;
}

/* The same in 1/256 of a unit, for a camera: aimed at a point that moves
   slowly, its heading moves a little every frame, not a unit at once. */
uint32_t fx_angle_fine8(i64 x, i64 z)
{
    return angle_fine(x, z, 256) & 0xffffff;
}
