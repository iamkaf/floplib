/* opus/libc.h: floplib's, not libopus's. opus/pin makes every include of
   the C library's math.h, string.h, stdlib.h and stdio.h in the copy one of
   this, so the decoder builds freestanding with no flags: in fixed point it
   calls nothing of the C library but memcpy, memmove and memset, which a
   core links from base/rt.c, and abs, given here. A hosted build (a maker,
   a test) takes the C library's own. */

#ifndef FLOPLIB_OPUS_LIBC_H
#define FLOPLIB_OPUS_LIBC_H

#if __STDC_HOSTED__
#include <string.h>
#include <stdlib.h>
#else
#include <stddef.h>
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
static inline int opus_abs(int x) { return x < 0 ? -x : x; }
#define abs opus_abs
#endif

#endif
