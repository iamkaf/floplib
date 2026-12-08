/* data.c: a core's sections of the data file (data.h). It needs
   heddle_unpack (../heddle/unpack.c), the decoder, linked in once: a core
   linked into a shell has the shell's; a core of its own, an image, its
   own, which may be the checked decoder (HEDDLE_CHECKED), since every
   stream it is given is whole. Whatever the bytes, it reads none of the file past size and writes
   none of copy past room. */

#include "data.h"

int heddle_unpack(const uint8_t *src, uint32_t n, uint8_t *dst, uint32_t size);   /* ../heddle/unpack.c */

static struct { uint32_t tag, at, size; } dir[FLOP_SECTIONS];
static uint32_t nsec;
static const uint8_t *base;

static uint32_t le32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

const uint8_t *flop_data_section(uint32_t tag, uint32_t *size)
{
    uint32_t i;

    for (i = 0; i < nsec; i++)
        if (dir[i].tag == tag) {
            *size = dir[i].size;
            return base + dir[i].at;
        }
    *size = 0;
    return 0;
}

int flop_data_load(const void *file, uint32_t size, uint8_t *copy, uint32_t room,
                   flop_settle *settle, uint32_t *used)
{
    const uint8_t *f = file, *e;
    uint32_t h = FLOP_DATA_SEED, i, at, u = 0, n, m, mine;

    nsec = 0;
    *used = 0;
    if (!f || size < 8)
        return 1;
    for (i = 4; i < size; i++)
        h = (h ^ f[i]) * 16777619u;
    n = le32(f + 4);
    if (h != le32(f) || n > FLOP_SECTIONS || 8 + 12 * n > size)
        return 1;
    for (at = 8 + 12 * n, i = 0; i < n; i++) {
        e = f + 8 + 12 * i;
        m = le32(e + 8);
        dir[i].tag = le32(e);
        dir[i].at = u;
        /* The core's own image, and the picture the shells draw while the
           file is read, are the shell's to unpack (image.c, card.c): kept
           as nothing here, and not given to the decoder. Every other
           stream is, with its size, so the checked decoder takes it. */
        mine = dir[i].tag != FLOP_TAG('C', 'O', 'R', 'E') && dir[i].tag != FLOP_TAG('C', 'A', 'R', 'D');
        dir[i].size = mine ? le32(e + 4) : 0;
        if (m > size - at || dir[i].size > room - u ||
            (mine && heddle_unpack(f + at, m, copy + u, dir[i].size)))
            return 1;
        if (settle && settle(dir[i].tag, copy + u, &dir[i].size, room - u))
            return 1;
        at += m;
        u += dir[i].size;
    }
    if (at != size)
        return 1;
    base = copy;
    nsec = n;
    *used = u;
    return 0;
}
