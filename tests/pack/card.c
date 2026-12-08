/* tests/pack/card.c: cards made by ../../pack/card.h, for tests/pack.py to
   hold to card.py's: each the colours and pixels of an LCG from a seed,
   tests/pack.py's own. Writes each card's size (0 when refused) as a u32,
   then its bytes.

       card SEED N PIXELS [BAD]     BAD: one pixel names colour N */
#include <stdio.h>
#include <stdlib.h>
#include "../../pack/card.h"

static uint32_t s;

static uint32_t next(void)
{
    s = s * 1103515245u + 12345u;
    return s >> 8;
}

int main(int argc, char **argv)
{
    if (argc < 4)
        return 2;
    s = (uint32_t)strtoul(argv[1], 0, 10);
    size_t n = strtoul(argv[2], 0, 10), pixels = strtoul(argv[3], 0, 10);
    uint32_t c[3][256] = { { 0 } };
    uint8_t *px = malloc(pixels + 1), *order = malloc(pixels + 1), *out = malloc(flop_card_size(n, pixels));
    for (int t = 0; t < 3; t++)
        for (size_t i = 0; i < n && i < 256; i++)
            c[t][i] = next() & 0xFFFFFF;
    for (size_t i = 0; i < pixels; i++)
        px[i] = (uint8_t)(n ? next() % n : 0), order[i] = (uint8_t)next();
    if (argc > 4 && pixels)
        px[pixels / 2] = (uint8_t)n;
    size_t got = flop_card(out, n, c[0], c[1], c[2], px, order, pixels);
    uint8_t len[4] = { (uint8_t)got, (uint8_t)(got >> 8), (uint8_t)(got >> 16), (uint8_t)(got >> 24) };
    fwrite(len, 1, 4, stdout);
    fwrite(out, 1, got, stdout);
    return 0;
}
