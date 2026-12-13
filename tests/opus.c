/* opus.c: Opus decoding (sound/opus.h), for tests/opus. Hosted; sound/opus.c
   is compiled as a core compiles it.

       opus signals DIR         the test's signals, 16-bit raw, into DIR
       opus check DIR           every vector DIR/vectors.txt lists, decoded:
                                its hash, and the reader's frames
       opus fuzz DIR N          N damaged packets and streams, decoded
       opus bench DIR           how long a packet takes to decode

   vectors.txt has a vector a line: NAME CHANNELS HASH, the stream in
   NAME.ops (sound/opus.h's packets one after another), HASH the FNV-1a of
   all it decodes to, 64 bits, as libopus's own opus_decode gives it
   (tests/opus-ref.c). check holds sound/opus.c to each hash, and its
   reader (op_seek, op_next) to the frames from the delay on; it prints
   what fails, and "opus: all held". */

#define _POSIX_C_SOURCE 199309L   /* clock_gettime, for bench */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "sound/opus.h"

static int fails;

static void check(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        fails++;
    }
}

static uint32_t lcg(uint32_t *s) { return *s = *s * 1664525u + 1013904223u; }

/* ---------------------------------------------------------------- the signals */

/* a sine of a 32-bit phase, Q15: a parabola corrected to within 0.1 % (sfx.h's) */
static int32_t sine(uint32_t ph)
{
    int32_t x = (int32_t)ph >> 16, y;
    y = (int32_t)((int64_t)x * (32768 - (x < 0 ? -x : x)) >> 13);
    y += (int32_t)(((int64_t)(((int64_t)y * (y < 0 ? -y : y)) >> 15) - y) * 7373 >> 15);
    return y > 32767 ? 32767 : y < -32767 ? -32767 : y;
}
static uint32_t step(int64_t hz, int rate) { return (uint32_t)(hz * 4294967296ll / rate); }
static int16_t clip(int64_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

static int put(const char *dir, const char *name, const int16_t *x, long n)
{
    char path[512];
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    if (!(f = fopen(path, "wb")))
        return 1;
    for (long i = 0; i < n; i++)
        fputc(x[i] & 255, f), fputc(x[i] >> 8 & 255, f);
    return fclose(f);
}

static int signals(const char *dir)
{
    static int16_t x[48000 * 2 * 2];
    uint32_t s = 99, ph = 0, ph2 = 0, ph3 = 0;
    int bad = 0;
    int64_t hz = (int64_t)50 << 24;                /* sweep: 50 Hz to 20 kHz over 2 s, -6 dBFS; Hz, Q24 */
    for (long i = 0; i < 96000; i++) {
        hz = hz * 16778263 >> 24;                  /* 2^(8.64 / 96000) a frame: 400 times over the 2 s */
        ph += step(hz >> 24, 48000);
        x[i] = (int16_t)(sine(ph) / 2);
    }
    bad |= put(dir, "sweep.raw", x, 96000);
    for (long i = 0; i < 48000; i++) {             /* clicks: a burst of noise every 100 ms, falling fast */
        long t = i % 4800;
        x[i] = t < 1200 ? clip((int64_t)((int32_t)(lcg(&s) >> 16) - 32768) * (1200 - t) / 1200) : 0;
    }
    bad |= put(dir, "clicks.raw", x, 48000);
    for (long i = 0; i < 96000; i++) {             /* chord: 220, 277 and 330 Hz over a little noise */
        ph += step(220, 48000), ph2 += step(277, 48000), ph3 += step(330, 48000);
        x[i] = clip((sine(ph) + sine(ph2) + sine(ph3)) / 5 + ((int32_t)(lcg(&s) >> 16) - 32768) / 40);
    }
    bad |= put(dir, "chord.raw", x, 96000);
    for (long i = 0; i < 22050; i++) {             /* low22: 1 kHz and 9 kHz at 22,050 Hz */
        ph += step(1000, 22050), ph2 += step(9000, 22050);
        x[i] = clip((sine(ph) + sine(ph2)) / 4);
    }
    bad |= put(dir, "low22.raw", x, 22050);
    for (long i = 0; i < 8000; i++) {              /* phone8: a buzz at 8 kHz */
        ph += step(150, 8000);
        x[i] = clip((int32_t)(ph >> 17) - 16384);
    }
    bad |= put(dir, "phone8.raw", x, 8000);
    for (long i = 0; i < 16000; i++) {             /* wide16: noise at 16 kHz */
        x[i] = clip(((int32_t)(lcg(&s) >> 16) - 32768) / 3);
    }
    bad |= put(dir, "wide16.raw", x, 16000);
    for (long i = 0; i < 24000; i++)               /* loud: a square at full scale */
        x[i] = (i / 120) & 1 ? 32767 : -32768;
    bad |= put(dir, "loud.raw", x, 24000);
    for (long i = 0; i < 48000; i++)               /* quiet: noise at -80 dBFS */
        x[i] = clip(((int32_t)(lcg(&s) >> 16) - 32768) / 10000);
    bad |= put(dir, "quiet.raw", x, 48000);
    for (long i = 0; i < 96000; i++) {             /* stereo: a chord left, noise and a tone right */
        ph += step(220, 48000), ph2 += step(1500, 48000);
        x[2 * i] = clip(sine(ph) / 3);
        x[2 * i + 1] = clip(sine(ph2) / 4 + ((int32_t)(lcg(&s) >> 16) - 32768) / 8);
    }
    bad |= put(dir, "stereo.raw", x, 192000);
    return bad;
}

/* ---------------------------------------------------------------- the vectors */

static uint8_t *slurp(const char *path, uint32_t *n)
{
    FILE *f = fopen(path, "rb");
    uint8_t *b = 0;
    size_t cap = 0, got;
    *n = 0;
    if (!f)
        return 0;
    do {
        b = realloc(b, cap += 1 << 20);
        got = fread(b + *n, 1, cap - *n, f);
        *n += (uint32_t)got;
    } while (got);
    fclose(f);
    return b;
}

/* the packets of a stream: how many, each's offset and length in off[] and len[] */
static uint32_t packets(const uint8_t *p, uint32_t n, uint32_t *off, uint32_t *len, uint32_t most)
{
    uint32_t at = 0, k = 0;
    while (at < n && k < most) {
        uint32_t l = p[at] < 252 ? p[at] : p[at] + 4u * p[at + 1], b = p[at] < 252 ? 1 : 2;
        off[k] = at + b, len[k] = l;
        at += b + l, k++;
    }
    return k;
}

#define MOST 4096
static uint32_t off[MOST], len[MOST];
static int16_t pcm[OP_FRAMES * 2], all[MOST * OP_FRAMES * 2];
static struct op_dec2 dec;
static struct op_play play;

static uint64_t fnv(const int16_t *x, long n, uint64_t h)
{
    for (long i = 0; i < n; i++)
        for (int b = 0; b < 2; b++)
            h = (h ^ (uint8_t)((uint16_t)x[i] >> 8 * b)) * 0x100000001b3ull;
    return h;
}

static int check_vectors(const char *dir)
{
    char path[512], line[256], name[64];
    FILE *f;
    int vectors = 0;
    snprintf(path, sizeof path, "%s/vectors.txt", dir);
    if (!(f = fopen(path, "r")))
        return printf("FAIL no %s\n", path), 1;
    while (fgets(line, sizeof line, f)) {
        unsigned long long want;
        int ch, ok;
        uint32_t n, k;
        uint8_t *p;
        uint64_t h = 0xcbf29ce484222325ull;
        if (line[0] == '#' || sscanf(line, "%63s %d %llx", name, &ch, &want) != 3)
            continue;
        snprintf(path, sizeof path, "%s/%s.ops", dir, name);
        if (!(p = slurp(path, &n)) || (ch != 1 && ch != 2)) {
            printf("FAIL %s: cannot read it\n", path);
            fails++;
            continue;
        }
        k = packets(p, n, off, len, MOST);
        check(op_check(p, n, k, ch) == n, "every vector's stream is whole");
        ok = !op_init(&dec, ch);
        for (uint32_t i = 0; i < k; i++) {
            ok &= !op_decode(&dec, p + off[i], len[i], all + (size_t)i * OP_FRAMES * ch);
        }
        h = fnv(all, (long)k * OP_FRAMES * ch, h);
        printf("%-10s %d ch %4u packets %016llx\n", name, ch, k, (unsigned long long)h);
        snprintf(line, sizeof line, "%s: libopus's samples", name);
        check(ok && h == want, line);
        op_seek(&play, &dec, p, k, ch, 0);         /* the reader: the same frames, from the delay */
        ok = 1;
        for (long i = 0; i < (long)k * OP_FRAMES - OP_DELAY && ok; i++) {
            int16_t r = 0, l = op_next(&play, &dec, p, k, &r);
            ok = l == all[(i + OP_DELAY) * ch] && (ch == 1 || r == all[(i + OP_DELAY) * 2 + 1]);
        }
        for (int i = 0; i < 2 * OP_FRAMES && ok; i++) {   /* past its last packet, silence */
            int16_t r = 0;
            ok = !op_next(&play, &dec, p, k, &r) && !r;
        }
        snprintf(line, sizeof line, "%s: the reader gives its frames from the delay on, then silence", name);
        check(ok, line);
        free(p);
        vectors++;
    }
    fclose(f);
    check(vectors >= 10, "at least ten vectors");
    printf("opus: %d vectors, %s\n", vectors, fails ? "FAILED" : "all held");
    return fails != 0;
}

/* ---------------------------------------------------------------- fuzz */

/* the vectors' packets, damaged: random bytes behind a TOC it takes (most
   reach CELT's decoder), runs cut short or grown, bits flipped, TOCs
   changed; with the decoder's state carried from packet to packet, and
   streams damaged whole and read by op_check, op_seek and op_next */
static int fuzz(const char *dir, long rounds)
{
    static const char *names[] = { "sweep", "clicks", "stereo96", "stereo24" };
    static const int chs[] = { 1, 1, 2, 2 };
    uint8_t *p[4], c[OP_MOST + 64];
    uint32_t n[4], k[4], seed = 3, taken = 0;
    char path[512];
    for (int v = 0; v < 4; v++) {
        snprintf(path, sizeof path, "%s/%s.ops", dir, names[v]);
        if (!(p[v] = slurp(path, &n[v])))
            return printf("FAIL cannot read %s\n", path), 1;
        k[v] = packets(p[v], n[v], off, len, MOST);
    }
    for (long r = 0; r < rounds; r++) {
        int v = (int)(lcg(&seed) % 4), ch = chs[v];
        uint32_t i = lcg(&seed) % k[v], m;
        packets(p[v], n[v], off, len, MOST);
        if (r % 64 == 0)
            op_init(&dec, ch);
        m = len[i];
        memcpy(c, p[v] + off[i], m);
        switch (lcg(&seed) % 5) {
        case 0:                                    /* random bytes behind its own TOC */
            m = lcg(&seed) % (OP_MOST + 2);
            for (uint32_t j = 1; j < m; j++)
                c[j] = (uint8_t)(lcg(&seed) >> 24);
            break;
        case 1:                                    /* cut short, or grown with junk */
            m = lcg(&seed) % (m + 40);
            for (uint32_t j = len[i]; j < m; j++)
                c[j] = (uint8_t)(lcg(&seed) >> 24);
            break;
        case 2:                                    /* bits flipped */
            for (int j = (int)(lcg(&seed) % 16); j >= 0 && m > 1; j--)
                c[1 + lcg(&seed) % (m - 1)] ^= (uint8_t)(1u << (lcg(&seed) % 8));
            break;
        case 3:                                    /* any TOC at all */
            c[0] = (uint8_t)(lcg(&seed) >> 24);
            break;
        default:                                   /* zeros, or all ones */
            memset(c + 1, lcg(&seed) & 1 ? 0xff : 0, m > 1 ? m - 1 : 0);
            break;
        }
        taken += !op_decode(&dec, c, m, pcm);
        if (r % 16 == 0) {                         /* a damaged stream, read whole */
            static uint8_t sbuf[1 << 16];
            uint32_t sn = n[v] < sizeof sbuf ? n[v] : sizeof sbuf, sk;
            memcpy(sbuf, p[v], sn);
            for (int j = (int)(lcg(&seed) % 4); j >= 0; j--)
                sbuf[lcg(&seed) % sn] = (uint8_t)(lcg(&seed) >> 24);
            sk = 1 + lcg(&seed) % k[v];
            if (op_check(sbuf, lcg(&seed) % 8 ? sn : lcg(&seed) % sn, sk, ch)) {
                op_seek(&play, &dec, sbuf, sk, ch, lcg(&seed) % (sk * OP_FRAMES + 2000));
                for (int t = 0; t < 3000; t++) {
                    int16_t rr;
                    op_next(&play, &dec, sbuf, sk, &rr);
                }
            }
        }
    }
    printf("fuzz: %ld damaged packets, %u decoded\n", rounds, taken);
    for (int v = 0; v < 4; v++)
        free(p[v]);
    return 0;
}

/* ---------------------------------------------------------------- bench */

static int bench(const char *dir)
{
    static const char *names[] = { "sweep", "chord", "stereo96" };
    static const int chs[] = { 1, 1, 2 };
    char path[512];
    for (int v = 0; v < 3; v++) {
        uint32_t n, k;
        uint8_t *p;
        struct timespec a, b;
        long reps = 0;
        double s;
        snprintf(path, sizeof path, "%s/%s.ops", dir, names[v]);
        if (!(p = slurp(path, &n)))
            return 1;
        k = packets(p, n, off, len, MOST);
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &a);
        do {
            op_init(&dec, chs[v]);
            for (uint32_t i = 0; i < k; i++)
                op_decode(&dec, p + off[i], len[i], pcm);
            reps++;
            clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &b);
            s = (double)(b.tv_sec - a.tv_sec) + (b.tv_nsec - a.tv_nsec) * 1e-9;
        } while (s < 1.0);
        printf("%-9s %d ch %3.0f kbps: %5.1f us a packet, %5.1f us a 60 Hz tick (%.2f %% of a core)\n", names[v], chs[v],
               n * 8.0 / (k * 0.02) / 1000, s * 1e6 / (reps * k), s * 1e6 / (reps * k) * 800 / OP_FRAMES,
               s * 100 / (reps * k * 0.02));
        free(p);
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "signals"))
        return signals(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "check"))
        return check_vectors(argv[2]);
    if (argc == 4 && !strcmp(argv[1], "fuzz"))
        return fuzz(argv[2], atol(argv[3]));
    if (argc == 3 && !strcmp(argv[1], "bench"))
        return bench(argv[2]);
    fprintf(stderr, "usage: opus signals DIR | check DIR | fuzz DIR N | bench DIR\n");
    return 2;
}
