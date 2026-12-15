/* tests/web/gpu.c: a core for web/check.mjs's part gpu (tests/web/check): a
   place drawn by floplib's renderer with all a list holds (render/list.h).
   A long floor whose image repeats and has smaller copies, walls with an
   image of another shape, cut out rails before them, posts in the ramps'
   own tones, one of them glowing, a fog to the far end, and a sign whose
   image is made again every half second; over the finished picture, a bar
   and a frame of its own. The eye walks and turns on its own, and by a key.

   Broken on purpose, for the check to fail: -DSTALE=1 makes the sign's
   image again and does not say so (draw.h's dr_img_changed); -DOWN=1
   darkens the finished words of what stands near, which no list holds;
   -DLACK=1 draws a decal (draw.h's dr_decal) after a second, which the list
   says it lacks, so the page goes back to the core's own picture. */
#include "floplib.h"
#include "render/draw.h"
#include "render/frame.h"
#include "render/place.h"
#include "render/scene.h"

#ifndef STALE
#define STALE 0
#endif
#ifndef OWN
#define OWN 0
#endif
#ifndef LACK
#define LACK 0
#endif
struct rd_place pl;
const struct rd_place *place = &pl;
int sh_on;
void sh_dir(int32_t d[3]) { d[0] = 0, d[1] = 16384, d[2] = 0; }
void sh_dark(uint32_t *g) { (void)g; }

static struct { uint32_t tick, walk, hash; } s;
static struct view vw;
static uint8_t floor_px[256 * 256], wall_px[64 * 128], rail_px[32 * 32], sign_px[64 * 64];
static uint32_t pal[4][256], floor_mip[(256 * 256) / 3 + 1];
static struct dr_img img[4] = {
    { .px = floor_px, .pal = pal[0], .wlog = 8, .hlog = 8, .mips = 6, .mip = floor_mip },
    { .px = wall_px, .pal = pal[1], .wlog = 6, .hlog = 7 },
    { .px = rail_px, .pal = pal[2], .wlog = 5, .hlog = 5, .cutoff = 128 },
    { .px = sign_px, .pal = pal[3], .wlog = 6, .hlog = 6 },
};

static uint32_t shade(uint32_t rgb, uint32_t k)   /* rgb at k of 256, opaque */
{
    return 0xff000000u | ((rgb & 0xff00ff) * k >> 8 & 0xff00ff) | ((rgb & 0xff00) * k >> 8 & 0xff00);
}

static void sign(uint32_t n)
{
    for (uint32_t i = 0; i < 64 * 64; i++)
        sign_px[i] = (uint8_t)((((i & 63) + 5 * n) / 12 + (i >> 6) / 12 + n) % 5 * 50);
    if (!STALE || !n)
        dr_img_changed(img + 3);
}

static void images(void)
{
    static const uint32_t tone[4] = { 0x9a8468, 0x5f7f96, 0xc9b070, 0xe06a4c };
    const uint32_t *from = 0;

    for (int k = 0; k < 4; k++)
        for (uint32_t i = 0; i < 256; i++)
            pal[k][i] = shade(tone[k], 80 + i * 176 / 255);
    pal[2][0] = 0;                     /* clear */
    for (uint32_t i = 0; i < 256 * 256; i++) {
        uint32_t x = i & 255, y = i >> 8;
        floor_px[i] = (uint8_t)((x / 32 + y / 32) % 2 * 120 + 60 + fx_hash(x / 4, y / 4) % 60);
    }
    for (uint32_t i = 0; i < 64 * 128; i++)
        wall_px[i] = (uint8_t)((i >> 6) % 16 == 0 || ((i & 63) + (i >> 10 & 1) * 16) % 32 == 0 ? 10 : 130 + fx_hash(i >> 2, 3) % 50);
    for (uint32_t i = 0; i < 32 * 32; i++)
        rail_px[i] = (i & 31) % 16 < 5 || (i >> 5) % 16 < 4 ? 200 : 0;
    uint32_t *to = floor_mip;
    for (uint32_t l = 1; l <= 6; l++) {   /* each half the last across and down */
        uint32_t side = 256u >> l;
        uint32_t *at = to;
        for (uint32_t y = 0; y < side; y++)
            for (uint32_t x = 0; x < side; x++) {
                uint32_t rb = 0, g = 0;
                for (uint32_t k = 0; k < 4; k++) {
                    uint32_t i = (2 * y + (k >> 1)) * 2 * side + 2 * x + (k & 1), c = from ? from[i] : pal[0][floor_px[i]];
                    rb += c & 0xff00ff, g += c >> 8 & 0xff;
                }
                *to++ = 0xff000000u | (rb >> 2 & 0xff00ff) | g >> 2 << 8;
            }
        from = at;
    }
}

static void face(const int32_t p[4][3], int32_t us, int32_t vs, const struct dr_img *im, int ramp, int32_t light)
{
    struct dv d[4];

    for (int i = 0; i < 4; i++) {
        d[i].c = vw_cam(&vw, p[i][0], p[i][1], p[i][2]);
        d[i].l = light - 40 * (i >> 1);
        d[i].f = dr_fog(d[i].c);
        d[i].u = i == 1 || i == 2 ? us : 0, d[i].v = i >> 1 ? vs : 0;
    }
    dr_img = im;
    dr_poly(d, 4, ramp, DR_FLAT);
    dr_img = 0;
}

#define M(x) ((int32_t)((x) * FX_M))
static void box(int32_t x, int32_t z, int32_t w, int32_t h, int ramp, int32_t light)
{
    for (int k = 0; k < 4; k++) {
        int32_t ax = k == 0 || k == 3 ? x - w : x + w, az = k < 2 ? z - w : z + w;
        int32_t bx = k < 2 ? x + w : x - w, bz = k == 1 || k == 2 ? z + w : z - w;
        if (k == 1) ax = x + w, az = z - w;
        const int32_t p[4][3] = { { ax, h, az }, { bx, h, bz }, { bx, 0, bz }, { ax, 0, az } };
        face(p, 0, 0, 0, ramp, light - 30 * k);
    }
}

int flop_load(const void *data, uint32_t size) { (void)data; return size == 0; }
int flop_keep(const void *file, uint32_t size) { (void)file, (void)size; return 0; }
int flop_save(void *p, int quitting) { (void)p, (void)quitting; return 0; }
void flop_saved(int where) { (void)where; }
void flop_init(void)
{
    s = (__typeof__(s)){ 0 };
    pl.far = M(60), pl.haze = M(40), pl.glow = 1u << 5;
    for (int r = 0; r < 16; r++) {
        pl.look.ramp[r].n = 4;
        for (int i = 0; i < 4; i++)
            pl.look.ramp[r].e[i] = (uint8_t)((r * 3 + i) & 15);
    }
    for (uint32_t i = 0; i < 16; i++)
        pl.look.pal[i] = shade(0xf0c8a0, 30 + i * 14) & 0xffffff;
    pl.look.ramp[RP_SKY] = (__typeof__(pl.look.ramp[0])){ .n = 3, .e = { 2, 9, 14 } };
    images();
    sign(0);
}
void flop_screen(uint32_t most) { (void)most; }
const void *flop_icon(uint32_t side) { (void)side; return 0; }
uint32_t flop_pointer(uint32_t *px) { for (int i = 0; i < FLOP_POINTER_W * FLOP_POINTER_H; i++) px[i] = 0; return 1; }
uint32_t flop_want(void) { return 1u << 8 | FLOP_WANT_WINDOW; }
uint32_t flop_hash(void) { return s.hash; }
void flop_feel(uint32_t pad, struct flop_feel *f) { (void)pad; *f = (struct flop_feel){ 0 }; }

int flop_tick(const struct flop_input *in, uint32_t *pixels, int16_t *audio)
{
    uint32_t t = s.tick++;

    s.walk += flop_key(in, FLOP_KEY_LETTER('W')) ? 4 : 1;
    s.hash = fx_hash(s.hash ^ s.walk, t);
    if (t && t % 30 == 0)
        sign(t / 30);
    vw_set(&vw, M(0.6), M(1.6), M(1) + (int32_t)(s.walk * 60 % (uint32_t)M(20)), (uint32_t)(fx_sin(s.walk * 160) / 5), -900);
    fr_look(&pl.look);
    fr_img_dark(60);
    fr_clear();
    dr_begin();
    {
        const int32_t ground[4][3] = { { M(-6), 0, M(50) }, { M(6), 0, M(50) }, { M(6), 0, M(-4) }, { M(-6), 0, M(-4) } };
        face(ground, 8 * 65536, 36 * 65536, img, 1, 230);
    }
    for (int side = -1; side <= 1; side += 2)
        for (int i = 0; i < 12; i++) {
            const int32_t a = M(4 * i), b = M(4 * i + 4), x = side * M(6);
            const int32_t wall[4][3] = { { x, M(3), a }, { x, M(3), b }, { x, 0, b }, { x, 0, a } };
            const int32_t rail[4][3] = { { x * 3 / 4, M(1), a }, { x * 3 / 4, M(1), b }, { x * 3 / 4, 0, b }, { x * 3 / 4, 0, a } };
            face(wall, 2 * 65536, 65536, img + 1, 2, 190);
            face(rail, 4 * 65536, 65536, img + 2, 3, 250);
            box(side * M(3), M(4 * i + 2), M(0.2), M(2), i % 4 == 3 ? 5 : 4, 220);
        }
    {
        const int32_t hung[4][3] = { { M(-1), M(2.4), M(26) }, { M(1), M(2.4), M(26) }, { M(1), M(0.8), M(26) }, { M(-1), M(0.8), M(26) } };
        face(hung, 65536, 65536, img + 3, 3, 255);
        dr_decal = LACK && t > 60 ? 8 : 0;
        if (dr_decal)
            face(hung, 0, 0, 0, 2, 60);
        dr_decal = 0;
    }
    for (int i = 0; i < FR_W * FR_H; i++) {
        uint32_t l = (uint32_t)(i / FR_W) * 180 / FR_H + 40;
        if (OWN && fr_z[i] > FR_ZK / M(8))
            fr_g[i] -= (fr_g[i] >> 9 & 127) << 8;
        fr_g[i] = fr_z[i] ? (fr_g[i] & 0x00ffff0fu) | RP_SKY << 4 | l << 24 : FR_WORD(RP_SKY, l, RP_SKY, 0);
    }
    fr_finish(pixels);
    for (int y = 0; y < FR_H; y++)
        for (int x = 0; x < FR_W; x++)
            if (x < 3 || x >= FR_W - 3 || (y > 330 && y < 350 && x > 20 && x < 20 + (int)(t % 200)))
                pixels[y * FR_W + x] = 0x203040;
    for (int i = 0; i < FLOP_SAMPLES * FLOP_CHANNELS; i++)
        audio[i] = (int16_t)(i / 2 % 100 < 50 ? 900 : -900);
    return 0;
}
