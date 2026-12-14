/* pack/icon.c: ICON, the game's icon on its window and the taskbar, from
   one master picture: icon.py's maker in C, byte for byte
   (tests/makers.py), which a game needs no Python for. icon.py says the
   master, the sums and the section; base/icon.h reads it for a core's
   flop_icon. The PNG is decoded by stb_image (../tools/glb/stb_image.h).
   One line builds it:

       cc -O2 floplib/pack/icon.c -o icon

       icon [--icon PNG] [--manifest MANIFEST]   PNG content/art/icon.png if not named */
#define _CRT_SECURE_NO_WARNINGS        /* MSVC: fopen is fine */
#include "maker.h"

#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_ONLY_PNG
#define STB_IMAGE_IMPLEMENTATION
#include "../tools/glb/stb_image.h"

static uint32_t be(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* The premultiplied master, w by w, reduced to side by side: icon.py's
   reduce(), its sums in the same integers, across and then down. */
static void reduce(const uint8_t *px, uint32_t w, uint32_t side, uint8_t *out)
{
    uint32_t s = w / side;
    int64_t k = (int64_t)(0.5 + 1.0 / s * (1 << 22)), half = 1 << 21, sum;
    uint8_t *across = mk_grow(0, (size_t)side * w * 4);
    for (uint32_t y = 0; y < w; y++)
        for (uint32_t x = 0; x < side; x++)
            for (int c = 0; c < 4; c++) {
                sum = 0;
                for (uint32_t j = 0; j < s; j++)
                    sum += px[((size_t)y * w + x * s + j) * 4 + c];
                sum = (half + k * sum) >> 22;
                across[((size_t)y * side + x) * 4 + c] = (uint8_t)(sum > 255 ? 255 : sum);
            }
    for (uint32_t y = 0; y < side; y++)
        for (uint32_t x = 0; x < side; x++)
            for (int c = 0; c < 4; c++) {
                sum = 0;
                for (uint32_t j = 0; j < s; j++)
                    sum += across[(((size_t)y * s + j) * side + x) * 4 + c];
                sum = (half + k * sum) >> 22;
                out[((size_t)y * side + x) * 4 + c] = (uint8_t)(sum > 255 ? 255 : sum);
            }
    free(across);
    for (size_t i = 0; i < (size_t)side * side * 4; i += 4) {
        uint32_t a = out[i + 3];
        if (a && a < 255)
            for (int j = 0; j < 3; j++) {
                uint32_t v = 255 * out[i + j] / a;
                out[i + j] = (uint8_t)(v > 255 ? 255 : v);
            }
    }
}

int main(int argc, char **argv)
{
    const char *path = "content/art/icon.png";
    mk_who = "floplib pack/icon.c";
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--icon") && i + 1 < argc)
            path = argv[++i];
        else if (!strcmp(argv[i], "--manifest") && i + 1 < argc)
            i++;                       /* the packer gives every maker the manifest; the icon needs none of it */
        else
            mk_die("usage: icon [--icon PNG] [--manifest MANIFEST]");
    if (!*path)
        return 0;

    FILE *f = fopen(path, "rb");
    mk_buf file = { 0 };
    uint8_t chunk[65536];
    size_t got;
    if (!f)
        mk_die("cannot read %s", path);
    while ((got = fread(chunk, 1, sizeof chunk, f)) > 0)
        mk_put(&file, chunk, got);
    fclose(f);
    const uint8_t *d = file.b;
    if (file.n < 33 || memcmp(d, "\x89PNG\r\n\x1a\n", 8) || memcmp(d + 12, "IHDR", 4))
        mk_die("%s: not a PNG", path);
    uint32_t w = be(d + 16);
    if (w != be(d + 20) || d[24] != 8 || d[25] != 6 || d[28] || !w || w % 64 || w > 16384)
        mk_die("%s: not a square 8-bit RGBA PNG, not interlaced, its side a multiple of 64", path);

    int pw, ph, comp;
    uint8_t *px = stbi_load_from_memory(d, (int)file.n, &pw, &ph, &comp, 4);
    if (!px || (uint32_t)pw != w || (uint32_t)ph != w)
        mk_die("%s: its pixels are damaged", path);
    for (size_t i = 0; i < (size_t)w * w * 4; i += 4)        /* premultiplied: icon.py's premultiplied() */
        for (int j = 0; j < 3; j++) {
            uint32_t t = (uint32_t)px[i + j] * px[i + 3] + 128;
            px[i + j] = (uint8_t)((t + (t >> 8)) >> 8);
        }

    static const uint32_t sides[] = { 64, 32 };
    mk_buf out = { 0 };
    uint8_t *small = mk_grow(0, 64 * 64 * 4);
    for (int n = 0; n < 2; n++) {
        uint32_t side = sides[n];
        reduce(px, w, side, small);
        mk_le(&out, side, 4);
        for (size_t i = 0; i < (size_t)side * side * 4; i += 4) {
            uint8_t bgra[4] = { small[i + 2], small[i + 1], small[i], small[i + 3] };
            mk_put(&out, bgra, 4);
        }
    }
    mk_section("ICON", &out);
    return 0;
}
