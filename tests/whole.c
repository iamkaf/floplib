/* tests/whole runs this: a sized picture drawn whole (render/frame.h's
   RD_WHOLE) holds the same pixels as a picture of that size fixed at
   build time (RD_W, RD_H). Built once with GAME_MAX_W, GAME_MAX_H and
   RD_WHOLE, and once for each size with RD_W and RD_H; each draws
   W x H, given as its arguments: a textured face across the view, faces
   of many ramps near and far, some of them leaving the picture at each
   side, and words, at each corner and centred, and a pad's buttons
   among words; and prints a hash of the pixels. */
#include <stdio.h>
#include <stdlib.h>
#include "floplib.h"
#include "render/game.h"
#include "render/draw.h"
#include "render/place.h"
#include "render/text.h"

struct rd_place pl;
const struct rd_place *place = &pl;
int sh_on;
void cs_fill(int32_t (*w)[3], int n) { (void)w, (void)n; }
void sh_dir(int32_t d[3]) { d[0] = 0, d[1] = 16384, d[2] = 0; }
void sh_dark(uint32_t *g) { (void)g; }

static uint32_t pixels[640 * 960];

static struct dv at(int32_t r, int32_t u, int32_t a, int l)
{
    struct dv d = { 0 };
    d.c.r = r, d.c.u = u, d.c.a = a, d.l = l;
    return d;
}

int main(int argc, char **argv)
{
    if (argc != 3) { fprintf(stderr, "usage: whole W H\n"); return 2; }
    int w = atoi(argv[1]), h = atoi(argv[2]);
#ifdef RD_WHOLE
    fr_size(w, h);
#endif
    if (FR_W != w || FR_H != h) { fprintf(stderr, "whole: %d x %d is not %d x %d\n", FR_W, FR_H, w, h); return 1; }
    for (int i = 0; i < 16; i++)
        pl.look.pal[i] = (uint32_t)(i * 0x0f0b07 + 0x101820);
    for (int i = 0; i < FR_RAMPS; i++) {
        pl.look.ramp[i].n = 4;
        for (int k = 0; k < 4; k++) pl.look.ramp[i].e[k] = (uint8_t)((i + k * 3) & 15);
    }
    pl.far = 100 * FX_M;
    fr_look(&pl.look);
    static uint8_t idx[64];
    static uint32_t rgb[4] = { 0xffe04030, 0xff30c050, 0xff3050e0, 0xfff0e0a0 };
    for (int i = 0; i < 64; i++) idx[i] = (uint8_t)((i ^ i >> 3) & 3);
    struct dr_img image = { idx, rgb, 3, 3, 128, 0, 0 };
    fr_clear();
    dr_begin();
    /* a textured floor, far across the view */
    struct dv f[4] = { at(-9 * FX_M, -2 * FX_M, 3 * FX_M, 90), at(9 * FX_M, -2 * FX_M, 3 * FX_M, 200),
                       at(9 * FX_M, -2 * FX_M, 40 * FX_M, 255), at(-9 * FX_M, -2 * FX_M, 40 * FX_M, 40) };
    dr_img = &image;
    dr_poly(f, 4, 1, 0);
    dr_img = 0;
    /* faces of every ramp, near and far, some past the picture's sides */
    for (int i = 0; i < 40; i++) {
        int32_t a = (2 + i % 9) * FX_M, r = (i * 7 % 17 - 8) * FX_M / 2, u = (i * 5 % 13 - 6) * FX_M / 2;
        struct dv t[3] = { at(r, u, a, 30 + i * 5), at(r + FX_M * (1 + i % 3), u, a + FX_M / 3, 250 - i * 4),
                           at(r, u + FX_M * (1 + i % 4), a, 128) };
        dr_poly(t, 3, i % FR_RAMPS, 0);
    }
    fr_finish(pixels);
    tx_text(pixels, 4, 4, "TOP LEFT", 2, 0xfff1de);
    tx_text(pixels, w - 60, h - 20, "END", 2, 0xffca22);
    tx_centre(pixels, w / 2, h / 2, "THE MIDDLE", 3, 0xb8b9ed);
    /* a pad's buttons in the words: an Xbox-style pad's letters, then a DualSense's shapes */
    if (tx_glyph(TX_PAD_B[0]) != tx_glyph('B')) { fprintf(stderr, "TX_PAD_B is not B on an Xbox-style pad\n"); return 1; }
    tx_text(pixels, 4, h - 40, TX_PAD_A " OK " TX_PAD_B " BACK", 2, 0xfff1de);
    tx_pad = FLOP_KIND_DUALSENSE;
    if (tx_glyph(TX_PAD_A[0]) == tx_glyph('A') || !tx_glyph(TX_PAD_Y[0])) { fprintf(stderr, "TX_PAD_ not a DualSense's\n"); return 1; }
    tx_text(pixels, 4, h - 20, TX_PAD_A " OK " TX_PAD_B " BACK " TX_PAD_X TX_PAD_Y, 2, 0xfff1de);
    tx_pad = 0;
    uint32_t hash = 2166136261u;
    for (int i = 0; i < w * h; i++) hash = (hash ^ pixels[i]) * 16777619u;
    printf("%d x %d: %08x\n", w, h, hash);
    return 0;
}
