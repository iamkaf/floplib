/* check/harness/fnv.h: the hash every check compares, freestanding, for a
   harness (kit.h) and for a dev build's tools (check/replay/dev.c) alike:
   FNV-1a over v's low bytes, little-endian, from FLOP_FNV. A picture is
   its pixels as 4 bytes each, the sound its samples as 2. */

#ifndef FLOP_FNV_H
#define FLOP_FNV_H

#include <stdint.h>

#define FLOP_FNV 2166136261u

static inline uint32_t flop_fnv(uint32_t h, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; i++)
        h = (h ^ (v >> (8 * i) & 0xff)) * 16777619u;
    return h;
}

#ifdef FLOP_W
static inline uint32_t flop_fnv_picture(const uint32_t *pixels)
{
    uint32_t h = FLOP_FNV;
    for (uint32_t i = 0; i < (uint32_t)FLOP_W * FLOP_H; i++)
        h = flop_fnv(h, pixels[i], 4);
    return h;
}

static inline uint32_t flop_fnv_sound(const int16_t *audio)
{
    uint32_t h = FLOP_FNV;
    for (uint32_t i = 0; i < (uint32_t)FLOP_SAMPLES * FLOP_CHANNELS; i++)
        h = flop_fnv(h, (uint16_t)audio[i], 2);
    return h;
}
#endif

#endif
