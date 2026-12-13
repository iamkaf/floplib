/* sfx.c: sound effects (sound/sfx.h), for tests/sfx. Hosted; sound/sfx.c
   is compiled as a game's core would compile it.

       sfx wav DIR              the test's WAVs, into DIR
       sfx run SECTION          every check, on SNDS as pack/sounds.c made it of
                                tests/sfx's text; a trace that must be the same
                                built by gcc and by clang
       sfx fuzz SECTION N       N damaged copies of it, each loaded and, if taken,
                                played: built with sanitizers, nothing may read
                                outside the copy or overflow

   What run holds sfx to:
   - a recording at the game's rate plays its samples exactly, decoded as
     the test's own mu-law and IMA ADPCM decoders decode them, and Opus as
     sound/opus.c's own reader decodes it, a sine through it within 20 dB;
     an Opus recording made at 22,050 Hz keeps its pitch, and one that
     loops runs round its loop with no click;
   - one at 22,050 Hz keeps its pitch at the game's rate, and an octave
     higher at a pitch of 2; a sine through ADPCM keeps 30 dB;
   - a recording that loops plays on until stopped, and one that does not
     ends; a stop fades over its ticks;
   - each layer's kind sounds, and each its own; a swell is slow, then all
     at once; a held layer holds until stopped; a near sound's crest stays
     under its class's knee;
   - a free voice first; then the lowest priority, the oldest of those; a
     sound that every voice outranks is not played;
   - placed: nearer is louder, the right side louder on the right, too far
     is not played; a class's level and its mute;
   - a pitch spread changes each start, and none leaves starts alike;
   - the room leaves a tail after a sound has ended, and none without it;
     the muffle darkens; the effects' ceiling holds a pile of hot sounds;
   - a scatter starts its sound every lo to hi ticks;
   - a damaged section is refused: every shorter copy, and each field out
     of its range, an Opus stream's too.
   Built without SFX_OPUS, "sfx plain" holds only that a section with Opus
   in it is refused and one without it is taken.
   It prints what fails, and "sfx: all held" with a hash of all it heard. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "base/fix.h"
#include "sound/sfx.h"
#if SFX_OPUS
#include "sound/opus.h"
#endif
#define E 28                           /* an entry's bytes */

#define TICK FLOP_SAMPLES
static int fails;
static uint32_t heard = 0x811c9dc5u;

static void check(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        fails++;
    }
}

/* ---------------------------------------------------------------- the WAVs */

static void put16(FILE *f, unsigned v) { fputc((int)(v & 255), f), fputc((int)(v >> 8 & 255), f); }
static void put32(FILE *f, unsigned long v) { put16(f, (unsigned)(v & 0xffff)), put16(f, (unsigned)(v >> 16)); }

static int wav(const char *dir, const char *name, int rate, int ch, const int16_t *x, long frames)
{
    char path[512];
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    if (!(f = fopen(path, "wb")))
        return 1;
    fwrite("RIFF", 1, 4, f), put32(f, 36 + (unsigned long)frames * 2 * ch), fwrite("WAVEfmt ", 1, 8, f), put32(f, 16);
    put16(f, 1), put16(f, (unsigned)ch), put32(f, (unsigned long)rate), put32(f, (unsigned long)rate * 2 * ch);
    put16(f, (unsigned)(2 * ch)), put16(f, 16);
    fwrite("data", 1, 4, f), put32(f, (unsigned long)frames * 2 * ch);
    for (long i = 0; i < frames * ch; i++)
        put16(f, (uint16_t)x[i]);
    return fclose(f);
}

/* a sine, Q15, of turn t (2^32 a turn): sfx's own */
static int16_t tone(uint32_t t, int amp) { return (int16_t)(sfx_sine(t) * amp >> 15); }

static int make_wavs(const char *dir)
{
    static int16_t x[96000 * 2];
    uint32_t seed = 12345;
    int bad = 0;
    for (long i = 0; i < 11025; i++)                       /* half a second of 1 kHz at 22,050 Hz, -6 dBFS */
        x[i] = tone((uint32_t)(i * (4294967296ll * 1000 / 22050)), 16384);
    bad |= wav(dir, "sine22.wav", 22050, 1, x, 11025);
    for (long i = 0; i < 9600; i++)                        /* a noise burst at the game's rate, falling */
        x[i] = (int16_t)((int32_t)(sfx_lcg(&seed) >> 17) - 16384) * (9600 - i) / 9600 * 2;
    bad |= wav(dir, "click48.wav", 48000, 1, x, 9600);
    for (long i = 0; i < 24000; i++)                       /* half a second of 600 Hz at the game's rate */
        x[i] = tone((uint32_t)(i * (4294967296ll * 600 / 48000)), 20000);
    bad |= wav(dir, "sine48.wav", 48000, 1, x, 24000);
    for (long i = 0; i < 6615; i++) {                      /* stereo: 500 Hz left, 700 right */
        x[2 * i] = tone((uint32_t)(i * (4294967296ll * 500 / 22050)), 12000);
        x[2 * i + 1] = tone((uint32_t)(i * (4294967296ll * 700 / 22050)), 12000);
    }
    bad |= wav(dir, "pair22.wav", 22050, 2, x, 6615);
    return bad;
}

/* ---------------------------------------------------------------- the section, and the test's own decoders */

static uint8_t *sec;
static uint32_t nsec;

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | rd16(p + 2) << 16; }

static int load_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    char head[64];
    long size;
    if (!f || !fgets(head, sizeof head, f) || strncmp(head, "SNDS ", 5))
        return 1;
    size = atol(head + 5);
    sec = malloc((size_t)size);
    nsec = (uint32_t)fread(sec, 1, (size_t)size, f);
    fclose(f);
    return nsec != (uint32_t)size;
}

/* recording i's frames as G.711 and IMA's reference decoders give them */
static long decode(int i, int16_t *out)
{
    const uint8_t *e = sec + 2 + E * i, *d = sec + rd32(e);
    long frames = (long)rd32(e + 4);
    static const int idx[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };
    static const int st[89] = { 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55,
        60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494,
        544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024,
        3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289,
        16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767 };
    if (!e[16]) {
        for (long k = 0; k < frames; k++) {
            int u = ~d[k] & 255, mag = ((u & 15) << 3 | 0x84) << (u >> 4 & 7);
            out[k] = (int16_t)(u & 128 ? 0x84 - mag : mag - 0x84);
        }
    } else {
        int pred = (int16_t)rd16(d), index = d[2];
        out[0] = (int16_t)pred;
        for (long k = 1; k < frames; k++) {
            int nib = d[4 + (k - 1) / 2] >> ((k - 1) & 1) * 4 & 15, s = st[index], dq = 0;
            if (nib & 4) dq += s;
            if (nib & 2) dq += s >> 1;
            if (nib & 1) dq += s >> 2;
            dq += s >> 3;
            pred += nib & 8 ? -dq : dq;
            pred = pred < -32768 ? -32768 : pred > 32767 ? 32767 : pred;
            index += idx[nib];
            index = index < 0 ? 0 : index > 88 ? 88 : index;
            out[k] = (int16_t)pred;
        }
    }
    return frames;
}

/* ---------------------------------------------------------------- playing */

static int32_t lr[2 * 48000 * 12];

static void fold(const int32_t *x, long n)
{
    for (long i = 0; i < n; i++)
        for (int b = 0; b < 4; b++)
            heard = (heard ^ (uint8_t)(x[i] >> 8 * b)) * 0x01000193u;
}

/* ticks of the effects into lr, from its start; its frames */
static long play(int ticks)
{
    long n = (long)ticks * TICK;
    memset(lr, 0, sizeof(int32_t) * 2 * (size_t)n);
    for (int t = 0; t < ticks; t++)
        sfx_render(lr + 2 * t * TICK, TICK);
    fold(lr, 2 * n);
    return n;
}

static double energy(long from, long to, int side)
{
    double e = 0;
    for (long i = from; i < to; i++)
        e += (double)lr[2 * i + side] * lr[2 * i + side];
    return e;
}
static double rough(long from, long to)   /* the energy of each step from the last: the top end */
{
    double e = 0;
    for (long i = from + 1; i < to; i++)
        e += (double)(lr[2 * i] - lr[2 * i - 2]) * (lr[2 * i] - lr[2 * i - 2]);
    return e;
}
static int32_t peak(long from, long to)
{
    int32_t p = 0;
    for (long i = 2 * from; i < 2 * to; i++)
        p = abs(lr[i]) > p ? abs(lr[i]) : p;
    return p;
}
static long crossings(long from, long to)
{
    long c = 0;
    for (long i = from + 1; i < to; i++)
        c += (lr[2 * i - 2] < 0) != (lr[2 * i] < 0);
    return c;
}

static struct sp_ear ear = { { 0, 0, 0 }, { { FX_ONE, 0, 0 }, { 0, FX_ONE, 0 }, { 0, 0, FX_ONE } }, { 0, 0, 0 } };

static void fresh(void)
{
    sfx_reset();
    sfx_ear(&ear);
}

/* ---------------------------------------------------------------- the recipes */

#define L(k, g, a, b, at, rise, fall) { SFX_##k, 128, 0, 0, g, a, b, at, rise, fall }
enum { TONE, KINDS0, NKINDS = KINDS0 + 9, SWELL = NKINDS, HELD, FAR, LOW, HIGH, VARY, ROOMY, HOT, TICKY, RECIPES };
static struct sfx_recipe book[RECIPES] = {
    [TONE] = { SFX_NEAR, 128, 0, 0, 0, 4096, { L(SINE, 8000, 440, 440, 0, 2, 300) } },
    [SWELL] = { SFX_NEAR, 128, 0, 0, 0, 4096, { { SFX_SAW, 128, 0, SFX_SWELL, 8000, 220, 220, 0, 500, 200 } } },
    [HELD] = { SFX_BED, 128, 0, 0, 0, 4096, { L(TRI, 6000, 110, 110, 0, 50, SFX_HOLD) } },
    [FAR] = { SFX_FAR, 128, 0, 0, 10, 4096, { L(SINE, 6000, 700, 700, 0, 2, 2000) } },
    [LOW] = { SFX_FAR, 0, 0, 0, 0, 4096, { L(SINE, 3000, 300, 300, 0, 2, SFX_HOLD) } },
    [HIGH] = { SFX_FAR, 255, 0, 0, 0, 4096, { L(SINE, 3000, 900, 900, 0, 2, SFX_HOLD) } },
    [VARY] = { SFX_UI, 128, 8, 0, 0, 4096, { L(SINE, 6000, 1000, 1000, 0, 2, 200) } },
    [ROOMY] = { SFX_FAR, 128, 0, 255, 0, 4096, { L(SQUARE, 6000, 300, 300, 0, 1, 60) } },
    [HOT] = { SFX_NEAR, 128, 0, 0, 0, 60000, { L(SAW, 32000, 120, 60, 0, 1, 400), L(LOW, 32000, 900, 200, 0, 0, 300) } },
    [TICKY] = { SFX_UI, 128, 0, 0, 0, 4096, { L(SINE, 8000, 2000, 2000, 0, 0, 20) } },
};

static void kinds(void)
{
    static const uint8_t k[9] = { SFX_SINE, SFX_TRI, SFX_SAW, SFX_SQUARE, SFX_LOW, SFX_BAND, SFX_HIGH, SFX_HELD, SFX_FM };
    for (int i = 0; i < 9; i++) {
        struct sfx_recipe *r = book + KINDS0 + i;
        r->cls = SFX_NEAR, r->pri = 128, r->vol = 4096;
        r->l[0] = (struct sfx_layer){ k[i], (uint8_t)(k[i] == SFX_FM ? 23 : 60), 40, 0, 8000, 600, 1200, 0, 2, 250 };
    }
}

/* ---------------------------------------------------------------- the checks */

#if SFX_OPUS
/* Opus: what sfx plays is what sound/opus.c's reader decodes; a sine keeps
   20 dB through it; one made at 22,050 Hz keeps its pitch; a loop runs
   round with no click */
static void opus(void)
{
    static struct op_dec1 d;
    static struct op_play st;
    const uint8_t *e = sec + 2 + E * (sfx_find("sing") - SFX_RECORDING);
    uint32_t frames = rd32(e + 4), packets = op_packets(frames);
    double sig = 0, err = 0;
    long n;
    int ok, id;
    fresh();
    id = sfx_start(sfx_find("sing"), 0, 0, 65536, 4096);
    n = play(40);
    op_seek(&st, &d, sec + rd32(e), packets, 1, 0);
    ok = id >= 0 && frames == 24000;
    for (uint32_t i = 0; i < frames && ok; i++) {
        int16_t x = op_next(&st, &d, sec + rd32(e), packets, 0), orig = tone((uint32_t)(i * (4294967296ll * 600 / 48000)), 20000);
        ok = lr[2 * i] == x && lr[2 * i + 1] == x;
        sig += (double)orig * orig, err += (double)(orig - x) * (orig - x);
    }
    for (long i = frames + 1; i < n && ok; i++)
        ok = lr[2 * i] == 0;
    check(ok, "Opus at the game's rate: what sound/opus.c's reader decodes, and then silence");
    check(!sfx_playing(id), "an Opus recording that does not loop ends");
    printf("opus sine at 64 kbps: %.1f dB\n", 10 * __builtin_log10(sig / (err + 1)));
    check(sig > err * 100, "a sine through Opus keeps 20 dB");
    fresh();                                   /* made at 22,050 Hz: 1 kHz still, round its loop */
    id = sfx_start(sfx_find("hum"), 0, 0, 65536, 4096);
    n = play(150);
    printf("1 kHz through Opus: %ld crossings in 0.2 s\n", crossings(2400, 12000));
    check(labs(crossings(2400, 12000) - 400) <= 2, "an Opus recording made at 22,050 Hz keeps its pitch");
    check(sfx_playing(id) && energy(n - TICK, n, 0) > 0, "an Opus loop plays on past its end");
    {                                          /* at each turn of the loop (every 24,000 frames), no step bigger than the tone's */
        int32_t most = 0, seam = 0;
        for (long i = 1; i < n; i++) {
            int32_t step = abs(lr[2 * i] - lr[2 * i - 2]);
            if (i % 24000 < 48 || i % 24000 > 24000 - 48)
                seam = step > seam ? step : seam;
            else if (i > 2400)
                most = step > most ? step : most;
        }
        printf("opus loop: steps %d at the seams, %d elsewhere\n", seam, most);
        check(seam <= most + most / 8, "an Opus loop runs round with no click");
    }
}
#endif

static void recordings(void)
{
    static int16_t ref[48000];
    long n, frames;
    int ok, id;
    check(!sfx_load(sec, nsec), "the section is taken");
    check(sfx_find("exact") == SFX_RECORDING + 1 && sfx_find("nope") == -1 && sfx_find("exac") == -1, "found by name");

    for (int k = 0; k < 2; k++) {              /* at the game's rate: its samples, exactly */
        fresh();
        id = sfx_start(sfx_find(k ? "exactq" : "exact"), 0, 0, 65536, 4096);
        frames = decode(k ? 2 : 1, ref);
        n = play(14);
        ok = id >= 0;
        for (long i = 0; i < frames && ok; i++)
            ok = lr[2 * i] == ref[i] && lr[2 * i + 1] == ref[i];
        for (long i = frames + 1; i < n && ok; i++)
            ok = lr[2 * i] == 0;
        check(ok, k ? "IMA ADPCM at the game's rate: the reference decoder's samples" : "mu-law at the game's rate: G.711's samples");
        check(!sfx_playing(id), "a recording that does not loop ends");
    }
    {                                          /* a sine through ADPCM keeps 30 dB */
        double sig = 0, err = 0;
        int16_t orig[24000];
        long f = decode(4, ref);
        for (long i = 0; i < 24000; i++)
            orig[i] = tone((uint32_t)(i * (4294967296ll * 600 / 48000)), 20000);
        for (long i = 0; i < f; i++)
            sig += (double)orig[i] * orig[i], err += (double)(orig[i] - ref[i]) * (orig[i] - ref[i]);
        printf("adpcm sine: %.1f dB\n", 10 * __builtin_log10(sig / (err + 1)));
        check(sig > err * 1000, "a sine through IMA ADPCM keeps 30 dB");
    }
    fresh();                                   /* 22,050 Hz at 48,000: the same pitch, and an octave up */
    sfx_start(sfx_find("sine"), 0, 0, 65536, 4096);
    n = play(15);
    printf("1 kHz at 22,050 Hz: %ld crossings in 0.2 s\n", crossings(2400, 12000));
    check(labs(crossings(2400, 12000) - 400) <= 2, "a recording at 22,050 Hz keeps its pitch");
    fresh();
    sfx_start(sfx_find("sine"), 0, 0, 131072, 4096);
    n = play(10);
    printf("at a pitch of 2: %ld crossings in 0.1 s\n", crossings(2400, 7200));
    check(labs(crossings(2400, 7200) - 400) <= 2, "at a pitch of 2, an octave up");
    {                                          /* its level: a sine of -6 dBFS stays so, through the cubic */
        int32_t p;
        fresh();
        sfx_start(sfx_find("sine"), 0, 0, 65536, 4096);
        play(10);
        p = peak(1000, 9600);
        printf("1 kHz resampled: peak %d\n", p);
        check(p > 16000 && p < 16900, "resampled, its level kept");
    }
    fresh();                                   /* a loop plays on until stopped, then fades */
    id = sfx_start(sfx_find("pair"), 0, 0, 65536, 4096);
    n = play(60);
    check(sfx_playing(id) && energy(n - TICK, n, 0) > 0, "a loop plays on past its end");
    sfx_stop(id, 10);
    n = play(9);
    check(sfx_playing(id) && energy(0, TICK, 0) > energy(n - TICK, n, 0), "a stop fades");
    n = play(2);
    check(!sfx_playing(id) && energy(n - TICK, n, 0) == 0, "and is over after its ticks");
#if SFX_OPUS
    opus();
#endif
}

static void recipes(void)
{
    double e[9];
    long n;
    int id, ok;
    uint32_t h[9];
    fresh();
    id = sfx_start(TONE, 0, 0, 65536, 4096);
    n = play(25);
    check(energy(0, TICK, 0) > 0 && !sfx_playing(id), "a tone sounds, and ends");
    check(energy(0, n, 0) == energy(0, n, 1), "a sound with no place is in the middle");
    for (int i = 0; i < 9; i++) {
        fresh();
        sfx_start(KINDS0 + i, 0, 0, 65536, 4096);
        n = play(10);
        e[i] = energy(0, n, 0), h[i] = heard;
        heard = heard * 31 + (uint32_t)i;
    }
    ok = 1;
    for (int i = 0; i < 9; i++) {
        ok &= e[i] > 1e9;
        for (int j = 0; j < i; j++)
            ok &= e[i] != e[j];
    }
    check(ok, "each kind of layer sounds, and each its own");
    (void)h;
    fresh();
    sfx_start(SWELL, 0, 0, 65536, 4096);
    play(31);
    check(energy(0, 4800, 0) * 100 < energy(19200, 24000, 0), "a swell: slow, then all at once");
    fresh();
    id = sfx_start(HELD, 0, 0, 65536, 4096);
    n = play(180);
    check(sfx_playing(id) && energy(n - TICK, n, 0) > 0, "a held layer holds");
    sfx_stop(id, 30);
    play(31);
    check(!sfx_playing(id), "until it is stopped");
    fresh();
    sfx_start(HOT, 0, 0, 65536, 4096);
    n = play(30);
    printf("a hot near sound: peak %d\n", peak(0, n));
    check(peak(0, n) <= 16000, "a near sound's crest under its knee");
}

static void voices(void)
{
    int first, id, ok = 1, ids[SFX_VOICES];
    fresh();
    for (int i = 0; i < SFX_VOICES; i++) {
        ids[i] = sfx_start(LOW, 0, 0, 65536, 4096);
        play(1);
    }
    first = ids[0];
    for (int i = 0; i < SFX_VOICES; i++)
        ok &= ids[i] >= 0 && sfx_playing(ids[i]);
    check(ok, "every voice taken");
    id = sfx_start(LOW, 0, 0, 65536, 4096);
    check(id >= 0 && !sfx_playing(first) && sfx_playing(ids[1]), "at the same priority, the oldest gives way");
    id = sfx_start(HIGH, 0, 0, 65536, 4096);
    check(id >= 0 && !sfx_playing(ids[1]), "a higher priority takes the lowest's voice");
    for (int i = 0; i < SFX_VOICES; i++)
        sfx_start(HIGH, 0, 0, 65536, 4096);
    check(sfx_start(LOW, 0, 0, 65536, 4096) < 0, "a sound every voice outranks is not played");
    check(sfx_start(TONE, 0, 0, 65536, 4096) < 0, "nor one under them all");
    sfx_stop(ids[2], 0);
    check(!sfx_playing(ids[2]), "a voice that ended is not stopped twice");
}

static void places(void)
{
    int32_t near5[3] = { 0, 0, 5 * FX_M }, far40[3] = { 0, 0, 40 * FX_M }, right[3] = { 20 * FX_M, 0, 0 }, gone[3] = { 0, 0, 100000 * FX_M };
    double a, b;
    long n;
    fresh();
    sfx_start(FAR, near5, 0, 65536, 4096);
    n = play(10);
    a = energy(0, n, 0);
    fresh();
    sfx_start(FAR, far40, 0, 65536, 4096);
    n = play(10);
    b = energy(0, n, 0);
    check(a > b * 4, "nearer is louder");
    fresh();
    sfx_start(FAR, right, 0, 65536, 4096);
    n = play(10);
    check(energy(0, n, 1) > energy(0, n, 0) * 2 && energy(0, n, 0) > 0, "to the right, louder on the right");
    fresh();
    check(sfx_start(FAR, gone, 0, 65536, 4096) < 0, "too far is not played");
    fresh();
    sfx_start(FAR, near5, 0, 65536, 4096);
    sfx_class(SFX_FAR, 2048);
    n = play(10);
    printf("a class at 2048: %.3f\n", energy(0, n, 0) / a);
    check(energy(0, n, 0) * 3.6 < a && energy(0, n, 0) * 4.4 > a, "a class's level");
    fresh();
    sfx_start(FAR, near5, 0, 65536, 4096);
    sfx_start(TONE, 0, 0, 65536, 4096);
    sfx_mute(1u << SFX_FAR);
    n = play(10);
    sfx_mute(0);
    {
        double both = energy(0, n, 0);
        fresh();
        sfx_start(TONE, 0, 0, 65536, 4096);
        n = play(10);
        check(both == energy(0, n, 0), "a muted class is silent, the rest as they are");
    }
}

/* sound n started alone, then one tick of it, into out */
static void alone(int n, int32_t *out, int stop_first)
{
    int id = stop_first;
    memset(out, 0, sizeof(int32_t) * 2 * TICK);
    if (stop_first >= 0) {                     /* a start before it, whose draws it follows */
        id = sfx_start(n, 0, 0, 65536, 4096);
        sfx_stop(id, 0);
    }
    sfx_start(n, 0, 0, 65536, 4096);
    sfx_render(out, TICK);
}

static void spread(void)
{
    static int32_t one[2 * TICK], two[2 * TICK];
    fresh();
    alone(VARY, one, -1);
    fresh();
    alone(VARY, two, -1);
    check(!memcmp(one, two, sizeof one), "the same draws, the same pitch");
    fresh();
    alone(VARY, two, 0);
    check(memcmp(one, two, sizeof one) != 0, "a pitch spread: each start its own");
    fresh();
    alone(TONE, one, -1);
    fresh();
    alone(TONE, two, 0);
    check(!memcmp(one, two, sizeof one), "with none, each start alike");
}

static void room(void)
{
    long n;
    double dry, wet;
    fresh();
    sfx_start(ROOMY, 0, 0, 65536, 4096);
    n = play(60);
    dry = energy(n / 2, n, 0);
    fresh();
    sfx_room(55000, 13000, 256, 4096);
    sfx_start(ROOMY, 0, 0, 65536, 4096);
    n = play(60);
    wet = energy(n / 2, n, 0);
    printf("the room's tail: %.3g\n", wet);
    check(SFX_ROOM ? dry == 0 && wet > 1e6 && energy(n / 2, n, 0) != energy(n / 2, n, 1) : wet == 0,
          "the room's tail, wider than the sound; none without it");
    fresh();
    sfx_start(KINDS0 + 6, 0, 0, 65536, 4096);   /* high-passed noise */
    n = play(5);
    dry = rough(0, n);
    fresh();
    sfx_muffle(3000, 0);
    sfx_start(KINDS0 + 6, 0, 0, 65536, 4096);
    n = play(5);
    check(rough(0, n) * 20 < dry, "the muffle darkens");
    fresh();
    sfx_ceiling(23197);
    for (int i = 0; i < 6; i++)
        sfx_start(HOT, 0, 0, 65536 + i * 3000, 4096), sfx_start(sfx_find("click"), 0, 0, 65536, 16384);
    n = play(30);
    printf("six hot sounds under a ceiling of 23197: peak %d\n", peak(0, n));
    check(peak(0, n) <= 23197, "the effects' ceiling holds a pile of hot sounds");
}

static void scatter(void)
{
    int onsets = 0, was = 0;
    long n;
    fresh();
    sfx_scatter(0, TICKY, 20, 40, 4096, 0);
    n = play(600);
    for (long t = 0; t < n / TICK; t++) {
        int on = energy(t * TICK, (t + 1) * TICK, 0) > 0;
        onsets += on && !was, was = on;
    }
    printf("a scatter of 20 to 40 ticks: %d in 600\n", onsets);
    check(onsets >= 15 && onsets <= 30, "a scatter starts its sound every lo to hi ticks");
    sfx_scatter(0, -1, 0, 0, 0, 0);
    n = play(60);
    check(energy(3 * TICK, n, 0) == 0, "and stops");
}

static void refusals(void)
{
    uint8_t *c = malloc(nsec);
    int ok = 1;
    for (uint32_t k = 0; k < nsec && ok; k++)
        ok = sfx_load(sec, k) != 0;
    check(ok, "every shorter copy of the section is refused");
    struct { uint32_t at, size, v; const char *what; } bad[] = {
        { 0, 2, 1025, "1025 recordings" }, { 0, 2, rd16(sec) + 1, "a count past its entries" },
        { 2, 4, 3, "a recording in the header" }, { 2, 4, 0xfffffff0u, "a recording past the end" },
        { 6, 4, 0, "a recording of no frames" }, { 6, 4, (1u << 24) + 1, "a recording too long" },
        { 6, 4, nsec, "a recording longer than the section" },
        { 10, 4, 0, "a rate of 0" }, { 10, 4, 3999, "a rate of 3,999" }, { 10, 4, 96001, "a rate of 96,001" },
        { 18, 1, 3, "a codec it does not know" }, { 19, 1, 2, "a flag it does not know" },
        { 19, 1, 0xf0, "more layers than follow it" }, { 20, 1, SFX_CLASSES, "a class it does not know" },
        { 26, 4, 1, "a loop that is not from the start, not in Opus" },
    };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        memcpy(c, sec, nsec);
        for (uint32_t b = 0; b < bad[i].size; b++)
            c[bad[i].at + b] = (uint8_t)(bad[i].v >> 8 * b);
        check(sfx_load(c, nsec) != 0, bad[i].what);
    }
    memcpy(c, sec, nsec);                      /* an ADPCM step index past 88 */
    c[rd32(sec + 2 + E * 2) + 2] = 89;
    check(sfx_load(c, nsec) != 0, "an ADPCM step index past 88");
    memcpy(c, sec, nsec);                      /* a name that never ends */
    for (uint32_t k = 2 + E * rd16(sec); k < nsec; k++)
        c[k] = 'a';
    check(sfx_load(c, nsec) != 0, "a name that never ends");
#if SFX_OPUS
    {                                          /* an Opus stream's fields, and its packets */
        uint32_t i = (uint32_t)(sfx_load(sec, nsec), sfx_find("sing") - SFX_RECORDING), at = 2 + E * i, off = rd32(sec + at);
        struct { uint32_t at, size, v; const char *what; } op[] = {
            { at + 8, 4, 44100, "Opus not at 48 kHz" }, { at + 24, 4, rd32(sec + at + 4), "a loop past its end" },
            { at + 4, 4, rd32(sec + at + 4) + 48000, "more frames than its packets" },
            { off + 1, 1, 0x08, "a packet that is not CELT" }, { off + 1, 1, 0xfb, "a packet of 10 ms" },
            { off + 1, 1, 0xfd, "a packet of two frames" }, { off + 1, 1, 0xfc, "a stereo packet in a mono stream" },
            { off, 1, 1, "a packet of one byte" }, { off, 1, 251, "a packet run into the next" },
        };
        for (unsigned k = 0; k < sizeof op / sizeof op[0]; k++) {
            memcpy(c, sec, nsec);
            for (uint32_t b = 0; b < op[k].size; b++)
                c[op[k].at + b] = (uint8_t)(op[k].v >> 8 * b);
            check(sfx_load(c, nsec) != 0, op[k].what);
        }
    }
#endif
    check(sfx_load(0, 0) != 0 && sfx_find("exact") == -1 && sfx_start(SFX_RECORDING, 0, 0, 65536, 4096) < 0,
          "with no section, no recording");
    free(c);
    sfx_load(sec, nsec);
}

static int run(void)
{
    kinds();
    sfx_recipes(book, RECIPES);
    recordings();
    recipes();
    voices();
    places();
    spread();
    room();
    scatter();
    refusals();
    printf("sfx: %s (%08x)\n", fails ? "FAILED" : "all held", heard);
    return fails != 0;
}

/* ---------------------------------------------------------------- fuzz */

static int fuzz(long rounds)
{
    uint32_t seed = 7, taken = 0;
    for (long r = 0; r < rounds; r++) {
        uint32_t n = nsec, hot = 2 + E * (nsec >= 2 ? rd16(sec) : 0) + 64;
        uint8_t *c;
        if (sfx_lcg(&seed) % 8 == 0)
            n = sfx_lcg(&seed) % (nsec + 1);
        c = malloc(n ? n : 1);
        memcpy(c, sec, n);
        for (int k = (int)(sfx_lcg(&seed) % 8); k >= 0 && n; k--) {
            uint32_t at = sfx_lcg(&seed) % 4 ? sfx_lcg(&seed) % (hot < n ? hot : n) : sfx_lcg(&seed) % n;
            c[at] = sfx_lcg(&seed) % 3 ? (uint8_t)(sfx_lcg(&seed) >> 24) : (uint8_t)(c[at] ^ 1u << (sfx_lcg(&seed) % 8));
        }
        fresh();
        if (!sfx_load(c, n)) {
            int id[8];
            taken++;
            for (int k = 0; k < 8; k++) {
                int32_t p[3] = { (int32_t)(sfx_lcg(&seed) >> 12) - (1 << 19), 0, (int32_t)(sfx_lcg(&seed) >> 12) - (1 << 19) };
                int32_t pitch = (int32_t)(sfx_lcg(&seed) >> 11);
                id[k] = sfx_start(SFX_RECORDING + (int)(sfx_lcg(&seed) % 8), k & 1 ? p : 0, 0, pitch, 4096);
            }
            sfx_find("exact"), sfx_find("");
            for (int t = 0; t < 20; t++) {
                memset(lr, 0, sizeof(int32_t) * 2 * TICK);
                sfx_render(lr, TICK);
                if (t == 10)
                    for (int k = 0; k < 8; k++)
                        sfx_stop(id[k], k);
            }
        }
        free(c);
    }
    sfx_load(0, 0);
    printf("fuzz: %ld damaged sections, %u taken and played\n", rounds, taken);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "wav"))
        return make_wavs(argv[2]);
    if (argc >= 3 && load_file(argv[2]))
        return fprintf(stderr, "sfx: %s is not a section of SNDS\n", argv[2]), 2;
    if (argc == 3 && !strcmp(argv[1], "run"))
        return run();
    if (argc == 4 && !strcmp(argv[1], "fuzz"))
        return fuzz(atol(argv[3]));
    if (argc == 4 && !strcmp(argv[1], "plain")) {   /* built without SFX_OPUS: SECTION has Opus, refused; argv[3] has none, taken */
        int refused = sfx_load(sec, nsec) != 0;
        free(sec);
        if (load_file(argv[3]))
            return 2;
        check(refused && !SFX_OPUS, "without SFX_OPUS, a section with Opus in it is refused");
        check(!sfx_load(sec, nsec), "and one without it is taken");
        printf("sfx plain: %s\n", fails ? "FAILED" : "all held");
        return fails != 0;
    }
    fprintf(stderr, "usage: sfx wav DIR | run SECTION | fuzz SECTION N | plain SECTION PLAIN\n");
    return 2;
}
