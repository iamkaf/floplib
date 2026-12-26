/* tests/web/gpu.c: a core for web/check.mjs's part gpu (tests/web/check): a
   place drawn by floplib's renderer with all a list holds (render/list.h).
   A long floor whose image repeats and has smaller copies, walls with an
   image of another shape, cut out rails before them, posts in the ramps'
   own tones, one of them glowing, a fog to the far end, and a sign whose
   image is made again every half second; and every pass of render/pass.h:
   shadows under the posts, breath on a pane of glass, a hole in the end
   wall with a place of its own behind it, the glow of what is bright, the
   picture dimmed but for what is spared and drawn towards a colour, graded,
   a sheet of liquid over the floor and by turns over the eye; patches
   that lie on the floor and the walls (draw.h's dr_lay); behind it all, a
   sky with a sun's glow and streaks of cloud, and by turns stars, which the
   core draws itself, and one of the place's own, its glow an overlay; over
   it, a bar, a card that lets some of the picture through and its drop
   shadow, and a frame; half the time lit by coloured lamps, a pass of the
   place's own as a shader (pass.h's fr_paint), and now and then gone over
   from the picture before. The eye walks and turns on its own, and by a key.

   Broken on purpose, for the check to fail: -DSTALE=1 makes the sign's
   image again and does not say so (draw.h's dr_img_changed); -DOWN=1
   darkens the finished words of what stands near, which no list holds;
   -DLACK=1 draws a soft edge (draw.h's dr_soft) after a second, which the list
   says it lacks, so the page goes back to the core's own picture.

   -DLATE=1 calls fr_paint after another pass, which the list says it lacks;
   -DBAD=1 gives it GLSL that is not.

   With -DRD_FACE=1 the images are seen at a slant with four taps (draw.h's
   dr_img_aniso) and each face has a word of its own (dr_nbuf), which
   own_pass colours it by; and -DBLANK=1 then keeps the words from the
   list, -DSTRAIGHT=1 the taps, for the check to fail.

   With -DRD_TINT=1 every image on a face is lit by two colours (draw.h's
   DR_TINT); and -DPALE=1 then keeps the tint from the list, its corners
   saying there is none, for the check to fail.

   At its end, what web/tape.mjs asks of a game's harness, exported when the
   module is linked for it (web/build --link). */
#include "floplib.h"
#include "render/draw.h"
#include "render/frame.h"
#include "render/pass.h"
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
#ifndef PALE
#define PALE 0
#endif
#ifndef RD_FACE
#define RD_FACE 0
#endif
#ifndef BLANK
#define BLANK 0
#endif
#ifndef STRAIGHT
#define STRAIGHT 0
#endif
#ifndef LATE
#define LATE 0
#endif
#ifndef BAD
#define BAD 0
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
static const uint8_t one_px;
static const uint32_t one_pal = 0xff25d4ff;
static const struct dr_img one = { .px = &one_px, .pal = &one_pal };   /* one texel: a colour of its own, as fx.c's particles have */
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

#if RD_FACE
static uint32_t faces[FR_W * FR_H];
#endif

static void sign(uint32_t n)
{
    for (uint32_t i = 0; i < 64 * 64; i++)
        sign_px[i] = (uint8_t)((((i & 63) + 5 * n) / 12 + (i >> 6) / 12 + n) % 5 * 50);
    if (!STALE || !n)
        dr_img_changed(img + 3);
}

static uint32_t breath[64 * 64];       /* thick in the middle of the pane, streaked */

static void fog(uint32_t t)
{
    for (int i = 0; i < 64 * 64; i++) {
        int x = i % 64 - 32, y = i / 64 - 32, a = 230 - (x * x + y * y) / 5 - (x + (int)t / 4) % 7 * 12;
        breath[i] = a <= 0 ? 0 : (uint32_t)a << 24 | 0xd2d8d4;
    }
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
#if RD_TINT                            /* an image's, lit by two colours, from one side to the other and from top to bottom */
        d[i].rg = (int16_t)(i == 1 || i == 2 ? 56 : -64), d[i].bg = (int16_t)(i >> 1 ? -60 : 40);
#endif
    }
#if RD_FACE                            /* one of its place, mid-tones */
    dr_nrm = 0x1000000 | (fx_hash((uint32_t)(p[0][0] >> 6), (uint32_t)(p[0][1] + p[0][2]) >> 6) & 0x7f7f7f);
#endif
    dr_img = im;
#if RD_TINT
    dr_poly(d, 4, ramp, DR_FLAT | DR_TINT);
#else
    dr_poly(d, 4, ramp, DR_FLAT);
#endif
    dr_img = 0;
}

/* a sky that is not sky.c's: its level lends the fog of what is drawn, the glow over it does not */
static void own_sky(void)
{
    for (int i = 0; i < FR_W * FR_H; i++) {
        uint32_t l = (uint32_t)(i / FR_W) * 220 / FR_H + 20, x = (uint32_t)(i % FR_W) * 255 / FR_W;
        fr_g[i] = fr_z[i] ? (fr_g[i] & 0xffffffu) | l << 24 : FR_WORD(RP_SKY, l, 5, x) | 230u << 24;
    }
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

static int blind;                      /* gpu_draws(0) */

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
    pl.sky = (struct sky){ .top = 20, .low = 130, .climb = 6000, .glow = 110, .wide = 5000, .high = 3000, .dark = 255,
                           .clouds = 190, .cloud_up = 7000, .cloud = 40 };
    pl.sun_yaw = 2500, pl.sun_up = 700;
    images();
    sign(0);
#if RD_FACE
    dr_nbuf = faces, dr_img_aniso = 4;
#endif
}
void flop_screen(uint32_t most) { (void)most; }
const void *flop_icon(uint32_t side) { (void)side; return 0; }
uint32_t flop_pointer(uint32_t *px) { for (int i = 0; i < FLOP_POINTER_W * FLOP_POINTER_H; i++) px[i] = 0; return 1; }
uint32_t flop_want(void) { return 1u << 8 | FLOP_WANT_WINDOW; }
uint32_t flop_hash(void) { return s.hash; }
void flop_feel(uint32_t pad, struct flop_feel *f) { (void)pad; *f = (struct flop_feel){ 0 }; }

#if DEPTH
/* Two sloping faces, already clipped, with just a little between them.
   Rounding their corners to sixteenths of a pixel reverses which is
   nearer. In the third pair the depths tie and the first must stay. */
static void overlap(uint32_t t)
{
    static const struct cam pair[][2][3] = {
        { { { -3252, -4284, 7615 }, { -3252, -4083, 8260 }, { 25, -4083, 8260 } },
          { { -3049, -3170, 11193 }, { -3048, -4284, 7615 }, { -2798, -4284, 7615 } } },
        { { { 13126, -7242, 27346 }, { 13125, -6464, 30529 }, { 16401, -6463, 30530 } },
          { { 9608, -5185, 35762 }, { 11016, -7300, 27114 }, { 19917, -6965, 28483 } } },
        { { { -4889, -4754, 8451 }, { -4889, -3985, 10980 }, { -1612, -3985, 10980 } },
          { { -4256, -4754, 8451 }, { -1613, -3985, 10980 }, { -4890, -3985, 10980 } } },
        { { { 8187, -12262, 21797 }, { 8183, -11915, 23233 }, { 11460, -11913, 23241 } },
          { { 11460, -11913, 23241 }, { 8183, -11916, 23232 }, { 8187, -12262, 21798 } } },
        { { { -58, -4284, 7615 }, { 3221, -4100, 8206 }, { 3218, -4284, 7615 } },
          { { 3219, -4284, 7616 }, { 2810, -4221, 7816 }, { 2823, -4284, 7615 } } },
    };
    static const uint32_t colours[] = { 0xffff0000, 0xff00ff00 };
    for (int i = 0; i < 2; i++) {
        struct dv d[3] = { 0 };
        const struct dr_img colour = { .px = &one_px, .pal = colours + i };
        for (int j = 0; j < 3; j++)
            d[j].c = pair[t % (sizeof pair / sizeof *pair)][i][j], d[j].l = 255;
        dr_img = &colour;
        dr_poly_any(d, 3, 2, DR_FLAT, 0);
        dr_img = 0;
    }
}
#endif

/* a pass of the place's own on the finished picture: a haze by its depth from
   given[0] on, a line round what is on ramp 3, the texels' red let through it in
   a band, a disc given, and the pixel to the left of each in the top rows; by
   its loops, or by its shader (pass.h's fr_paint) in a listed frame */
static uint32_t own_mix(uint32_t c, uint32_t to, int k) { return fr_mix(c, to, k) & 0xffffff; }
static void own_pass(uint32_t *px, uint32_t t)
{
    static uint32_t was[FR_W * FR_H];
    static int32_t given[6000];
    static const int32_t again = 70;   /* and a second pass, on what the first made: the left of the low rows turned about */
    given[0] = M(12), given[5999] = 200 + (int32_t)(t % 100), given[4097] = 180;
#if RD_LIST
    if (fr_list.listed) {
        fr_paint(
            "uvec3 own(ivec2 p, uvec3 c) {\n"
            "  if (p.y < 8 && p.x > 0) c = seen(p - ivec2(1, 0));\n"
            "  float z = depth(p);\n"
            "  if (z > 0.0) c = blend(c, 0x8090c0u, clamp((int(floor(ZK / z)) - data(0)) / 256, 0, 60));\n"
            "  if (p.x > 0 && ((word(p) & 15u) == 3u) != ((word(p - ivec2(1, 0)) & 15u) == 3u)) c = blend(c, 0xfff0d0u, 60);\n"
#if RD_FACE
            "  if ((face(p) >> 24) != 0u) c = blend(c, face(p) & 0xffffffu, 90);\n"
#endif
            "  if (p.y > 200 && p.y < 230 && p.x < 320) c = blend(c, texel(p) & 0xff0000u, 100);\n"
            "  vec2 d = vec2(p) - vec2(real(5999), real(4097));\n"
            "  if (dot(d, d) < 900.0) c = blend(c, 0x40ff80u, 120);\n"
#if BAD
            "  return shade(c);\n"
#else
            "  return c;\n"
#endif
            "}\n", given, 6000);
        fr_paint("uvec3 own(ivec2 p, uvec3 c) { return p.y >= 300 && p.x < 320 ? blend(seen(ivec2(319 - p.x, p.y)), 0x6020a0u, data(0)) : c; }\n", &again, 1);
        return;
    }
#endif
    __builtin_memcpy(was, px, sizeof was);
    for (int y = 0; y < FR_H; y++)
        for (int x = 0; x < FR_W; x++) {
            const int i = y * FR_W + x;
            uint32_t c = y < 8 && x ? was[i - 1] : was[i];
            if (fr_z[i]) {
                int k = ((int)(FR_ZK / fr_z[i]) - given[0]) / 256;
                c = own_mix(c, 0x8090c0, k < 0 ? 0 : k > 60 ? 60 : k);
            }
#define ON(i) (fr_z[i] && (fr_g[i] & 15) == 3)
            if (x && ON(i) != ON(i - 1))
                c = own_mix(c, 0xfff0d0, 60);
#if RD_FACE
            if (fr_z[i] && faces[i] >> 24)
                c = own_mix(c, faces[i] & 0xffffff, 90);
#endif
            if (y > 200 && y < 230 && x < 320)
                c = own_mix(c, fr_ic[i] & 0xff0000, 100);
            if ((x - given[5999]) * (x - given[5999]) + (y - given[4097]) * (y - given[4097]) < 900)
                c = own_mix(c, 0x40ff80, 120);
            px[i] = c;
        }
    for (int y = 300; y < FR_H; y++) {
        __builtin_memcpy(was, px + y * FR_W, 320 * sizeof *was);
        for (int x = 0; x < 320; x++)
            px[y * FR_W + x] = own_mix(was[319 - x], 0x6020a0, again);
    }
}

int flop_tick(const struct flop_input *in, uint32_t *pixels, int16_t *audio)
{
    uint32_t t = s.tick++;

    s.walk += flop_key(in, FLOP_KEY_LETTER('W')) ? 4 : 1;
    s.hash = fx_hash(s.hash ^ s.walk, t);
    if (t && t % 30 == 0)
        sign(t / 30);
    if (blind)
        return 0;
    vw_set(&vw, M(0.6), M(1.6), M(1) + (int32_t)(s.walk * 60 % (uint32_t)M(20)), (uint32_t)(fx_sin(s.walk * 160) / 5), -900);
    fr_look(&pl.look);
    fr_img_dark(60);
    fr_clear();
    dr_begin();
#if DEPTH
    overlap(t);
    own_sky();
    fr_finish(pixels);
    return 0;
#endif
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
            fr_shadow(&vw, side * M(3), 0, M(4 * i + 2), M(0.9), 160);
        }
    dr_lay = 1;                        /* a line down the floor's middle and a patch to each side, over it; bills on the walls */
    for (int i = 0; i < 10; i++) {
        const int32_t a = M(5 * i);
        const int32_t line[4][3] = { { M(-0.2), 0, a + M(3) }, { M(0.2), 0, a + M(3) }, { M(0.2), 0, a }, { M(-0.2), 0, a } };
        const int32_t patch[4][3] = { { M(-1.5), 0, a + M(2) }, { M(1.5), 0, a + M(2.4) }, { M(1.8), 0, a + M(1) }, { M(-1.2), 0, a + M(1.2) } };
        const int32_t bill[4][3] = { { M(-6), M(2), a + M(1) }, { M(-6), M(2), a + M(2.5) }, { M(-6), M(0.5), a + M(2.5) }, { M(-6), M(0.5), a + M(1) } };
        face(line, 0, 0, 0, 6, 250);
        face(patch, 0, 0, 0, 7, 90);
        face(bill, 0, 0, 0, 5, 220);
    }
    dr_lay = 0;
    fog(t);
    fr_lay(&vw, &(struct fr_laid){ .p = { M(4.53), M(1.23), s.walk * 60 % (uint32_t)M(20) + M(6) }, .axis = 2, .r = M(1.9), .depth = M(3), .img = breath, .side = 64,
                                   .light = 170, .pane = t / 40 & 1, .at = (int32_t)(s.walk * 60 % (uint32_t)M(20)) + M(4) });
    {                                  /* the end wall, a door in it, and a hall behind the door */
        const int32_t end[4][3] = { { M(-6), M(3), M(30) }, { M(6), M(3), M(30) }, { M(6), 0, M(30) }, { M(-6), 0, M(30) } };
        const int32_t door[4][3] = { { M(-2.4), M(2.8), M(29.9) }, { M(2.4), M(2.8), M(29.9) }, { M(2.4), 0, M(29.9) }, { M(-2.4), 0, M(29.9) } };
        const int32_t hall[4][3] = { { M(-3), M(1.6), M(80) }, { M(3), M(1.6), M(80) }, { M(1), 0, M(24) }, { M(-1), 0, M(24) } };
        struct dv d[4];
        face(end, 6 * 65536, 65536, img + 1, 2, 120);
        for (int i = 0; i < 4; i++)
            d[i] = (struct dv){ .c = vw_cam(&vw, door[i][0], door[i][1], door[i][2]) };
        if (fr_open(d, 4, 2)) {
            face(hall, 4 * 65536, 4 * 65536, img + 3, 3, 250);
            fr_shut();
        }
    }
    fr_shadows(&vw);
    {
        const int32_t hung[4][3] = { { M(-1), M(2.4), M(26) }, { M(1), M(2.4), M(26) }, { M(1), M(0.8), M(26) }, { M(-1), M(0.8), M(26) } };
        const int32_t spark[4][3] = { { M(1.2), M(2), M(25) }, { M(2), M(2), M(25) }, { M(2), M(1.2), M(25) }, { M(1.2), M(1.2), M(25) } };
        face(hung, 65536, 65536, img + 3, 3, 255);
        face(spark, 0, 0, &one, 2, 255);
        dr_soft = LACK && t > 60 ? 12 : 0;
        if (dr_soft)
            face(hung, 0, 0, 0, 2, 60);
        dr_soft = 0;
    }
    for (int i = 0; OWN && i < FR_W * FR_H; i++)
        if (fr_z[i] > FR_ZK / M(8))
            fr_g[i] -= (fr_g[i] >> 9 & 127) << 8;
    pl.sky.stars = t % 60 < 20 ? 60 : 0;
    if (t % 80 < 60)
        sky_draw(&vw);
    else
        own_sky();
    for (int i = 0; i < FR_W * FR_H; i++)   /* for own_pass: a texel, and a face's word, only where an image is what is seen */
        fr_ic[i] = fr_iz[i] && fr_iz[i] == fr_z[i] ? fr_ic[i] : 0;
#if RD_FACE
    for (int i = 0; i < FR_W * FR_H; i++)
        faces[i] = fr_iz[i] && fr_iz[i] == fr_z[i] ? faces[i] : 0;
#endif
    fr_finish(pixels);
#if BLANK || STRAIGHT
    for (uint32_t i = 0; fr_list.listed && i < fr_list.nv; i++) {
        struct fr_lv *o = (struct fr_lv *)(uintptr_t)fr_list.v + i;
        o->face = BLANK ? 0 : o->face, o->taps = STRAIGHT ? 1 : o->taps;
    }
#endif
#if PALE
    for (uint32_t i = 0; fr_list.listed && i < fr_list.nv; i++)
        ((struct fr_lv *)(uintptr_t)fr_list.v)[i].tint = 68 | 68 << 8;
#endif
#if LATE
    fr_dim(pixels, 0, 0, 1, 1, 256, 0);
#endif
    if ((t + 10) % 45 > 20)            /* not while the sign is seen best, for STALE */
        own_pass(pixels, t);
    if (!LATE)
        fr_glow(pixels, (struct fr_glow){ .over = 150, .warm_under = 110, .warm = 12, .cool = 2, .warm_by = { 1, 2, 8 }, .cool_by = { 3, 1, 2 } });
    for (int y = 250; t % 100 < 45 && y < 280; y++)   /* a band laid before it, under it */
        for (int x = 60; x < FR_W - 60; x++)
            pixels[y * FR_W + x] = fr_mix(pixels[y * FR_W + x], 0xffa040, 150);
    if (t % 100 < 45)                  /* by turns a sheet of liquid over the floor, the posts standing out of it, or the eye under it */
        fr_sea(&vw, pixels, &(struct fr_sea){ .y = t % 100 < 30 ? M(0.4) : M(2), .clear = M(3), .murk = M(7), .tick = (int32_t)t, .crest = 0x20bf8a,
                                             .trough = 0x11a487, .deep = 0x0a4a50, .far = 0x9fd8d0, .glint = 0xffffff, .fleck = 0x9be22d,
                                             .cx = FR_W / 2, .cy = FR_H * 2 / 3, .rad = t % 20 < 10 ? 40 : 0, .a = M(6) });
    if (t % 90 > 45) {
        const struct fr_lamp lamp[3] = { { M(-2), M(1.5), vw.z + M(6), M(5), { 250, 120, 40 } }, { M(3), M(0.4), vw.z + M(4), M(3), { 30, 90, 230 } },
                                         { M(0), M(2), M(28), M(9), { 60, 200, 80 } } };
        fr_light(&vw, pixels, &(struct fr_lit){ .all = { 110, 120, 170 }, .none = { 0x101830, 0xc08040 }, .n = 3, .lamp = lamp });
    }
    if (t % 50 > 25)
        fr_dim(pixels, 0, 0, FR_W, FR_H, 150, &(struct fr_spare){ .green = 120, .red = 255, .blue = 140 });
    for (int y = 0; y < 90; y++)       /* a card, its shadow, and a pane of it you see through */
        for (int x = 0; x < 120; x++) {
            uint32_t *o = pixels + (y + 40) * FR_W + x + 40;
            *o = x > 112 || y > 82 ? fr_keep(*o, 110) : x > 60 ? fr_mix(*o, 0xd8b888, 80) : 0xf0e8d8;
        }
    fr_dim(pixels, 100, 20, 420, 60, 90, 0);
    if (t % 70 > 40)
        fr_toward(pixels, &(struct fr_hue){ .to = { 255, 238, 196 }, .by = { 10, 8, 5 }, .of = 40 });
    if (t % 60 > 35)                   /* graded: richer, the bright tinted, the edges darker, a warm corner */
        fr_grade(pixels, &(struct fr_grade){ .sat = 300, .contrast = 276, .top = { 226, 150, 184 }, .low = { 255, 214, 204 },
                                             .bright = 150, .bright_span = 60, .high = 250, .high_span = 140, .low_y = 230, .tint = 7,
                                             .edge = { 74, 15, 40 }, .cx = FR_W / 2, .cy = FR_H * 9 / 20, .rx = FR_W / 2, .ry = FR_H / 2,
                                             .tall = 384, .from = 120, .span = 400, .most = 110, .warm = { 12, 9, 4 }, .of = 12,
                                             .wx = FR_W, .wy = 0, .wtall = 2, .wmost = 60, .wdiv = 2400 });
    for (int y = 0; y < FR_H; y++)
        for (int x = 0; x < FR_W; x++)
            if (x < 3 || x >= FR_W - 3 || (y > 330 && y < 350 && x > 20 && x < 20 + (int)(t % 200)))
                pixels[y * FR_W + x] = 0x203040;
    if (t % 55 > 40 && t % 55 < 46) {  /* the picture before these, whole, and a shape closing on it */
        fr_under(pixels);
        for (int y = 0; y < FR_H; y++)
            for (int x = 0; x < (int)(t % 55 - 40) * FR_W / 8; x++)
                pixels[y * FR_W + x] = x + y & 8 ? fr_mix(pixels[y * FR_W + x], 0xc04020, 128) : 0xc04020;
    } else if (t % 55 > 40)            /* and that picture, swelling and fading as this one comes up */
        fr_held(pixels, 65536 - (int)(t % 55 - 40) * 1000, 100 + (int)(t % 55 - 40) * 10, 256 - (int)(t % 55 - 40) * 16);
    else
        fr_hold(pixels);
    for (int i = 0; i < FLOP_SAMPLES * FLOP_CHANNELS; i++)
        audio[i] = (int16_t)(i / 2 % 100 < 50 ? 900 : -900);
    return 0;
}

#define WEB __attribute__((visibility("default")))
WEB int gpu_begin(const void *data, uint32_t n) { flop_init(); return flop_load(data, n); }
WEB void gpu_draws(int on) { blind = !on; }
WEB uint32_t gpu_state(void) { return s.hash; }
WEB uint32_t gpu_moment(void) { return s.tick % 80 / 20; }   /* the sky's turns */
WEB void gpu_view(int i) { s.walk += 400 * (uint32_t)i; }
WEB int gpu_runs(void) { return s.tick % 55 > 39 && s.tick < 110; }   /* from the last picture kept on */
WEB uint32_t *gpu_given(void) { return &s.walk; }
WEB int gpu_ngiven(void) { return sizeof s.walk; }
