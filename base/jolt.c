/* jolt.c: the feel of a blow (jolt.h). */

#include "jolt.h"
#include "fix.h"

/* ---------------------------------------------------------------- time */

void fj_stop(struct fj_time *t, uint32_t ticks)
{
    if (ticks > 0xffff)
        ticks = 0xffff;
    if (ticks > t->stop)
        t->stop = (uint16_t)ticks;
}

void fj_slow(struct fj_time *t, uint32_t ticks, uint32_t rate)
{
    if (ticks > 0xffff)
        ticks = 0xffff;
    t->slow = t->of = (uint16_t)ticks;
    t->rate = rate > 65536 ? 65536 : rate;
}

uint32_t fj_tick(struct fj_time *t)
{
    uint32_t k, half;

    if (t->stop) {
        t->stop--;
        return 0;
    }
    if (!t->slow)
        return 65536;
    k = t->slow--;                     /* ticks left, this one among them */
    half = t->of / 2 ? t->of / 2 : 1;
    if (k > half)                      /* the first half at the slow's rate */
        return t->rate;
    /* then back to full speed, smoothly: k of half left, as much of the slow left */
    return t->rate + (uint32_t)((uint64_t)(65536 - t->rate) * (uint32_t)(65536 - fx_ease(k, half + 1)) >> 16);
}

/* ---------------------------------------------------------------- a shake */

void fj_shake(struct fj_shake *s, uint32_t power)
{
    s->power = s->power + power > 65536 ? 65536 : s->power + power;
}

/* a turn of hz at the game's ticks, 1/65536 a tick */
#define TURN(hz) ((uint32_t)((hz) * 65536u / FLOP_HZ))

void fj_shake_tick(struct fj_shake *s, int32_t out[3])
{
    static const uint32_t a[3] = { TURN(17), TURN(21), TURN(11) }, b[3] = { TURN(29), TURN(13), TURN(19) };
    static const uint32_t from[3] = { 0, 21845, 43690 };   /* each axis starts at its own place */
    uint32_t sq = (uint32_t)((uint64_t)s->power * s->power >> 16), fall = s->fall ? s->fall : 65536 * 3 / FLOP_HZ;
    int i;

    for (i = 0; i < 3; i++) {          /* two sines, two thirds and a third: -16384 .. 16384, then Q16 of what is left */
        int32_t w = (fx_sin(from[i] + s->t * a[i]) * 2 + fx_sin(from[i] * 3 + s->t * b[i])) / 3;
        out[i] = (int32_t)((i64)w * sq >> 14);
    }
    s->t = s->power ? s->t + 1 : 0;
    s->power = s->power > fall ? s->power - fall : 0;
}

/* ---------------------------------------------------------------- a pad */

void fj_thump(struct fj_pad *p, uint32_t hz, uint32_t strength, uint32_t ms, int side)
{
    int i, k = 0;
    int32_t least = 0x7fffffff;

    for (i = 0; i < FJ_THUMPS; i++) {  /* a free one, or the faintest now */
        int32_t now;
        if (p->v[i].age >= p->v[i].len) {
            k = i;
            break;
        }
        now = (int32_t)((i64)p->v[i].amp * (p->v[i].len - p->v[i].age) / p->v[i].len);
        if (now < least)
            least = now, k = i;
    }
    p->v[k].ph = 0, p->v[k].hz = hz;
    p->v[k].age = 0, p->v[k].len = (ms ? ms : 1) * 65536 / 1000;
    p->v[k].amp = (int32_t)(strength > 255 ? 255 : strength) * 128;
    p->v[k].side = (uint8_t)(side < 0 || side > 2 ? 0 : side);
}

/* its level at its age: (1 - age/len)², of 32767 */
static int32_t level(uint32_t age, uint32_t len, int32_t amp)
{
    i64 left;

    if (age >= len)
        return 0;
    left = (i64)(len - age) * 65536 / len;
    return (int32_t)((i64)amp * (left * left >> 16) >> 16);
}

void fj_pad_tick(struct fj_pad *p, uint32_t rate)
{
    uint32_t n = rate > FJ_RATE ? FJ_RATE / FLOP_HZ : rate / FLOP_HZ, f, dt = 65536 / FLOP_HZ;
    int i;

    p->heavy = p->light = 0, p->sounding = 0, p->frames = (uint16_t)n;
    for (f = 0; f < 2 * n; f++)
        p->wave[f] = 0;
    for (i = 0; i < FJ_THUMPS; i++) {
        uint32_t age = p->v[i].age, len = p->v[i].len, step;
        if (age >= len)
            continue;
        if (n) {                       /* the waveform: the tone under its fall, frame by frame */
            int32_t l = 0, r = 0;
            step = (uint32_t)((uint64_t)p->v[i].hz * 4294967296ull / (n * FLOP_HZ));
            for (f = 0; f < n; f++) {
                int32_t a = level(age + (uint32_t)((uint64_t)f * dt / n), len, p->v[i].amp);
                int32_t s = (int32_t)((i64)fx_sin(p->v[i].ph >> 16) * a >> 14);
                p->v[i].ph += step;
                l = p->v[i].side != 2 ? p->wave[2 * f] + s : p->wave[2 * f];
                r = p->v[i].side != 1 ? p->wave[2 * f + 1] + s : p->wave[2 * f + 1];
                p->wave[2 * f] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
                p->wave[2 * f + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
            }
            p->sounding = 1;
        } else {                       /* rumble: a low thump in the heavy motor, a high one in the light */
            int32_t a = level(age, len, p->v[i].amp) * 255 / 32767;
            uint8_t *m = p->v[i].hz < 120 ? &p->heavy : &p->light;
            *m = (uint8_t)(a > *m ? a : *m);
        }
        p->v[i].age = age + dt;
    }
}

void fj_pad_feel(const struct fj_pad *p, struct flop_feel *f)
{
    if (p->frames) {                   /* a pad that plays a waveform: the waveform, the motors still */
        f->haptic = p->sounding ? p->wave : 0;
        f->heavy = f->light = 0;
    } else {
        f->haptic = 0;
        f->heavy = f->heavy > p->heavy ? f->heavy : p->heavy;
        f->light = f->light > p->light ? f->light : p->light;
    }
}
