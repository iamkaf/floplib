/* shore.c: a sea's shore as the terrain draws it (render/terrain.c): a
   round island, a cone rising out of the sea, seen from above it on the
   first level and the next. Each pixel of the ground, taken back into the
   world by its depth, is sea, beach (RD_BEACH) or grass as the cone's
   height there says, but for those within a hand of an edge; and all the
   sea is lit as the sky it mirrors, up to the shore, however steep
   wd_shore says the shore is. Then a sea of islets, land and water in
   turns finer than a quad, from near and far: a quad's edge crosses the
   shore as often as it has corners, and is drawn whole.

   tests/shore builds it by gcc and by clang and runs each. It prints what
   fails, and "shore: all held". */

#include <math.h>
#include <stdio.h>
#include "render/game.h"
#include "render/place.h"
#include "render/draw.h"
#include "render/frame.h"
#include "render/scene.h"
#include "render/shadow.h"
#include "picture.h"

struct rd_place pl;
const struct rd_place *place = &pl;
int sh_on, sh_off;
void sh_dir(int32_t d[3]) { d[0] = 0, d[1] = 16384, d[2] = 0; }
void sh_decal_now(const struct view *v, const int32_t (*w)[3], int n) { (void)v, (void)w, (void)n; }

void sh_dark(uint32_t *g) { (void)g; }

static struct view vw;
static uint32_t px[FR_W * FR_H];
static int fails;

#define SHORE 60.0                     /* the island's radius, metres */
#define RISE  8.0                      /* metres out for each metre down */

static double cone(double x, double z) { return (SHORE - hypot(x, z)) / RISE; }
static int islets;
static int32_t raw(int32_t x, int32_t z)
{
    if (islets)                        /* 3 m up to 3 m down, a value a metre square */
        return (int32_t)(fx_hash((uint32_t)(x >> 12), (uint32_t)(z >> 12)) % (6 * FX_M)) - 3 * FX_M;
    return (int32_t)lrint(cone(x / (double)FX_M, z / (double)FX_M) * FX_M);
}
int32_t wd_height(int32_t x, int32_t z) { int32_t h = raw(x, z); return h > 0 ? h : 0; }
int32_t wd_shore(int32_t x, int32_t z) { return raw(x, z) * 256; }
int32_t wd_path(int32_t x, int32_t z) { (void)x, (void)z; return 31 * FX_M; }
int32_t wd_glow(int32_t x, int32_t z) { (void)x, (void)z; return 0; }
int wd_ground(int32_t x, int32_t z) { (void)x, (void)z; return WD_GRASS; }

static void fail(const char *what, int x, int y)
{
    if (fails++ < 10)
        printf("FAIL %s at (%d, %d)\n", what, x, y);
}

/* The island from up over (0, 0), looking down; hand: how near an edge, in the ground's height, a pixel is left out. */
static void look(double up, double hand)
{
    const double beach = (double)RD_BEACH / 256 / FX_M;
    int seen[3] = { 0, 0, 0 }, x, y;

    vw_set(&vw, 0, (int32_t)lrint(up * FX_M), 0, 0x1000, -0x3800);
    fr_clear();
    dr_begin();
    terrain_forget();
    terrain_draw(&vw);
    for (y = 0; y < FR_H; y++)
        for (x = 0; x < FR_W; x++) {
            int i = y * FR_W + x, ramp = fr_g[i] & 15, level = fr_g[i] >> 8 & 255, want;
            struct dir d = vw_ray(&vw, x, y);
            double t, h;
            if (!fr_z[i] || d.y >= 0)
                continue;
            t = (double)FR_ZK / fr_z[i] / FX_M;   /* metres ahead; the ray's own ahead is its length along the view */
            {
                double ahead = (d.x * (double)vw.sy + d.z * (double)vw.cy) / 16384 * vw.cp / 16384 + d.y * (double)vw.sp / 16384;
                h = cone(d.x / ahead * t, d.z / ahead * t);
            }
            if (fabs(h) < hand || fabs(h - beach) < hand || h < -3)
                continue;
            want = h < 0 ? RP_SKY : h < beach ? RP_ROCK : RP_GRASS;
            seen[want]++;
            if (ramp != want)
                fail(want == RP_SKY ? "sea, not drawn as it" : want == RP_ROCK ? "beach, not drawn as it" : "grass, not drawn as it", x, y);
            if (want == RP_SKY && level < pl.sky.low * 13 / 16 - 2)
                fail("the sea by the shore darker than the sky it mirrors", x, y);
        }
    if (seen[RP_SKY] < 2000 || seen[RP_ROCK] < 1000 || seen[RP_GRASS] < 5000)
        fail("too little of the sea, the beach or the grass in view", seen[RP_SKY], seen[RP_ROCK]);
    fr_finish(px);
    remember(px);
}

/* The islets from up over (0, 0): that they are drawn at all. */
static void over_islets(double up)
{
    vw_set(&vw, 0, (int32_t)lrint(up * FX_M), 0, 0x1000, -0x2000);
    fr_clear();
    dr_begin();
    terrain_forget();
    terrain_draw(&vw);
    fr_finish(px);
    remember(px);
}

int main(void)
{
    int k;

    for (k = 0; k < FR_RAMPS; k++)
        pl.look.ramp[k].n = 1, pl.look.ramp[k].e[0] = (uint8_t)k;
    for (k = 0; k < 16; k++)
        pl.look.pal[k] = 0x111111u * (uint32_t)k;
    pl.sun_up = 0x2000, pl.shade = 128, pl.far = 1000 * FX_M, pl.sky.low = 200;
    fr_look(&pl.look);
    look(90, .1);                      /* quads of 2 m, and of 4 m outside them */
    look(140, .15);
    fails += changed(0xd2078723u);
    islets = 1;
    for (k = 10; k <= 640; k *= 2)
        over_islets(k);
    fails += changed(0x98d9ffd3u);
    printf(fails ? "shore: %d failed\n" : "shore: all held\n", fails);
    return fails != 0;
}
