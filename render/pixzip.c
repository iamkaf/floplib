/* pixzip.c: the picture codec's reader (pixzip.h): Pixzip's decoder
   (iamkaf/pixzip), stream for stream.

   A pixel tries W, N and NE before coding a literal palette index. W
   and N use the equality of nearby colours and the column parity. NE
   and the literal tree use the north colour. The range coder adapts
   its 11-bit probabilities by 1/16. Whatever the bytes, the decoder
   reads nothing past the stream and writes nothing past the picture. */

#include "pixzip.h"

#define ONCE __attribute__((noinline))

static const uint8_t *in, *end;
static uint32_t range, code;
static uint16_t prob[3 * 64 + 64 * 64];   /* the three questions' contexts, then a tree for each N */

ONCE static unsigned bit(uint16_t *q)
{
    uint32_t bound = (range >> 11) * *q;
    unsigned b = code >= bound;

    if (b) {
        range -= bound;
        code -= bound;
        *q -= *q >> 4;
    } else {
        range = bound;
        *q += (2048 - *q) >> 4;
    }
    if (range < 1u << 24) {
        range <<= 8;
        code = code << 8 | (in < end ? *in++ : 0);
    }
    return b;
}

/* Fills p's w x h entries from the n bytes at s, each below 1 << bits;
   returns non-zero if one is not below k. */
int pz_unpack(const uint8_t *s, uint32_t n, uint8_t *p, int w, int h, int bits, int k)
{
    int x, y, i;
    unsigned m, v, cw, cn, nw, ne, pat;

    in = s;
    end = s + n;
    range = 0xffffffffu;
    code = 0;
    for (i = 0; i < 5; i++)
        code = code << 8 | (in < end ? *in++ : 0);
    for (i = 0; i < 3 * 64 + 64 * 64; i++)
        prob[i] = 1024;
    for (i = 128; i < 192; i++)
        prob[i] = 1536;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++, p++) {
            /* The neighbours; off the picture, the nearest one on it. */
            cw = x ? p[-1] : y ? p[-w] : 0;
            cn = y ? p[-w] : cw;
            nw = x && y ? p[-w - 1] : cn;
            ne = y && x + 1 < w ? p[-w + 1] : cn;
            pat = (cw == cn) | (cw == nw) << 1 | (cn == ne) << 2 | (cn == nw) << 3
                | (cw == ne) << 4 | (unsigned)(x & 1) << 5;
            if (bit(prob + pat))
                v = cw;
            else if (cn != cw && bit(prob + 64 + pat))
                v = cn;
            else if (ne != cw && ne != cn && bit(prob + 128 + cn))
                v = ne;
            else {
                for (m = 1, i = 0; i < bits; i++)
                    m = m * 2 + bit(prob + 192 + cn * 64 + m);
                v = m - (1u << bits);
            }
            if ((int)v >= k)
                return 1;
            *p = (uint8_t)v;
        }
    return 0;
}
