/* tests/bench: one fixed picture per scene. Time from clearing the frame
   through the finish. Loading, making the mips and shadow levels, and
   checking every picture (including the warmup) are outside the clock. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "render/draw.h"
#include "render/model.h"
#include "render/shadow.h"
#include "kit.h"
#include "picture.h"

static struct rd_place pl;
const struct rd_place *place = &pl;
static struct view eye;
static uint32_t pixels[FR_W * FR_H];
static uint8_t silhouette[16 * 16];
const struct card trees[] = { { 16, 16, silhouette } };
struct card_at grove[RD_NCARDS];

int32_t wd_height(int32_t x, int32_t z) { (void)x, (void)z; return 0; }

/* A repeating tile with a finer pattern at each finer level. */
static uint8_t tile[256 * 256];
static uint32_t pal[256], mip[256 * 256 / 3];
static const struct dr_img paving = { tile, pal, 8, 8, 0, 8, mip };

static void setup(void)
{
    int n = 0;
    pl.sun_up = 0x1c00, pl.sun_yaw = 0x1800, pl.shade = 112;
    pl.far = 160 * FX_M, pl.haze = 28 * FX_M, pl.glow = 1 << RP_LIGHT;
    pl.look.haze = 0xbacfde, pl.look.hazemax = 160;
    for (int i = 0; i < 16; i++) {
        pl.look.pal[i] = i * 0x100e0c;
        pl.look.ramp[i].n = 8;
        for (int j = 0; j < 8; j++)
            pl.look.ramp[i].e[j] = (i & 7) + j;
    }
    for (int i = 0; i < 256; i++)
        pal[i] = 0xff000000u | i * 0x010101u;
    for (int w = 256; w; w /= 2)
        for (int y = 0; y < w; y++)
            for (int x = 0; x < w; x++) {
                int c = (x ^ y) * (256 / w) + (256 / w - 1) / 2;
                if (w == 256)
                    tile[y * w + x] = c;
                else
                    mip[n++] = pal[c];
            }
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++)
            silhouette[16 * y + x] = abs(x - 8) <= (y < 12 ? y / 2 : 1) ? 1 : 255;
    for (int i = 0; i < RD_NCARDS; i++)
        grove[i] = (struct card_at){ (i % 16 * 5 - 38) * FX_M, 0, (i / 16 * 5 + 5) * FX_M, 4 * FX_M, 0, 0 };
}

enum scene { MODELS, SLANT, FLAT, GLOW, SMALL, FLOOR, CARDS };

static void models(int car)
{
    int k = md_find(car ? "car" : "body");
    for (int z = 0; z < 6; z++)
        for (int x = -z - 2; x <= z + 2; x++) {
            uint32_t yaw = (x + 16) * 5201 + z * 3251;
            int32_t c = fx_cos(yaw), s = fx_sin(yaw);
            const int32_t b[3][3] = { { c, 0, s }, { 0, 16384, 0 }, { -s, 0, c } };
            md_draw(k, &eye, x * 4 * FX_M, 0, (5 + 6 * z) * FX_M, b, 16, 0);
        }
}

/* The foreground crosses the near plane. The slant also changes depth
   across a row, so the longer step on the image changes direction. */
static void ground(enum scene scene)
{
    struct dv d[4];
    for (int i = 0; i < 4; i++) {
        int x = i == 1 || i == 2 ? 64 : -64, z = i < 2 ? 64 : -3;
        d[i].c = vw_cam(&eye, x * FX_M, scene == SLANT ? x * FX_M / 8 : 0, z * FX_M);
        d[i].l = 220;
        d[i].f = dr_fog(d[i].c);
        d[i].u = x * 65536;
        d[i].v = z * 65536;
    }
    if (scene == CARDS) {
        sh_begin();
        dr_s = 128;
    } else {
        dr_img = &paving;
        dr_img_aniso = scene == SLANT ? 4 : 1;
    }
    dr_poly(d, 4, RP_PATH, DR_FLAT);
    dr_img = 0;
    if (scene == CARDS)
        sh_light(&eye);
}

static struct dv corner(int x, int y, int z, int l)
{
    struct cam c = { (x - FR_W / 2) * z, (FR_H / 2 - y) * z, VW_F * z };
    return (struct dv){ c, l, z / 2, 0, 0 };
}

/* Overlapping walls or a field of small triangles, some clipped. */
static void faces(int small)
{
    int step = small ? 6 : 48;
    for (int y = -step / 2; y < FR_H; y += step)
        for (int x = -step / 2; x < FR_W; x += step) {
            int z = 32 + ((x * 13 + y * 37) & 255), l = z & 255;
            int w = x + step * 2, h = y + step * 2;
            struct dv d[] = { corner(x, y, z, l), corner(w, y, z + 4, l),
                              corner(w, h, z + 4, l), corner(x, h, z, l) };
            dr_poly(d, small ? 3 : 4, RP_WALL + (z % 3), DR_FLAT);
        }
}

static void frame(enum scene scene)
{
    fr_clear();
    memset(fr_g, 0, sizeof fr_g);      /* the sky */
    dr_begin();
    switch (scene) {
    case MODELS: case GLOW: models(scene == GLOW); break;
    case FLAT: case SMALL: faces(scene == SMALL); break;
    default: ground(scene); break;
    }
    fr_finish(pixels);
}

static int order(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

int main(int argc, char **argv)
{
    static const char *const names[] = { "models", "slant", "flat", "glow", "small", "floor", "cards" };
    static const uint32_t expected[] = {
        0x67f6c12au, 0x47ce463fu, 0xdf8795c5u, 0x19154e14u, 0xf56ef8f3u, 0x8d0b6feeu, 0xd545b939u
    };
    char *end;
    long count = argc == 6 ? strtol(argv[5], &end, 10) : 101;
    double *times, total = 0;

    if ((argc != 5 && argc != 6) || (argc == 6 && *end) || count < 1 || count > 100000) {
        fprintf(stderr, "usage: tests/bench [frames, 1..100000]\n");
        return 2;
    }
    times = malloc(sizeof *times * count);
    if (!times)
        return 1;
    setup();
    md_glow_emissive = 1;
    if (md_load(blob, make(argv + 1)) || md_find("body") < 0 || md_find("car") < 0)
        return 1;
    printf("%d x %d, %ld frames per scene, median CPU ms/frame\n", FR_W, FR_H, count);
    for (int s = MODELS; s <= CARDS; s++) {
        pl.city = s == CARDS;
        pl.look.flat = s == FLAT || pl.city;
        fr_look(&pl.look);
        md_light(s == GLOW ? 0x505060 : 0xffffff, s == GLOW ? RP_LIGHT : -1);
        md_mipmap(4);
        dr_img_aniso = 4;
        vw_set(&eye, 0, 2 * FX_M, 0, 0, s == FLOOR ? -7000 : s == SLANT || s == CARDS ? -3900 : -1600);
        if (s == CARDS) {
            sh_make();
            sh_follow(0, 0);
        }
        for (int i = -1; i < count; i++) {
            clock_t start = clock();
            frame(s);
            clock_t stop = clock();
            if (start == (clock_t)-1 || stop == (clock_t)-1)
                return 1;
            if (i >= 0)
                times[i] = (stop - start) * 1000.0 / CLOCKS_PER_SEC;
            uint32_t hash = picture(pixels);
            if (hash != expected[s]) {
                fprintf(stderr, "FAIL %s frame %d: %08x, expected %08x\n", names[s], i, hash, expected[s]);
                return 1;
            }
        }
        qsort(times, count, sizeof *times, order);
        double median = (times[count / 2] + times[(count - 1) / 2]) / 2;
        printf("%-8s %8.4f  %08x\n", names[s], median, expected[s]);
        total += median;
    }
    printf("total    %8.4f\n", total);
    free(times);
    return 0;
}
