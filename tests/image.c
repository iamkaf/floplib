/* image.c: the renderer's image on a face (render/draw.h's dr_img), held
   to sums done here: each pixel shows the texel under its centre, in its
   own colour; on a floor going away from the eye, the texel its depth
   puts there (perspective, not straight across the picture); a cutout's
   clear texels are not drawn; one side or both, as cull says.

     cc -O2 -I tests -I . -o image tests/image.c render/draw.c render/frame.c render/view.c render/tex.c base/fix.c -lm

   It prints what fails, and "image: all held". */

#include <math.h>
#include <stdio.h>
#include "render/draw.h"
#include "render/frame.h"
#include "picture.h"
#include "render/place.h"

struct rd_place pl;
const struct rd_place *place = &pl;
int sh_on;
void sh_dir(int32_t d[3]) { d[0] = 0, d[1] = 16384, d[2] = 0; }
void sh_dark(uint32_t *g) { (void)g; }

static uint32_t px[FR_W * FR_H];
static int fails;

/* a 4 x 4 image, each texel its own colour; texel (3, 0) clear */
static const uint8_t tex[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
static uint32_t pal[16];
static struct dr_img img = { tex, pal, 2, 2, 128, 0, 0 };
static struct view vw;

static void fail(const char *what, int x, int y)
{
    if (fails++ < 10)
        printf("FAIL %s at (%d, %d)\n", what, x, y);
}

static struct dv corner(double x, double y, double z, double u, double v)
{
    struct dv d;

    d.c = vw_cam(&vw, (int32_t)lrint(x * FX_M), (int32_t)lrint(y * FX_M), (int32_t)lrint(z * FX_M));
    d.l = 255, d.f = 0;
    d.u = (int32_t)lrint(u * 65536), d.v = (int32_t)lrint(v * 65536);
    return d;
}

static void frame(const struct dv *d, int cull)
{
    fr_clear();
    dr_begin();
    dr_img = &img;
    dr_poly(d, 4, 1, cull);
    dr_img = 0;
    fr_finish(px);
    remember(px);
}

/* the texel under (x, y), or -1 near a texel's edge, where rounding may go either way */
static int want(double u, double v)
{
    double tu = u * 4, tv = v * 4;

    if (fabs(tu - floor(tu + 0.5)) < 0.02 || fabs(tv - floor(tv + 0.5)) < 0.02)
        return -1;
    return ((int)floor(tv) & 3) * 4 + ((int)floor(tu) & 3);
}

/* At these depths, multiples of VW_F, the corners project exactly. */
static struct dv screen(int x, int y, int a)
{
    return (struct dv){ { (x - FR_W / 2) * (a / VW_F), (FR_H / 2 - y) * (a / VW_F), a }, 255, 0, 0, 0 };
}

static void depth(void)
{
    struct dv slope[] = { screen(80, 100, 409600), screen(560, 100, 424960), screen(80, 260, 409600) };
    struct dv wall[] = { screen(80, 100, 422400), screen(560, 100, 422400), screen(80, 260, 422400) };
    int i = 110 * FR_W + 480;

    /* At x = 480.5 the slope's inverse depth is 671088 - 24256 * 400.5 / 480
       = 650849.4, nearer than the wall's 650752. Rounding the step to -51
       instead put it behind the wall, at 650662. */
    for (int order = 0; order < 2; order++) {
        fr_clear();
        dr_begin();
        dr_poly(order ? slope : wall, 3, order ? 1 : 2, 0);
        dr_poly(order ? wall : slope, 3, order ? 2 : 1, 0);
        remember(NULL);
        if (fr_z[i] != 650849 || (fr_g[i] & 15) != 1)
            fail("farther triangle won", 480, 110);
    }
}

/* Two triangles on exactly the same wall: ahead = 204800 + right / 3.
   Their rounded projections disagree by one depth unit at (130, 181).
   A trim drawn first should stay visible in the flat finish. Moving the
   wall two millimetres forward should hide it. */
static void coplanar(void)
{
    struct dv trim[] = { { .c = { -119700, 0, 164900 } }, { .c = { -45000, 0, 189800 } },
                         { .c = { -119700, -30000, 164900 } } };
    struct dv wall[] = { { .c = { -135000, 0, 159800 } }, { .c = { 0, 0, 204800 } },
                         { .c = { -135000, -30000, 159800 } } };
    int i = 181 * FR_W + 130;

    fr_clear();
    dr_begin();
    dr_poly(trim, 3, 1, 0);
    dr_poly(wall, 3, 2, 0);
    remember(NULL);
    if ((fr_g[i] & 15) != 1 || !fr_z[i])
        fail("coplanar trim lost its colour", 130, 181);
    for (int k = 0; k < 3; k++)
        wall[k].c.a -= 8;
    dr_poly(wall, 3, 2, 0);
    remember(NULL);
    if ((fr_g[i] & 15) != 2)
        fail("trim in front of a nearer wall", 130, 181);
}

/* Draw the halves separately so the depth test cannot hide a double hit.
   On the 13 by 300 diagonal, (112.5, 308.5) lies 1/600 pixel inside the
   left triangle. On the square's diagonal every centre is an exact tie. */
static void edges(int w)
{
    int a = 81920;
    struct dv p = screen(100, 20, a), q = screen(100 + w, 320, a);
    struct dv left[] = { p, q, screen(100, 320, a) }, right[] = { q, p, screen(100 + w, 20, a) };

    for (int side = 0; side < 2; side++) {
        fr_clear();
        dr_begin();
        dr_poly(side ? right : left, 3, 1, 0);
        remember(NULL);
        for (int y = 0; y < 300; y++)
            for (int x = 0; x < w; x++) {
                int on_right = (2 * x + 1) * 300 >= (2 * y + 1) * w;
                if (!!fr_z[(20 + y) * FR_W + 100 + x] != (on_right == side)) {
                    fail("wrong side of shared edge", 100 + x, 20 + y);
                    return;
                }
            }
    }
}

static void repeat(void)
{
    struct dv d[] = { screen(100, 100, 960), screen(300, 100, 960), screen(100, 300, 960) };
    int i = 120 * FR_W + 120;

    /* The same texel on both sides of zero, at an exact boundary and
       half a texel in, even thousands of repeats from the origin. */
    for (int n = -4096; n <= 4096; n += 4096) {
        for (int k = 0; k < 3; k++) {
            d[k].u = n * 65536 + 16384;
            d[k].v = -n * 65536 + 8192;
        }
        fr_clear();
        dr_begin();
        dr_poly(d, 3, 1, 0);
        remember(NULL);
        if (!fr_z[i] || fr_ic[i] != pal[1])
            fail("wrong repeating texel", 120, 120);
    }

    /* 6001 texels per pixel. A seven-pixel span runs through 42007,
       so its Q16 difference needs more than a signed word. */
    d[0] = screen(100, 100, 81920);
    d[1] = screen(108, 100, 81920);
    d[2] = screen(100, 108, 81920);
    d[1].u = 12002 * 65536;
    fr_clear();
    dr_begin();
    dr_poly(d, 3, 1, 0);
    remember(NULL);
    for (int x = 0; x < 7; x++) {
        i = 100 * FR_W + 100 + x;
        if (!fr_z[i] || fr_ic[i] != pal[x & 3])
            fail("wide repeating span", 100 + x, 100);
    }
}

/* A one-texel image reads its texel at each pixel it draws, as a larger
   image does, even where drawing changes it. Here the texel is the low
   byte of the first pixel's own fr_ic: the second pixel shows the colour
   that the first one's write names. */
static void single_texel(void)
{
    static const uint32_t two[2] = { 0xff000001u, 0xff0000ffu };
    static const union { uint32_t w; uint8_t b[4]; } order = { 1 };
    int i = 100 * FR_W + 100;
    struct dr_img one = { (const uint8_t *)&fr_ic[i] + (order.b[0] ? 0 : 3), two, 0, 0, 0, 0, 0 };
    struct dv d[] = { screen(100, 100, 960), screen(200, 100, 960), screen(100, 200, 960) };

    fr_ic[i] = 0;
    fr_clear();
    dr_begin();
    dr_img = &one;
    dr_poly(d, 3, 1, 0);
    dr_img = 0;
    fr_finish(px);
    if (fr_ic[i] != two[0] || fr_ic[i + 1] != two[1])
        fail("a one-texel image read its texel once a row", 101, 100);
}

/* A 256 x 256 image whose texel's blue is its column */
static uint8_t columns[256 * 256];
static uint32_t blue[256];
static const struct dr_img col = { columns, blue, 8, 8, 0, 0, 0 };

static void make_columns(void)
{
    for (int i = 0; i < 256 * 256; i++)
        columns[i] = (uint8_t)(i & 255);
    for (int i = 0; i < 256; i++)
        blue[i] = 0xff000000u | (uint32_t)i;
}

/* fr_ic at (x, y) after drawing triangle d with image im */
static uint32_t texel_at(const struct dr_img *im, const struct dv *d, int x, int y)
{
    fr_clear();
    dr_begin();
    dr_img = im;
    dr_poly(d, 3, 1, 0);
    dr_img = 0;
    fr_finish(px);
    return fr_z[y * FR_W + x] ? fr_ic[y * FR_W + x] : 0;
}

/* Clipped at the right edge, halfway along the top, where u is 0: the
   corners' -20000 and 20000 repeats are 2^31 apart in Q16. At (0, 0) u is
   -20000 + 0.5 * 40000 / 1280 repeats, column 160. */
static void clipped(void)
{
    struct dv d[] = { screen(0, 0, 81920), screen(1280, 0, 81920), screen(0, 360, 81920) };
    int lod = dr_img_lod;

    make_columns();
    dr_img_lod = 0;
    d[0].u = d[2].u = -20000 * 65536, d[1].u = 20000 * 65536;
    if ((texel_at(&col, d, 0, 0) & 255) != 160)
        fail("clipping overflowed the coordinates", 0, 0);
    dr_img_lod = lod;
}

/* 1024 repeats across a face filling the picture, at a = 640 and 1280:
   at (0, 0), half a pixel in, column 0.5 * 1024 * 256 / 640. Near, a
   coordinate's difference times a height passed 64 bits. */
static void near_face(void)
{
    int lod = dr_img_lod;

    make_columns();
    dr_img_lod = 0;
    for (int a = 640; a <= 1280; a *= 2) {
        struct dv d[] = { screen(0, 0, a), screen(640, 0, a), screen(0, 360, a) };
        d[1].u = 1024 << 16;
        if ((texel_at(&col, d, 0, 0) & 255) != 204)
            fail(a == 640 ? "a near face's coordinates overflowed" : "a face's coordinates", 0, 0);
    }
    dr_img_lod = lod;
}

/* Black and white squares whose eight mips are all grey, drawn 65536
   texels a pixel one way and a texel the other: the coarsest level. The
   step had been cut to 32 bits, which made it 0 and chose level 0. */
static void long_step(void)
{
    static uint8_t squares[256 * 256];
    static uint32_t grey[21845];
    static const uint32_t black_white[2] = { 0xff000000u, 0xffffffffu };
    const struct dr_img sq = { squares, black_white, 8, 8, 0, 8, grey };
    int lod = dr_img_lod, aniso = dr_img_aniso;

    for (int i = 0; i < 256 * 256; i++)
        squares[i] = (uint8_t)((i ^ i >> 8) & 1);
    for (int i = 0; i < 21845; i++)
        grey[i] = 0xff808080u;
    dr_img_lod = 8;
    for (dr_img_aniso = 1; dr_img_aniso <= 4; dr_img_aniso += 3)
        for (int axis = 0; axis < 2; axis++) {
            struct dv d[] = { screen(100, 100, 81920), screen(102, 100, 81920), screen(100, 102, 81920) };
            d[1].u = axis ? 512 : 512 << 16;
            d[2].v = axis ? 512 << 16 : 512;
            if ((texel_at(&sq, d, 100, 100) & 0xffffff) != 0x808080)
                fail(axis ? "a long step down missed the coarsest level" : "a long step across missed the coarsest level",
                     100, 100);
        }
    dr_img_lod = lod, dr_img_aniso = aniso;
}

/* fx_atan2_8 within 1 of the true angle, any way round; vw_look_at puts
   what it looks at in the middle of the picture, within what the sines
   hold to (fix.h: 0.002) */
static void look_at(void)
{
    uint32_t r = 12345;
    for (int i = 0; i < 200000; i++) {
        r = r * 1103515245u + 12345u;
        i64 x = (int32_t)r >> (r & 15);
        r = r * 1103515245u + 12345u;
        i64 y = (int32_t)r >> (r & 15);
        if (i < 8)
            x = (i & 1 ? 1 : -1) * (i & 2 ? 0 : 7), y = (i & 4 ? 1 : -1) * (i & 2 ? 7 : 0);
        if (x == 0 && y == 0)
            continue;
        double t = atan2((double)y, (double)x) / (2 * M_PI) * 16777216.0;
        int32_t d = (int32_t)(((uint32_t)fx_atan2_8(y, x) - (uint32_t)(i64)llround(t < 0 ? t + 16777216.0 : t)) << 8) >> 8;
        if (d > 1 || d < -1) {
            fail("an arctangent off by more than 1", (int)x, (int)y);
            break;
        }
    }
    for (int i = 0; i < 20000; i++) {
        struct view v;
        int32_t p[6];
        for (int k = 0; k < 6; k++)
            r = r * 1103515245u + 12345u, p[k] = (int32_t)(r >> 8) % (4000 * FX_M);
        vw_look_at(&v, p[0], p[1], p[2], p[3], p[4], p[5]);
        struct cam c = vw_cam(&v, p[3], p[4], p[5]);
        i64 far = c.a, off = (i64)(c.r < 0 ? -c.r : c.r) + (c.u < 0 ? -c.u : c.u);
        if (far <= 0 || off * 250 > far + 250) {
            fail("a look not at what it looks at", (int)c.r, (int)c.u);
            break;
        }
    }
}

int main(void)
{
    struct dv d[4];
    int x, y, k, drawn = 0;

    for (k = 0; k < 16; k++)
        pal[k] = (k == 3 ? 0x00000000u : 0xff000000u) | (uint32_t)(k * 15) << 16 | (uint32_t)(255 - k * 13) << 8 | (uint32_t)(k * 7);
    for (k = 0; k < FR_RAMPS; k++)
        pl.look.ramp[k].n = 1;
    pl.look.pal[0] = 0x123456;
    pl.sun_up = 0x2000, pl.shade = 128, pl.far = 4000 * FX_M;
    fr_look(&pl.look);
    vw_set(&vw, 0, 0, 0, 0, 0);

    /* square on to the eye, 2 m off, 2 m across: each pixel the texel
       under its centre, clockwise as the eye sees it */
    d[0] = corner(-1, 1, 2, 0, 0), d[1] = corner(1, 1, 2, 1, 0), d[2] = corner(1, -1, 2, 1, 1), d[3] = corner(-1, -1, 2, 0, 1);
    frame(d, 1);
    for (y = 0; y < FR_H; y++)
        for (x = 0; x < FR_W; x++) {
            double u = ((x + 0.5 - FR_W / 2) / VW_F * 2 + 1) / 2, v = (1 - (FR_H / 2 - y - 0.5) / VW_F * 2) / 2;
            int t = u > 0 && u < 1 && v > 0 && v < 1 ? want(u, v) : -2, i = y * FR_W + x;
            if (t == -1)
                continue;
            if (t == -2 || t == 3) {   /* off the square, or its clear texel: nothing drawn */
                if (fr_z[i])
                    fail(t == 3 ? "a clear texel drawn" : "drawn off the face", x, y);
                continue;
            }
            drawn++;
            if (!fr_z[i] || px[i] != (pal[t] & 0xffffff))
                fail("not the texel under the pixel, in its colour", x, y);
        }
    if (!drawn)
        fail("nothing drawn", 0, 0);

    /* from behind: not with cull, and with it off, drawn */
    d[0] = corner(-1, 1, 2, 0, 0), d[1] = corner(-1, -1, 2, 0, 1), d[2] = corner(1, -1, 2, 1, 1), d[3] = corner(1, 1, 2, 1, 0);
    frame(d, 1);
    if (fr_z[180 * FR_W + 300])
        fail("its back drawn with cull", 300, 180);
    frame(d, 0);
    if (!fr_z[180 * FR_W + 300])
        fail("its back not drawn without cull", 300, 180);

    /* a floor 1 m below the eye, from 1 m ahead to 9: down the picture,
       the texel its depth puts there */
    d[0] = corner(-4, -1, 9, 0, 0), d[1] = corner(4, -1, 9, 1, 0), d[2] = corner(4, -1, 1, 1, 1), d[3] = corner(-4, -1, 1, 0, 1);
    img.cutoff = 0;
    frame(d, 0);
    for (y = FR_H / 2 + 1; y < FR_H; y++) {
        double z = VW_F / (y + 0.5 - FR_H / 2.0), v = (9 - z) / 8;
        for (x = 200; x < 440; x += 7) {
            double u = ((x + 0.5 - FR_W / 2) / VW_F * z + 4) / 8;
            int t = z > 1 && z < 9 ? want(u, v) : -1, i = y * FR_W + x;
            if (t < 0)
                continue;
            if (!fr_z[i] || px[i] != (pal[t] & 0xffffff))
                fail("the floor's texel not where its depth puts it", x, y);
        }
    }
    depth();
    edges(13);
    edges(300);
    pl.look.flat = 1;
    coplanar();
    depth();
    pl.look.flat = 0;
    dr_img = &img;
    depth();
    edges(13);
    edges(300);
    repeat();
    dr_img = 0;

    /* An edge 1/16 pixel before the centre, the whole image 1.5
       pixels across. Both taps belong to texel zero after clamping:
       the first falls just below zero, the second just short of one. */
    {
        uint32_t mip[4] = { pal[0], pal[2], pal[8], pal[10] };
        double left = 7.0 / 256, right = 31.0 / 256, z = VW_F / 16.0;
        img.mips = 1, img.mip = mip;
        dr_img_aniso = 2;
        for (int axis = 0; axis < 2; axis++) {
            d[0] = corner(left, 1, z, 0, 0), d[1] = corner(right, 1, z, 1 - axis, axis);
            d[2] = corner(right, -1, z, 1 - axis, axis), d[3] = corner(left, -1, z, 0, 0);
            dr_img_box[2] = dr_img_box[3] = (4 << 16) - 1;
            frame(d, 0);
            k = FR_H / 2 * FR_W + FR_W / 2;
            if (!fr_z[k] || px[k] != (pal[0] & 0xffffff))
                fail(axis ? "a tap wrapped above the image" : "a tap wrapped left of the image", FR_W / 2, FR_H / 2);
            dr_img_box[2] = dr_img_box[3] = 0xffffffffu;  /* repeating: the first tap should wrap */
            frame(d, 0);
            if (!fr_z[k] || px[k] == (pal[0] & 0xffffff))
                fail("a repeating image lost the tap across its edge", FR_W / 2, FR_H / 2);
        }
    }
    fails += changed(0xa084dfabu);
    /* after the pictures the digest holds */
    single_texel();
    clipped();
    near_face();
    long_step();
    look_at();
    printf(fails ? "image: %d failed\n" : "image: all held\n", fails);
    return fails != 0;
}
