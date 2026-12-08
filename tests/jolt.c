/* jolt.c: the feel of a blow (base/jolt.h), for tests/jolt: holds each
   piece to what jolt.h says, and prints a trace of every value, which
   must be the same built by gcc and by clang. Prints "FAIL ..." and exits
   1 for anything that does not hold. Hosted; jolt.c is compiled as a
   game's core would. */

#include <stdio.h>
#include <string.h>
#include "base/jolt.h"

static int fails;

static void check(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        fails++;
    }
}

static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
    const uint8_t *q = p;

    while (n--)
        h = (h ^ *q++) * 16777619u;
    return h;
}

int main(void)
{
    struct fj_time t;
    struct fj_shake s;
    static struct fj_pad p;
    struct flop_feel f;
    uint32_t r, last, h = 2166136261u;
    int32_t o[3], most = 0;
    int i, k, ok;

    /* time: held, the longer kept; slowed half its ticks, back smoothly, then full */
    memset(&t, 0, sizeof t);
    fj_stop(&t, 3);
    fj_stop(&t, 2);
    for (i = 0; i < 3; i++)
        check(fj_tick(&t) == 0, "a stop of 3 holds 3 ticks");
    check(fj_tick(&t) == 65536, "after a stop, full speed");
    fj_slow(&t, 40, 16384);
    for (i = 0; i < 20; i++)
        check(fj_tick(&t) == 16384, "a slow's first half at its rate");
    for (last = 16384, ok = 1, i = 0; i < 20; i++) {
        r = fj_tick(&t);
        ok &= r >= last && r <= 65536;
        last = r;
        printf("slow %d %u\n", i, r);
        h = fnv(h, &r, 4);
    }
    check(ok, "a slow comes back without going down");
    check(fj_tick(&t) == 65536, "after a slow, full speed");
    fj_slow(&t, 10, 0);
    fj_stop(&t, 2);
    check(fj_tick(&t) == 0 && fj_tick(&t) == 0 && fj_tick(&t) == 0, "a stop within a slow holds, then the slow");

    /* a shake: bounded, moving, dying to nothing; a quarter of the power a sixteenth of the shake */
    memset(&s, 0, sizeof s);
    fj_shake(&s, 40000);
    fj_shake(&s, 40000);
    check(s.power == 65536, "a shake is held to the most");
    for (i = 0, ok = 0; i < 40; i++) {
        fj_shake_tick(&s, o);
        for (k = 0; k < 3; k++) {
            check(o[k] >= -65536 && o[k] <= 65536, "a shake stays within the most");
            most = o[k] > most ? o[k] : -o[k] > most ? -o[k] : most;
            ok |= o[k] != 0;
        }
        printf("shake %d %d %d %d\n", i, o[0], o[1], o[2]);
        h = fnv(h, o, sizeof o);
    }
    check(ok && most > 20000, "a full shake moves the view");
    check(s.power == 0 && (fj_shake_tick(&s, o), !o[0] && !o[1] && !o[2]), "a shake dies to nothing");
    fj_shake(&s, 16384);
    for (i = 0, most = 0; i < 10; i++) {
        fj_shake_tick(&s, o);
        for (k = 0; k < 3; k++)
            most = o[k] > most ? o[k] : -o[k] > most ? -o[k] : most;
    }
    check(most <= 65536 / 16, "a quarter's shake is a sixteenth's");

    /* a pad with a waveform: 3,000 frames a second, a thump on the left, then silence; the motors still */
    memset(&p, 0, sizeof p);
    fj_thump(&p, 80, 255, 100, 1);
    fj_pad_tick(&p, 3000);
    check(p.frames == 3000 / FLOP_HZ && p.sounding, "a thump sounds in the tick it starts");
    for (i = 0, ok = 1; i < p.frames; i++)
        ok &= p.wave[2 * i + 1] == 0;
    check(ok, "a thump on the left is silent on the right");
    memset(&f, 0, sizeof f);
    f.heavy = 9;
    fj_pad_feel(&p, &f);
    check(f.haptic == p.wave && !f.heavy && !f.light, "a pad with a waveform gets it, and still motors");
    for (i = 0; i < 12; i++) {
        h = fnv(h, p.wave, sizeof p.wave[0] * 2 * p.frames);
        fj_pad_tick(&p, 3000);
    }
    check(!p.sounding, "a thump of 100 ms is over in 7 ticks");
    fj_pad_feel(&p, &f);
    check(!f.haptic, "a silent pad is sent no waveform");

    /* a pad without: low in the heavy motor, high in the light, dying away */
    memset(&p, 0, sizeof p);
    fj_thump(&p, 60, 200, 200, 0);
    fj_thump(&p, 200, 100, 50, 0);
    fj_pad_tick(&p, 0);
    check(p.heavy == 200 * 128 * 255 / 32767 && p.light > 0 && !p.frames, "rumble: low heavy, high light");
    memset(&f, 0, sizeof f);
    fj_pad_feel(&p, &f);
    check(f.heavy == p.heavy && f.light == p.light && !f.haptic, "a pad without a waveform gets the rumble");
    for (i = 0, last = p.heavy; i < 20; i++) {
        fj_pad_tick(&p, 0);
        check(p.heavy <= last, "rumble dies away");
        last = p.heavy;
    }
    check(!p.heavy && !p.light, "rumble ends");
    /* more thumps than voices: the faintest gives way */
    memset(&p, 0, sizeof p);
    for (i = 0; i < FJ_THUMPS + 2; i++)
        fj_thump(&p, 100, (uint32_t)(50 + i * 20), 300, 0);
    for (i = 0, k = 0; i < FJ_THUMPS; i++)
        k = p.v[i].amp > k ? p.v[i].amp : k;
    check(k == (50 + (FJ_THUMPS + 1) * 20) * 128, "the strongest thump is kept");

    printf("%s: %d failed; trace %08x\n", fails ? "FAIL tests/jolt" : "ok", fails, h);
    return fails ? 1 : 0;
}
