/* opus/libc.h: floplib's, not libopus's. opus/pin makes every include of
   the C library's math.h, string.h, stdlib.h and stdio.h in the copy one of
   this, so the decoder builds freestanding with no flags: in fixed point it
   calls nothing of the C library but memcpy, memmove and memset, which a
   core links from base/rt.c, and abs, given here. A hosted build (a maker,
   a test) takes the C library's own.

   opus/pin also makes the decoder's test for a lost packet (celt_decoder.c:
   no data, or a byte or none) CELT_LOST(data, len). A build that never
   gives the decoder such a packet defines it 0 before the decoder's files
   and so leaves libopus's loss concealment out, as sound/opus.c does. */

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

#ifndef CELT_LOST
#define CELT_LOST(data, len) ((data) == NULL || (len) <= 1)
#endif

#endif
