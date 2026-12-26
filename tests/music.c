/* music.c: music (sound/music.h), for tests/music. Hosted; sound/music.c is
   compiled as a core compiles it.

       music wav DIR            the test's WAVs and loop sheets, into DIR
       music run SECTION        every check, on SNDS as pack/sounds.c made it
                                of tests/music's text; a trace that must be
                                the same built by gcc and by clang

   What run holds music to:
   - a piece of a 1 s bed and a 1/4 s drum layer, both in, plays the two
     summed exactly as each decodes alone, the drums round four times to
     the bed's once, from the clock's frame 3 (what the clock passed while
     the drums were silent is silence);
   - faded out and in again, the drums come back on the clock, within
     30 dB of how they first played, and silent, they cost no decoding;
   - at a rate of 50/51 the bed's tone drops by as much;
   - a crossfade leaves only the new piece, and the new piece alone after
     its ticks; a piece that plays once ends, and mu_playing says so;
   - a stop fades out;
   - a piece resumed (mu_resume) goes on where it left off, every layer
     on the one clock and as loud, within 30 dB of a decode from its
     start until its loop comes round, and from there exactly; one still
     fading out turns round where it is, exactly; one that plays once
     goes on to its end; and what the player does not remember starts as
     mu_play starts it, to the hash. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sound/sfx.h"
#include "sound/music.h"
#include "sound/opus.h"

#define TICK FLOP_SAMPLES
#define E 28
static int fails;
static uint32_t heard = 0x811c9dc5u;

static void check(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        fails++;
    }
}

static void put16(FILE *f, unsigned v) { fputc((int)(v & 255), f), fputc((int)(v >> 8 & 255), f); }
static void put32(FILE *f, unsigned long v) { put16(f, (unsigned)(v & 0xffff)), put16(f, (unsigned)(v >> 16)); }

static int wav(const char *dir, const char *name, const int16_t *x, long frames)
{
    char path[512];
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    if (!(f = fopen(path, "wb")))
        return 1;
    fwrite("RIFF", 1, 4, f), put32(f, 36 + (unsigned long)frames * 2), fwrite("WAVEfmt ", 1, 8, f), put32(f, 16);
    put16(f, 1), put16(f, 1), put32(f, 48000), put32(f, 96000), put16(f, 2), put16(f, 16);
    fwrite("data", 1, 4, f), put32(f, (unsigned long)frames * 2);
    for (long i = 0; i < frames; i++)
        put16(f, (uint16_t)x[i]);
    return fclose(f);
}

static int make(const char *dir)
{
    static int16_t x[48000];
    uint32_t seed = 5;
    int bad = 0;
    char path[512];
    FILE *f;
    for (long i = 0; i < 48000; i++)               /* the bed: 220 Hz, 4 cycles... */
        x[i] = (int16_t)(sfx_sine((uint32_t)(i * (4294967296ll * 220 / 48000))) / 3);
    bad |= wav(dir, "bed.wav", x, 48000);
    for (long i = 0; i < 12000; i++)               /* the drums: a thump every 1/8 s */
        x[i] = (int16_t)(i % 6000 < 1500 ? ((int32_t)(sfx_lcg(&seed) >> 17) - 16384) * (1500 - i % 6000) / 1500 : 0);
    bad |= wav(dir, "drums.wav", x, 12000);
    for (long i = 0; i < 48000; i++)               /* the mix, for reference only: never played */
        x[i] = 0;
    bad |= wav(dir, "mix.wav", x, 48000);
    for (long i = 0; i < 24000; i++)               /* the cue: half a second of 880 Hz, once */
        x[i] = (int16_t)(sfx_sine((uint32_t)(i * (4294967296ll * 880 / 48000))) / 4);
    bad |= wav(dir, "cue.wav", x, 24000);
    snprintf(path, sizeof path, "%s/fight.txt", dir);
    if (!(f = fopen(path, "w")))
        return 1;
    fputs("master=mix.wav\nsample_rate=48000\nloop_out_exclusive=true\nfile start loop_in loop_out length\n"
          "mix.wav 0 0 48000 48000\nbed.wav 0 0 48000 48000\ndrums.wav 0 0 12000 12000\n", f);
    bad |= fclose(f);
    snprintf(path, sizeof path, "%s/cue.txt", dir);
    if (!(f = fopen(path, "w")))
        return 1;
    fputs("master=cue.wav\nsample_rate=48000\nloop_out_exclusive=true\nfile start loop_in loop_out length\n"
          "cue.wav 0 -1 -1 24000\n", f);
    return bad | fclose(f);
}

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

/* recording n decoded alone, from its start, by sound/opus.c's reader: frames of it into out */
static void alone(int n, int16_t *out, long frames)
{
    static struct op_dec1 d;
    static struct op_play st;
    const uint8_t *e = sec + 2 + E * (n - SFX_RECORDING);
    uint32_t packets = op_packets(rd32(e + 4));
    op_seek(&st, &d, sec + rd32(e), packets, 1, 0);
    for (long i = 0; i < frames; i++)
        out[i] = op_next(&st, &d, sec + rd32(e), packets, 0);
}

static int32_t lr[2 * 48000 * 4];

static long play(int ticks)
{
    long n = (long)ticks * TICK;
    memset(lr, 0, sizeof(int32_t) * 2 * (size_t)n);
    for (int t = 0; t < ticks; t++)
        mu_render(lr + 2 * t * TICK, TICK);
    for (long i = 0; i < 2 * n; i++)
        for (int b = 0; b < 4; b++)
            heard = (heard ^ (uint8_t)(lr[i] >> 8 * b)) * 0x01000193u;
    return n;
}

static double energy(long from, long to)
{
    double e = 0;
    for (long i = from; i < to; i++)
        e += (double)lr[2 * i] * lr[2 * i];
    return e;
}

static long crossings(long from, long to)
{
    long c = 0;
    for (long i = from + 1; i < to; i++)
        c += (lr[2 * i - 2] < 0) != (lr[2 * i] < 0);
    return c;
}

static void fresh(void)
{
    sfx_reset();
    mu_reset();
}

/* how far n frames from from are from bed and drums on the clock from at, in dB under them */
static double off(long from, long n, long at, const int16_t *bed, const int16_t *drums)
{
    double sig = 0, err = 0;
    for (long i = from; i < n; i++) {
        double want = bed[(at + i) % 48000] + drums[(at + i) % 12000], d = lr[2 * i] - want;
        sig += want * want, err += d * d;
    }
    return 10 * __builtin_log10(sig / (err + 1e-9));
}

static int resumed(int fight, int cue, const int16_t *bed, const int16_t *drums)
{
    static int16_t c[24000];
    long n, at;
    double db;
    int ok;
    uint32_t hash;
    alone(cue, c, 24000);

    fresh();                                   /* left for another, which ends, then taken up: twice, the drums in */
    mu_play(fight, 0);
    mu_fade(1, 4096, 0);
    play(37);
    at = 37 * TICK;
    for (int round = 0; round < 2; round++) {
        mu_play(cue, 10);
        play(10);                              /* heard to the end of its fade, and there its clock stops */
        at += 10 * TICK + 3;                   /* the three frames that were around the clock are not said again */
        play(60);
        check(mu_playing() < 0 && !mu_resume(fight, 0) && mu_playing() == fight, "a piece resumed is the one playing");
        n = play(120);
        db = off(TICK, n, at, bed, drums);
        printf("resumed at frame %ld: %.1f dB from its first play\n", at % 48000, db);
        check(db > 30, "resumed, every layer is where it left off, as loud as it was");
        ok = 1;
        for (long i = 48000 - at % 48000; i < n && ok; i++)
            ok = lr[2 * i] == bed[(at + i) % 48000] + drums[(at + i) % 12000];
        check(ok, "and from its loop on, exactly as if it had never been left");
        at += n;
    }

    mu_play(cue, 20);                          /* back while it is still fading out: its fade turned round, nothing decoded anew */
    play(5);
    at += 5 * TICK;
    mu_resume(fight, 10);
    n = play(20);
    at %= 48000;
    ok = 1;
    for (long i = 0; i < 100; i++) {           /* no jump where it turns: three parts of it and one of the other */
        double want = .75 * (bed[(at + i) % 48000] + drums[(at + i) % 12000]) + .25 * c[5 * TICK + i];
        ok &= lr[2 * i] - want < 200 && want - lr[2 * i] < 200;
    }
    check(ok, "still fading out, it turns round from as loud as it is");
    ok = 1;
    for (long i = 10 * TICK; i < n && ok; i++)
        ok = lr[2 * i] == bed[(at + i) % 48000] + drums[(at + i) % 12000];
    check(ok, "and is exactly the piece as it went on, the other gone");

    mu_resume(cue, 0);                         /* the other way: it played 15 ticks, and plays once */
    play(1);                                   /* the piece it replaces is gone after a tick */
    n = play(1);
    db = 0;
    for (long i = 0; i < TICK; i++)
        db += (double)(lr[2 * i] - c[16 * TICK + 3 + i]) * (lr[2 * i] - c[16 * TICK + 3 + i]);
    /* a tone of 880 Hz a frame out of place is 19 dB from itself */
    check(db * 100 < energy(0, TICK), "the other piece is remembered too, where its own fade left it");
    n = play(20);
    check(mu_playing() < 0 && energy(n - TICK, n) == 0, "a piece that plays once goes on to its end");
    mu_resume(cue, 0);
    n = play(5);
    ok = 1;
    for (long i = 0; i < n && ok; i++)
        ok = lr[2 * i] == c[i];
    check(ok, "and, ended, starts again");

    fresh();                                   /* stopped, and taken up; asked for while it plays, left alone */
    mu_play(fight, 0);
    play(20);
    mu_stop(0);
    play(3);
    check(!mu_resume(fight, 0), "a piece stopped is taken up");
    n = play(60);
    ok = energy(0, TICK) > 0;
    for (long i = 48000 - 21 * TICK; i < n && ok; i++)   /* the stop's own tick was its last */
        ok = lr[2 * i] == bed[(21 * TICK + 3 + i) % 48000];
    check(ok, "where the stop left it");
    hash = mu_hash();
    check(!mu_resume(fight, 7) && mu_hash() == hash, "resumed while it plays, a piece is left as it is");
    check(mu_resume(SFX_RECORDING + 999, 0) < 0 && mu_resume(0, 0) < 0 && mu_hash() == hash, "nothing changes for what is no piece");

    fresh();
    mu_play(fight, 5);
    play(9);
    hash = mu_hash();
    fresh();
    mu_resume(fight, 5);
    play(9);
    check(mu_hash() == hash, "a piece not played before starts as mu_play starts it");
    printf("resumed: %s (%08x, %08x)\n", fails ? "FAILED" : "all held", heard, mu_hash());
    return fails != 0;
}

static int run(void)
{
    static int16_t bed[48000], drums[12000];
    int fight, cue;
    long n;
    int ok;
    check(!sfx_load(sec, nsec), "the section is taken");
    fight = sfx_find("fight"), cue = sfx_find("cue");
    check(fight >= 0 && sfx_find("drums") == fight + 1 && cue >= 0 && sfx_find("mix") < 0,
          "a sheet's layers follow its first, and its master is left out");
    alone(fight, bed, 48000), alone(fight + 1, drums, 12000);

    fresh();                                   /* both in: the sum of each alone, the drums four times round */
    check(!mu_play(fight, 0) && mu_playing() == fight, "a piece plays");
    mu_fade(1, 4096, 0);
    n = play(120);                             /* 2 s: the bed twice round, the drums eight times */
    ok = 1;
    for (long i = 0; i < n && ok; i++) {
        int32_t want = bed[i % 48000] + (i < 3 ? 0 : drums[i % 12000]);
        ok = lr[2 * i] == want && lr[2 * i + 1] == want;
        if (!ok)
            printf("frame %ld: %d, not %d\n", i, lr[2 * i], want);
    }
    check(ok, "its layers on one clock: each round its own loop, summed exactly as each decodes alone");

    mu_fade(1, 0, 0);                          /* out, then in again: back on the clock */
    n = play(17);
    mu_fade(1, 4096, 0);
    n = play(60);
    {
        double sig = 0, err = 0;
        long at = 137 * TICK;                  /* the clock's frame at this play's start */
        for (long i = TICK; i < n; i++) {
            double want = bed[(at + i) % 48000] + drums[(at + i) % 12000], d = lr[2 * i] - want;
            sig += (double)drums[(at + i) % 12000] * drums[(at + i) % 12000], err += d * d;
        }
        printf("drums faded back in: %.1f dB from how they first played\n", 10 * __builtin_log10(sig / (err + 1)));
        check(sig > err * 1000, "faded in again, a layer is back on the clock");
    }

    fresh();                                   /* at 50/51: the tone drops by as much */
    mu_play(fight, 0);
    mu_rate(65536 * 50 / 51, 0);
    n = play(60);
    printf("220 Hz at 50/51: %ld crossings in 1 s\n", crossings(0, n));
    check(labs(crossings(0, n) - 431) <= 2, "at a rate of 50/51, the tone drops by as much");

    fresh();                                   /* a crossfade, and a piece that plays once */
    mu_play(fight, 0);
    n = play(10);
    check(!mu_play(cue, 20) && mu_playing() == cue, "a crossfade: the new piece is the one playing");
    n = play(20);
    {
        static int16_t c[24000];
        long at = 30 * TICK - 10 * TICK;       /* the cue's frame at this play's end */
        alone(cue, c, 24000);
        n = play(5);
        ok = 1;
        for (long i = 0; i < n && ok; i++)
            ok = lr[2 * i] == c[at + i];
        check(ok, "after its ticks, the new piece alone");
    }
    n = play(15);
    check(mu_playing() < 0 && energy(n - TICK, n) == 0, "a piece that plays once ends");
    check(mu_play(SFX_RECORDING + 999, 0) < 0 && mu_play(0, 0) < 0, "no piece of what is not Opus");

    fresh();                                   /* a piece over the music: summed onto it, once, the music left as it was */
    {
        static int16_t c[24000];
        alone(cue, c, 24000);
        mu_play(fight, 0);
        check(!mu_over(cue, 4096) && mu_playing() == fight, "a piece over the music leaves the music playing");
        n = play(60);
        ok = 1;
        for (long i = 0; i < n && ok; i++) {
            int32_t want = bed[i % 48000] + (i < 24000 ? c[i] : 0);
            ok = lr[2 * i] == want && lr[2 * i + 1] == want;
            if (!ok)
                printf("frame %ld: %d, not %d\n", i, lr[2 * i], want);
        }
        check(ok, "over the music: summed onto it exactly, once, to its end");
        mu_over(cue, 2048);                    /* again, at half: replaced from its start; under a stop, it plays on */
        mu_stop(5);
        n = play(40);                          /* the cue's half second is 30 ticks */
        check(energy(n - 5 * TICK, n) == 0 && mu_playing() < 0, "the music stopped and the over piece ended");
        ok = 1;
        for (long i = 5 * TICK; i < 24000 && ok; i++)
            ok = lr[2 * i] == (int32_t)((int64_t)c[i] * 2048 >> 12) || lr[2 * i] == c[i] / 2;
        check(ok, "the over piece again from its start, at its gain, on under a stop");
        check(mu_over(SFX_RECORDING + 999, 4096) < 0 && mu_over(0, 4096) < 0, "no over piece of what is not Opus");
    }

    fresh();                                   /* a stop fades out */
    mu_play(fight, 0);
    play(5);
    mu_stop(10);
    n = play(5);
    check(energy(0, TICK) > energy(n - TICK, n) && mu_playing() < 0, "a stop fades");
    n = play(6);
    check(energy(n - TICK, n) == 0, "and is over after its ticks");
    printf("music: %s (%08x, %08x)\n", fails ? "FAILED" : "all held", heard, mu_hash());
    return resumed(fight, cue, bed, drums);
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "wav"))
        return make(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "run")) {
        if (load_file(argv[2]))
            return fprintf(stderr, "music: %s is not a section of SNDS\n", argv[2]), 2;
        return run();
    }
    fprintf(stderr, "usage: music wav DIR | run SECTION\n");
    return 2;
}
