/* synth.c: puddle's synth, segments to samples (internal.h, synth.h).

   A cascade/parallel formant synthesizer after Klatt 1980 and KLSYN88:

   - the source: a glottal pulse (KLGLOTT88, or a smooth one), tilted, with
     breath in it; aspiration noise; and a voice bar, the pulse low-passed;
   - the cascade: a nasal pole and zero, then F7 down to F1, for voicing and
     aspiration;
   - the parallel branch: frication noise through two band-pass peaks
     (the first doubled) and a bypass, for fricatives and bursts.

   Each sound has targets for F1 to F3, and each consonant loci its
   neighbouring vowels' formants move from (onset = locus + k (vowel -
   locus)), so the formants glide through each segment from one boundary
   value to its targets and on to the next. Stops close, burst and aspirate;
   the pitch runs straight from one vowel's to the next. */

#include "synth.h"

#define ONE (1 << 30)

enum { VOW, DIP, LIQ, NAS, STP, FRC, AFR, HHK, PAU, BRE };
#define VOICED 16
#define KINDOF(p) (ph[p][KIND] & 15)

/* Each sound, a woman's (slt's), for a tract of 150, a row of fields:
   KIND, kind | VOICED; AV, its voicing, dB; AN, its noise, dB: frication,
   or a stop's burst, or aspiration for h; TR, how long a vowel beside it
   takes to move from its locus, ms; F1 to F3, its targets, Hz; B1 to B3,
   their widths, Hz; G1 to G3, a diphthong's second targets; L1 to L3, its
   loci, Hz, and K1 to K3, how far toward a vowel's formants a vowel's onset
   starts from them, /256; NZ, a nasal's zero, Hz; two noise peaks, P1 W1
   A1 and P2 W2 A2: centre (Hz, or 1 for F2's and 2 for F3's), width, Hz,
   and gain, dB; BY, the noise beside the peaks, dB.
   Then the voice's own: F4 to F7 and their widths, the nasal pole and
   their widths, the voice bar, dB, a burst's length, ms, the most of a
   voiceless stop the release takes, ms, aspiration after a burst, dB
   below it, how much wider F1 is while the glottis is open and silent,
   Hz, and a vowel's nasal zero beside a nasal, Hz, over how long, ms. Written by tools/synth_params.py. */
enum { KIND, AV, AN, TR, F1, F2, F3, B1, B2, B3, G1, G2, G3, L1, L2, L3, K1, K2, K3, NZ,
       P1, W1, A1, P2, W2, A2, BY, NF };
enum { GF4, GB4, GF5, GB5, GF6, GB6, GF7, GB7, GFNP, GBNP, GBNZ, GBAR, GBURST, GREL, GASP, GBWA, GNZV, GNAS, GTR1, NG };
#ifdef SYNTH_DEV
#define TABLE
#else
#define TABLE const
#endif
/* TABLE BEGIN: tools/synth_params.py writes what follows, to TABLE END */
static TABLE uint16_t ph[MP_SOUNDS][NF] = {
    { 16, 60, 0, 40, 349, 2755, 3487, 33, 161, 241, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* iy */
    { 16, 60, 0, 40, 543, 2260, 3323, 84, 176, 239, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* ih */
    { 17, 60, 0, 40, 584, 2379, 3323, 39, 176, 198, 422, 2597, 3111, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* ey */
    { 16, 60, 0, 40, 690, 2120, 3269, 129, 176, 210, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* eh */
    { 16, 60, 0, 40, 870, 1980, 3215, 145, 192, 273, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* ae */
    { 16, 60, 0, 40, 854, 1380, 3105, 161, 161, 257, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* aa */
    { 16, 60, 0, 40, 737, 1214, 3051, 145, 145, 241, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* ao */
    { 17, 60, 0, 40, 654, 1618, 3051, 129, 145, 185, 497, 1220, 2997, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* ow */
    { 16, 60, 0, 40, 560, 1600, 3051, 129, 161, 185, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* uh */
    { 16, 60, 0, 40, 373, 1874, 2942, 71, 161, 224, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* uw */
    { 16, 60, 0, 40, 754, 1615, 3160, 145, 176, 198, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* ah */
    { 16, 60, 0, 40, 634, 1949, 3105, 117, 209, 260, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* ax */
    { 16, 60, 0, 40, 575, 1653, 2071, 129, 176, 209, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* er */
    { 17, 60, 0, 40, 831, 1623, 3160, 139, 161, 239, 598, 2298, 3150, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* ay */
    { 17, 60, 0, 40, 835, 1793, 3105, 161, 161, 224, 668, 1178, 3051, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* aw */
    { 17, 60, 0, 40, 533, 1077, 3051, 99, 135, 241, 520, 2229, 3189, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* oy */
    { 20, 0, 49, 24, 250, 1000, 2400, 80, 120, 180, 0, 0, 0, 270, 1453, 2825, 64, 191, 35, 0, 0, 0, 3, 400, 2500, 46, 24 }, /* b */
    { 20, 0, 62, 67, 250, 1900, 2900, 80, 120, 180, 0, 0, 0, 270, 2170, 3162, 72, 102, 10, 0, 2900, 1500, 42, 5419, 3214, 30, 5 }, /* d */
    { 20, 0, 65, 32, 250, 2300, 2500, 80, 120, 180, 0, 0, 0, 264, 3216, 3042, 112, 178, 27, 0, 1, 964, 41, 2, 1286, 35, 5 }, /* g */
    { 4, 0, 50, 34, 250, 1000, 2400, 80, 120, 180, 0, 0, 0, 205, 1050, 2600, 48, 155, 48, 0, 0, 0, 0, 400, 900, 56, 0 }, /* p */
    { 4, 0, 63, 67, 250, 1900, 2900, 80, 120, 180, 0, 0, 0, 227, 2153, 3115, 48, 94, 10, 0, 3752, 2410, 36, 5419, 3214, 46, 30 }, /* t */
    { 4, 0, 66, 54, 250, 2300, 2500, 80, 120, 180, 0, 0, 0, 221, 3034, 3202, 64, 164, 10, 0, 1, 964, 50, 2, 1286, 39, 14 }, /* k */
    { 5, 0, 52, 26, 300, 1000, 2400, 80, 120, 180, 0, 0, 0, 200, 1149, 2789, 24, 192, 10, 0, 4989, 6428, 32, 0, 0, 3, 34 }, /* f */
    { 21, 43, 49, 50, 300, 1000, 2400, 80, 120, 180, 0, 0, 0, 257, 991, 2582, 88, 230, 190, 0, 5835, 2380, 16, 0, 0, 5, 30 }, /* v */
    { 5, 0, 46, 28, 300, 1600, 2700, 80, 120, 180, 0, 0, 0, 246, 1876, 2987, 64, 106, 10, 0, 5663, 4945, 26, 0, 0, 0, 36 }, /* th */
    { 21, 43, 42, 56, 300, 1600, 2700, 80, 120, 180, 0, 0, 0, 246, 1833, 2992, 96, 176, 186, 0, 5697, 3145, 27, 0, 0, 0, 33 }, /* dh */
    { 5, 0, 65, 60, 300, 1800, 2900, 80, 120, 180, 0, 0, 0, 200, 1858, 3122, 24, 116, 10, 0, 6670, 1794, 46, 7875, 2500, 38, 28 }, /* s */
    { 21, 43, 60, 60, 300, 1800, 2900, 80, 120, 180, 0, 0, 0, 200, 1926, 3093, 24, 108, 10, 0, 6201, 1929, 44, 7054, 2172, 36, 20 }, /* z */
    { 5, 0, 63, 38, 300, 2100, 2700, 80, 120, 180, 0, 0, 0, 200, 2654, 3072, 40, 141, 10, 0, 3829, 1500, 47, 5500, 1785, 44, 22 }, /* sh */
    { 21, 48, 48, 40, 300, 2100, 2700, 80, 120, 180, 0, 0, 0, 240, 2100, 2700, 80, 130, 140, 0, 2800, 600, 36, 4500, 1500, 30, 0 }, /* zh */
    { 7, 0, 62, 18, 500, 1500, 2700, 80, 120, 180, 0, 0, 0, 284, 1719, 2905, 255, 231, 239, 0, 0, 0, 0, 0, 0, 0, 0 }, /* hh */
    { 6, 0, 62, 60, 300, 2100, 2700, 80, 120, 180, 0, 0, 0, 200, 2451, 3118, 32, 129, 10, 0, 3696, 1560, 46, 5040, 3450, 44, 10 }, /* ch */
    { 22, 39, 61, 60, 300, 2100, 2700, 80, 120, 180, 0, 0, 0, 258, 2815, 3353, 56, 148, 10, 0, 3829, 1820, 46, 5313, 1785, 41, 10 }, /* jh */
    { 19, 59, 0, 24, 251, 1128, 2530, 44, 192, 153, 0, 0, 0, 233, 1492, 3022, 56, 183, 10, 751, 0, 0, 0, 0, 0, 0, 0 }, /* m */
    { 19, 59, 0, 46, 251, 1856, 3051, 59, 192, 107, 0, 0, 0, 252, 2162, 3309, 24, 84, 10, 1334, 0, 0, 0, 0, 0, 0, 0 }, /* n */
    { 19, 58, 0, 28, 251, 2402, 2565, 60, 148, 126, 0, 0, 0, 233, 2534, 2839, 40, 228, 198, 3552, 0, 0, 0, 0, 0, 0, 0 }, /* ng */
    { 18, 57, 0, 37, 474, 1003, 3410, 129, 192, 184, 0, 0, 0, 439, 1263, 3337, 84, 127, 10, 0, 0, 0, 0, 0, 0, 0, 0 }, /* l */
    { 18, 62, 0, 37, 377, 1440, 1800, 129, 192, 117, 0, 0, 0, 378, 1622, 2276, 52, 128, 10, 0, 0, 0, 0, 0, 0, 0, 0 }, /* r */
    { 18, 60, 0, 41, 296, 795, 2615, 129, 192, 289, 0, 0, 0, 336, 750, 2659, 68, 30, 50, 0, 0, 0, 0, 0, 0, 0, 0 }, /* w */
    { 18, 51, 0, 64, 286, 2839, 3487, 44, 144, 249, 0, 0, 0, 284, 2696, 3339, 44, 52, 44, 0, 0, 0, 0, 0, 0, 0, 0 }, /* y */
    { 8, 0, 0, 0, 500, 1500, 2700, 80, 120, 180, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* pau */
    { 9, 0, 40, 0, 600, 1600, 2700, 80, 120, 180, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, /* breath */
};
static TABLE uint16_t gl[NG] = { 4505, 150, 5400, 281, 6110, 281, 6528, 422, 270, 100, 100, 42, 8, 45, 72, 250, 450, 50, 24 };
/* TABLE END */

#ifdef SYNTH_DEV
void mp_synth_set(int p, int f, int x);
void mp_synth_set(int p, int f, int x)
{
    if (p < 0 && f < NG)
        gl[f] = (uint16_t)x;
    else if (p < MP_SOUNDS && f < NF)
        ph[p][f] = (uint16_t)x;
}
#endif

/* A man's formants against a woman's, /256, for a tract of 128: Peterson
   and Barney's men against their women, near enough. */
static const uint16_t manly[3] = { 210, 218, 224 };

/* 2^(i/48), Q15 */
static const uint16_t qst[48] = {
    32768, 33245, 33728, 34219, 34716, 35221, 35734, 36254, 36781, 37316, 37859, 38409,
    38968, 39535, 40110, 40693, 41285, 41886, 42495, 43113, 43740, 44376, 45022, 45677,
    46341, 47015, 47699, 48393, 49097, 49811, 50535, 51270, 52016, 52773, 53540, 54319,
    55109, 55911, 56724, 57549, 58386, 59235, 60097, 60971, 61858, 62757, 63670, 64596,
};

/* An amplitude for d dB, 1 << 12 at 60 dB, 0 at 0 dB or below. */
static int32_t amp(int32_t d)
{
    int32_t q = (d - 60) * 8, o;
    if (d <= 0)
        return 0;
    o = q >= 0 ? q / 48 : -((47 - q) / 48);
    q = 4096 * qst[q - o * 48] >> 15;
    return o < 0 ? (o < -20 ? 0 : q >> -o) : q << (o > 8 ? 8 : o);
}

int32_t mp_noise(yapper *y)
{
    y->seed = y->seed * 1664525u + 1013904223u;
    return (int32_t)(y->seed >> 16) - (int32_t)(y->seed >> 15 & 0x10000);   /* the top half, signed */
}

/* ------------------------------------------------------------------ resonators */

/* A two-pole resonator at fr Hz, bw Hz wide (Klatt 1980, eq. 2): cos and
   exp by their series, in Q30, close enough below 10 kHz. c[1] and c[2]
   are the feedback; c[0] the input's gain, set for gain 1 at 0 Hz, or with
   peak, for gain 1 at the peak with a zero at 0 Hz and at half the rate.
   Kept to 9 kHz and 4 kHz wide, where the series hold and nothing
   overflows. */
static void coef(int64_t *c, int32_t fr, int32_t bw, int peak)
{
    fr = fr < 0 ? 0 : fr > 9000 ? 9000 : fr;
    bw = bw < 0 ? 0 : bw > 4000 ? 4000 : bw;
    int64_t th = (int64_t)fr * 152981, x = th * th >> 30, x2 = x * x >> 30;
    int64_t u = (int64_t)bw * 76490, u2 = u * u >> 30;
    int64_t cs = ONE - x / 2 + x2 / 24 - (x2 * x >> 30) / 720 + (x2 * x2 >> 30) / 40320;
    int64_t r = ONE - u + u2 / 2 - (u2 * u >> 30) / 6;
    c[1] = 2 * r * cs >> 30;
    c[2] = -(r * r >> 30);
    c[0] = peak ? (ONE + c[2]) / 2 : ONE - c[1] - c[2];
}

/* A band-pass resonator (coef's peak), given its input less the input two
   samples back. */
static int32_t band(yapper *y, int i, int32_t d)
{
    int32_t o = (int32_t)((y->k[i][0] * d + y->k[i][1] * y->z[i][0] + y->k[i][2] * y->z[i][1] + (1 << 29)) >> 30);
    y->z[i][1] = y->z[i][0];
    y->z[i][0] = o;
    return o;
}

static int32_t res(yapper *y, int i, int32_t x)
{
    int32_t o = (int32_t)((y->k[i][0] * x + y->k[i][1] * y->z[i][0] + y->k[i][2] * y->z[i][1] + (1 << 29)) >> 30);
    y->z[i][1] = y->z[i][0];
    y->z[i][0] = o;
    return o;
}

/* ------------------------------------------------------------------ the plan of a segment */

enum { R1, R2, R3, R4, R5, R6, R7, RNP, RNZ, RN0, RN1, RNX };

/* The segment before or after i that is said (its length not 0), or -1. */
static int near(const yapper *y, int i, int d)
{
    for (i += d; i >= 0 && i < (int)y->nseg; i += d)
        if (y->seg[i].ms)
            return i;
    return -1;
}

static int kind(const yapper *y, int i)
{
    return i < 0 ? PAU : KINDOF(y->seg[i].ph);
}

/* Formant frequency f, Hz, for formant j, scaled for the voice's tract. */
static int32_t scaled(const yapper *y, int32_t f, int j)
{
    return y->v.style & YAP_WOMAN ? f * y->v.tract / 150 : f * manly[j] / 256 * y->v.tract / 128;
}

/* Formant j's target at the start (end 0) or end (1) of segment i, scaled
   for the voice. h and a pause take the next sound's, or the last's. */
static int32_t target(const yapper *y, int i, int j, int end)
{
    int p = y->seg[i].ph, k = KINDOF(p), n;
    int32_t f;
    if (k == HHK || k == PAU) {
        n = near(y, i, 1);
        if (n >= 0 && kind(y, n) != PAU && kind(y, n) != HHK)
            return target(y, n, j, 0);
        n = near(y, i, -1);
        if (n >= 0 && kind(y, n) != PAU && kind(y, n) != HHK)
            return target(y, n, j, 1);
    }
    f = end && ph[p][G1 + j] ? ph[p][G1 + j] : ph[p][F1 + j];
    if (p == 6 && j < 2 && (n = near(y, i, 1)) >= 0 && y->seg[n].ph == 37)
        f = j ? 1069 : 536;                             /* ao before r, "or": closer, rounder */
    if (p == 1 && j < 2 && (n = near(y, i, 1)) >= 0 && y->seg[n].ph == 37)
        f = j ? 2567 : 435;                             /* ih before r, "ear": nearly iy */
    return scaled(y, f, j);
}

static int vocalic(int k)
{
    return k == VOW || k == DIP || k == HHK;
}

/* The boundary between segments a and b for formant j: the value on a's
   side, *l, and on b's, *r, and how long each side takes to move there,
   in ms (*tl in a, *tr in b). */
static void edge(const yapper *y, int a, int b, int j, int32_t *l, int32_t *r, int32_t *tl, int32_t *tr)
{
    int ka = kind(y, a), kb = kind(y, b);
    int32_t va = a >= 0 ? target(y, a, j, 1) : 0, vb = b >= 0 ? target(y, b, j, 0) : 0;
    *tl = *tr = 0;
    if (ka == PAU || ka == BRE) {
        *l = *r = vb;
        return;
    }
    if (kb == PAU || kb == BRE) {
        *l = *r = va;
        return;
    }
    if (vocalic(ka) && vocalic(kb)) {                   /* vowel to vowel: halfway */
        *l = *r = (va + vb) / 2;
        *tl = ph[y->seg[a].ph][TR];
        *tr = ph[y->seg[b].ph][TR];
    } else if (vocalic(ka) || vocalic(kb)) {            /* a consonant and a vowel: the locus */
        int c = vocalic(ka) ? b : a, p = y->seg[c].ph;
        int32_t v = vocalic(ka) ? va : vb, lo = scaled(y, ph[p][L1 + j], j);
        /* The tongue closes farther back for k and g next to aa, ao,
           ow and uh. Their release and the vowel edge share a lower F2. */
        int vowel = y->seg[vocalic(ka) ? a : b].ph;
        if ((p == 21 || p == 18) && j == 1 && vowel >= 5 && vowel <= 8)
            lo = scaled(y, 1850, j);
        int32_t on = lo + (v - lo) * ph[p][K1 + j] / 256, own = vocalic(ka) ? vb : va;
        int32_t t = ph[p][TR], tc = KINDOF(p) == LIQ ? 1000 : 0;
        if (j == 0 && !tc && t > gl[GTR1])            /* F1 moves quicker than F2 and F3 */
            t = gl[GTR1];
        /* a liquid glides from it; a stop's closure holds it, silent; a
           fricative or nasal jumps to its own */
        *l = vocalic(ka) ? on : (tc || KINDOF(p) == STP ? on : own);
        *r = vocalic(ka) ? (tc || KINDOF(p) == STP ? on : own) : on;
        *tl = vocalic(ka) ? t : tc;
        *tr = vocalic(ka) ? tc : t;
    } else if ((ka == STP || ka == AFR) && kb == LIQ) {
        /* a stop releases into a liquid (tr, bl, gw) with F2 at its locus,
           as into a vowel, and the liquid's own F1 and F3 */
        int p = y->seg[a].ph;
        int32_t lo = scaled(y, ph[p][L1 + j], j);
        *l = *r = j == 1 ? lo + (vb - lo) * ph[p][K1 + j] / 256 : vb;
        *tr = j == 1 ? ph[p][TR] : 0;
    } else if (ka == LIQ && kb == LIQ) {
        *l = *r = (va + vb) / 2;
        *tl = *tr = 1000;
    } else {
        *l = va;
        *r = vb;
    }
}

/* ms to control steps */
static int32_t steps(int32_t ms)
{
    return ms * 63 / 50;
}

/* The formants' plan for segment y->at, just begun: each one's start, its
   targets and end, and how long it takes to leave the start and to reach
   the end. */
static void plan(yapper *y)
{
    int i = (int)y->at, a = near(y, i, -1), b = near(y, i, 1), j;
    int pa = a >= 0 ? y->seg[a].ph : MP_PAU;
    int32_t d, x, t1, t2, t3;

    /* A t between a vowel (or n, l, r) and an unstressed vowel is tapped:
       a flick of the tongue, voiced, without a burst, and 25 ms at most;
       held longer, its closure hums like an n ("kettle", "candle"). */
    y->tap = y->seg[i].ph == 20 && b >= 0 && MP_VOWEL(y->seg[b].ph) && !y->seg[b].stress
             && (MP_VOWEL(pa) || pa == 34 || pa == 36 || pa == 37);
    if (y->tap && y->seg[i].ms > 25) {
        y->seg[i].ms = 25;
        y->left = y->total = (uint32_t)steps(25);
    }
    d = (int32_t)y->total;

    for (j = 0; j < 3; j++) {
        int32_t tin, tout, s;
        edge(y, a, i, j, &x, &y->fx[j][0], &t1, &t2);
        edge(y, i, b, j, &y->fx[j][3], &x, &t3, &t1);
        tin = steps(t2);
        tout = steps(t3);
        y->fx[j][1] = target(y, i, j, 0);
        y->fx[j][2] = target(y, i, j, 1);
        if ((s = tin + tout) > d) {                     /* glides that overlap meet */
            tin = tin * d / s;
            tout = d - tin;
        }
        if (KINDOF(y->seg[i].ph) == DIP && (s = tin + tout) > d / 2) {
            tin = tin * d / 2 / s;                      /* a diphthong glides through its middle */
            tout = tout * d / 2 / s;
        }
        y->tin[j] = tin;
        y->tout[j] = tout;
    }

    /* A stop's release, from its end: a voiceless one aspirates before a
       stressed vowel, less before another, hardly after s; a tapped t
       hardly at all; a voiced one releases at its end. "this track" aspirates its t: the
       s is another word's. t and d before r release as ch and jh do, for
       25 ms: the tongue is already back for the r. g and k burst for 16 ms,
       as a velar's slow release does. */
    y->rel = 0;
    y->aff = 0;
    if (KINDOF(y->seg[i].ph) == STP) {
        int p = y->seg[i].ph, v = b >= 0 && MP_VOWEL(y->seg[b].ph), s = v && y->seg[b].stress;
        if (ph[p][KIND] & VOICED)
            y->rel = steps(8);
        else if (pa == 26 && !(y->seg[i].flags & MP_WORD))      /* s, in its word */
            y->rel = steps(10);
        else if (y->tap)
            y->rel = steps(5);
        else
            y->rel = steps(s || !v ? gl[GREL] : gl[GREL] * 2 / 3);
        if ((p == 17 || p == 20) && b >= 0 && y->seg[b].ph == 37) {    /* d, t before r */
            y->aff = p == 20 ? 31 : 32;
            if (y->rel < steps(25))
                y->rel = steps(25);
        }
        if ((p == 18 || p == 21) && y->rel < steps(16))                 /* g, k */
            y->rel = steps(16);
        if (y->rel > d * 3 / 5)
            y->rel = d * 3 / 5;
    } else if (KINDOF(y->seg[i].ph) == AFR)
        y->rel = d * 3 / 5;
    if (KINDOF(y->seg[i].ph) == STP) {
        /* the closure moves from the locus before it to the one after, and
           the release and aspiration keep that */
        for (j = 0; j < 3; j++) {
            y->fx[j][1] = y->fx[j][0];
            y->fx[j][2] = y->fx[j][3];
            y->tin[j] = 0;
            y->tout[j] = y->rel;
        }
    }
    /* a vowel beside a nasal is nasalized toward it */
    y->nas = vocalic(KINDOF(y->seg[i].ph)) ? (kind(y, a) == NAS) | (kind(y, b) == NAS) << 1 : 0;
}

/* 3t^2 - 2t^3 for t = a / b, Q15 */
static int32_t ease(int32_t a, int32_t b)
{
    int32_t t = b > 0 ? (int32_t)((int64_t)a * 32768 / b) : 32768;
    t = t < 0 ? 0 : t > 32768 ? 32768 : t;
    return (int32_t)((int64_t)(t * t >> 15) * (98304 - 2 * t) >> 15);
}

static int32_t track(const int32_t *x, int32_t pos, int32_t tin, int32_t tout, int32_t d)
{
    if (pos < tin)
        return x[0] + (int32_t)((int64_t)(x[1] - x[0]) * ease(pos, tin) >> 15);
    if (pos >= d - tout)
        return x[2] + (int32_t)((int64_t)(x[3] - x[2]) * ease(pos - (d - tout) + 1, tout) >> 15);
    /* a diphthong holds its first targets to two fifths of its length, then glides */
    if (tin < d * 2 / 5)
        tin = d * 2 / 5 < d - tout ? d * 2 / 5 : d - tout;
    return x[1] + (int32_t)((int64_t)(x[2] - x[1]) * ease(pos - tin, d - tin - tout) >> 15);
}

/* ------------------------------------------------------------------ the pitch
   Straight from one anchor to the next. A vowel anchors its pitch at its
   middle; a segment whose pitch moves anchors its start and its end. A
   pause holds, then jumps to the next phrase's first pitch. */

static int anchored(const mp_seg *g)
{
    return g->f0[0] && (MP_VOWEL(g->ph) || g->f0[0] != g->f0[1]);
}

/* The next anchor after now, segment y->at with y->left steps of it to go:
   its pitch in *f and how far ahead, in steps. 0 if there is none. Past a
   pause, the next phrase's first pitch, from the pause's end. */
static int ahead(const yapper *y, int32_t *f, int32_t *dist)
{
    int32_t t = -(int32_t)(y->total - y->left), hold = -1;   /* the segment's start, from now */
    uint32_t i;
    for (i = y->at; i < y->nseg; i++) {
        const mp_seg *g = &y->seg[i];
        int32_t d = steps(g->ms), at = -1;
        if (g->ph == MP_PAU && t + d > 0 && hold < 0)
            hold = t + d;
        else if (anchored(g)) {
            if (g->f0[0] == g->f0[1])
                at = t + d / 2;
            else
                at = t > 0 ? t : t + d;
            *f = at == t + d ? g->f0[1] : g->f0[0];
        }
        if (at > 0) {
            *dist = hold >= 0 ? hold : at;
            return 1;
        }
        t += d;
    }
    return 0;
}

static void next_anchor(yapper *y)
{
    int32_t f, d;
    y->pa = y->pb;
    y->pe = 0;
    if (ahead(y, &f, &d)) {
        y->pb = f;
        y->pd = d > 0 ? d : 1;
    } else
        y->pd = 1 << 30;
}

/* ------------------------------------------------------------------ control */

void mp_synth_start(yapper *y)
{
    int32_t f, d;
    int j;
    y->at = 0;
    y->left = y->total = y->nseg ? (uint32_t)steps(y->seg[0].ms) : 0;
    while (y->at < y->nseg && !y->left)
        if (++y->at < y->nseg)
            y->left = y->total = (uint32_t)steps(y->seg[y->at].ms);
    if (y->at < y->nseg)
        plan(y);
    for (j = 0; j < 3; j++)
        y->form[j] = y->at < y->nseg ? y->fx[j][0] : 500 * (2 * j + 1);
    y->pb = y->v.pitch * 16;
    y->pd = 1;
    y->pe = 1;
    if (ahead(y, &f, &d))
        y->pb = f;
    y->pa = y->pb;
    next_anchor(y);
    y->f0 = y->pa;
    y->av = y->avs = y->ah = y->af = 0;
    for (j = 0; j < 3; j++)
        y->ng[j] = 0;
}

void mp_synth_control(yapper *y)
{
    const yap_voice *v = &y->v;
    int32_t tav = 0, tavs = 0, tah = 0, taf = 0, tng[3] = { 0, 0, 0 }, fe, tri, open;
    int32_t nzf = 0, nf[2] = { 1000, 3000 }, nb[2] = { 500, 500 }, bw[3] = { 100, 100, 100 };
    int j, burst = 0;

    while (y->at < y->nseg && !y->left)
        if (++y->at < y->nseg && (y->left = y->total = (uint32_t)steps(y->seg[y->at].ms)))
            plan(y);
    if (y->at < y->nseg) {
        const mp_seg *e = &y->seg[y->at];
        const uint16_t *p = ph[e->ph];
        int32_t d = (int32_t)y->total, pos = d - (int32_t)y->left, k = p[KIND] & 15, a = e->amp;
        int voiced = p[KIND] & VOICED;
        y->left--;
        for (j = 0; j < 3; j++) {
            /* at most 250 Hz a millisecond: a loud resonator whose
               frequency jumps rings out as a click */
            int32_t f = track(y->fx[j], pos, y->tin[j], y->tout[j], d) - y->form[j];
            y->form[j] += f > 200 ? 200 : f < -200 ? -200 : f;
            bw[j] = p[B1 + j];
        }
        y->warm = k == HHK;
        if (k == STP || k == AFR) {
            /* closed, then the burst, then (voiceless) aspiration to the end */
            int32_t rel = y->rel, bd = k == AFR ? d : steps(y->aff ? 25 : e->ph == 18 || e->ph == 21 ? 16 : gl[GBURST]);
            if (y->tap) {
                voiced = 1;
                bd = 0;
            }
            if (pos < d - rel) {
                if (voiced)
                    tavs = gl[GBAR];                    /* a voice bar */
                if (y->tap)
                    tav = gl[GBAR] + 4;
            } else if (pos < d - rel + bd) {
                if (y->aff)
                    p = ph[y->aff];
                taf = p[AN];
                burst = 1;
                if (voiced)
                    tav = p[AV] ? p[AV] : 54;           /* voiced from its burst on */
            } else if (voiced)
                tav = p[AV] ? p[AV] : 54;
            else
                tah = gl[GASP];
            if (k == AFR && voiced && pos >= d - rel)
                tav = p[AV];
        } else if (k == FRC) {
            taf = p[AN];
            burst = 1;
            tav = p[AV];
            tavs = p[AV] ? p[AV] - 6 : 0;
        } else if (k == HHK || k == BRE) {
            tah = p[AN];
            tav = p[AV];
        } else if (k != PAU)
            tav = p[AV];
        if (burst) {
            for (j = 0; j < 2; j++) {
                int32_t c = p[P1 + 3 * j];
                nf[j] = c == 1 ? y->form[1] : c == 2 ? y->form[2] : scaled(y, c, 2);
                nb[j] = p[W1 + 3 * j];
                tng[j] = c ? amp(p[A1 + 3 * j]) : 0;
            }
            tng[2] = amp(p[BY]);
        }
        if (k == NAS)
            nzf = scaled(y, p[NZ], 1);
        else if (y->nas) {
            int32_t w = steps(gl[GNAS]), q = 0;
            if (y->nas & 1 && pos < w)
                q = w - pos;
            if (y->nas & 2 && pos > d - w && pos - (d - w) > q)
                q = pos - (d - w);
            if (q)
                nzf = gl[GFNP] + (scaled(y, gl[GNZV], 1) - gl[GFNP]) * q / w;
        }
        /* the loudness prosody gave it, 128 as usual */
        tav = amp(tav) * a >> 7;
        tavs = amp(tavs) * a >> 7;
        tah = amp(tah) * (k == BRE ? a : 128) >> 7;
        taf = amp(taf) * a >> 7;
    }
    y->av += (tav - y->av) >> 2;
    y->avs += (tavs - y->avs) >> 2;
    y->ah += (tah - y->ah) >> 2;
    y->af += (taf - y->af) >> 1;
    for (j = 0; j < 3; j++)
        y->ng[j] += (tng[j] - y->ng[j]) >> 1;
    if (y->hushed)
        y->lvl -= 11;

    /* The pitch: from one anchor to the next, then flutter and tremor. */
    if (++y->pe >= y->pd)
        next_anchor(y);
    y->f0 = y->pa + (int32_t)((int64_t)(y->pb - y->pa) * y->pe / y->pd);
    y->wob[0] += (mp_noise(y) - y->wob[0]) >> 4;
    y->wob[1] += (mp_noise(y) - y->wob[1]) >> 7;
    fe = y->f0 + (int32_t)((int64_t)y->f0 * ((y->wob[0] + 4 * y->wob[1]) * v->flutter >> 8) >> 15);
    y->trem += 5 * 65536 * BLK / 44100 * 11 / 10;
    tri = (y->trem & 65535) < 32768 ? (int32_t)(y->trem & 65535) - 16384 : 49152 - (int32_t)(y->trem & 65535);
    fe += (int32_t)((int64_t)fe * (tri * v->tremor >> 8) >> 18);
    if (fe < 16 * 20)
        fe = 16 * 20;
    y->inc = (uint32_t)((int64_t)fe * 6087);

    /* The resonators. */
    /* While it aspirates, the open glottis damps F1 (and F2 a little). */
    open = (int32_t)((int64_t)gl[GBWA] * y->ah / (y->ah + y->av + 1));
    bw[0] += open + v->breath / 4 + v->b1;
    bw[1] += open / 3;
    for (j = 0; j < 3; j++)
        coef(y->k[j], y->form[j] < 100 ? 100 : y->form[j], bw[j], 0);
    for (j = 0; j < 4; j++)
        coef(y->k[R4 + j], scaled(y, gl[GF4 + 2 * j], 2), gl[GB4 + 2 * j], 0);
    coef(y->k[RNP], gl[GFNP], gl[GBNP], 0);
    coef(y->k[RNZ], nzf > 150 ? nzf : gl[GFNP], nzf > 150 ? gl[GBNZ] : gl[GBNP], 0);
    y->nzg = (int32_t)(((int64_t)1 << 44) / y->k[RNZ][0]);
    for (j = 0; j < 2; j++)
        coef(y->k[RN0 + j], nf[j] < 200 ? 200 : nf[j] > 9000 ? 9000 : nf[j], nb[j] < 100 ? 100 : nb[j], 1);
}

/* ------------------------------------------------------------------ sound */

int32_t mp_synth_sample(yapper *y)
{
    const yap_voice *v = &y->v;
    int32_t g = 0, n = mp_noise(y), x, s, m;
    int open = y->phase < (uint32_t)v->oq << 24;

    y->phase += y->inc + y->jit;
    if (y->phase < y->inc + y->jit) {           /* a new period: jitter, shimmer */
        y->jit = (uint32_t)((int64_t)y->inc * mp_noise(y) >> 23);
        y->shim = 256 + (mp_noise(y) >> 12);
    }
    if (open && v->style & YAP_SMOOTH) {
        /* A smooth glottis: the flow rises and falls as smoothsteps, 60% of
           the open time up and 40% down, and closes gently. Its derivative
           drives the tract. */
        int32_t t = (int32_t)((y->phase >> 9) / v->oq), u, q;
        q = t < 19661 ? (int32_t)((int64_t)t * 32768 / 19661) : (int32_t)((int64_t)(32768 - t) * 32768 / 13107);
        q = q > 32768 ? 32768 : q < 0 ? 0 : q;
        u = (int32_t)((int64_t)q * q >> 15) * (98304 - 2 * q) >> 16;
        g = (int32_t)(((int64_t)(u - y->uprev) * ((int64_t)v->oq << 24) / (y->inc ? y->inc : 1)) >> 1);
        y->uprev = u;
    } else if (open) {
        /* The glottal flow's derivative (Rosenberg; KLGLOTT88): 2t - 3t^2
           while open, then the sudden close that drives the tract. */
        int32_t t = (int32_t)((y->phase >> 9) / v->oq);
        t = t > 65536 ? 65536 : t;
        g = (int32_t)((int64_t)t * (65536 - 3 * t) >> 15);
    } else
        y->uprev = 0;
    y->src += (int32_t)((int64_t)(g - y->src) * v->tilt >> 8);
    x = y->src + ((n * v->breath) >> (open ? 8 : 9));
    y->src2 += ((x - y->src2) * (256 - v->soft)) >> 8;
    x = y->src2 + ((n * v->breath >> 8) * v->soft >> 10);
    x = (x * (256 + v->soft * 15 / 16) >> 8) >> 4;
    /* The voice bar: the pulse, low-passed twice at about 200 Hz. */
    y->bar[0] += (x - y->bar[0]) >> 5;
    y->bar[1] += (y->bar[0] - y->bar[1]) >> 5;
    s = (int32_t)((((int64_t)x * y->av * y->shim >> 8) + (int64_t)y->bar[1] * y->avs * 4) >> 12);
    /* Aspiration: noise, tilted up 6 dB an octave, through the tract;
       softer while the glottis is shut. h's is not tilted: tilted, it is
       a hiss as loud as an s above 3 kHz, and after a stop, as in "pushed
       his", it is heard as the stop's own release. */
    s += ((y->warm ? n : n - y->np) * y->ah >> 18) >> (y->av > 64 && !open);
    y->np = n;
    /* The cascade: the nasal pole, then its zero, then F7 down to F1. The
       zero follows the pole so that where the two are one (no nasal) it
       undoes the pole exactly, whatever came before, and moving it never
       rings. The pole keeps 8 more bits, which the zero's gain would
       otherwise show as noise; the rest of the cascade keeps 4. */
    {
        int32_t o = res(y, RNP, s * 256);
        int64_t q = (int64_t)o * ONE - y->k[RNZ][1] * y->z[RNZ][0] - y->k[RNZ][2] * y->z[RNZ][1];
        y->z[RNZ][1] = y->z[RNZ][0];
        y->z[RNZ][0] = o;
        m = (int32_t)((((q >> 16) * y->nzg >> 28) + 8) >> 4);
    }
    s = res(y, R7, m);
    s = res(y, R6, s);
    s = res(y, R5, s);
    s = res(y, R4, s);
    s = res(y, R3, s);
    s = res(y, R2, s);
    s = (res(y, R1, s) + 8) >> 4;
    /* Frication: noise through its peaks, and beside them. */
    if (y->af) {
        int32_t f = n * y->af >> 15, d = f - y->n2;
        y->n2 = y->n1;
        y->n1 = f;
        int32_t p0 = band(y, RN0, d), p1;
        /* the first peak twice over, for steep sides */
        p1 = (int32_t)((y->k[RN0][0] * (p0 - y->nx[1]) + y->k[RN0][1] * y->z[RNX][0] + y->k[RN0][2] * y->z[RNX][1]) >> 30);
        y->nx[1] = y->nx[0];
        y->nx[0] = p0;
        y->z[RNX][1] = y->z[RNX][0];
        y->z[RNX][0] = p1;
        s += (int32_t)(((int64_t)p1 * y->ng[0] + (int64_t)band(y, RN1, d) * y->ng[1] + (int64_t)f * y->ng[2]) >> 12);
    }
    /* No DC, nor anything under about 30 Hz: a high-pass, in Q8. A wild
       voice can drive s to millions; held to 32 times full scale, the
       filter's state stays within twice that and never overflows. */
    s = s > 1 << 20 ? 1 << 20 : s < -(1 << 20) ? -(1 << 20) : s;
    y->hp = s * 256 - y->hpx + (int32_t)(((int64_t)y->hp * 32550 + (1 << 14)) >> 15);
    y->hpx = s * 256;
    return (y->hp + 128) >> 8;
}
