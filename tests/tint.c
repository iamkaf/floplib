/* tests/bands runs this in both picture modes. White material, clipped
   to the screen, with a constant green and opposite red and blue slopes.
   Check the resolved colours on either side of a band boundary, on a
   one-texel face and on a texture. */
#include <assert.h>
#include <stdio.h>
#include "render/game.h"
#include "render/draw.h"
#include "render/place.h"
#include "../render/model.c"
#if RD_BANDS
#include "floplib.h"
#endif

struct rd_place pl;
const struct rd_place *place = &pl;
int sh_on;
void cs_fill(int32_t (*w)[3], int n) { (void)w, (void)n; }
void sh_dir(int32_t d[3]) { d[0] = 0, d[1] = 16384, d[2] = 0; }
void sh_dark(uint32_t *g) { (void)g; }

static uint32_t pixels[640 * 360];

static unsigned channel(unsigned level)
{
    return (256 * level + 127) / 255 * 255 >> 8;
}

/* At a dark corner direct light and the shadow share fall together.
   The probe and the reflected colour remain. A glowing face is exempt. */
static void check_light(void)
{
    struct tri q = { .v = {0, 1, 2} };
    struct dv d[3] = { 0 };
    md_colour_light = MD_BOUNCE;
    md_fill = 0x181008;
    sh_on = 1;
    for (int i = 0; i < 3; i++) {
        d[i].l = 150;
        mocc[i] = (uint8_t)(85 * (i + 1));
        bounce[i][0] = (uint8_t)(8 * i);
    }
    struct shade h;
    shade_now(&h);
    assert(colour_light(d, &q, 0, 120, &h) == DR_TINT);
    assert(h.s == 80);
    for (int i = 0; i < 3; i++) {
        assert(d[i].l == 50 * (i + 1) + 16);
        assert(d[i].rg == 8 + i * 8 && d[i].bg == -8);
    }
    q.glow = 1;
    glow_ramp = 1;
    shade_now(&h);
    assert(!colour_light(d, &q, 0, 120, &h) && h.s == -1 && d[0].l == 66);
    sh_on = 0;
}

/* Many faces over each other, their light, fog, tint and depth sloping
   every way: of one texel, which are filled four pixels at a time, the
   picture's words, depths and colours are what they are of four texels of
   that colour, which are read a pixel at a time; in the order they come
   and, in bands, nearest first, where some lie in one plane. */
static uint32_t noise = 1;
static int any(int lo, int hi) { return noise = noise * 1664525 + 1013904223, lo + (int)((noise >> 8) % (uint32_t)(hi - lo + 1)); }

static void faces(int size, int ordered)
{
    static const uint32_t colour[3] = { 0xff4080c0, 0xffe0a030, 0x40ffffff };   /* the last is cut out */
    static const uint8_t idx[4] = { 0 };
    static struct dr_img image[3];

    noise = 77;
#if RD_BANDS
    fr_size(640, 360);
#endif
    fr_clear();
    dr_begin();
#if RD_BANDS
    const uint32_t from = fr_kept();
#endif
    for (int k = 0; k < 300; k++) {
        struct dv d[4] = { 0 };
        static int x, y, w, h, z, lean;
        if (k & 1)                     /* the nearer half of the one before, in its plane: nearest first, it comes before it */
            w = w / 2, lean /= 2, x += lean > 0 ? -w : w, z -= lean > 0 ? lean : -lean;
        else {
            x = any(-2500, 2500), y = any(-1500, 1500), w = 2 * any(1, k % 3 ? 200 : 1200), h = any(1, k % 3 ? 300 : 1500);
            z = 4096 + any(0, 40) * 64, lean = k % 5 ? 2 * any(-250, 250) : 0;
        }
        image[k % 3] = (struct dr_img){ idx, colour + k % 3, (uint8_t)size, (uint8_t)size, 128, 0, 0 };
        for (int i = 0; i < 4; i++) {
            const int right = i == 1 || i == 2 ? 1 : -1;
            d[i].c.r = x + right * w, d[i].c.u = y + (i < 2 ? h : -h), d[i].c.a = z + right * lean;
            d[i].l = any(0, 255), d[i].f = any(0, 200), d[i].rg = (int16_t)any(-64, 56), d[i].bg = (int16_t)any(-64, 56);
        }
        dr_img = image + k % 3;
        dr_poly(d, 4, k % 7, DR_TINT);
    }
    dr_img = 0;
#if RD_BANDS
    if (ordered)
        dr_near_first(from);
    fr_stage();
    for (int s = 0; s < 2; s++)
        for (int b = FLOP_BANDS(360); b-- > 0;)
            fr_band(pixels, b, s);
#else
    (void)ordered;
#endif
}

static void check_plain(void)
{
    static uint32_t g[640 * 360], c[640 * 360];
    static int32_t z[640 * 360], iz[640 * 360];
    int drawn = 0;

    for (int ordered = 0; ordered <= RD_BANDS; ordered++) {
        for (int i = 0; i < 640 * 360; i++)
            fr_g[i] = fr_ic[i] = 0, fr_iz[i] = 0;
        faces(1, ordered);
        for (int i = 0; i < 640 * 360; i++)
            g[i] = fr_g[i], c[i] = fr_ic[i], z[i] = fr_z[i], iz[i] = fr_iz[i], fr_g[i] = fr_ic[i] = 0, fr_iz[i] = 0;
        faces(0, ordered);
        for (int i = 0; i < 640 * 360; i++) {
            drawn += z[i] != 0;
            assert(fr_g[i] == g[i] && fr_ic[i] == c[i] && fr_z[i] == z[i] && fr_iz[i] == iz[i]);
        }
    }
    assert(drawn > 640 * 360 / 2);
}

int main(void)
{
    check_light();
    static const uint32_t white = 0xffffffff;
    static const uint8_t idx[4] = { 0 };
    struct dv d[4] = { 0 };
#if RD_BANDS
    fr_size(640, 360);
#endif
    for (int i = 0; i < FR_RAMPS; i++)
        pl.look.ramp[i].n = 1;
    pl.look.flat = 1;
    pl.far = 100 * FX_M;
    fr_look(&pl.look);
    fr_img_dark(0);
    for (int i = 0; i < 4; i++) {
        int x = i == 1 || i == 2 ? 1 : -1;
        d[i].c.r = 3 * x * FX_M;
        d[i].c.u = (i < 2 ? 2 : -2) * FX_M;
        d[i].c.a = 2 * FX_M;
        d[i].l = 128;
        d[i].rg = 48 * x;
        d[i].bg = -48 * x;
    }
    for (int size = 0; size <= 1; size++) {
        struct dr_img image = { idx, &white, size, size, 128, 0, 0 };
        fr_clear();
        dr_begin();
        dr_img = &image;
        dr_poly(d, 4, 0, DR_TINT);
        dr_img = 0;
        fr_finish(pixels);
#if RD_BANDS
        for (int s = 0; s < FLOP_STAGES; s++)
            for (int b = FLOP_BANDS(360); b-- > 0;)
                fr_band(pixels, b, s);
#endif
        for (int y = 1; y < 359; y++)
            for (int x = 80; x < 640; x += 80) {
                int delta = (x - 320) / 10;
                uint32_t expected = channel(128 + delta) << 16 | channel(128) << 8 | channel(128 - delta);
                assert(pixels[y * 640 + x] == expected);
            }
    }
    check_plain();
    puts("tint: clipped solid and textured gradients held, and faces of one texel as they are of four");
    return 0;
}
