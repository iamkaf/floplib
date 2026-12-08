/* pack/card.h: CARD, the picture a shell draws while the rest of the data
   file is still being read (../base/card.c), for a maker in C: card.py's
   section(), the reference it is held to (tests/pack.py), which says the
   section's layout. A game makes its picture as it likes; flop_card()
   makes the section of it, for its maker to write (pack.c says how).

   flop_card(out, n, lit, dark, glow, px, order, pixels): into out, which
   holds flop_card_size(n, pixels) bytes, the section of n colours
   (0x00RRGGBB) as drawn, before the read reaches them and at the read's
   edge, and each of pixels pixels' colour by number and step. Returns its
   size, or 0 for a card of no colours or more than FLOP_CARD_COLOURS, or
   a pixel that names a colour it does not have. Header only, no C
   library. */
#ifndef FLOP_CARD_H
#define FLOP_CARD_H
#include <stddef.h>
#include <stdint.h>

#define FLOP_CARD_COLOURS 64
#define FLOP_CARD_SEED 0x1d30373cu      /* the data file's seed (datafile.py) */

static inline size_t flop_card_size(size_t n, size_t pixels)
{
    return 8 + 12 * n + 2 * pixels;
}

static inline void flop_card_put(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

static inline size_t flop_card(uint8_t *out, size_t n, const uint32_t *lit, const uint32_t *dark,
                               const uint32_t *glow, const uint8_t *px, const uint8_t *order, size_t pixels)
{
    const uint32_t *table[3] = { lit, dark, glow };
    size_t at = 8, size = flop_card_size(n, pixels);
    uint32_t h = FLOP_CARD_SEED;
    if (n < 1 || n > FLOP_CARD_COLOURS)
        return 0;
    for (size_t i = 0; i < pixels; i++)
        if (px[i] >= n)
            return 0;
    flop_card_put(out + 4, (uint32_t)n);
    for (int t = 0; t < 3; t++)
        for (size_t i = 0; i < n; i++, at += 4)
            flop_card_put(out + at, table[t][i]);
    for (size_t i = 0; i < pixels; i++)
        out[at + i] = px[i], out[at + pixels + i] = order[i];
    for (size_t i = 4; i < size; i++)
        h = (h ^ out[i]) * 16777619u;
    flop_card_put(out, h);
    return size;
}
#endif
