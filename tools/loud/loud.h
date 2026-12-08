/* tools/loud/loud.h: a sound measured the way an ear weighs it, for the
   sound standard (standard.txt beside this). Never ships: it runs on the
   machine that builds a game, with its C library and doubles. A game's
   harness plays a sound through its own mixer into a buffer and measures
   it here, or writes it to a WAV for loud.c.

   loud_measure fills a struct loud:
     lufs   integrated loudness, LUFS, ITU-R BS.1770-4: K-weighted, 400 ms
            blocks overlapping by 75 %, gated at -70 LUFS and then 10 LU
            under the ungated mean (so a voice's pauses and an effect's
            silence after it are not counted); the channels' energies summed
     mmax   momentary maximum, LUFS: the loudest 400 ms (EBU Tech 3341)
     smax   short-term maximum, LUFS: the loudest 3 s (EBU Tech 3341)
     edge   the momentary maximum of what is at 2 kHz and above alone, LUFS:
            how loud the part that hurts is at its loudest
     peak   sample peak, dBFS (not true peak: standard.txt allows for it)
     harsh  the share of the energy at 2 kHz and above, %, over the 400 ms
            blocks the integrated gate kept: where the ear is most
            sensitive and a loud sound hurts (ISO 226's contours dip
            deepest from 2 to 5 kHz) and above it
     hiss   the share at 6 kHz and above, %
     body   the share below 200 Hz, %: the body a blow is felt in
     secs   the seconds measured
   loud_print writes them as one line:
     lufs I mmax M smax S edge E peak P harsh H hiss X body B secs T

   Filters at the sound's own rate: K-weighting's shelf and high-pass
   designed from BS.1770's analogue prototypes (as libebur128 and
   pyloudnorm do); the bands by 4th-order Butterworth sections. Drawn from
   the first game's meter, whose numbers it gives to the last digit. */

#ifndef LOUD_H
#define LOUD_H

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

struct loud { double lufs, mmax, smax, edge, peak, harsh, hiss, body, secs; };

struct loud_bq { double b0, b1, b2, a1, a2, x1, x2, y1, y2; };

static inline double loud_run(struct loud_bq *f, double x)
{
    double y = f->b0 * x + f->b1 * f->x1 + f->b2 * f->x2 - f->a1 * f->y1 - f->a2 * f->y2;
    f->x2 = f->x1; f->x1 = x; f->y2 = f->y1; f->y1 = y;
    return y;
}

/* RBJ's cookbook: a high shelf, a high-pass or a low-pass at f0, quality q, at rate fs. */
static inline struct loud_bq loud_shelf(double fs, double f0, double gdb, double q)
{
    double k = tan(M_PI * f0 / fs), vh = pow(10, gdb / 20), vb = pow(vh, 0.4996667741545416);
    double a0 = 1 + k / q + k * k;
    struct loud_bq f = { (vh + vb * k / q + k * k) / a0, 2 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0,
                         2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0, 0, 0, 0, 0 };
    return f;
}

static inline struct loud_bq loud_pass(double fs, double f0, double q, int high)
{
    double w = 2 * M_PI * f0 / fs, c = cos(w), al = sin(w) / (2 * q), a0 = 1 + al;
    struct loud_bq f = { 0, 0, 0, -2 * c / a0, (1 - al) / a0, 0, 0, 0, 0 };
    f.b0 = f.b2 = (high ? (1 + c) / 2 : (1 - c) / 2) / a0;
    f.b1 = (high ? -(1 + c) : 1 - c) / a0;
    return f;
}

static inline double loud_lufs(double ms)
{
    return ms > 0 ? -0.691 + 10 * log10(ms) : -99;
}

/* frames of channels interleaved samples (1 or 2), at rate fs */
static inline void loud_measure(const int16_t *snd, long frames, int channels, double fs, struct loud *o)
{
    struct loud_bq k1[2], k2[2], h2[2][2], h6[2][2], l2[2][2], e1[2], e2[2];
    long q = (long)(fs / 10), nq = frames / q, i, j;    /* 100 ms quarters of a block */
    double *kq = calloc((size_t)nq + 1, sizeof *kq), *hq = calloc((size_t)nq + 1, sizeof *hq), *e[4];
    double peak = 0, mmax = -99, smax = -99, edge = -99, sum = 0, gate, eh[4] = { 0 };
    int n = 0, kept = 0, c;

    for (c = 0; c < channels; c++) {
        k1[c] = loud_shelf(fs, 1681.974450955533, 3.999843853973347, 0.7071752369554196);
        k2[c] = loud_pass(fs, 38.13547087602444, 0.5003270373238773, 1);
        h2[c][0] = loud_pass(fs, 2000, 0.5411961, 1), h2[c][1] = loud_pass(fs, 2000, 1.3065630, 1);
        h6[c][0] = loud_pass(fs, 6000, 0.5411961, 1), h6[c][1] = loud_pass(fs, 6000, 1.3065630, 1);
        l2[c][0] = loud_pass(fs, 200, 0.5411961, 0), l2[c][1] = loud_pass(fs, 200, 1.3065630, 0);
        e1[c] = loud_shelf(fs, 1681.974450955533, 3.999843853973347, 0.7071752369554196);
        e2[c] = loud_pass(fs, 38.13547087602444, 0.5003270373238773, 1);
    }
    for (j = 0; j < 4; j++)
        e[j] = calloc((size_t)nq + 1, sizeof *e[j]);
    for (i = 0; i < nq * q; i++)
        for (c = 0; c < channels; c++) {
            double x = snd[i * channels + c] / 32768.0, k = loud_run(&k2[c], loud_run(&k1[c], x)), a = fabs(x), h, s, l;
            h = loud_run(&h2[c][1], loud_run(&h2[c][0], x));
            s = loud_run(&h6[c][1], loud_run(&h6[c][0], x));
            l = loud_run(&l2[c][1], loud_run(&l2[c][0], x));
            peak = a > peak ? a : peak;
            kq[i / q] += k * k;
            k = loud_run(&e2[c], loud_run(&e1[c], h));
            hq[i / q] += k * k;
            e[0][i / q] += x * x;
            e[1][i / q] += h * h;
            e[2][i / q] += s * s;
            e[3][i / q] += l * l;
        }
    /* Blocks of 400 ms every 100 ms: the gate's and the momentary's;
       3 s every 100 ms: the short-term's. */
    for (i = 0; i + 4 <= nq; i++) {
        double m = (kq[i] + kq[i + 1] + kq[i + 2] + kq[i + 3]) / (4 * q);
        mmax = loud_lufs(m) > mmax ? loud_lufs(m) : mmax;
        m = (hq[i] + hq[i + 1] + hq[i + 2] + hq[i + 3]) / (4 * q);
        edge = loud_lufs(m) > edge ? loud_lufs(m) : edge;
        m = (kq[i] + kq[i + 1] + kq[i + 2] + kq[i + 3]) / (4 * q);
        if (loud_lufs(m) > -70) {
            sum += m;
            n++;
        }
    }
    for (i = 0; i + 30 <= nq; i++) {
        double m = 0;
        for (j = 0; j < 30; j++)
            m += kq[i + j];
        m /= 30 * q;
        smax = loud_lufs(m) > smax ? loud_lufs(m) : smax;
    }
    if (nq < 30)                                /* shorter than a short-term block: all of it */
        smax = mmax;
    gate = n ? loud_lufs(sum / n) - 10 : 0;
    sum = 0;
    for (i = 0; n && i + 4 <= nq; i++) {
        double m = (kq[i] + kq[i + 1] + kq[i + 2] + kq[i + 3]) / (4 * q);
        if (loud_lufs(m) > -70 && loud_lufs(m) > gate) {
            sum += m;
            kept++;
            for (j = 0; j < 4; j++)
                eh[j] += e[j][i] + e[j][i + 1] + e[j][i + 2] + e[j][i + 3];
        }
    }
    eh[0] = eh[0] > 0 ? eh[0] : 1;
    o->lufs = kept ? loud_lufs(sum / kept) : -99.0, o->mmax = mmax, o->smax = smax, o->edge = edge;
    o->peak = 20 * log10(peak + 1e-9);
    o->harsh = 100 * eh[1] / eh[0], o->hiss = 100 * eh[2] / eh[0], o->body = 100 * eh[3] / eh[0];
    o->secs = (double)frames / fs;
    for (j = 0; j < 4; j++)
        free(e[j]);
    free(kq), free(hq);
}

static inline void loud_print(const struct loud *o)
{
    printf("lufs %.1f mmax %.1f smax %.1f edge %.1f peak %.1f harsh %.1f hiss %.1f body %.1f secs %.1f\n",
           o->lufs, o->mmax, o->smax, o->edge, o->peak, o->harsh, o->hiss, o->body, o->secs);
}

#endif
