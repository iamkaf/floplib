/* pack/unpacked.c: what a stub does with a packed program, on this
   machine, for ../heddle/split.py's check() (member.py): the stream on stdin through
   ../heddle/unpack.c into a scratch area, then through unsplit.c, and
   the program on stdout. Fails if the scratch area is not all zeros
   after, as the program's bss must be.

       unpacked SIZE STREAMS < stream > program

   SIZE is the program's, STREAMS what the stream unpacks to. */

#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32                   /* Windows: stdin and stdout as bytes, not text */
#include <fcntl.h>
#include <io.h>
#endif

#define HEDDLE_CHECKED
#include "../heddle/unpack.c"
#include "../heddle/unsplit.c"

int main(int argc, char **argv)
{
    static uint8_t in[1 << 24];
    size_t n, i, size, streams;
    uint8_t *scratch, *dst;

    if (argc != 3)
        return fprintf(stderr, "usage: unpacked SIZE STREAMS\n"), 2;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    size = strtoul(argv[1], 0, 10);
    streams = strtoul(argv[2], 0, 10);
    n = fread(in, 1, sizeof in, stdin);
    scratch = calloc(streams, 1);
    dst = malloc(size);
    if (!scratch || !dst)
        return fprintf(stderr, "no memory\n"), 1;
    if (heddle_decode(in, (uint32_t)n, dst, (uint32_t)size, scratch, (uint32_t)streams))
        return fprintf(stderr, "the stream is damaged\n"), 1;
    for (i = 0; i < streams; i++)
        if (scratch[i])
            return fprintf(stderr, "byte %zu of the scratch area is left %u\n", i, scratch[i]), 1;
    fwrite(dst, 1, size, stdout);
    return 0;
}
