/* fix.h: the units and the integer math every piece of the place shares.

   The rules:
   - No floating point anywhere: the same input gives the same pixels
     from gcc for Linux and clang for Windows. Products that can pass 31 bits go through int64_t.
     Signed right shifts are arithmetic on every compiler we build with.
   - Distances are Q12 metres: FX_M (4096) is one metre. int32_t holds
     +-512 km, so a region of a few kilometres has room for differences and
     sums, but not for squares: square in int64_t.
   - The world's axes: x east, y up, z north. Heading 0 looks along +z and
     grows clockwise seen from above, towards +x.
   - Angles are 1/65536 of a turn, in a uint32_t whose low 16 bits count.
   - Sines and cosines are Q14 (16384 is one), within 0.002 of the truth.
   - A camera's angles may be finer: 1/256 of a unit, 24 bits a turn
     (fx_sin8, fx_angle_fine8, view.h's vw_set_fine), so that a slow turn
     moves the picture a little every frame, never a unit at once.
   - Light, fog and levels along a ramp are 0 .. 255.
   - Random numbers come from fx_hash of positions or counters, never from
     state, so whatever is generated is the same whenever it is asked for. */

#ifndef FIX_H
#define FIX_H

#include <stdint.h>

typedef int64_t i64;

#define FX_M   4096            /* one metre, Q12 */
#define FX_ONE 16384           /* one, Q14 */

int32_t  fx_sin(uint32_t a);            /* Q14 */
int32_t  fx_cos(uint32_t a);            /* Q14 */
int32_t  fx_sin8(uint32_t a);           /* Q14, a in 1/256 of a unit: between fx_sin's entries */
/* a's sine and cosine, each Q14 to the nearest unit, where fx_sin is
   within 0.002 (33 units): for what must meet what was placed by another
   turn, as parts of a ring do (render/model.h's seams). A quarter turn's
   are exactly 0 and 16384. Some 40 multiplies; nothing kept. */
void     fx_turn(uint32_t a, int32_t *s, int32_t *c);
int32_t  fx_sin22(uint32_t a);          /* the same in Q22 */
uint32_t fx_sqrt(uint64_t v);           /* floor of the square root */
/* The angle of (x, y), from +x toward +y, in 1/256 of a unit (24 bits a
   turn, as fx_sin8 takes it), within 1 of them; 0 for (0, 0). |each| <
   2^62. Turned to the heading of a direction (dx, dz), as view.h's: the
   heading is fx_atan2_8(dx, dz). By CORDIC: shifts and adds, 31 rounds. */
uint32_t fx_atan2_8(i64 y, i64 x);
uint32_t fx_hash(uint32_t x, uint32_t y);
int32_t  fx_len(i64 x, i64 y, i64 z);   /* length within 9%, no root; |each| < 2^31 */

/* fx_len itself (fix.c's calls it): sorted magnitudes a >= b >= c, a +
   5/16 b + 9/32 c is within 9% of the true length, either way, which is
   all fog and level of detail need. Inline where a hot loop asks it, as
   every corner's fog does (render/draw.c's dr_fog). */
static inline __attribute__((always_inline)) int32_t fx_len_inline(i64 x, i64 y, i64 z)
{
    i64 t;

    x = x < 0 ? -x : x;
    y = y < 0 ? -y : y;
    z = z < 0 ? -z : z;
    if (x < y) { t = x; x = y; y = t; }
    if (y < z) { t = y; y = z; z = t; }
    if (x < y) { t = x; x = y; y = t; }
    t = x + (y * 5 >> 4) + (z * 9 >> 5);
    return (int32_t)(t > 0x7fffffff ? 0x7fffffff : t);
}
/* k of n, smooth at both ends: 0 .. 65536 (Q16). An ease in 256ths moves
   a slow thing in steps at its slow ends, where it changes by less than
   one a frame, and it is seen to step. */
static inline int32_t fx_ease(i64 k, i64 n)
{
    i64 f;

    if (k <= 0 || n <= 0)
        return 0;
    if (k >= n)
        return 65536;
    f = k * 65536 / n;
    return (int32_t)(f * f * (3 * 65536 - 2 * f) >> 32);
}
uint32_t fx_angle(i64 x, i64 z);        /* the heading of (x, z), 0 .. 65535; |each| < 2^40 */
uint32_t fx_angle_fine(i64 x, i64 z);   /* the same to within 1, for an eye's heading (fix.c) */
uint32_t fx_angle_fine8(i64 x, i64 z);  /* the same in 1/256 of a unit, 0 .. 2^24 - 1, for a camera's (view.h) */
static inline int32_t fx_tilt8(i64 y, i64 h)   /* a pitch so: of (y, h), h > 0, signed, in 1/256 of a unit */
{
    return (int32_t)(fx_angle_fine8(y, h) << 8) >> 8;
}

#endif
