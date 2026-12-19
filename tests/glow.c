/* Hold the faster row interpolation to the original four-cell pictures,
   including the unblurred strip at a partial edge. Run by tests/whole. */
#include <stdio.h>
#include "render/pass.h"
#include "dev/fnv.h"

int fr_w, fr_h;
static uint32_t pixels[FR_MAX_W * FR_MAX_H];

static uint32_t draw(int edge)
{
    uint32_t h = FLOP_FNV;
    for (int y = 0; y < fr_h; y++)
        for (int x = 0; x < fr_w; x++)
            pixels[y * fr_w + x] = edge ? (x >= (fr_w & ~7) ? 0xff00 : 0)
                                         : (x * 98761u + y * 54321u) & 0xffffff;
    fr_glow(pixels, (struct fr_glow){ 200, 128, 12, 9, { 2, 3, 4 }, { 3, 4, 5 } });
    for (int i = 0; i < fr_w * fr_h; i++)
        h = flop_fnv(h, pixels[i], 4);
    return h;
}

/* Each full cell contributes 64 times its strength before division.
   Check both channels at the first overflow of the packed interpolation,
   a larger strength, and the largest possible input to the blur. */
static int field(int warm, int cool, uint32_t expected)
{
    fr_w = 32, fr_h = 16;
    for (int i = 0; i < fr_w * fr_h; i++)
        pixels[i] = 0xff00;
    fr_glow(pixels, (struct fr_glow){ 200, !!warm, warm, cool, { 64, 255, 128 }, { 128, 255, 64 } });
    for (int i = 0; i < fr_w * fr_h; i++)
        if (pixels[i] != expected) {
            printf("FAIL glow at strengths %d and %d: %06x, expected %06x\n", warm, cool, pixels[i], expected);
            return 1;
        }
    return 0;
}

int main(void)
{
    static const struct { int w, h; uint32_t hash; } sizes[] = {
        { 640, 360, 0x13589601 }, { 360, 640, 0x64fc6fb6 }, { 1280, 800, 0x3686c3bd }, { 1920, 1080, 0x686ad2bb },
        { 1366, 768, 0x4cb43f3a }, { 1365, 767, 0x3eca74b6 }, { 639, 359, 0x7fe859ad }, { 641, 361, 0x8e2656e5 },
        { 1366, 769, 0xdda30058 }
    };
    int fails = 0;
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        fr_w = sizes[i].w, fr_h = sizes[i].h;
        if (fr_w > FR_MAX_W || fr_h > FR_MAX_H)
            continue;
        uint32_t hash = draw(0);
        if (hash != sizes[i].hash) {
            printf("FAIL glow at %dx%d: %08x\n", fr_w, fr_h, hash);
            fails++;
        }
    }
    fr_w = 1366, fr_h = 768;
    uint32_t edge = draw(1);
    if (edge != 0x87b975c5) {
        printf("FAIL glow at the right edge: %08x\n", edge);
        fails++;
    }
    fails += field(16, 0, 0x10ff08);
    fails += field(0, 22, 0x0bff16);
    fails += field(255, 0, 0xffff7f);
    fails += field(0, 255, 0x7fffff);
    return !!fails;
}
