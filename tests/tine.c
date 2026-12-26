/* tine.c: Tine's music (sound/tine.h, through sound/music.h), for
   tests/tine. Hosted; sound/music.c and sound/tine.c are compiled as a
   core compiles them, with MU_TINE, and a small TN_BUDGET, so a piece
   takes many ticks to render.

       tine run SECTION     every check, on SNDS as pack/sounds.c made it of
                            tests/music.tine's two pieces; a trace that must
                            be the same built by gcc and by clang

   What run holds it to:
   - rendered ahead (mu_prepare), a looping piece plays from its first
     tick exactly as tine_decode renders it, round and round;
   - played before it is rendered, it waits silent, then plays: from its
     second time round exactly as tine_decode renders it, and the first
     time round too, past its start (which takes its end's tail last);
   - a piece played while one plays waits for its start with the other
     playing on as it was, then crossfades, and after its ticks is
     exactly the new piece alone; one that plays once ends;
   - a piece cued (mu_cue) waits at its start, ready, with the other
     playing on as it was, until mu_go, then plays from that tick, after
     its crossfade exactly the new piece alone;
   - a piece resumed (mu_resume) goes on exactly where it left off, once
     what follows is rendered; taken up while the piece that was to
     replace it waits for its start, it plays on as it was;
   - sfx_start never plays one; a damaged bank never plays, and a bank
     cut short, or an entry Tine's cannot be, is refused, whatever bytes
     it holds. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sound/sfx.h"
#include "sound/music.h"
#include "sound/tine.h"
#include "tine/tine.h"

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

static uint8_t *sec;
static uint32_t nsec;

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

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

static int silent(long from, long to)
{
    for (long i = from; i < to; i++)
        if (lr[2 * i] || lr[2 * i + 1])
            return 0;
    return 1;
}

static void fresh(void)
{
    sfx_reset();
    mu_reset();
    tn_reset();
}

/* every piece asked for, rendered whole: a call begins one, the next does all its work */
static void rendered(void)
{
    for (int i = 0; i < 4; i++)
        tn_step(INT64_MAX);
}

static int16_t ra[48000], rb[24000];

/* each piece rendered whole by tine_decode, before any render of tine.c's (Tine renders one at a time) */
static void reference(int a, int b)
{
    void *work = malloc(TN_WORK);
    const uint8_t *bank = sec + rd32(sec + 2 + E * (a - SFX_RECORDING));
    check(bank == sec + rd32(sec + 2 + E * (b - SFX_RECORDING)), "a bank's pieces share its one copy");
    check(tine_decode(bank + 4, rd32(bank), 0, ra, 48000, work, TN_WORK) == 48000
          && tine_decode(bank + 4, rd32(bank), 1, rb, 24000, work, TN_WORK) == 24000, "tine_decode renders both pieces");
    free(work);
}

static int resumed(int a, int b)
{
    int ok = 1, k;
    long n, at = 0;

    fresh();                                   /* left as soon as it is heard, much of it not rendered */
    mu_play(a, 0);
    for (k = 0; k < 2000; k++) {
        play(1);
        if (!silent(0, TICK))
            break;
    }
    play(3);
    mu_play(b, 0);
    play(1);
    check(mu_playing() == b && !mu_resume(a, 0) && mu_playing() == a, "taken up while the next waits for its start");
    n = play(5);                               /* it never stopped: 10 ticks of it by now */
    check(!silent(0, TICK) && !silent(n - TICK, n), "it plays on");
    mu_play(b, 0);
    for (k = 0; k < 2000; k++) {               /* until the next replaces it */
        play(1);
        for (long i = 0; i < TICK && ok; i++)
            ok = lr[2 * i] == rb[i];
        if (ok)
            break;
        ok = 1, at++;
    }
    check(k < 2000, "the next piece starts");
    at = (10 + at) * TICK + 3;                 /* where a was, past the frames that were around its clock */
    mu_resume(a, 0);
    for (k = 0; k < 2000; k++) {
        n = play(1);
        if (lr[2 * (TICK - 1)] == ra[(at + TICK - 1) % 48000] && lr[2 * (TICK / 2)] == ra[(at + TICK / 2) % 48000] && !silent(0, TICK))
            break;
    }
    printf("resumed, a piece waited %d ticks\n", k);
    check(k < 2000, "resumed, it goes on where it left off");
    at += TICK;
    n = play(120);
    ok = 1;
    for (long i = 0; i < n && ok; i++)
        if ((at + i) % 48000 > 24000 + 123 || at + i > 48000)
            ok = lr[2 * i] == ra[(at + i) % 48000];
    check(ok, "and round its loop, exactly");
    at += n + 3;
    mu_play(b, 0);                             /* rendered long ago: it plays at once */
    play(1);
    tn_reset();                                /* and every render lost: a is made again up to where it was */
    mu_resume(a, 0);
    for (k = 0; k < 2000; k++) {
        play(1);
        if (!silent(0, TICK))
            break;
    }
    check(k > 1 && k < 2000, "resumed before it is rendered that far, it waits");
    ok = lr[2 * (TICK - 1)] == ra[(at + TICK - 1) % 48000];
    n = play(60);
    for (long i = 0; i < n && ok; i++)
        ok = lr[2 * i] == ra[(at + TICK + i) % 48000];
    printf("resumed at frame %ld, it waited %d ticks\n", at % 48000, k);
    check(ok, "then goes on from there");
    printf("resumed: %s (%08x, %08x)\n", fails ? "FAILED" : "all held", heard, mu_hash());
    return fails != 0;
}

static int run(void)
{
    int a, b, ok, k;
    long n;
    if (sfx_load(sec, nsec)) {
        check(0, "the section is taken");
        return 1;
    }
    a = sfx_find("loop"), b = sfx_find("once");
    check(a >= 0 && b >= 0, "both pieces are found");
    reference(a, b);
    check(sfx_start(a, 0, 0, 65536, 4096) < 0, "sfx_start never plays a Tine piece");

    fresh();                                   /* rendered ahead: exact from its first tick, and round */
    check(!mu_prepare(a), "a piece is prepared");
    rendered();
    check(!mu_play(a, 0) && mu_playing() == a, "a piece plays");
    n = play(150);
    ok = 1;
    for (long i = 0; i < n && ok; i++) {
        ok = lr[2 * i] == ra[i % 48000] && lr[2 * i + 1] == ra[i % 48000];
        if (!ok)
            printf("frame %ld: %d, not %d\n", i, lr[2 * i], ra[i % 48000]);
    }
    check(ok, "rendered ahead, it plays exactly as tine_decode renders it, round and round");

    fresh();                                   /* played at once: it waits, then plays */
    mu_play(a, 0);
    for (k = 0; k < 2000; k++) {
        play(1);
        if (!silent(0, TICK))
            break;
    }
    printf("a piece waited %d ticks for its start\n", k);
    check(k > 1 && k < 2000, "played before it is rendered, it waits silent for its start");
    {
        static int32_t got[3 * 48000];
        for (long i = 0; i < TICK; i++)
            got[i] = lr[2 * i];
        for (int t = 1; t < 3 * 48000 / TICK; t++) {
            play(1);
            for (long i = 0; i < TICK; i++)
                got[t * TICK + i] = lr[2 * i];
        }
        ok = 1;
        for (long i = 24000 + 123; i < 3 * 48000 && ok; i++)   /* past its start's tail: its roll and 0.5 s */
            if (got[i] != ra[i % 48000])
                ok = 0, printf("frame %ld: %d, not %d\n", i, got[i], ra[i % 48000]);
        check(ok, "then it plays as tine_decode renders it, and from its second time round, exactly");
    }

    fresh();                                   /* a crossfade that waits for the new piece's start */
    mu_prepare(a);
    rendered();
    mu_play(a, 0);
    play(10);
    check(!mu_play(b, 10) && mu_playing() == b, "a crossfade: the new piece is the one playing");
    for (k = 0; k < 2000; k++) {
        long at = (10 + k) * TICK;
        play(1);
        ok = 1;
        for (long i = 0; i < TICK && ok; i++)
            ok = lr[2 * i] == ra[(at + i) % 48000];
        if (!ok)
            break;
    }
    printf("the old piece played on for %d ticks\n", k);
    check(k > 1 && k < 2000, "while the new piece waits for its start, the old one plays on as it was");
    play(9);                                   /* the first of the ten ticks has already played */
    n = play(10);
    ok = 1;
    for (long i = 0; i < n && ok; i++)
        ok = lr[2 * i] == rb[10 * TICK + i];
    check(ok, "after its ticks, the new piece alone, exactly");
    n = play(15);
    check(mu_playing() < 0 && silent(n - TICK, n), "a piece that plays once ends");

    fresh();                                   /* over the music: it waits for its start, the music on as it was, then is summed onto it once */
    mu_prepare(a);
    rendered();
    mu_play(a, 0);
    play(10);
    check(!mu_over(b, 4096) && mu_playing() == a, "a piece over the music leaves the music playing");
    for (k = 0; k < 2000; k++) {
        long at = (10 + k) * TICK;
        play(1);
        ok = 1;
        for (long i = 0; i < TICK && ok; i++)
            ok = lr[2 * i] == ra[(at + i) % 48000];
        if (!ok)
            break;
    }
    printf("the over piece waited %d ticks for its start\n", k);
    check(k > 1 && k < 2000, "the over piece waits for its start, the music on under it as it was");
    {
        static int32_t got[24000 + 20 * TICK];
        long at = (10 + k) * TICK;             /* the music's frame where the over piece began */
        for (long i = 0; i < TICK; i++)
            got[i] = lr[2 * i];
        for (int t = 1; t < 24000 / TICK + 20; t++) {
            play(1);
            for (long i = 0; i < TICK; i++)
                got[t * TICK + i] = lr[2 * i];
        }
        ok = 1;
        for (long i = 0; i < 24000 + 20 * TICK && ok; i++) {
            int32_t want = ra[(at + i) % 48000] + (i < 24000 ? rb[i] : 0);
            if (got[i] != want)
                ok = 0, printf("frame %ld: %d, not %d\n", i, got[i], want);
        }
        check(ok, "then summed onto the music exactly, from its start, once, to its end");
    }

    fresh();                                   /* a cue: the new piece held at its start, ready, until it goes */
    mu_prepare(a);
    rendered();
    mu_play(a, 0);
    play(10);
    check(!mu_cue(b, 10) && mu_cued() == 1, "a piece is cued");
    for (k = 0; k < 2000 && mu_cued() != 2; k++)
        play(1);
    check(k > 0 && k < 2000 && mu_cued() == 2, "a cued piece's start gets ready");
    for (int w = 0; w < 30; w++) {             /* ready, it waits on; the old one plays on as it was */
        long at = (10 + k + w) * TICK;
        play(1);
        ok = 1;
        for (long i = 0; i < TICK && ok; i++)
            ok = lr[2 * i] == ra[(at + i) % 48000];
        if (!ok)
            break;
    }
    check(ok && mu_cued() == 2, "ready, a cued piece waits for mu_go, and the old one plays on as it was");
    mu_go();
    check(mu_cued() == 0, "mu_go lets it go");
    play(10);                                  /* both fades start on the release tick */
    n = play(10);
    ok = 1;
    for (long i = 0; i < n && ok; i++)
        ok = lr[2 * i] == rb[10 * TICK + i];
    check(ok, "then from the tick it went, after its ticks, the new piece alone, exactly");

    fresh();
    mu_prepare(a);
    mu_prepare(b);
    rendered();
    mu_play(a, 0);
    play(10);
    {
        int op = sfx_find("short");
        uint32_t hash = mu_hash();
        check(op >= 0 && mu_cue(op, 0) == -1 && mu_hash() == hash, "cueing Opus is refused without changing playback");
    }
    mu_reset();
    mu_play(a, 0);
    play(10);
    mu_cue(b, 0);
    play(1);
    check(mu_cued() == 2 && !mu_cue(b, 0) && mu_cued() == 2, "cueing the same piece again leaves it ready");
    mu_stop(0);
    check(mu_cued() == 0 && mu_playing() < 0, "a stop cancels a ready cue");
    play(1);
    n = play(120);
    check(silent(0, n), "a stop with a ready cue stops the piece heard");

    mu_reset();                                /* both pieces still rendered */
    mu_play(a, 0);
    play(10);
    mu_cue(b, 0);
    play(1);
    mu_go();
    play(1);
    ok = 1;
    for (int i = 0; i < TICK && ok; i++)
        ok = lr[2 * i] == rb[i] && lr[2 * i + 1] == rb[i];
    check(ok, "a cut on mu_go plays only the new piece from its very first sample");

    fresh();                                   /* the loop is still rendering when the cue arrives */
    mu_rate(2 * 65536, 0);
    mu_play(a, 0);
    for (k = 0; k < 2000; k++) {
        play(1);
        if (!silent(0, TICK))
            break;
    }
    check(k < 2000 && !mu_cue(b, 0), "cue at twice the rate as soon as the loop is heard");
    ok = 1;
    for (k = 0; k < 2000 && mu_cued() != 2; k++) {
        play(1);
        if (silent(0, TICK))
            ok = 0;
    }
    check(k < 2000 && mu_cued() == 2, "the cue gets ready at twice the rate");
    check(ok, "the loop plays without a gap until the cue is ready");

    {                                          /* damaged banks: none plays, none reads past its bytes */
        uint8_t *copy = malloc(nsec);
        uint32_t off = rd32(sec + 2 + E * (a - SFX_RECORDING)), len = rd32(sec + off), seed = 7, played = 0;
        for (int m = 0; m < 60; m++) {
            memcpy(copy, sec, nsec);
            for (int j = 0; j < 1 + m % 4; j++) {
                seed = seed * 1103515245u + 12345u;
                copy[off + 4 + (seed >> 8) % len] ^= (uint8_t)(1u << (seed >> 24) % 8);
            }
            fresh();
            if (sfx_load(copy, nsec)) {
                check(0, "a damaged bank's section is taken (only its length is checked)");
                break;
            }
            mu_play(m & 1 ? b : a, 0);
            play(5);
            rendered();
            n = play(40);
            played += !silent(0, n);
        }
        printf("damaged banks: %u of 60 still play\n", played);
        memcpy(copy, sec, nsec);
        copy[off] = (uint8_t)(len + 1), copy[off + 1] = (uint8_t)((len + 1) >> 8);
        copy[off + 2] = (uint8_t)((len + 1) >> 16), copy[off + 3] = (uint8_t)((len + 1) >> 24);
        check(sfx_load(copy, off + 4 + len) != 0, "a bank cut short is refused");
        {
            uint32_t at = 2 + E * (uint32_t)(a - SFX_RECORDING);
            struct { uint32_t at, size, v; const char *what; } bad[] = {
                { at + 8, 4, 44100, "a piece not at 48 kHz" }, { at + 24, 4, 1, "a piece with a loop" },
                { at + 17, 1, 0x11, "a piece with layers following it" }, { off, 4, 4, "a bank of 4 bytes" },
            };
            for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
                memcpy(copy, sec, nsec);
                for (uint32_t k = 0; k < bad[i].size; k++)
                    copy[bad[i].at + k] = (uint8_t)(bad[i].v >> 8 * k);
                check(sfx_load(copy, nsec) != 0, bad[i].what);
            }
        }
        fresh();
        sfx_load(copy, nsec);
        free(copy);
        check(sfx_load(sec, nsec) == 0, "the section is taken again");
    }
    printf("tine: %s (%08x, %08x)\n", fails ? "FAILED" : "all held", heard, mu_hash());
    return resumed(a, b);
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "run")) {
        if (load_file(argv[2]))
            return fprintf(stderr, "tine: %s is not a section of SNDS\n", argv[2]), 2;
        return run();
    }
    fprintf(stderr, "usage: tine run SECTION\n");
    return 2;
}
