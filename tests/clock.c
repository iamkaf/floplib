/* clock.c: base/clock.h, a shell's song clock, against sound devices made up
   here whose truth is known: which of the core's frames is heard at every
   moment. tests/clock builds it with gcc and with clang and runs both.

   Each device plays the core's frames at its own rate (a few in a million
   off the shell's clock, or a web page's resampler's half a percent),
   after a latency, and reports where it is as real ones do: in a sound
   server's quanta, with jitter, late, or smoothly. Presses happen at
   random moments; the shell sees each at the next tick, by its own time.
   The clock must give the frame heard at every tick, and at every press,
   to within a millisecond or so, where the tick a press is seen on is off
   by up to a whole tick (16.7 ms). Then a core's judgment of the presses,
   integers from struct flop_time alone, is the same played again from the
   kept stamps: what a replay does. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GAME_W 16
#define GAME_H 16
#define GAME_HZ 60
#define GAME_RATE 48000
#define GAME_CHANNELS 2
#include "../floplib.h"
#include "../base/clock.h"

#define TICK (GAME_RATE / GAME_HZ)
#define NS 1000000000.0

static uint64_t rng = 0x9e3779b97f4a7c15u;
static double rnd(void)            /* 0 to 1 */
{
    rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17;
    return (double)(rng >> 11) / 9007199254740992.0;
}

struct device {
    const char *name;
    double ppm;          /* its rate against the shell's clock */
    double wobble;       /* or: its rate swinging this many in a million either way, every 4 s (a resampler holding its queue) */
    double latency;      /* ms from a frame read to it heard */
    int quantum;         /* reads in steps of this many frames; 0 smooth */
    double jitter;       /* ms of noise on each report, either way */
    double late;         /* a report in this many is late by up to 20 ms */
    double tick_jitter;  /* ms the tick comes late, at most */
    int drop_at;         /* the tick whose sound is dropped (a full queue), or 0 */
    double rms, most;    /* what the clock must keep to, ms, at the ticks and the stamps */
};

/* The truth: the core's frame heard at t ns. Frames flow from t = 0 at
   the device's rate, minus the latency; a dropped tick (its 800 frames
   never played) puts every frame after it 800 later on the core's count. */
static double played(const struct device *d, double t)   /* frames the device has read by t */
{
    double s = t / NS;
    return s * GAME_RATE * (1 + d->ppm * 1e-6) + d->wobble * 1e-6 * GAME_RATE * 4 / 6.283185307179586 * (1 - __builtin_cos(6.283185307179586 * s / 4));
}

static double truth(const struct device *d, double t, double drop_heard_at)
{
    double f = played(d, t) - d->latency * GAME_RATE / 1000;
    return f + (d->drop_at && t >= drop_heard_at ? TICK : 0);
}

static int fails;

static void run(const struct device *d, double *worst_tick, double *worst_stamp, double *spread_seen, double *rms_out)
{
    struct flop_clock c;
    fc_init(&c, GAME_RATE);
    double sum2 = 0, most = 0, smost = 0, ssum = 0, seen2 = 0;
    int n = 0, sn = 0;
    /* where the drop is heard: its frames are the core's drop_at * TICK on */
    double drop_dev = d->drop_at * (double)TICK;
    double drop_heard_at = (drop_dev + d->latency * GAME_RATE / 1000) / (GAME_RATE * (1 + d->ppm * 1e-6)) * NS;
    fc_made(&c, 0, 0);
    for (int k = 1; k < 60 * GAME_HZ; k++) {
        double tick = k * NS / GAME_HZ + rnd() * d->tick_jitter * 1e6;
        /* the device's report, made at some moment in the last tick */
        double tr = tick - rnd() * NS / GAME_HZ;
        double dev = played(d, tr);                                    /* frames read, the device's */
        if (d->quantum) dev = (double)((int64_t)dev / d->quantum * d->quantum);
        double heard_dev = dev - d->latency * GAME_RATE / 1000;
        double told = tr;
        if (d->late && rnd() * d->late < 1) told -= rnd() * 20e6;   /* a report that says it is earlier than it is */
        heard_dev += (rnd() * 2 - 1) * d->jitter * GAME_RATE / 1000;
        if (d->quantum) heard_dev = fc_step(&c, dev) - d->latency * GAME_RATE / 1000 + (heard_dev - (dev - d->latency * GAME_RATE / 1000));   /* as the Linux shell reads its server */
        if (heard_dev > 0) fc_see(&c, (int64_t)told, heard_dev, FLOP_KNOWN_DEVICE);
        /* the core's frame on the device: after the drop, 800 more */
        if (d->drop_at && k == d->drop_at + 1) fc_made(&c, drop_dev, TICK);
        /* presses in the last tick, at random */
        int np = rnd() < 0.3 ? 1 + (int)(rnd() * 3) : 0;
        double at[4];
        for (int i = 0; i < np; i++) {
            at[i] = tick - rnd() * NS / GAME_HZ;
            fc_stamp(&c, FLOP_STAMP_KEY, 44, i & 1 ? 0 : 1, (int64_t)at[i]);
        }
        int64_t made = (int64_t)k * TICK;
        const struct flop_time *ft = fc_tick(&c, (int64_t)tick, made);
        if (k < GAME_HZ) continue;   /* a second to settle */
        double e = (made + ft->heard - truth(d, tick, drop_heard_at)) / GAME_RATE * 1000;
        if (d->drop_at && tick > drop_heard_at - 50e6 && tick < drop_heard_at + 300e6) continue;   /* the moment it moves */
        sum2 += e * e, n++;
        if (e > most || -e > most) most = e < 0 ? -e : e;
        /* each stamp, against the truth when it happened; sorted by time, so match by order */
        double sorted[4];
        memcpy(sorted, at, sizeof at);
        for (int i = 1; i < np; i++) for (int j = i; j > 0 && sorted[j - 1] > sorted[j]; j--) { double x = sorted[j]; sorted[j] = sorted[j - 1]; sorted[j - 1] = x; }
        for (int i = 0; i < ft->n; i++) {
            double se = (made + ft->s[i].at - truth(d, sorted[i], drop_heard_at)) / GAME_RATE * 1000;
            /* judged by the tick alone: the frame heard as the tick begins */
            double ke = (made + ft->heard - truth(d, sorted[i], drop_heard_at)) / GAME_RATE * 1000;
            ssum += se * se, sn++, seen2 += ke * ke;
            if (se > smost || -se > smost) smost = se < 0 ? -se : se;
        }
    }
    double rms = __builtin_sqrt(sum2 / n), srms = __builtin_sqrt(ssum / sn), krms = __builtin_sqrt(seen2 / sn);
    printf("%-34s tick: rms %.2f ms, most %.2f; stamps: rms %.2f ms, most %.2f (by the tick alone: rms %.2f)\n",
           d->name, rms, most, srms, smost, krms);
    *worst_tick = most, *worst_stamp = smost, *spread_seen = krms, *rms_out = rms > srms ? rms : srms;
}

/* A core's judgment, integers only: each press's song frame, less the
   player's offset, against the nearest beat of a song at 120 a minute;
   the hash of every judgment. */
static uint32_t judge(const struct flop_time *ft, int nticks, int32_t offset)
{
    uint32_t h = 2166136261u;
    for (int k = 0; k < nticks; k++)
        for (int i = 0; i < ft[k].n; i++) {
            if (!ft[k].s[i].down) continue;
            int64_t song = (int64_t)k * TICK + ft[k].s[i].at - offset;
            int64_t beat = GAME_RATE / 2, off = ((song % beat) + beat) % beat;
            int32_t miss = (int32_t)(off > beat / 2 ? off - beat : off);   /* frames early (-) or late */
            h = (h ^ (uint32_t)miss) * 16777619u;
        }
    return h;
}

int main(void)
{
    static const struct device devs[] = {
        /* name                              ppm wobble ms   quantum jitter late tick_jitter drop  rms  most */
        { "PipeWire, 512-frame quanta",        13,    0,  12,   512,   0,     0,   2,   0,     1,   3 },
        { "PipeWire, 1024-frame quanta",      -40,    0,  25,  1024,   0,     0,   2,   0,     2,   6 },
        { "waveOut, smooth",                   13,    0,  44,     0,  0.02,   0,   1,   0,   0.1, 0.1 },
        { "web page, its resampler swinging",   0, 5000,  80,   128,   3,    20,   4,   0,   1.5,   4 },
        { "web page, slow by half a percent", -5000,  0,  80,   128,   3,    20,   4,   0,   1.5,   4 },
        { "a tick dropped",                    13,    0,  44,     0,  0.02,   0,   1, 1200, 0.1, 0.1 },
    };
    double wt, ws, ks, rms;
    for (unsigned i = 0; i < sizeof devs / sizeof devs[0]; i++) {
        run(&devs[i], &wt, &ws, &ks, &rms);
        if (rms > devs[i].rms || wt > devs[i].most || ws > devs[i].most || ks < 8) {
            printf("FAIL clock: %s: the clock is off by %.2f ms at a tick and %.2f at a stamp\n", devs[i].name, wt, ws);
            fails++;
        }
    }

    /* replay: a session's struct flop_time kept, judged again, and judged
       with the player's offset changed (a calibration screen's result) */
    static struct flop_time kept[600];
    struct flop_clock c;
    fc_init(&c, GAME_RATE);
    for (int k = 0; k < 600; k++) {
        double t = k * NS / GAME_HZ;
        fc_see(&c, (int64_t)t, t / NS * GAME_RATE - 2400, FLOP_KNOWN_DEVICE);
        if (k % 7 == 3) fc_stamp(&c, FLOP_STAMP_KEY, 44, 1, (int64_t)(t - rnd() * NS / GAME_HZ));
        kept[k] = *fc_tick(&c, (int64_t)t, (int64_t)k * TICK);
    }
    c.held = 1;            /* the shell held the game: said on the next tick, and on no other */
    int first = fc_tick(&c, 10 * (int64_t)NS, 600 * TICK)->held, then = fc_tick(&c, 10 * (int64_t)NS + (int64_t)(NS / GAME_HZ), 601 * TICK)->held;
    if (first != 1 || then || kept[599].held) { printf("FAIL clock: held %d, then %d\n", first, then); fails++; }
    uint32_t a = judge(kept, 600, 0);
    static struct flop_time again[600];
    memcpy(again, kept, sizeof kept);
    uint32_t b = judge(again, 600, 0), d = judge(kept, 600, 480);
    if (a != b || a == d) { printf("FAIL clock: a replay judges otherwise (%08x %08x %08x)\n", a, b, d); fails++; }
    printf("judgment %08x, replayed %08x, with 10 ms of offset %08x\n", a, b, d);

    if (!fails) printf("ok clock: a stamp within a millisecond or two of the frame heard, where the tick it comes on is off by up to 16.7\n");
    return fails != 0;
}
