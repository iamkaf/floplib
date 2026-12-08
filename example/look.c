/* example/look.c: LOOK, the example's colours, from look.txt (or the file
   named): five little-endian u32s, 0x00RRGGBB, in the order of names. The
   example's one section, which its core finds by its tag (core.c,
   ../base/data.c). A maker, as ../pack/pack.c says one: floplib's packer
   compiles it and runs it, and it writes its section to its standard
   output. look.py beside it is the same maker for the Python packer, and
   the two make the same bytes (../tests/pack.py). */
#define _CRT_SECURE_NO_WARNINGS  /* MSVC: fopen and strtok are fine */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static const char *const names[] = { "sky-top", "sky-bottom", "square", "sounding", "pad" };
#define N 5

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "look.txt";
    unsigned long colour[N];
    int seen[N] = { 0 }, line = 0;
    char text[512];
    FILE *f = fopen(path, "r");
    if (!f)
        return fprintf(stderr, "%s: cannot be read\n", path), 1;
    while (fgets(text, sizeof text, f)) {
        char *w[3], *s = text, *end;
        int n = 0, k = 0;
        line++;
        if ((s = strchr(text, '#')))
            *s = 0;
        for (s = text; n < 3 && (w[n] = strtok(s, " \t\r\n")); s = NULL)
            n++;
        if (!n)
            continue;
        while (n == 2 && k < N && strcmp(w[0], names[k]))
            k++;
        unsigned long c = n == 2 ? strtoul(w[1], &end, 16) : 0;
        if (n != 2 || k == N || seen[k] || strlen(w[1]) != 6 || *end)
            return fprintf(stderr, "%s:%d: not one of sky-top, sky-bottom, square, sounding, pad, "
                           "each once, and its RRGGBB\n", path, line), 1;
        seen[k] = 1, colour[k] = c;
    }
    fclose(f);
    for (int k = 0; k < N; k++)
        if (!seen[k])
            return fprintf(stderr, "%s: no %s\n", path, names[k]), 1;
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);   /* the bytes as they are, no \n made \r\n */
#endif
    printf("LOOK %d\n", 4 * N);
    for (int k = 0; k < N; k++)
        for (int b = 0; b < 4; b++)
            putchar((int)(colour[k] >> 8 * b & 255));
    return 0;
}
