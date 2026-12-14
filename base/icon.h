/* base/icon.h: a core's flop_icon (floplib.h), from the data file's ICON
   section, which pack/icon.c makes (pack/icon.py says it): pictures one
   after another, each a u32 side, then side * side u32 pixels, 0xAARRGGBB,
   row by row, all little-endian. A core with base/data.c:

       const void *flop_icon(uint32_t side)
       {
           uint32_t n = 0;
           const uint8_t *p = flop_data_section(FLOP_TAG('I', 'C', 'O', 'N'), &n);
           return flop_icon_find(p, n, side);
       }

   A header alone, as it is all a core needs of it. */
#ifndef FLOP_ICON_H
#define FLOP_ICON_H

#include <stdint.h>

/* The picture of this side in the section p, n bytes, or 0 when it has
   none, or p is 0, or the section is damaged before it. */
static inline const void *flop_icon_find(const uint8_t *p, uint32_t n, uint32_t side)
{
    uint32_t at = 0, k;

    while (p && n - at >= 4) {
        k = (uint32_t)p[at] | (uint32_t)p[at + 1] << 8 | (uint32_t)p[at + 2] << 16 | (uint32_t)p[at + 3] << 24;
        if (k > 256 || (n - at - 4) / 4 < k * k)
            return 0;
        if (k == side)
            return p + at + 4;
        at += 4 + k * k * 4;
    }
    return 0;
}

#endif
