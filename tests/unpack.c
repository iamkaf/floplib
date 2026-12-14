/* unpack.c: a version 3 or 4 model unpacked into version 2 by the reader
   (model/flm.c's flm_unpack), for tests/test.py to hold to the version 2
   file glb -2 makes and to tests/reference.py's unpack3 and unpack4.

     unpack IN.flm OUT.flm
     unpack --damage N IN.flm      N damaged copies of IN, each unpacked

   Damaged, each copy has bytes changed at random or is cut short, and is
   unpacked into room and work no bigger than flm_unpacked asks, each its
   own allocation, so that a build with the address sanitizer stops at
   any read or write outside them. It prints how many were refused and how
   many unpacked (and then opened by flm_open, or refused by it).

   Hosted; the reader is not: it includes model/flm.c as a core would
   compile it. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../model/flm.c"

static uint8_t in[64 << 20];

static uint32_t rnd(uint64_t *s)
{
    *s = *s * 6364136223846793005u + 1442695040888963407u;
    return (uint32_t)(*s >> 33);
}

static int damage(long tries, size_t n)
{
    uint8_t *copy = malloc(n ? n : 1);
    uint64_t seed = 1;
    long t, refused = 0, unpacked = 0, opened = 0;

    for (t = 0; t < tries; t++) {
        uint32_t size = (uint32_t)n, words, n2, k, changes = 1 + rnd(&seed) % 8;
        memcpy(copy, in, n);
        if (rnd(&seed) % 8 == 0)
            size = rnd(&seed) % (uint32_t)n;               /* cut short */
        else
            for (k = 0; k < changes; k++) {                /* bytes changed: often the header's or a record's */
                uint32_t at = rnd(&seed) % 4 ? rnd(&seed) % (uint32_t)n : rnd(&seed) % (n < 2048 ? (uint32_t)n : 2048);
                copy[at] = rnd(&seed) % 3 ? (uint8_t)rnd(&seed) : (uint8_t)(copy[at] + (rnd(&seed) % 2 ? 1 : 255));
            }
        if (!(n2 = flm_unpacked(copy, size, &words)) || n2 > (256u << 20) || words > (64u << 20)) {
            refused++;
            continue;
        }
        {
            uint8_t *out = malloc(n2);
            uint32_t *work = malloc(sizeof *work * (words ? words : 1));
            struct flm m;
            if (flm_unpack(copy, size, out, n2, work, words))
                refused++;
            else {
                unpacked++;
                opened += flm_open(&m, out, n2) == 0;
            }
            free(out), free(work);
        }
    }
    free(copy);
    printf("%ld refused, %ld unpacked (%ld of them opened)\n", refused, unpacked, opened);
    return 0;
}

int main(int argc, char **argv)
{
    uint8_t *out;
    uint32_t *work, words, n2;
    size_t n;
    FILE *f;
    int r;

    if (argc == 4 && !strcmp(argv[1], "--damage")) {
        if (!(f = fopen(argv[3], "rb")))
            return 2;
        n = fread(in, 1, sizeof in, f);
        fclose(f);
        return n ? damage(atol(argv[2]), n) : 2;
    }
    if (argc != 3 || !(f = fopen(argv[1], "rb")))
        return 2;
    n = fread(in, 1, sizeof in, f);
    fclose(f);
    if (!(n2 = flm_unpacked(in, (uint32_t)n, &words))) {
        fprintf(stderr, "unpack: %s is not a version 3 or 4 model\n", argv[1]);
        return 1;
    }
    out = malloc(n2), work = malloc(sizeof *work * (words + 1));
    if (n2 > 1 && flm_unpack(in, (uint32_t)n, out, n2 - 1, work, words) >= 0) {   /* too little room is refused */
        fprintf(stderr, "unpack: made in too little room\n");
        return 1;
    }
    if ((r = flm_unpack(in, (uint32_t)n, out, n2, work, words))) {
        fprintf(stderr, "unpack: %s: %d\n", argv[1], r);
        return 1;
    }
    if (!(f = fopen(argv[2], "wb")) || fwrite(out, 1, n2, f) != n2 || fclose(f))
        return 2;
    return 0;
}
