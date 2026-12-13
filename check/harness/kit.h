/* check/harness/kit.h: what every harness of a core needs, whichever core:
   the hash every check compares, a frame as PNG, the sound as WAV, the
   instructions a tick ran, and a file's bytes. A harness never ships, so
   it uses the C library freely; include this once, in its one file.

   flop_fnv(h, v, bytes)             FNV-1a (dev/fnv.h): start from FLOP_FNV; a
                                     picture is its pixels as 4 bytes each
                                     (flop_fnv_picture), the sound its samples
                                     as 2 (flop_fnv_sound), where floplib.h is
                                     included first: the same on every machine
   flop_png(path, px, w, h)          px (0x00RRGGBB, row by row) as an RGB
                                     PNG of stored deflate blocks, no zlib: 0,
                                     or -1 when it cannot be written
   flop_wav_header(f, frames, rate, channels)  a 16-bit PCM WAV's header
   flop_counter_open()               the user-space instruction counter of
                                     this thread (perf_event_open), or -1
                                     where there is none (not Linux, or
                                     perf_event_paranoid above 2)
   flop_instructions(fd)             what it counts now; 0 for no counter
   flop_nanos()                      a monotonic clock, nanoseconds
   flop_slurp(path, &size)           a whole file, malloc'd, or 0 */

#ifndef FLOP_KIT_H
#define FLOP_KIT_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __linux__
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "../../dev/fnv.h"

static uint32_t flop_crc(uint32_t c, const unsigned char *p, size_t n)
{
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t k = i;
            for (int j = 0; j < 8; j++)
                k = k & 1 ? 0xedb88320u ^ k >> 1 : k >> 1;
            table[i] = k;
        }
    c = ~c;
    while (n--)
        c = table[(c ^ *p++) & 0xff] ^ c >> 8;
    return ~c;
}

static void flop_be32(unsigned char *p, uint32_t v)
{
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

static void flop_png_chunk(FILE *f, const char *type, const unsigned char *data, uint32_t n)
{
    unsigned char b[4];
    flop_be32(b, n);
    fwrite(b, 1, 4, f);
    fwrite(type, 1, 4, f);
    if (n)
        fwrite(data, 1, n, f);
    flop_be32(b, flop_crc(flop_crc(0, (const unsigned char *)type, 4), data, n));
    fwrite(b, 1, 4, f);
}

static __attribute__((unused)) int flop_png(const char *path, const uint32_t *px, int w, int h)
{
    enum { BLOCK = 65535 };
    size_t row = 1 + (size_t)w * 3, rawn = row * (size_t)h, n = 0, i;
    unsigned char *raw = malloc(rawn), *z = malloc(2 + rawn + 5 * (rawn / BLOCK + 1) + 4);
    unsigned char ihdr[13] = { 0 };
    uint32_t a = 1, b = 0;
    FILE *f;
    int ok = -1;

    if (!raw || !z)
        goto out;
    for (int y = 0; y < h; y++) {
        unsigned char *r = raw + y * row;
        r[0] = 0;
        for (int x = 0; x < w; x++) {
            uint32_t p = px[y * w + x];
            r[1 + x * 3] = p >> 16;
            r[2 + x * 3] = p >> 8;
            r[3 + x * 3] = p;
        }
    }
    z[n++] = 0x78;
    z[n++] = 0x01;
    for (i = 0; i < rawn; i += BLOCK) {
        size_t len = rawn - i < BLOCK ? rawn - i : BLOCK;
        z[n++] = i + len == rawn;
        z[n++] = len; z[n++] = len >> 8;
        z[n++] = ~len; z[n++] = ~len >> 8;
        memcpy(z + n, raw + i, len);
        n += len;
    }
    for (i = 0; i < rawn; i++) {
        a = (a + raw[i]) % 65521;
        b = (b + a) % 65521;
    }
    flop_be32(z + n, b << 16 | a);
    n += 4;
    flop_be32(ihdr, (uint32_t)w);
    flop_be32(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8;               /* bit depth */
    ihdr[9] = 2;               /* RGB */
    if ((f = fopen(path, "wb"))) {
        fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
        flop_png_chunk(f, "IHDR", ihdr, 13);
        flop_png_chunk(f, "IDAT", z, (uint32_t)n);
        flop_png_chunk(f, "IEND", NULL, 0);
        ok = fclose(f) ? -1 : 0;
    }
out:
    free(raw);
    free(z);
    return ok;
}

static void flop_le(FILE *f, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; i++)
        fputc(v >> (8 * i) & 0xff, f);
}

static __attribute__((unused)) void flop_wav_header(FILE *f, uint32_t frames, uint32_t rate, uint32_t channels)
{
    uint32_t bytes = frames * channels * 2;
    fwrite("RIFF", 1, 4, f); flop_le(f, 36 + bytes, 4);
    fwrite("WAVEfmt ", 1, 8, f); flop_le(f, 16, 4);
    flop_le(f, 1, 2); flop_le(f, channels, 2);  /* PCM */
    flop_le(f, rate, 4); flop_le(f, rate * channels * 2, 4);
    flop_le(f, channels * 2, 2); flop_le(f, 16, 2);
    fwrite("data", 1, 4, f); flop_le(f, bytes, 4);
}

static __attribute__((unused)) int flop_counter_open(void)
{
#ifdef __linux__
    struct perf_event_attr a;
    memset(&a, 0, sizeof a);
    a.size = sizeof a;
    a.type = PERF_TYPE_HARDWARE;
    a.config = PERF_COUNT_HW_INSTRUCTIONS;
    a.exclude_kernel = 1;
    a.exclude_hv = 1;
    return (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
#else
    return -1;
#endif
}

/* What the counter counts now: 0 for no counter; -1 (all ones) when it
   cannot be read. */
static __attribute__((unused)) uint64_t flop_instructions(int fd)
{
    uint64_t v = 0;
#ifdef __linux__
    if (fd >= 0 && read(fd, &v, sizeof v) != (ssize_t)sizeof v)
        return ~(uint64_t)0;
#else
    (void)fd;
#endif
    return v;
}

static __attribute__((unused)) uint64_t flop_nanos(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

static __attribute__((unused)) unsigned char *flop_slurp(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    unsigned char *p = 0;
    long n;

    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) >= 0 && fseek(f, 0, SEEK_SET) == 0 &&
        (p = malloc((size_t)n + 1)) && fread(p, 1, (size_t)n, f) == (size_t)n) {
        *size = (size_t)n;
        fclose(f);
        return p;
    }
    free(p);
    fclose(f);
    return 0;
}

#endif
