/* tests/synth.c: the synthesizer (sound/synth.c) on the section that
   pack/tunes.py made of tests/tunes/tunes.txt (tests/synth makes it):
   it loads, plays the first piece 20 s, its layer 1 heard from 5 s to
   12 s (eased in and out over 1 s), fades into the second over 2 s and
   on 8 s more, and prints a hash of the samples, its state's hash,
   the loudest sample and whether any sounded; gcc and clang must print
   the same. With an argument, the samples go to that file too, a WAV. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "floplib.h"
#include "sound/synth.h"

static int32_t mix[FLOP_SAMPLES * 2];

int main(int argc, char **argv)
{
    static uint8_t sec[1 << 16];
    FILE *f = fopen("build/synth/TUNE", "rb"), *w = argc > 1 ? fopen(argv[1], "wb") : 0;
    size_t n = f ? fread(sec, 1, sizeof sec, f) : 0;
    uint32_t h = 0x811c9dc5u, frames = 0;
    int top = 0;

    static int32_t loud[30];           /* each second's loudest sample */
    if (!n || sy_load(sec, (uint32_t)n))
        return fprintf(stderr, "tests/synth: the section is refused\n"), 1;
    if (sy_pieces() != 2 || sy_find("two") != 1 || sy_find("three") != -1)
        return fprintf(stderr, "tests/synth: the pieces are not found by name\n"), 1;
    if (w)
        fwrite("RIFF\0\0\0\0WAVEfmt \x10\0\0\0\1\0\2\0\x80\xbb\0\0\0\xee\2\0\4\0\x10\0data\0\0\0\0", 1, 44, w);
    sy_reset();
    sy_play(0, 0);
    for (int t = 0; t < 30 * FLOP_HZ; t++) {
        if (t == 20 * FLOP_HZ)
            sy_play(1, 2 * FLOP_HZ);
        if (t == 5 * FLOP_HZ || t == 12 * FLOP_HZ)
            sy_layers(t == 5 * FLOP_HZ ? 2 : 0, FLOP_HZ);
        memset(mix, 0, sizeof mix);
        sy_render(mix, FLOP_SAMPLES);
        for (int i = 0; i < FLOP_SAMPLES * 2; i++) {
            int32_t v = mix[i] > 32767 ? 32767 : mix[i] < -32768 ? -32768 : mix[i];
            int16_t o = (int16_t)v;
            top = abs(v) > top ? abs(v) : top;
            loud[t / FLOP_HZ] = abs(v) > loud[t / FLOP_HZ] ? abs(v) : loud[t / FLOP_HZ];
            h = (h ^ (uint16_t)o) * 0x01000193u;
            if (w)
                fwrite(&o, 2, 1, w);
        }
        frames += FLOP_SAMPLES;
    }
    if (w) {
        uint32_t b = frames * 4, r = 36 + b;
        fseek(w, 4, SEEK_SET), fwrite(&r, 4, 1, w);
        fseek(w, 40, SEEK_SET), fwrite(&b, 4, 1, w);
        fclose(w);
    }
    printf("%08x %08x top %d %s\n", h, sy_hash(), top, top > 1000 ? "sounds" : "silent");
    if (!(loud[8] > loud[3] && loud[16] < loud[8]))   /* the layer heard while asked for, and not after */
        return fprintf(stderr, "tests/synth: layer 1 is not heard while asked for (%d, %d, %d)\n", loud[3], loud[8], loud[16]), 1;
    return top > 1000 ? 0 : 1;
}
