/* The models tests/kit made, together as md_load takes them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static uint8_t blob[1 << 20];

static uint32_t take(const char *path, uint8_t *to, uint32_t room)
{
    FILE *f = fopen(path, "rb");
    size_t n;

    if (!f) { perror(path); exit(1); }
    n = fread(to, 1, room, f);
    fclose(f);
    return (uint32_t)n;
}

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24); }

/* the blob: the atlas, "body", "wheel", "car" */
static uint32_t make(char **paths)
{
    static uint8_t file[4][1 << 18];
    static const char *const names[4] = { "atlas", "body", "wheel", "car" };
    uint32_t size[4], n = 4, k;

    for (k = 0; k < 4; k++)
        size[k] = take(paths[k], file[k], sizeof file[k]);
    put32(blob, 4);
    for (k = 0; k < 4; k++) {
        put32(blob + n, size[k]);
        n += 4;
        memcpy(blob + n, names[k], strlen(names[k]) + 1);
        n += (uint32_t)strlen(names[k]) + 1;
    }
    for (k = 0; k < 4; k++)
        memcpy(blob + n, file[k], size[k]), n += size[k];
    return n;
}
