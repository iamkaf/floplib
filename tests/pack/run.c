/* tests/pack/run.c: a core's section CORE, loaded as a shell built with
   --image loads it (../../base/image.c), for tests/pack.py.

       run CORE    puts the section in a data file of its own, loads the
                   image from it into memory of just the size the section
                   asks, with a page after it that faults, and calls the
                   core's flop_hash; prints the size and the hash, or exits
                   1 if the loader refuses it */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "../../floplib.h"

#define PAGE 4096u

void *flop_core_alloc(uint32_t size)
{
    uint8_t *p = mmap(0, (size_t)size + PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED || mprotect(p + size, PAGE, PROT_NONE))
        return 0;
    return p;
}

int flop_core_protect(void *p, uint32_t size) { return mprotect(p, size, PROT_READ | PROT_EXEC); }

void flop_nocore(void) { exit(1); }

static void le32(uint8_t *p, uint32_t v) { p[0] = v, p[1] = v >> 8, p[2] = v >> 16, p[3] = v >> 24; }

int main(int argc, char **argv)
{
    FILE *in = argc == 2 ? fopen(argv[1], "rb") : 0;
    static uint8_t f[1 << 24];
    uint32_t n, h = 0x1d30373cu, entries;          /* base/image.c's SEED */
    if (!in)
        return fprintf(stderr, "usage: run CORE\n"), 2;
    n = (uint32_t)fread(f + 20, 1, sizeof f - 20, in);
    le32(f + 4, 1), le32(f + 8, 0x45524f43u), le32(f + 12, n), le32(f + 16, n);   /* one section, CORE, stored */
    for (uint32_t i = 4; i < 20 + n; i++)
        h = (h ^ f[i]) * 16777619u;
    le32(f, h);
    void *const *table = flop_core_image(f, 20 + n, &entries);
    if (!table)
        return fprintf(stderr, "run: the loader refuses the image\n"), 1;
    printf("%u %08x\n", f[20] | f[21] << 8 | f[22] << 16 | (uint32_t)f[23] << 24, flop_hash());
    return 0;
}
