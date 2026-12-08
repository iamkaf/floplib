/* pixzip.h: the picture codec's reader (pixzip.c), Pixzip's
   (iamkaf/pixzip; its FORMAT.md is the stream's). A game keeps its
   pictures' records and palettes as it likes; each picture's pixels are
   one coded stream of palette indices, which this turns back into them. */

#ifndef PIXZIP_H
#define PIXZIP_H

#include <stdint.h>

/* Fills p's w x h entries, row by row, from the n bytes at s, each below
   1 << bits; returns non-zero if one is not below k (a damaged stream).
   Not reentrant: one stream at a time. */
int pz_unpack(const uint8_t *s, uint32_t n, uint8_t *p, int w, int h, int bits, int k);

#endif
