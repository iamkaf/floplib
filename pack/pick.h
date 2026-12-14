/* pack/pick.h: an Opus stream (pack/opus.h) of a recording, at the rates
   that keep it as accurate as a given coding in the fewest bytes, by a
   meter of masked error: for a maker (pack/sounds.c, and pack/opusenc.c,
   which pack/sounds.py runs).

   The meter compares a coding, decoded as a game decodes it (libopus's
   CELT decoder, fixed point), with the recording as pack/opus.h resampled
   it to 48 kHz, in cells of 1,024 frames (21 ms, Hann's window, every 512
   frames) and 80 bands of equal width in ERB (to 20 kHz; the 11 lowest,
   narrower than an FFT bin, are empty). A cell's mask is the recording's
   own energy spread across the bands, falling 10 dB an ERB above each
   band and 27 dB below, set 14 dB under, and never under 70 dB down from
   the loudest band of any cell. The masked error is the error's energy
   over the mask, a band and a cell at a time, summed: the coding whose
   sum is less is the more accurate. 10 log10 of its mean is 0 dB where
   the error sits at the mask on average.

   The coding to match (pick): Opus at kbps, flat; or, given its samples
   (like), a coding of the recording at its own rate, such as mu-law or
   ADPCM. The search: Opus flat at each of PK_RATES rates, and with each
   packet's rate by its level (a sound's quiet tail coded cheaper: the
   full rate while the packet's loudest 5 ms is within 6 or 10 dB of the
   sound's loudest, falling evenly in dB to 6 or 8 kbps 30 dB further
   down; a looping sound is coded flat), each from its lowest rate up,
   until one keeps the accuracy or costs as many bytes as the best so far.
   The fewest bytes that keep it win, the earlier on a tie; if none does,
   there is no pick (a short click, say, which mu-law keeps cleaner than
   Opus does at 128 kbps). Matching Opus at kbps, that coding itself is
   the first best, so a pick is never bigger than it.

   The meter is worked out in doubles with + - * / alone, in a fixed
   order, and with no contraction into fused multiply-adds, so it picks
   the same from gcc, clang and MSVC. */

#ifndef PACK_PICK_H
#define PACK_PICK_H

#define PACK_OPUS_DECODE 1             /* libopus's CELT decoder too */
#include "opus.h"

#if defined(__clang__) || defined(_MSC_VER)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#endif

#define PK_CELL  1024                  /* a cell's frames, and its FFT's */
#define PK_HOP   512
#define PK_BANDS 80
#define PK_RATES 34                    /* from 6 kbps to 128, an eighth of an octave apart */

static const int pk_rates[PK_RATES] = {
    6, 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 27, 29, 32, 35, 38, 41, 45, 49, 54, 59, 64, 70, 76, 83, 91,
    99, 108, 118, 128,
};

/* each band's first FFT bin (46.875 Hz each), and the last's end: bin k is
   in band floor(erb(k 46.875) / (erb(20000) / 80)), erb(f) = 21.4
   log10(1 + 0.00437 f) */
static const uint16_t pk_edges[PK_BANDS + 1] = {
    1, 1, 1, 1, 2, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 8, 8, 9, 10, 11, 11, 12, 13, 14, 15, 17, 18, 19, 20, 22, 23,
    25, 27, 28, 30, 32, 34, 37, 39, 42, 44, 47, 50, 53, 56, 60, 64, 67, 72, 76, 81, 86, 91, 96, 102, 108, 115, 121,
    129, 136, 144, 153, 162, 172, 182, 193, 204, 216, 229, 242, 256, 271, 287, 304, 322, 341, 360, 381, 404, 427,
};
#define PK_UP    0.3015254811236749    /* the spread a band up: 10^(-1.0 erb(20000) / 80), 10 dB an ERB */
#define PK_DOWN  0.039280305026912724  /* a band down: 10^(-2.7 erb(20000) / 80), 27 dB an ERB */
#define PK_UNDER 0.039810717055349734  /* 14 dB: 10^-1.4 */
#define PK_FLOOR 1e-7                  /* 70 dB */

/* 10 log10 r, r > 0: r halved or doubled into [1, 2), then ln by atanh's series */
static double pk_db(double r)
{
    double z, z2, p, s = 0;
    int e = 0;
    while (r >= 2)
        r /= 2, e++;
    while (r < 1)
        r *= 2, e--;
    z = (r - 1) / (r + 1), z2 = z * z, p = z;
    for (int k = 1; k <= 25; k += 2)
        s += p / k, p *= z2;
    return (e * 0.6931471805599453 + 2 * s) * 4.3429448190325182;
}

static double pk_win[PK_CELL], pk_cos[PK_CELL / 2], pk_sin[PK_CELL / 2];
static uint16_t pk_rev[PK_CELL];

static void pk_tables(void)
{
    static int made;
    if (made)
        return;
    made = 1;
    for (int i = 0; i < PK_CELL; i++) {
        double s = (double)opus_sinpi(((int64_t)(2 * i + 1) << 30) / (2 * PK_CELL)) / (1 << 30);
        int r = 0;
        pk_win[i] = s * s;             /* Hann's: sin^2(pi (i + 1/2) / N) */
        for (int b = 1; b < PK_CELL; b <<= 1)
            r = r << 1 | ((i & b) != 0);
        pk_rev[i] = (uint16_t)r;
    }
    for (int k = 0; k < PK_CELL / 2; k++) {
        int64_t t = ((int64_t)k << 31) / PK_CELL;   /* 2 k / N half turns, Q30 */
        pk_cos[k] = (double)opus_sinpi(t + ((int64_t)1 << 29)) / (1 << 30);
        pk_sin[k] = (double)opus_sinpi(t) / (1 << 30);
    }
}

/* the energy in each band of the cell of x (n frames, 0 past them) from frame at */
static void pk_cell(const double *x, int64_t n, int64_t at, double *band)
{
    double re[PK_CELL], im[PK_CELL];
    for (int i = 0; i < PK_CELL; i++) {
        int64_t t = at + i;
        re[pk_rev[i]] = t >= 0 && t < n ? x[t] * pk_win[i] : 0;
        im[pk_rev[i]] = 0;
    }
    for (int len = 2; len <= PK_CELL; len <<= 1)
        for (int i = 0; i < PK_CELL; i += len)
            for (int j = 0; j < len / 2; j++) {
                int k = j * (PK_CELL / len), a = i + j, b = a + len / 2;
                double c = pk_cos[k], s = pk_sin[k];
                double tr = re[b] * c + im[b] * s, ti = im[b] * c - re[b] * s;
                re[b] = re[a] - tr, im[b] = im[a] - ti;
                re[a] = re[a] + tr, im[a] = im[a] + ti;
            }
    for (int b = 0; b < PK_BANDS; b++) {
        double e = 0;
        for (int k = pk_edges[b]; k < pk_edges[b + 1]; k++)
            e += re[k] * re[k] + im[k] * im[k];
        band[b] = e;
    }
}

/* A recording's masks, a cell at a time. */
typedef struct {
    const int16_t *r;
    double *x;                         /* scratch: a signal as doubles */
    double *mask;                      /* cells by PK_BANDS */
    int64_t n, cells;
} pk_meter;

static void pk_meter_make(pk_meter *m, const int16_t *r, uint32_t n)
{
    double floor = 0;
    pk_tables();
    m->r = r, m->n = n, m->cells = ((int64_t)n + PK_HOP - 1) / PK_HOP + 1;
    m->x = mk_grow(0, sizeof *m->x * n);
    m->mask = mk_grow(0, sizeof *m->mask * (size_t)m->cells * PK_BANDS);
    for (uint32_t i = 0; i < n; i++)
        m->x[i] = r[i];
    for (int64_t c = 0; c < m->cells; c++) {
        double e[PK_BANDS], up[PK_BANDS], down[PK_BANDS], *mk = m->mask + c * PK_BANDS;
        pk_cell(m->x, m->n, c * PK_HOP - PK_HOP, e);
        for (int b = 0; b < PK_BANDS; b++) {
            up[b] = e[b] + (b ? up[b - 1] * PK_UP : 0);
            floor = e[b] > floor ? e[b] : floor;
        }
        for (int b = PK_BANDS - 1; b >= 0; b--)
            down[b] = e[b] + (b < PK_BANDS - 1 ? down[b + 1] * PK_DOWN : 0);
        for (int b = 0; b < PK_BANDS; b++)
            mk[b] = (up[b] + down[b] - e[b]) * PK_UNDER;
    }
    floor *= PK_FLOOR;
    floor = floor > 64 ? floor : 64;   /* and never under 16 bits' own grain */
    for (int64_t i = 0; i < m->cells * PK_BANDS; i++)
        m->mask[i] = m->mask[i] > floor ? m->mask[i] : floor;
}

static void pk_meter_free(pk_meter *m)
{
    free(m->x), free(m->mask);
}

/* the masked error of d, n frames like the recording's: the sum, each cell's bands' error over their mask */
static double pk_error(pk_meter *m, const int16_t *d)
{
    double sum = 0;
    for (int64_t i = 0; i < m->n; i++)
        m->x[i] = (double)(d[i] - m->r[i]);
    for (int64_t c = 0; c < m->cells; c++) {
        double e[PK_BANDS], *mk = m->mask + c * PK_BANDS;
        pk_cell(m->x, m->n, c * PK_HOP - PK_HOP, e);
        for (int b = 0; b < PK_BANDS; b++)
            if (pk_edges[b + 1] > pk_edges[b])
                sum += e[b] / mk[b];
    }
    return sum;
}

/* the masked error as dB: 10 log10 of its mean */
static inline double pk_error_db(const pk_meter *m, double sum)
{
    int bands = 0;
    for (int b = 0; b < PK_BANDS; b++)
        bands += pk_edges[b + 1] > pk_edges[b];
    return sum > 0 ? pk_db(sum / ((double)m->cells * bands)) : -999;
}

/* stream s (pack/opus.h's, of m frames) decoded as sound/opus.c decodes it, into d */
static void pk_decode(const mk_buf *s, uint32_t m, int16_t *d)
{
    static const int ends[4] = { 13, 17, 19, 21 };
    CELTDecoder *st = mk_grow(0, (size_t)celt_decoder_get_size(1));
    opus_int16 pcm[OPUS_FRAMES];
    size_t at = 0;
    uint64_t t = 0;
    if (celt_decoder_init(st, OPUS_RATE, 1) != OPUS_OK)
        mk_die("the decoder does not start");
    st->signalling = 0;
    while (at < s->n) {
        size_t n = s->b[at] < 252 ? s->b[at] : 252 + (s->b[at] & 3) + 4 * (size_t)s->b[at + 1];
        at += s->b[at] < 252 ? 1 : 2;
        st->end = ends[((s->b[at] >> 3) - 16) >> 2];
        if (celt_decode_with_ec(st, s->b + at + 1, (int)n - 1, pcm, OPUS_FRAMES, 0, 0) != OPUS_FRAMES)
            mk_die("the decoder fails");
        at += n;
        for (int i = 0; i < OPUS_FRAMES; i++, t++)   /* it lags the recording by OPUS_DELAY frames */
            if (t >= OPUS_DELAY && t - OPUS_DELAY < m)
                d[t - OPUS_DELAY] = pcm[i];
    }
    free(st);
}

/* Each packet's level: 10 log10 of how far the loudest 5 ms it codes
   (240 frames, in steps of 120, to the next's overlap) is under the
   sound's loudest, into db (1e9 for silence). */
static void pk_levels(const int16_t *x, uint32_t m, uint32_t packets, double *db)
{
    int64_t *loud = mk_grow(0, sizeof *loud * packets), most = 0;
    for (uint32_t k = 0; k < packets; k++) {
        loud[k] = 0;
        for (uint64_t s = (uint64_t)k * OPUS_FRAMES; s < (uint64_t)k * OPUS_FRAMES + OPUS_FRAMES; s += 120) {
            int64_t e = 0;
            for (uint64_t t = s; t < s + 240 && t < m; t++)
                e += (int64_t)x[t] * x[t];
            loud[k] = e > loud[k] ? e : loud[k];
        }
        most = loud[k] > most ? loud[k] : most;
    }
    for (uint32_t k = 0; k < packets; k++)
        db[k] = loud[k] ? pk_db((double)most / (double)loud[k]) : 1e9;
    free(loud);
}

/* the rate of each packet, bits a second: kbps while it is within knee dB of
   the loudest, least kbps 30 dB further down, evenly in dB between */
static void pk_shape(const double *db, uint32_t packets, int kbps, int knee, int least, int *rates)
{
    for (uint32_t k = 0; k < packets; k++) {
        double d = db[k] - knee, r = d <= 0 ? kbps : d >= 30 ? least : kbps - (kbps - least) * d / 30;
        rates[k] = (int)(r * 1000 + 0.5);
    }
}

/* A recording: n frames of x at rate, looping from frame loop if loops, as
   a stream onto out, as accurate as Opus at kbps (like 0) or as like (n
   frames at rate, as a game would play another coding of it), in the
   fewest bytes; its frames at 48 kHz, or 0 if no Opus here is as
   accurate as like, when out is as it was. */
static uint32_t pick_stream(mk_buf *out, const int16_t *x, uint32_t n, uint32_t rate, int loops, uint32_t loop, int kbps,
                            const int16_t *like)
{
    static const int shapes[5][2] = { { 0, 0 }, { 6, 6 }, { 6, 8 }, { 10, 6 }, { 10, 8 } };   /* knee dB, least kbps */
    uint32_t m, loop48 = opus_at48(loop, rate), packets;
    int16_t *y = opus_resample(x, n, rate, loops, loop, &m), *d;
    int *rates;
    double *db, target;
    mk_buf best = { 0 }, s = { 0 };
    int have = 0;
    pk_meter meter;
    packets = (m + OPUS_DELAY + OPUS_FRAMES - 1) / OPUS_FRAMES;
    d = mk_grow(0, sizeof *d * m);
    rates = mk_grow(0, sizeof *rates * packets);
    db = mk_grow(0, sizeof *db * packets);
    pk_meter_make(&meter, y, m);
    if (like) {
        uint32_t m2;
        int16_t *z = opus_resample(like, n, rate, loops, loop, &m2);
        target = pk_error(&meter, z);
        free(z);
    } else {
        opus_code(&best, y, m, loops, loop48, kbps, rate);
        pk_decode(&best, m, d);
        target = pk_error(&meter, d);
        have = 1;
    }
    pk_levels(y, m, packets, db);
    for (int sh = 0; sh < 5; sh++) {
        if (sh && loops)
            break;
        for (int i = 0; i < PK_RATES; i++) {
            double err;
            if (sh && shapes[sh][1] >= pk_rates[i])
                continue;
            if (sh)
                pk_shape(db, packets, pk_rates[i], shapes[sh][0], shapes[sh][1], rates);
            s.n = 0;
            opus_code_rates(&s, y, m, loops, loop48, pk_rates[i], sh ? rates : 0, rate);
            if (have && s.n >= best.n)
                break;
            pk_decode(&s, m, d);
            err = pk_error(&meter, d);
            if (err <= target) {
                mk_buf t = best;
                best = s, s = t, have = 1;
                break;
            }
        }
    }
    if (have)
        mk_put(out, best.b, best.n);
    free(best.b), free(s.b);
    pk_meter_free(&meter);
    free(y), free(d), free(rates), free(db);
    return have ? m : 0;
}

#endif
