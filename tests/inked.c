/* inked.c: ink (render/ink.h) on a picture of one size (ink_onto): boxes,
   lines, the 5 x 7 font's words, rings, a path filled and stroked, the
   outline font's words with a halo, slanted, stretched, and in a second
   face (ink_use); each drawn at once over what is there. Held to: a box's
   middle is its colour exactly and nothing is drawn past a shape's
   reach; the second face's capitals are as tall as asked; ink_use(0)
   draws as the first face again; nothing is drawn before ink_onto; ink_side
   darkens its own side, on a picture wider than the renderer's too. It
   prints a hash of the picture, which the same test built by gcc and by
   clang must print alike, and writes the picture to OUT.ppm for eyes.

     cc -O2 -include example/manifest.h -I tests -I . -o inked tests/inked.c \
        render/ink.c render/text.c base/fix.c
     inked OUT.ppm                       (tests/inked)

   It prints what fails, and "inked: all held" with the hash. */

#include <stdio.h>
#include <string.h>
#include "floplib.h"
#include "render/ink.h"
#include "render/ink-font.h"

static const struct ink_face tall = { INK_GRID, INK_CAP / 2, ink_glyph_at, ink_glyph };   /* the same letters, twice as tall */

static uint32_t px[GAME_W * GAME_H + 1];
static int fails;

static void fail(const char *what)
{
    fails++;
    printf("FAIL %s\n", what);
}

/* the rows of the strip, 135 to 175, with anything but the ground on them, between x0 and x1 */
static void rows_inked(uint32_t ground, int x0, int x1, int *top, int *bottom)
{
    *top = GAME_H, *bottom = -1;
    for (int y = 135; y < 175; y++)
        for (int x = x0; x < x1; x++)
            if (px[y * GAME_W + x] != ground) {
                *top = y < *top ? y : *top, *bottom = y;
                break;
            }
}

/* ink_side, over the whole picture, however wide: its right edge is as dark as asked, and nothing is written past it */
static void sided(uint32_t ground)
{
    for (int i = 0; i < GAME_W * GAME_H; i++)
        px[i] = ground;
    ink_side(60, 0x000000, 256, 1, 0);
    if (px[GAME_H / 2 * GAME_W + GAME_W - 1] == ground || px[GAME_H / 2 * GAME_W] != ground || px[GAME_W * GAME_H] != 0xdeadbeef)
        fail("ink_side does not darken the right edge alone");
}

int main(int argc, char **argv)
{
    const uint32_t ground = 0x203040;
    uint64_t h = 1469598103934665603ull;
    int top, bottom, top2, bottom2;
    FILE *f;

    for (int i = 0; i < GAME_W * GAME_H; i++)
        px[i] = ground;
    px[GAME_W * GAME_H] = 0xdeadbeef;

    ink_box(10, 10, 40, 30, 0xff0000, 256);   /* before ink_onto: nothing */
    for (int i = 0; i < GAME_W * GAME_H; i++)
        if (px[i] != ground) {
            fail("a shape before ink_onto is drawn");
            break;
        }

    ink_onto(px);
    if (ink_w != GAME_W || ink_h != GAME_H)
        fail("a unit is not a pixel");
    ink_box(10, 10, 40, 30, 0xff0000, 256);
    if (px[20 * GAME_W + 25] != 0xff0000)
        fail("a box's middle is not its colour");
    if (px[31 * GAME_W + 25] != ground || px[20 * GAME_W + 41] != ground)
        fail("a box reaches past its edges");
    ink_line(50, 12, 120, 40, 3, 0xffffff, 256);
    ink_dot(140, 20, 9, 0xda8549, 256);
    ink_text(10, 50, "ONE SIZE: 0123", 2, 0xfff6dc);
    ink_ring(220 * INK_F, 40 * INK_F, 20 * INK_F + 3, INK_F, 0xfff6dc, 230);
    ink_ring(220 * INK_F, 40 * INK_F, 6 * INK_F, 12 * INK_F, 0x951c36, 256);
    ink_move(260 * INK_F, 10 * INK_F);
    ink_to(300 * INK_F, 10 * INK_F);
    ink_quad(300 * INK_F, 60 * INK_F, 280 * INK_F, 70 * INK_F + 9);
    ink_quad(260 * INK_F, 60 * INK_F, 260 * INK_F, 10 * INK_F);
    ink_fill(0x951c36, 240);
    ink_close();
    ink_stroke(INK_F / 2, 0xffd890, 256);
    ink_halo = 0x161113, ink_halo_w = INK_F / 2, ink_track = INK_F / 4;
    ink_words(10 * INK_F, 100 * INK_F, "Lettered \u00b7 smooth", 16 * INK_F, 0xfff6dc, 256);
    ink_halo_w = 0, ink_track = 0, ink_slant = 60;
    ink_words_right((GAME_W - 10) * INK_F, 100 * INK_F, "Leaning", 10 * INK_F, 0xffd890, 220);
    ink_slant = 0, ink_wide = 150;
    ink_words_centre(GAME_W / 2 * INK_F, 130 * INK_F, "410", 12 * INK_F, 0xffd890, 256);
    ink_wide = 256;

    /* the faces: the same word at the same size in each, in a strip of its own */
    ink_words(10 * INK_F, 160 * INK_F, "HIH", 10 * INK_F, 0xffffff, 256);
    rows_inked(ground, 10, 60, &top, &bottom);
    ink_use(&tall);
    ink_words(70 * INK_F, 160 * INK_F, "HIH", 10 * INK_F, 0xffffff, 256);
    ink_use(0);
    ink_words(130 * INK_F, 160 * INK_F, "HIH", 10 * INK_F, 0xffffff, 256);
    rows_inked(ground, 130, 180, &top2, &bottom2);
    if (top2 != top || bottom2 != bottom)
        fail("ink_use(0) does not draw as the first face");
    if (bottom - top < 9 || bottom - top > 12)
        fail("the first face's capitals are not as tall as asked");
    rows_inked(ground, 70, 125, &top2, &bottom2);
    if (bottom2 != bottom || bottom2 - top2 < 19 || bottom2 - top2 > 22)
        fail("a second face's capitals are not its own height on the baseline");
    if (px[GAME_W * GAME_H] != 0xdeadbeef)
        fail("drawn past the picture");

    for (int i = 0; i < GAME_W * GAME_H; i++)
        h = (h ^ px[i]) * 1099511628211ull;
    if (argc > 1 && (f = fopen(argv[1], "wb"))) {
        fprintf(f, "P6\n%d %d\n255\n", GAME_W, GAME_H);
        for (int i = 0; i < GAME_W * GAME_H; i++)
            fputc(px[i] >> 16 & 255, f), fputc(px[i] >> 8 & 255, f), fputc(px[i] & 255, f);
        fclose(f);
    }
    sided(ground);
    if (fails)
        return 1;
    printf("inked: all held, %016llx\n", (unsigned long long)h);
    return 0;
}
