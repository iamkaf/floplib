/* tests/pack/load.c: what the game itself makes of the packer's files, for
   tests/pack.py: base/data.c's loader and ../../heddle/unpack.c's decoder,
   as a game links them, built as a shell's (as it is) and as an image's
   own (-DHEDDLE_CHECKED), so a stream either refuses fails the test.

       load FILE        each section flop_data_load keeps, in order, a line
                        "TAG SIZE" and its bytes (CORE and CARD empty: the
                        shells'); exits 1 if it refuses the file
       load - SIZE      a raw stream on standard input, heddle_unpack'd to
                        SIZE bytes, as image.c's relocations and card.c's
                        card are; exits 1 if it refuses it */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../base/data.h"

int heddle_unpack(const uint8_t *src, uint32_t n, uint8_t *dst, uint32_t size);   /* ../../heddle/unpack.c */

static uint8_t *slurp(FILE *f, size_t *n)
{
    size_t cap = 1 << 16;
    uint8_t *b = malloc(cap);
    *n = 0;
    for (size_t got; b && (got = fread(b + *n, 1, cap - *n, f)) > 0;)
        if ((*n += got) == cap)
            b = realloc(b, cap *= 2);
    return b;
}

static uint32_t le32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int main(int argc, char **argv)
{
    size_t n;
    uint8_t *f, *copy;
    uint64_t room = 1;
    uint32_t used, size;

    if (argc == 3 && !strcmp(argv[1], "-")) {
        size = (uint32_t)strtoul(argv[2], 0, 10);
        f = slurp(stdin, &n), copy = malloc(size + 1);
        if (!f || !copy || n > UINT32_MAX)
            return fprintf(stderr, "load: no memory\n"), 2;
        if (heddle_unpack(f, (uint32_t)n, copy, size))
            return fprintf(stderr, "load: the decoder refuses the stream\n"), 1;
        fwrite(copy, 1, size, stdout);
        return 0;
    }
    if (argc != 2)
        return fprintf(stderr, "usage: load FILE | load - SIZE\n"), 2;
    FILE *in = fopen(argv[1], "rb");
    if (!in || !(f = slurp(in, &n)) || n > UINT32_MAX)
        return fprintf(stderr, "load: cannot read %s\n", argv[1]), 2;
    /* Room for every section the directory names, as a game sizes it. */
    for (uint32_t i = 0; n >= 8 && i < le32(f + 4) && i < FLOP_SECTIONS && 20 + 12 * i <= n; i++)
        room += le32(f + 12 + 12 * i);
    if (room > UINT32_MAX || !(copy = malloc(room)))
        return fprintf(stderr, "load: no memory\n"), 2;
    if (flop_data_load(f, (uint32_t)n, copy, (uint32_t)room, NULL, &used))
        return fprintf(stderr, "load: the game's loader refuses %s\n", argv[1]), 1;
    /* The sections lie back to back in copy, as data.c keeps them, CORE
       and CARD as nothing: so a tag that comes twice is each one's own. */
    uint32_t u = 0;
    for (uint32_t i = 0; i < le32(f + 4); i++) {
        const char *tag = (const char *)(f + 8 + 12 * i);
        size = memcmp(tag, "CORE", 4) && memcmp(tag, "CARD", 4) ? le32(f + 12 + 12 * i) : 0;
        printf("%.4s %u\n", tag, size);
        fwrite(copy + u, 1, size, stdout);
        u += size;
    }
    if (u != used)
        return fprintf(stderr, "load: the loader kept %u bytes, not the sections' %u\n", used, u), 1;
    if (flop_data_section(FLOP_TAG(f[8], f[9], f[10], f[11]), &size) != (le32(f + 4) ? copy : NULL))
        return fprintf(stderr, "load: the first section is not where the loader says\n"), 1;
    return 0;
}
