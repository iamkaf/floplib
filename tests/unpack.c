/* unpack.c: a version 3 model unpacked into version 2 by the reader
   (model/flm.c's flm_unpack), for tests/test.py to hold to the version 2
   file glb -2 makes and to tests/reference.py's unpack3.

     unpack IN.flm OUT.flm

   Hosted; the reader is not: it includes model/flm.c as a core would
   compile it. */

#include <stdio.h>
#include <stdlib.h>
#include "../model/flm.c"

int main(int argc, char **argv)
{
    static uint8_t in[64 << 20];
    uint8_t *out;
    uint32_t *work, words, n2;
    size_t n;
    FILE *f;
    int r;

    if (argc != 3 || !(f = fopen(argv[1], "rb")))
        return 2;
    n = fread(in, 1, sizeof in, f);
    fclose(f);
    if (!(n2 = flm_unpacked(in, (uint32_t)n, &words))) {
        fprintf(stderr, "unpack: %s is not a version 3 model\n", argv[1]);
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
