/* render/text.c: words on the picture (text.h). */

#include "floplib.h"
#include "render/text.h"

uint32_t tx_shadow = 0x0a0c18, tx_star;

/* The capitals, digits and marks, 5 x 7, a row a byte, its five low bits
   the columns, left the highest. */
static const char chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.:-/+!?'%()<>*,#";
static const uint8_t font[][7] = {
    { 14, 17, 17, 31, 17, 17, 17 }, { 30, 17, 17, 30, 17, 17, 30 }, { 14, 17, 16, 16, 16, 17, 14 }, { 30, 17, 17, 17, 17, 17, 30 },
    { 31, 16, 16, 30, 16, 16, 31 }, { 31, 16, 16, 30, 16, 16, 16 }, { 14, 17, 16, 23, 17, 17, 15 }, { 17, 17, 17, 31, 17, 17, 17 },
    { 14, 4, 4, 4, 4, 4, 14 },      { 7, 2, 2, 2, 2, 18, 12 },      { 17, 18, 20, 24, 20, 18, 17 }, { 16, 16, 16, 16, 16, 16, 31 },
    { 17, 27, 21, 21, 17, 17, 17 }, { 17, 17, 25, 21, 19, 17, 17 }, { 14, 17, 17, 17, 17, 17, 14 }, { 30, 17, 17, 30, 16, 16, 16 },
    { 14, 17, 17, 17, 21, 18, 13 }, { 30, 17, 17, 30, 20, 18, 17 }, { 15, 16, 16, 14, 1, 1, 30 },  { 31, 4, 4, 4, 4, 4, 4 },
    { 17, 17, 17, 17, 17, 17, 14 }, { 17, 17, 17, 17, 17, 10, 4 },  { 17, 17, 17, 21, 21, 21, 10 }, { 17, 17, 10, 4, 10, 17, 17 },
    { 17, 17, 17, 10, 4, 4, 4 },    { 31, 1, 2, 4, 8, 16, 31 },
    { 14, 17, 19, 21, 25, 17, 14 }, { 4, 12, 4, 4, 4, 4, 14 },      { 14, 17, 1, 2, 4, 8, 31 },     { 31, 2, 4, 2, 1, 17, 14 },
    { 2, 6, 10, 18, 31, 2, 2 },     { 31, 16, 30, 1, 1, 17, 14 },   { 6, 8, 16, 30, 17, 17, 14 },   { 31, 1, 2, 4, 8, 8, 8 },
    { 14, 17, 17, 14, 17, 17, 14 }, { 14, 17, 17, 15, 1, 2, 12 },
    { 0, 0, 0, 0, 0, 12, 12 },      { 0, 12, 12, 0, 12, 12, 0 },    { 0, 0, 0, 31, 0, 0, 0 },       { 0, 1, 2, 4, 8, 16, 0 },
    { 0, 4, 4, 31, 4, 4, 0 },       { 4, 4, 4, 4, 4, 0, 4 },        { 14, 17, 1, 2, 4, 0, 4 },      { 12, 4, 8, 0, 0, 0, 0 },
    { 24, 25, 2, 4, 8, 19, 3 },     { 2, 4, 8, 8, 8, 4, 2 },        { 8, 4, 2, 2, 2, 4, 8 },        { 2, 4, 8, 16, 8, 4, 2 },
    { 8, 4, 2, 1, 2, 4, 8 },        { 4, 4, 31, 14, 14, 27, 17 },   { 0, 0, 0, 0, 12, 4, 8 },       { 10, 10, 31, 10, 31, 10, 10 },
};

#ifdef GAME_MAX_W                      /* a sized picture: its size now (render/frame.h) */
extern int fr_w, fr_h;
#define TX_W fr_w
#define TX_H fr_h
#else
#define TX_W FLOP_W
#define TX_H FLOP_H
#endif

static void dot(uint32_t *px, int x, int y, int s, uint32_t rgb)
{
    for (int j = 0; j < s; j++)
        for (int i = 0; i < s; i++) {
            int X = x + i, Y = y + j;
            if (X >= 0 && X < TX_W && Y >= 0 && Y < TX_H)
                px[Y * TX_W + X] = rgb;
        }
}

const uint8_t *tx_glyph(char c)
{
    int k;

    if (c >= 'a' && c <= 'z')
        c = (char)(c - 32);
    for (k = 0; chars[k]; k++)
        if (chars[k] == c)
            return font[k];
    return 0;
}

int tx_width(const char *s, int scale)
{
    int n = 0;

    while (s[n])
        n++;
    return n ? (n * 6 - 1) * scale : 0;
}

int tx_text(uint32_t *px, int x0, int y, const char *s, int scale, uint32_t rgb)
{
    int pass, r, c, x = x0, sh = (scale + 1) / 2;
    const char *p;

    for (pass = 0; pass < 2; pass++)   /* the shadow, then the letters */
        for (x = x0, p = s; *p; p++, x += 6 * scale) {
            const uint8_t *g = tx_glyph(*p);
            uint32_t col = pass ? (*p == '*' && tx_star ? tx_star : rgb) : tx_shadow;
            if (g)
                for (r = 0; r < 7; r++)
                    for (c = 0; c < 5; c++)
                        if (g[r] >> (4 - c) & 1)
                            dot(px, x + c * scale + (pass ? 0 : sh), y + r * scale + (pass ? 0 : sh), scale, col);
        }
    return x;
}

void tx_centre(uint32_t *px, int cx, int y, const char *s, int scale, uint32_t rgb) { tx_text(px, cx - tx_width(s, scale) / 2, y, s, scale, rgb); }
void tx_right(uint32_t *px, int rx, int y, const char *s, int scale, uint32_t rgb) { tx_text(px, rx - tx_width(s, scale), y, s, scale, rgb); }

