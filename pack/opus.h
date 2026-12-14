/* pack/opus.h: a recording made an Opus stream of sound/opus.h's, for a
   maker (pack/sounds.c, and pack/opusenc.c, which pack/sounds.py runs):
   resampled to 48 kHz, if it was made at another rate, and coded by
   libopus's CELT layer (opus/), fixed point, so gcc and clang make the
   same bytes. It includes libopus's files itself, so a maker that
   includes it still builds with one cc line.

   The coder: CELT, mono, 20 ms packets, unconstrained VBR at kbps,
   complexity 10, as deep as 16 bits; its band ends at what the recording
   holds (narrow band, 4 kHz, for a rate up to 8,000 Hz; wide, 8 kHz, to
   16,000; super-wide, 12 kHz, to 24,000; else full, 20 kHz), so no bits go
   on what is empty. Each packet is a whole Opus packet (its TOC byte
   first). What is coded past the recording's end, to fill the last
   packet and the coder's delay, is the recording again from its loop if
   it loops, so its end runs into its loop as it will be played; else
   silence.

   The resampler: a windowed sinc (Blackman, 16 taps either side, at 1,024
   phases), its cut at 95 % of the lower Nyquist, in integers alone (the
   sine is a series in Q30), so it makes the same samples on any machine
   and compiler; a looping recording is resampled round its loop. */

#ifndef PACK_OPUS_H
#define PACK_OPUS_H

#include "maker.h"

#define FIXED_POINT 1
#define OPUS_BUILD 1
#ifdef _MSC_VER
#define USE_ALLOCA 1                   /* MSVC has no variable-length arrays */
#else
#define VAR_ARRAYS 1
#endif
#define DISABLE_FLOAT_API 1
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wshadow"
#if !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
#endif
#ifdef PACK_OPUS_DECODE                /* pack/pick.h's: both in one unit, so opus_custom.h declares both */
#define CELT_ENCODER_C
#include "../opus/celt_decoder.c"
#endif
#include "../opus/celt_encoder.c"
#include "../opus/celt.c"
#include "../opus/bands.c"
#include "../opus/quant_bands.c"
#include "../opus/rate.c"
#include "../opus/cwrs.c"
#include "../opus/entcode.c"
#include "../opus/entenc.c"
#include "../opus/entdec.c"
#include "../opus/laplace.c"
#include "../opus/mdct.c"
#include "../opus/kiss_fft.c"
#include "../opus/pitch.c"
#include "../opus/vq.c"
#include "../opus/modes.c"
#include "../opus/mathops.c"
#include "../opus/celt_lpc.c"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#define OPUS_RATE   48000
#define OPUS_FRAMES 960                /* sound/opus.h's OP_FRAMES and OP_DELAY */
#define OPUS_DELAY  120
#define OPUS_TAPS   16                 /* either side */
#define OPUS_PHASES 1024

/* a recording's frames at 48 kHz, or a frame of it: n at rate, rounded */
static inline uint32_t opus_at48(uint64_t n, uint32_t rate) { return (uint32_t)((n * OPUS_RATE + rate / 2) / rate); }

/* sin(pi t) for t in Q30 (1 << 30 a half turn), Q30 */
static int64_t opus_sinpi(int64_t t)
{
    const int64_t pi = 3373259426;     /* pi, Q30 */
    int64_t x, x2, term, sum;
    int neg = 0;
    t %= (int64_t)2 << 30;             /* into a turn either way, then into -1/2 .. 1/2 */
    if (t < 0)
        t += (int64_t)2 << 30;
    if (t >= (int64_t)1 << 30)
        t -= (int64_t)1 << 30, neg = 1;    /* sin(pi (t + 1)) = -sin(pi t) */
    if (t > (int64_t)1 << 29)
        t = ((int64_t)1 << 30) - t;    /* sin(pi (1 - t)) = sin(pi t) */
    x = t * pi >> 30;                  /* radians, Q30, at most pi / 2 */
    x2 = x * x >> 30;
    sum = term = x;
    for (int k = 2; k <= 12; k += 2) { /* x - x^3/3! + x^5/5! - ... to x^13 */
        term = -(term * x2 >> 30) / (k * (k + 1));
        sum += term;
    }
    return neg ? -sum : sum;
}

/* the kernel for cut c (Q30 of the input's Nyquist), each phase's taps Q15 summing to 32768 */
static int16_t (*opus_kernel(int64_t c))[2 * OPUS_TAPS]
{
    int16_t (*k)[2 * OPUS_TAPS] = mk_grow(0, sizeof *k * OPUS_PHASES);
    const int64_t pi = 3373259426;
    for (int p = 0; p < OPUS_PHASES; p++) {
        int32_t sum = 0, mid = 0;
        for (int j = 0; j < 2 * OPUS_TAPS; j++) {
            /* d: how far the tap is from the point, in input samples, Q30 */
            int64_t d = (int64_t)(j - (OPUS_TAPS - 1)) * ((int64_t)1 << 30) - ((int64_t)p << 20), u = d / OPUS_TAPS, h, w;
            if (d == 0)
                h = c;                 /* c sinc(c d) at 0 */
            else {
                int64_t cd = (c >> 10) * d / ((int64_t)1 << 20);   /* c d, Q30: c cut short so it holds in 64 bits */
                int64_t den = (cd / 1024) * (pi >> 10) / 1024;      /* pi c d, Q30 */
                h = den ? opus_sinpi(cd) * ((int64_t)1 << 30) / den * c / ((int64_t)1 << 30) : c;
            }
            /* Blackman's window over -OPUS_TAPS .. OPUS_TAPS: 0.42 + 0.5 cos(pi u) + 0.08 cos(2 pi u), 0 past it */
            if (u <= -((int64_t)1 << 30) || u >= (int64_t)1 << 30)
                w = 0;
            else
                w = (450971566 + (opus_sinpi(u + ((int64_t)1 << 29)) >> 1) + (opus_sinpi(2 * u + ((int64_t)1 << 29)) * 2 / 25));
            k[p][j] = (int16_t)((h * w >> 30) * 32768 >> 30);
            sum += k[p][j];
            if (k[p][j] > k[p][mid])
                mid = j;
        }
        k[p][mid] = (int16_t)(k[p][mid] + 32768 - sum);   /* exactly unity at DC */
    }
    return k;
}

/* x's n frames at rate as *m frames at 48 kHz; round its loop (from frame loop) if loops */
static int16_t *opus_resample(const int16_t *x, uint32_t n, uint32_t rate, int loops, uint32_t loop, uint32_t *m)
{
    int16_t *y, (*k)[2 * OPUS_TAPS];
    uint32_t len = n - loop;
    *m = opus_at48(n, rate);
    y = mk_grow(0, (size_t)*m * sizeof *y + 2);
    if (rate == OPUS_RATE) {
        memcpy(y, x, (size_t)n * sizeof *x);
        return y;
    }
    k = opus_kernel(rate <= OPUS_RATE ? 1020054733 : (int64_t)1020054733 * OPUS_RATE / rate);   /* 0.95, Q30 */
    for (uint32_t i = 0; i < *m; i++) {
        uint64_t at = (uint64_t)i * rate;
        int64_t i0 = (int64_t)(at / OPUS_RATE), acc = 0;
        uint32_t p = (uint32_t)((at % OPUS_RATE * OPUS_PHASES + OPUS_RATE / 2) / OPUS_RATE);
        if (p == OPUS_PHASES)
            i0++, p = 0;
        for (int j = 0; j < 2 * OPUS_TAPS; j++) {
            int64_t t = i0 - (OPUS_TAPS - 1) + j;
            int32_t v;
            if (t >= 0 && t < n)
                v = x[t];
            else if (loops && t >= n)
                v = x[loop + (uint32_t)((t - n) % len)];
            else if (loops && t < 0)   /* before the start of a loop from frame 0: its end */
                v = loop ? 0 : x[n - 1 - (uint32_t)((-t - 1) % n)];
            else
                v = 0;
            acc += (int64_t)v * k[p][j];
        }
        acc = (acc + 16384) >> 15;
        y[i] = (int16_t)(acc > 32767 ? 32767 : acc < -32768 ? -32768 : acc);
    }
    free(k);
    return y;
}

/* m frames of x at 48 kHz, looping from frame loop if loops, onto out as a
   stream of op_packets(m) packets at kbps, or each packet at its own rate
   in rates (bits a second) if rates is not 0 (pack/pick.h's); band: the
   rate it was made at, which says where the band ends */
static void opus_code_rates(mk_buf *out, const int16_t *x, uint32_t m, int loops, uint32_t loop, int kbps,
                            const int *rates, uint32_t band)
{
    static const int ends[4] = { 13, 17, 19, 21 };
    int bw = band <= 8000 ? 0 : band <= 16000 ? 1 : band <= 24000 ? 2 : 3, err;
    uint32_t packets = (m + OPUS_DELAY + OPUS_FRAMES - 1) / OPUS_FRAMES;
    CELTEncoder *e = mk_grow(0, (size_t)celt_encoder_get_size(1));
    opus_int16 pcm[OPUS_FRAMES];
    unsigned char pkt[1276];
    if (celt_encoder_init(e, OPUS_RATE, 1, 0) != OPUS_OK)
        mk_die("the coder does not start");
    err = opus_custom_encoder_ctl(e, CELT_SET_SIGNALLING(0));
    err |= opus_custom_encoder_ctl(e, OPUS_SET_COMPLEXITY(10));
    err |= opus_custom_encoder_ctl(e, OPUS_SET_VBR(1));
    err |= opus_custom_encoder_ctl(e, OPUS_SET_VBR_CONSTRAINT(0));
    err |= opus_custom_encoder_ctl(e, OPUS_SET_BITRATE(kbps * 1000));
    err |= opus_custom_encoder_ctl(e, CELT_SET_END_BAND(ends[bw]));
    err |= opus_custom_encoder_ctl(e, OPUS_SET_LSB_DEPTH(16));
    if (err != OPUS_OK)
        mk_die("the coder refuses its settings");
    for (uint32_t k = 0; k < packets; k++) {
        int n;
        for (uint32_t i = 0; i < OPUS_FRAMES; i++) {
            uint64_t t = (uint64_t)k * OPUS_FRAMES + i;
            pcm[i] = t < m ? x[t] : loops ? x[loop + (uint32_t)((t - m) % (m - loop))] : 0;
        }
        if (rates && opus_custom_encoder_ctl(e, OPUS_SET_BITRATE(rates[k])) != OPUS_OK)
            mk_die("the coder refuses a rate of %d", rates[k]);
        n = celt_encode_with_ec(e, pcm, OPUS_FRAMES, pkt + 1, 1275, NULL);
        if (n < 1)
            mk_die("the coder fails (%d)", n);
        pkt[0] = (unsigned char)((16 + 4 * bw + 3) << 3);   /* TOC: CELT, its band, 20 ms, mono, one frame */
        n++;
        if (n < 252)
            mk_le(out, (unsigned)n, 1);
        else
            mk_le(out, 252 + ((unsigned)n & 3), 1), mk_le(out, ((unsigned)n - 252) >> 2, 1);
        mk_put(out, pkt, (size_t)n);
    }
    free(e);
}

static void opus_code(mk_buf *out, const int16_t *x, uint32_t m, int loops, uint32_t loop, int kbps, uint32_t band)
{
    opus_code_rates(out, x, m, loops, loop, kbps, 0, band);
}

/* a recording: n frames of x at rate, looping from frame loop if loops, as a
   stream onto out; its frames at 48 kHz */
static uint32_t opus_stream(mk_buf *out, const int16_t *x, uint32_t n, uint32_t rate, int loops, uint32_t loop, int kbps)
{
    uint32_t m;
    int16_t *y = opus_resample(x, n, rate, loops, loop, &m);
    opus_code(out, y, m, loops, opus_at48(loop, rate), kbps, rate);
    free(y);
    return m;
}

#endif
