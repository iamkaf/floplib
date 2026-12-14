/* pick.c: pack/pick.h's meter and its pick, for tests/pick. Hosted.

       pick                     every check; what fails, then a line a
                                signal (its bytes flat and picked, and
                                their masked error) and "pick: all held"

   The signals are made here, at random from fixed seeds: a shot (a crack
   and its decaying tail) at 22,050 Hz, a step at 48 kHz, a hum that
   loops at 16 kHz, and a tone that swells. Each is picked to match Opus
   at a rate, and to match mu-law, which Opus can't for some.
   tests/pick runs it built by gcc and by clang, whose output must match. */

#include "pack/pick.h"

static int fails;

static void check(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        fails++;
    }
}

static uint32_t lcg(uint32_t *s) { return *s = *s * 1664525u + 1013904223u; }
static int16_t clip(int64_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

/* a sine of t half turns, Q30, at full scale times amp */
static int16_t tone(int64_t t, int64_t amp) { return clip(opus_sinpi(t) * amp >> 30); }

/* signal k: its samples, frames, rate and loop */
static int16_t *signal(int k, uint32_t *n, uint32_t *rate, int *loops)
{
    uint32_t seed = 7 + k, i;
    int16_t *x;
    static const uint32_t ns[4] = { 9000, 14000, 8000, 30000 }, rates[4] = { 22050, 48000, 16000, 48000 };
    *n = ns[k], *rate = rates[k], *loops = k == 2;
    x = mk_grow(0, sizeof *x * *n);
    for (i = 0; i < *n; i++) {
        int64_t noise = (int32_t)lcg(&seed) >> 16, v = 0;
        switch (k) {
        case 0:                        /* a crack, then a tail falling 60 dB */
            v = i < 200 ? noise : noise * 30000 / (30000 + (int64_t)i * 40);
            v = i < 200 ? v : v * (int64_t)(*n - i) / *n;
            break;
        case 1:                        /* a step: silence, a thud and grit, silence */
            v = i < 2000 || i > 9000 ? 0 : (tone((int64_t)i * ((int64_t)1 << 30) / 400, 20000) + noise / 3)
                * (int64_t)(9000 - i) / 7000;
            break;
        case 2:                        /* a hum: 100 Hz and its third, and a hiss */
            v = tone((int64_t)i * ((int64_t)1 << 30) / 80, 8000) + tone((int64_t)i * ((int64_t)1 << 30) * 3 / 80, 3000)
                + noise / 64;
            break;
        case 3:                        /* a tone that swells from nothing */
            v = tone((int64_t)i * ((int64_t)1 << 30) / 109, 24000) * (int64_t)i / *n;
            break;
        }
        x[i] = clip(v);
    }
    return x;
}

static uint64_t fnv(const mk_buf *b)
{
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < b->n; i++)
        h = (h ^ b->b[i]) * 1099511628211ull;
    return h;
}

/* the masked error of stream s (or, if s is 0, of like) against x as pack/opus.h resampled it; in dB into *db */
static double error_of(const mk_buf *s, const int16_t *like, const int16_t *x, uint32_t n, uint32_t rate, int loops,
                       double *db)
{
    uint32_t m;
    int16_t *y = opus_resample(x, n, rate, loops, 0, &m), *d;
    pk_meter meter;
    double e;
    pk_meter_make(&meter, y, m);
    if (s)
        d = mk_grow(0, sizeof *d * m), pk_decode(s, m, d);
    else
        d = opus_resample(like, n, rate, loops, 0, &m);
    e = pk_error(&meter, d);
    *db = pk_error_db(&meter, e);
    pk_meter_free(&meter), free(y), free(d);
    return e;
}

/* x through G.711's mu-law and back, as sound/sfx.c plays it */
static int16_t *mulaw(const int16_t *x, uint32_t n)
{
    int16_t *y = mk_grow(0, sizeof *y * n);
    for (uint32_t i = 0; i < n; i++) {
        int32_t v = x[i] < 0 ? -x[i] : x[i], e = 0, t;
        uint32_t u;
        v = (v > 32635 ? 32635 : v) + 0x84;
        while (e < 7 && v >> (e + 8))
            e++;
        u = (uint32_t)((x[i] < 0 ? 0x80 : 0) | e << 4 | (v >> (e + 3) & 0x0f));   /* the byte, before G.711 flips it */
        t = (int32_t)(((u & 0x0f) << 3) + 0x84) << ((u & 0x70) >> 4);
        y[i] = (int16_t)(u & 0x80 ? 0x84 - t : t - 0x84);
    }
    return y;
}

static void meter_checks(void)
{
    uint32_t n = 4800, seed = 1;
    int16_t *r = mk_grow(0, sizeof *r * n), *d = mk_grow(0, sizeof *d * n);
    pk_meter m;
    double e[4];
    for (uint32_t i = 0; i < n; i++)
        r[i] = tone((int64_t)i * ((int64_t)1 << 30) / 60, 16000);
    pk_meter_make(&m, r, n);
    check(pk_error(&m, r) == 0, "the meter: no error, none measured");
    for (int k = 0; k < 4; k++) {     /* noise 12 dB louder each time */
        for (uint32_t i = 0; i < n; i++)
            d[i] = clip(r[i] + ((((int32_t)lcg(&seed) >> 16) << (2 * k)) >> 8));
        e[k] = pk_error(&m, d);
    }
    for (int k = 1; k < 4; k++) {
        double step = pk_error_db(&m, e[k]) - pk_error_db(&m, e[k - 1]);
        check(step > 11 && step < 13, "the meter: noise 12 dB louder, 12 dB more masked error");
    }
    check(pk_db(1000) > 29.9999999 && pk_db(1000) < 30.0000001 && pk_db(0.5) < -3.0102 && pk_db(0.5) > -3.0103,
          "pk_db: 10 log10");
    pk_meter_free(&m), free(r), free(d);
}

int main(void)
{
    static const int kbps[4] = { 64, 24, 14, 32 };
    mk_who = "pick";
    meter_checks();
    for (int k = 0; k < 4; k++) {
        uint32_t n, rate, fm;
        int loops;
        int16_t *x = signal(k, &n, &rate, &loops), *like = mulaw(x, n);
        mk_buf flat = { 0 }, pick = { 0 }, again = { 0 }, mu = { 0 };
        double ef, ep, el, em = 0, df, dp, dl, dm = 0;
        char what[96];
        opus_stream(&flat, x, n, rate, loops, 0, kbps[k]);
        pick_stream(&pick, x, n, rate, loops, 0, kbps[k], 0);
        pick_stream(&again, x, n, rate, loops, 0, kbps[k], 0);
        fm = pick_stream(&mu, x, n, rate, loops, 0, kbps[k], like);
        ef = error_of(&flat, 0, x, n, rate, loops, &df), ep = error_of(&pick, 0, x, n, rate, loops, &dp);
        el = error_of(0, like, x, n, rate, loops, &dl);
        if (fm)
            em = error_of(&mu, 0, x, n, rate, loops, &dm);
        snprintf(what, sizeof what, "signal %d: picked to match %d kbps, no more bytes and no more error", k, kbps[k]);
        check(pick.n <= flat.n && ep <= ef, what);
        snprintf(what, sizeof what, "signal %d: picked alike twice", k);
        check(again.n == pick.n && !memcmp(again.b, pick.b, pick.n), what);
        snprintf(what, sizeof what, "signal %d: picked to match mu-law, no more error, or none", k);
        check(fm ? em <= el : !mu.n, what);
        printf("signal %d: %u Hz, %d kbps flat %zu B (%.2f dB), picked %zu B (%.2f dB); mu-law (%.2f dB), picked %zu B "
               "(%.2f dB); %016llx %016llx\n", k, (unsigned)rate, kbps[k], flat.n, df, pick.n, dp, dl, mu.n, dm,
               (unsigned long long)fnv(&pick), (unsigned long long)fnv(&mu));
        free(flat.b), free(pick.b), free(again.b), free(mu.b), free(x), free(like);
    }
    printf(fails ? "pick: %d failed\n" : "pick: all held\n", fails);
    return fails != 0;
}
