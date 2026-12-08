/* sound/place.c: a sound placed in 3D (place.h says what each number is). */

#include "../floplib.h"
#include "../base/fix.h"
#include "place.h"

#define SP_SOUND  343                  /* m/s */
#define SP_SPAN   12                   /* a hard side is 12/16 of the way to one ear */

static int32_t clamp32(i64 v, i64 lo, i64 hi) { return (int32_t)(v < lo ? lo : v > hi ? hi : v); }

void sp_pan(int32_t side, int32_t gain[2])
{
    /* a quarter turn of equal power, the middle 4096 a side (cos and sin of an eighth times the root of 2) */
    uint32_t a = (uint32_t)(clamp32((i64)side * SP_SPAN / 16, -FX_ONE, FX_ONE) + FX_ONE) / 2;   /* 0 .. 16384: a quarter turn */
    gain[0] = (int32_t)((i64)fx_cos(a) * 5793 >> 14);   /* Q14 x Q12 root 2 (5793) >> 14: Q12 */
    gain[1] = (int32_t)((i64)fx_sin(a) * 5793 >> 14);
}

/* a one-pole's step for a corner at hz: 1 - e^-w, w = 2 pi hz / rate, near enough in integers */
static int32_t step_of(i64 hz)
{
    i64 w = hz * 411775 / FLOP_RATE;   /* 2 pi in Q16 is 411775 */
    i64 d = 65536 + w / 2 + w * w / (6 * 65536);
    return clamp32(w * 65536 / d, 1, 65536);
}

void sp_hear(const struct sp_ear *e, const int32_t p[3], const int32_t v[3], int32_t near, struct sp_heard *o)
{
    i64 d[3], dist, u[3], side, ahead, rear, g, hz, close, num, den;

    for (int k = 0; k < 3; k++)
        d[k] = (i64)p[k] - e->p[k];
    dist = (i64)fx_sqrt((uint64_t)(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
    if (near < FX_M)
        near = FX_M;
    o->dist = clamp32(dist, 0, 0x7fffffff);
    o->ticks = (int32_t)(dist * FLOP_HZ / ((i64)SP_SOUND * FX_M));
    if (dist < FX_M / 4) {             /* at the ear: in the middle, as it is */
        o->gain[0] = o->gain[1] = 4096;
        o->cut = 65536, o->pitch = 65536;
        return;
    }
    for (int k = 0; k < 3; k++)
        u[k] = d[k] * FX_ONE / dist;   /* toward it, Q14 */
    side = (u[0] * e->ax[0][0] + u[1] * e->ax[0][1] + u[2] * e->ax[0][2]) >> 14;
    ahead = (u[0] * e->ax[2][0] + u[1] * e->ax[2][1] + u[2] * e->ax[2][2]) >> 14;
    rear = ahead < 0 ? -ahead : 0;     /* 0 .. 16384 */

    g = (i64)near * 4096 / (dist > near ? dist : near);   /* Q12 */
    g = g * (FX_ONE - rear / 5) >> 14; /* behind: 2 dB down at most */
    sp_pan((int32_t)side, o->gain);
    o->gain[0] = (int32_t)(o->gain[0] * g >> 12);
    o->gain[1] = (int32_t)(o->gain[1] * g >> 12);

    hz = (i64)18000 * 150 * FX_M / (150 * FX_M + dist);   /* the air */
    hz = hz * (FX_ONE - rear * 9 / 20) >> 14;   /* behind: darker, to 55 % */
    o->cut = step_of(hz);

    /* Doppler: (c + the ear's speed toward it) / (c + its speed away from the ear) */
    close = 0;
    for (int k = 0; k < 3; k++)
        close += (i64)e->v[k] * u[k];
    num = (i64)SP_SOUND * 65536 + (close >> 14);
    close = 0;
    for (int k = 0; v && k < 3; k++)
        close += (i64)v[k] * u[k];
    den = (i64)SP_SOUND * 65536 + (close >> 14);
    if (den < SP_SOUND * 65536 / 4)
        den = SP_SOUND * 65536 / 4;
    o->pitch = clamp32(num * 65536 / den, 32768, 131072);
}
