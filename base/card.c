/* card.c: the game's card, drawn by a shell while the data file is still
   being read. A full disk takes about a minute to read from a floppy, so
   the shell draws this before there is a core: a picture whose light
   grows as the read goes on.

   Not part of the core: each shell compiles it, as it does unpack.c, whose
   heddle_unpack it calls. The card is the data file's first section, CARD
   (image.c says the file's layout), a raw LZMA stream of: a u32 FNV-1a
   hash of the rest, seeded with the file's 0x1d30373c; the number of
   colours n (64 at most); three tables of n u32 colours (0x00RRGGBB), lit,
   unlit and at the read's edge; then FLOP_W by FLOP_H bytes, each pixel's
   colour by number; then as many bytes again, each pixel's order, 0 for
   always lit and 1 to 255 for the step of the read at which it lights. A
   core skips the section.

   flop_card(f, n, size, px): f is the file as far as it has been read, n
   bytes of size. Returns 0 while the card is not yet read, and draws
   nothing; then 1, drawing it into px (FLOP_W by FLOP_H, 0x00RRGGBB) lit as
   far as the read has gone; or -1 for good when the file has no card, or
   a damaged one, and draws nothing. Whatever the bytes, it reads none of f
   past n and writes none of px past the picture. */

#include <stdint.h>
#include "../floplib.h"

#define SEED 0x1d30373cu       /* the data file's version (image.c) */
#define CARD 0x44524143u       /* "CARD" */
#define MAXC 64                /* colours, at most */
#define EDGE 6                 /* the read's edge: so many steps glow */

int heddle_unpack(const uint8_t *src, uint32_t n, uint8_t *dst, uint32_t size);

static uint8_t card[8 + 12 * MAXC + 2 * FLOP_W * FLOP_H];
static uint32_t ncol, from;    /* its colours; where the rest of the file starts */
static int state;              /* 0 not yet, 1 drawn, -1 none */

static uint32_t le32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* 1 when the card is whole, -1 when there is none, 0 when more must be read. */
static int take(const uint8_t *f, uint32_t n, uint32_t size)
{
    uint32_t dn, head, raw, m, h = SEED, i;

    if (n < 20)
        return n < size ? 0 : -1;
    dn = le32(f + 4);
    head = 8 + 12 * dn;
    if (dn < 1 || dn > 32 || le32(f + 8) != CARD)
        return -1;
    raw = le32(f + 12);
    m = le32(f + 16);
    if (raw < 8 || raw > sizeof card || m > size || head > size - m)
        return -1;
    if (n < head + m)
        return 0;
    if (heddle_unpack(f + head, m, card, raw))
        return -1;
    for (i = 4; i < raw; i++)
        h = (h ^ card[i]) * 16777619u;
    ncol = le32(card + 4);
    if (h != le32(card) || ncol < 1 || ncol > MAXC || raw != 8 + 12 * ncol + 2 * FLOP_W * FLOP_H)
        return -1;
    for (i = 0; i < FLOP_W * FLOP_H; i++)
        if (card[8 + 12 * ncol + i] >= ncol)
            return -1;
    from = head + m;
    return 1;
}

int flop_card(const uint8_t *f, uint32_t n, uint32_t size, uint32_t *px)
{
    const uint8_t *pal, *pick, *ord;
    uint32_t i, cut, o;

    if (!state)
        state = take(f, n, size);
    if (state < 1)
        return state;
    pal = card + 8;
    pick = pal + 12 * ncol;
    ord = pick + FLOP_W * FLOP_H;
    /* How far the read has gone past the card, on its 255 steps
       and its edge beyond them: all of it lit when the file is read. */
    cut = size > from ? (uint32_t)((uint64_t)(n - from) * (255 + EDGE) / (size - from)) : 255 + EDGE;
    for (i = 0; i < FLOP_W * FLOP_H; i++) {
        o = ord[i];
        px[i] = le32(pal + 4 * (pick[i] + (!o || o + EDGE <= cut ? 0 : o <= cut ? 2 * ncol : ncol)));
    }
    return 1;
}
