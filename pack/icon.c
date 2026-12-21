/* pack/icon.c: ICON, the game's icon on its window and the taskbar, from
   one master picture: icon.py's maker in C, byte for byte
   (tests/makers.py), which a game needs no Python for. icon.py says the
   master, the sums and the section; base/icon.h reads it for a core's
   flop_icon. icon.h does the work, which exe.c shares. One line builds
   it:

       cc -O2 floplib/pack/icon.c -o icon

       icon [--icon PNG] [--manifest MANIFEST]   PNG content/art/icon.png if not named */
#define _CRT_SECURE_NO_WARNINGS        /* MSVC: fopen is fine */
#include "maker.h"
#include "icon.h"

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
    uint32_t w;
    uint8_t *px;
    const char *why = icon_master(file.b, file.n, 0, &w, &px);
    if (why)
        mk_die("%s: %s", path, why);

    static const uint32_t sides[] = { 64, 32 };
    mk_buf out = { 0 };
    uint8_t *small = mk_grow(0, 64 * 64 * 4);
    for (int n = 0; n < 2; n++) {
        uint32_t side = sides[n];
        icon_reduce(px, w, side, small);
        mk_le(&out, side, 4);
        for (size_t i = 0; i < (size_t)side * side * 4; i += 4) {
            uint8_t bgra[4] = { small[i + 2], small[i + 1], small[i], small[i + 3] };
            mk_put(&out, bgra, 4);
        }
    }
    mk_section("ICON", &out);
    return 0;
}
