/* A whole picture, including the background. Some tests only draw into
   the frame, without finishing it: keep their depth, word and texel. */
#include <stdio.h>
#include "render/frame.h"
#include "check/harness/fnv.h"

static uint32_t picture(const uint32_t *pixels)
{
    uint32_t h = FLOP_FNV;

    for (int i = 0; i < FR_W * FR_H; i++) {
        if (pixels)
            h = flop_fnv(h, pixels[i], 4);
        else {
            h = flop_fnv(h, fr_z[i], 4);
            if (fr_z[i]) {
                h = flop_fnv(h, fr_g[i], 4);
                if (fr_iz[i] == fr_z[i])
                    h = flop_fnv(h, fr_ic[i], 4);
            }
        }
    }
    return h;
}

/* One digest of all the pictures in a test, in order. */
static uint32_t pictures = FLOP_FNV;

static inline void remember(const uint32_t *pixels)
{
    pictures = flop_fnv(pictures, picture(pixels), 4);
}

static inline int changed(uint32_t expected)
{
    if (pictures == expected)
        return 0;
    printf("FAIL pictures: %08x, expected %08x\n", pictures, expected);
    return 1;
}
