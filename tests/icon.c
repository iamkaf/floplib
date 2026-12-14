/* tests/icon.c: base/icon.h's flop_icon_find on a section in a file, for
   tests/makers.py: where it finds the 64, 32 and 16 pixel pictures, each
   an offset into the section, or -1 for none.

       icon SECTION */
#include <stdio.h>
#include "../base/icon.h"

static unsigned char sec[1 << 20];

int main(int argc, char **argv)
{
    FILE *f = argc == 2 ? fopen(argv[1], "rb") : 0;
    uint32_t n, sides[3] = { 64, 32, 16 };
    if (!f)
        return 1;
    n = (uint32_t)fread(sec, 1, sizeof sec, f);
    fclose(f);
    for (int i = 0; i < 3; i++) {
        const unsigned char *p = flop_icon_find(sec, n, sides[i]);
        printf(i ? " %ld" : "%ld", p ? (long)(p - sec) : -1L);
    }
    printf("\n");
    return flop_icon_find(0, 0, 64) != 0;
}
