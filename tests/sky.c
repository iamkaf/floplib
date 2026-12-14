/* tests/sky runs this: a sky with what hangs in it (render/sky.c: its
   stars, a planet with rings and a moon, and a ring across the sky, over
   cloud), behind a floor and a wall that hide some of each, drawn the
   same in a picture fixed at build time (RD_W, RD_H), in a sized one
   drawn whole (RD_WHOLE), and in a sized one drawn a band at a time
   (frame.h's bands), the bands in order and in reverse. Each draws
   W x H, given as its arguments, and prints a hash of the frame's words
   (frame.h's fr_g: what the sky writes, before the finish, whose edges a
   sized picture's bands smooth their own way) and how many of each of
   the stars, the bodies, their rings and the ring across the sky it
   drew. */
#include <stdio.h>
#include <stdlib.h>
#include "floplib.h"
#include "render/game.h"
#include "render/draw.h"
#include "render/place.h"
#include "render/scene.h"

struct rd_place pl;
const struct rd_place *place = &pl;
int sh_on;
void cs_fill(int32_t (*w)[3], int n) { (void)w, (void)n; }
void sh_dir(int32_t d[3]) { d[0] = 0, d[1] = 16384, d[2] = 0; }
void sh_dark(uint32_t *g) { (void)g; }

#define ARCH (RP_RING + 1)             /* the ring across the sky's own ramp */

static uint32_t pixels[640 * 960];

static struct dv at(int32_t r, int32_t u, int32_t a, int l)
{
    struct dv d = { 0 };
    d.c.r = r, d.c.u = u, d.c.a = a, d.l = l;
    return d;
}

/* the frame, finished into pixels; a sized picture's bands in order, or
   in reverse */
static void frame(int w, int h, int reverse)
{
    struct view v;
#ifdef GAME_MAX_W
    fr_size(w, h);
#else
    (void)w, (void)h;
#endif
    (void)reverse;
    fr_clear();
    dr_begin();
    vw_set(&v, 0, 2 * FX_M, 0, 0x0200, 0x0900);
    /* a floor across the lower picture and a wall before part of the planet */
    struct dv f[4] = { at(-30 * FX_M, -2 * FX_M, 2 * FX_M, 90), at(30 * FX_M, -2 * FX_M, 2 * FX_M, 200),
                       at(30 * FX_M, -2 * FX_M, 60 * FX_M, 255), at(-30 * FX_M, -2 * FX_M, 60 * FX_M, 40) };
    struct dv wall[4] = { at(-FX_M, 0, 8 * FX_M, 120), at(FX_M / 2, 0, 8 * FX_M, 120),
                          at(FX_M / 2, 4 * FX_M, 8 * FX_M, 160), at(-FX_M, 4 * FX_M, 8 * FX_M, 160) };
    dr_poly(f, 4, 1, 0);
    dr_poly(wall, 4, 2, 0);
    sky_draw(&v);
    fr_finish(pixels);
#if RD_BANDS
    {
        int bands = (FR_H + FR_BAND - 1) / FR_BAND;
        for (int s = 0; s < FLOP_STAGES; s++)
            for (int b = 0; b < bands; b++)
                fr_band(pixels, reverse ? bands - 1 - b : b, s);
    }
#endif
}

int main(int argc, char **argv)
{
    if (argc != 3) { fprintf(stderr, "usage: sky W H\n"); return 2; }
    int w = atoi(argv[1]), h = atoi(argv[2]);
    for (int i = 0; i < 16; i++)
        pl.look.pal[i] = (uint32_t)(i * 0x0f0b07 + 0x101820);
    for (int i = 0; i < FR_RAMPS; i++) {
        pl.look.ramp[i].n = 4;
        for (int k = 0; k < 4; k++) pl.look.ramp[i].e[k] = (uint8_t)((i + k * 3) & 15);
    }
    pl.look.ramp[RP_SKY].n = 8;
    for (int k = 0; k < 8; k++) pl.look.ramp[RP_SKY].e[k] = (uint8_t)k;
    pl.far = 100 * FX_M;
    pl.sun_yaw = 0x1800, pl.sun_up = 0x0300, pl.shade = 100, pl.seed = 1234;
    pl.sky = (struct sky){ .top = 20, .low = 150, .climb = 0x2000, .glow = 60, .wide = 0x1000, .high = 0x0800,
                           .stars = 200, .dark = 120, .clouds = 140, .cloud_up = 0x0c00, .cloud = 90 };
    pl.sky.body[0] = (struct body){ .yaw = 0x0500, .up = 0x0c00, .size = 0x0300, .light = 40, .phase = 30, .bands = 6,
                                    .ring_in = 20, .ring_out = 34, .ring_tilt = 60, .ring_roll = 20 };
    pl.sky.body[1] = (struct body){ .yaw = 0xf600, .up = 0x0900, .size = 0x0100, .light = 200, .phase = 90 };
    pl.sky.arch = (struct arch){ .yaw = 0x0200, .lat = -0x0400, .far = 400, .wide = 10, .deep = 3, .ramp = ARCH, .ribs = 20 };
    fr_look(&pl.look);

    uint32_t hash = 2166136261u;
    int n[4] = { 0, 0, 0, 0 };
    for (int reverse = 0; reverse < (RD_BANDS ? 2 : 1); reverse++) {
        uint32_t one = 2166136261u;
        frame(w, h, reverse);
        if (FR_W != w || FR_H != h) { fprintf(stderr, "sky: %d x %d is not %d x %d\n", FR_W, FR_H, w, h); return 1; }
        for (int i = 0; i < w * h; i++) one = (one ^ fr_g[i]) * 16777619u;
        if (reverse && one != hash) { fprintf(stderr, "sky: %d x %d: the bands in reverse draw another picture\n", w, h); return 1; }
        hash = one;
    }
    for (int i = 0; i < w * h; i++) {
        int r = (int)(fr_g[i] & 15);
        n[0] += r == RP_STAR, n[1] += r == RP_BODY, n[2] += r == RP_RING, n[3] += r == ARCH;
    }
    printf("%d x %d: %08x; %d stars, %d of the bodies, %d of their rings, %d of the ring across the sky\n", w, h, hash,
           n[0], n[1], n[2], n[3]);
    return !n[0] || !n[1] || !n[2] || !n[3];
}
