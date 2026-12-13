/* opus-ref.c: libopus's own decoder and encoder, for tests/opus when it is
   given a checkout of libopus (built fixed point, as tests/opus builds it):
   the reference sound/opus.c is held to.

       opus-ref decode OPS CHANNELS            the FNV-1a, 64 bits, of all opus_decode gives
       opus-ref encode RAW CHANNELS KBPS OPS   RAW (16-bit, 48 kHz) as CELT packets of 20 ms,
                                               by opus_encode, as a stream of sound/opus.h's */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "opus.h"
#include "opus_private.h"

static unsigned char *slurp(const char *path, long *n)
{
    FILE *f = fopen(path, "rb");
    unsigned char *b;
    if (!f)
        exit(2);
    fseek(f, 0, SEEK_END);
    *n = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = malloc((size_t)*n + 1);
    if (fread(b, 1, (size_t)*n, f) != (size_t)*n)
        exit(2);
    fclose(f);
    return b;
}

int main(int argc, char **argv)
{
    int err;
    if (argc == 4 && !strcmp(argv[1], "decode")) {
        long n, at = 0;
        int ch = atoi(argv[3]);
        unsigned char *p = slurp(argv[2], &n);
        OpusDecoder *d = opus_decoder_create(48000, ch, &err);
        unsigned long long h = 0xcbf29ce484222325ull;
        opus_int16 pcm[960 * 2];
        while (at < n) {
            int len = p[at] < 252 ? p[at] : p[at] + 4 * p[at + 1], got;
            at += p[at] < 252 ? 1 : 2;
            got = opus_decode(d, p + at, len, pcm, 960, 0);
            if (got != 960)
                return fprintf(stderr, "opus-ref: a packet decodes to %d frames\n", got), 1;
            for (int i = 0; i < 960 * ch; i++)
                for (int b = 0; b < 2; b++)
                    h = (h ^ (unsigned char)((unsigned short)pcm[i] >> 8 * b)) * 0x100000001b3ull;
            at += len;
        }
        printf("%016llx\n", h);
        return 0;
    }
    if (argc == 6 && !strcmp(argv[1], "encode")) {
        long n;
        int ch = atoi(argv[3]);
        unsigned char *raw = slurp(argv[2], &n), pkt[1276];
        long frames = n / 2 / ch;
        OpusEncoder *e = opus_encoder_create(48000, ch, OPUS_APPLICATION_AUDIO, &err);
        FILE *out = fopen(argv[5], "wb");
        opus_int16 pcm[960 * 2];
        opus_encoder_ctl(e, OPUS_SET_BITRATE(atoi(argv[4]) * 1000));
        opus_encoder_ctl(e, OPUS_SET_FORCE_MODE(MODE_CELT_ONLY));
        for (long f = 0; f < frames + 960 + 120; f += 960) {
            int got;
            for (int i = 0; i < 960 * ch; i++) {
                long k = f * ch + i;
                pcm[i] = k < frames * ch ? (opus_int16)(raw[2 * k] | raw[2 * k + 1] << 8) : 0;
            }
            got = opus_encode(e, pcm, 960, pkt, 1275);
            if (got < 2 || (pkt[0] & 3) || (pkt[0] >> 3) < 16 || ((pkt[0] >> 3) & 3) != 3)
                return fprintf(stderr, "opus-ref: not one CELT frame of 20 ms (%d)\n", got), 1;
            if (got < 252)
                fputc(got, out);
            else
                fputc(252 + (got & 3), out), fputc((got - 252) >> 2, out);
            fwrite(pkt, 1, (size_t)got, out);
        }
        return fclose(out) != 0;
    }
    fprintf(stderr, "usage: opus-ref decode OPS CHANNELS | encode RAW CHANNELS KBPS OPS\n");
    return 2;
}
