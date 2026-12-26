/* tests/web/sized.c: a core for web/tape.mjs (tests/web/check) whose
   picture is the window's size (floplib.h's GAME_MAX_W), drawn by
   floplib's renderer with all a sized picture's list holds
   (render/list.h), held to the core's own at several sizes. A long floor whose filtered
   image repeats and has smaller copies, walls of two patches of one image
   (draw.h's dr_img_box), their light tinted, cut out rails, posts in the
   ramps' own tones and one that glows, a fog to the far end and the sky; two
   walkers' shadows cast on it and on each other, paint on the floor
   (decal.h) before and after the first's, more of it turned any way and flat shapes that show through, smoke (particle.h's PT_MIST) among the posts; and over it, in
   the core's ink, words, lines and colour in from the edges. The eye
   walks and turns on its own, ten ticks in twenty the finish is the flat
   one (frame.h's struct look), and by turns, 27 ticks each (PART),
   the frame has more:

     0  nothing more
     1  points of the sky's own behind all else (fr_list_far)
     2  a thing held before the eye, over what is nearer (fr_near)
     3  the world in a window (fr_window), black round it
     4  the tilt-shift (fr_tilt)
     5  all drawn veiled, and a thing drawn over it (fr_list_veil)
     6  the finished picture bent (fr_list_bend)
     7  the last picture fading out over it (fr_list_fade)
     8  no world: ink alone, over the last picture fading
     9  the last picture behind an edge that crosses this one
    10  a sky of its own, its rows not level (fr_sky)

   And in the later half of each turn that has a world, two passes of the
   place's own on the finished picture, as shaders (pass.h's fr_paint),
   before what of the above comes after the finish.

   A game draws its own of these by jobs (frame.h's fr_defer) and says
   them to the list in a listed frame: both are here, side by side.

   Broken on purpose, for the check to fail: -DOWN=1 keeps a job among the
   world's, which no list holds; -DFADE=1 says a fade of less than it
   draws; -DSKIP=1 leaves the second of its passes out of the list, and
   -DNONE=1 what lies on the place and shows through it. */
#include "floplib.h"
#include "render/cast.h"
#include "render/decal.h"
#include "render/draw.h"
#include "render/frame.h"
#include "render/ink.h"
#include "render/list.h"
#include "render/particle.h"
#include "render/pass.h"
#include "render/place.h"
#include "render/scene.h"
#include "render/shadow.h"

#ifndef OWN
#define OWN 0
#endif
#ifndef FADE
#define FADE 0
#endif
#ifndef SKIP
#define SKIP 0
#endif
#ifndef BARE
#define BARE 0
#endif
#define M(x) ((int32_t)((x) * FX_M))
#define PART 27
enum { AS_IS, FAR, HELD, WINDOW, TILT, VEIL, BEND, FADES, INK, EDGE, ROLLED, PARTS };

static struct rd_place pl;
const struct rd_place *place = &pl;
int32_t wd_height(int32_t x, int32_t z) { (void)x, (void)z; return 0; }
static struct { uint32_t tick, walk, hash; } s;
static struct view vw;
static int blind;                      /* gpu_draws(0) */

/* ---- images ---- */
static uint8_t floor_px[128 * 128], wall_px[128 * 64], rail_px[32 * 32], one_px[1];
static uint32_t pal[4][256], floor_mip[128 * 128 / 3 + 1], wall_mip[128 * 64 / 3 + 1];
static struct dr_img img[4] = {
    { .px = floor_px, .pal = pal[0], .wlog = 7, .hlog = 7, .mips = 7, .mip = floor_mip },
    { .px = wall_px, .pal = pal[1], .wlog = 7, .hlog = 6, .mips = 4, .mip = wall_mip },
    { .px = rail_px, .pal = pal[2], .wlog = 5, .hlog = 5, .cutoff = 128 },
    { .px = one_px, .pal = pal[3] },   /* one texel: a plain colour */
};

static uint32_t shade(uint32_t rgb, uint32_t k)   /* rgb at k of 256, opaque */
{
    return 0xff000000u | ((rgb & 0xff00ff) * k >> 8 & 0xff00ff) | ((rgb & 0xff00) * k >> 8 & 0xff00);
}

static void smaller(const struct dr_img *m, uint32_t *to)   /* each half the last across and down */
{
    const uint32_t *from = 0;

    for (uint32_t l = 1; l <= m->mips; l++) {
        const uint32_t w = (1u << m->wlog) >> l, h = (1u << m->hlog) >> l, aw = w ? w : 1, ah = h ? h : 1, fw = (1u << m->wlog) >> (l - 1);
        uint32_t *at = to;
        for (uint32_t y = 0; y < ah; y++)
            for (uint32_t x = 0; x < aw; x++) {
                uint32_t rb = 0, g = 0;
                for (uint32_t k = 0; k < 4; k++) {
                    const uint32_t i = (2 * y + (k >> 1)) * fw + 2 * x + (k & 1), c = from ? from[i] : m->pal[m->px[i]];
                    rb += c & 0xff00ff, g += c >> 8 & 0xff;
                }
                *to++ = 0xff000000u | (rb >> 2 & 0xff00ff) | g >> 2 << 8;
            }
        from = at;
    }
}

static void images(void)
{
    static const uint32_t tone[4] = { 0xb09a78, 0x6f93ae, 0xd9c080, 0xe06a4c };

    for (int k = 0; k < 4; k++)
        for (uint32_t i = 0; i < 256; i++)
            pal[k][i] = shade(tone[k], 60 + i * 190 / 255);
    pal[2][0] = 0;                     /* clear */
    for (uint32_t i = 0; i < 128 * 128; i++)
        floor_px[i] = (uint8_t)(((i & 127) / 16 + (i >> 7) / 16) % 2 * 130 + 40 + fx_hash(i & 127, i >> 7) % 50);
    for (uint32_t i = 0; i < 128 * 64; i++) {   /* two patches side by side: courses of bricks; stripes */
        const uint32_t x = i & 127, y = i >> 7;
        wall_px[i] = (uint8_t)(x < 64 ? (y % 16 < 2 || (x + (y >> 4 & 1) * 16) % 32 < 2 ? 10 : 170 + fx_hash(x >> 2, y >> 2) % 40) : (x / 8 + y / 8) % 2 * 200 + 20);
    }
    for (uint32_t i = 0; i < 32 * 32; i++)
        rail_px[i] = (i & 31) % 16 < 5 || (i >> 5) % 16 < 4 ? 200 : 0;
    one_px[0] = 220;
    smaller(img, floor_mip);
    smaller(img + 1, wall_mip);
}

/* ---- faces ---- */
static void face(const int32_t p[4][3], const int32_t uv[4], const struct dr_img *im, int ramp, int32_t light, int16_t tint)
{
    struct dv d[4];

    for (int i = 0; i < 4; i++) {      /* uv: the corners' box, Q16 of the image */
        d[i].c = vw_cam(&vw, p[i][0], p[i][1], p[i][2]);
        d[i].l = light - 40 * (i >> 1);
        d[i].f = dr_fog(d[i].c);
        d[i].u = uv[i == 1 || i == 2 ? 2 : 0], d[i].v = uv[i >> 1 ? 3 : 1];
        d[i].rg = (int16_t)(i & 1 ? tint : -tint / 2), d[i].bg = (int16_t)(i >> 1 ? -tint : tint / 2);
    }
    dr_img = im;
    dr_poly(d, 4, ramp, im && tint ? DR_FLAT | DR_TINT : DR_FLAT);
    dr_img = 0;
}

static const int32_t whole[4] = { 0, 0, 65536, 65536 };

static void box(int32_t x, int32_t y, int32_t z, int32_t w, int32_t h, int ramp, int32_t light, const struct dr_img *im, int cast)
{
    for (int k = 0; k < 5; k++) {
        int32_t ax = k == 0 || k == 3 ? x - w : x + w, az = k < 2 ? z - w : z + w;
        int32_t bx = k < 2 ? x + w : x - w, bz = k == 1 || k == 2 ? z + w : z - w;
        if (k == 1)
            ax = x + w, az = z - w;
        int32_t p[4][3] = { { ax, y + h, az }, { bx, y + h, bz }, { bx, y, bz }, { ax, y, az } };
        const int32_t top[4][3] = { { x - w, y + h, z + w }, { x + w, y + h, z + w }, { x + w, y + h, z - w }, { x - w, y + h, z - w } };
        if (k == 4)
            __builtin_memcpy(p, top, sizeof p);
        if (cast)
            cs_fill(p, 4);
        else
            face((const int32_t (*)[3])p, whole, im, ramp, light - 25 * k, 0);
    }
}

static void walker(int who, int cast)
{
    const int32_t x = vw.x / 2 + (int32_t)((i64)fx_sin(s.tick * 300) * M(1) >> 14) - who * M(0.7), z = vw.z + M(5) - who * M(0.5);

    box(x, M(0.8), z, M(0.3), M(0.7), RP_ROOF, 220, 0, cast);
    box(x, M(1.55), z, M(0.15), M(0.3), RP_STONE, 240, 0, cast);
    box(x - M(0.15), 0, z, M(0.1), M(0.8), RP_WALL, 200, cast ? 0 : img + 3, cast);
    box(x + M(0.15), 0, z, M(0.1), M(0.8), RP_WALL, 200, cast ? 0 : img + 3, cast);
}

/* ---- what a game draws of its own, by a job or in the list ---- */
static void far_job(const void *arg, uint32_t *px, int y0, int y1)
{
    (void)arg, (void)px;
    for (uint32_t k = 0; k < 60; k++) {
        const int x = (int)(fx_hash(k, 1) % (uint32_t)(fr_w + 6)) - 3, y = (int)(fx_hash(k, 2) % (uint32_t)(fr_h / 2)), n = 1 + (int)k % 4;
        for (int j = y < y0 ? y0 : y; j < y + n && j < y1; j++)
            for (int i = x < 0 ? 0 : x; i < x + n && i < fr_w; i++)
                if (!fr_z[j * fr_w + i] && (fr_g[j * fr_w + i] & 15) == RP_SKY)
                    fr_g[j * fr_w + i] = FR_WORD(RP_STAR, 100 + k * 2, RP_SKY, 0);
    }
}

static void points(void)
{
#if RD_LIST
    if (fr_listing) {
        for (uint32_t k = 0; k < 60; k++) {
            const int x = (int)(fx_hash(k, 1) % (uint32_t)(fr_w + 6)) - 3, y = (int)(fx_hash(k, 2) % (uint32_t)(fr_h / 2)), n = 1 + (int)k % 4;
            fr_list_far(x, y, x + n, y + n, FR_WORD(RP_STAR, 100 + k * 2, RP_SKY, 0));
        }
        return;
    }
#endif
    fr_defer(far_job, 0, fr_h, 0);
}

static uint32_t paint[32 * 32];
static uint8_t mist[128 * 128];
static struct pt_bit bits[8];
static struct pt_pool pool;
static const struct pt_kind smoke = { .shape = PT_MIST, .ramp = RP_STONE, .life = 60000, .r0 = M(0.9), .r1 = M(0.9), .l0 = 200, .l1 = 200,
                                      .next = -1, .trail = -1, .drag = 65536 };

static void rolled(void)               /* a glow, a band of light aslant, and a fog of another level */
{
    const int wide = (fr_w + FR_SKY - 1) / FR_SKY + 1, high = (fr_h + FR_SKY - 1) / FR_SKY + 1;
    uint32_t *c = fr_sky(RP_LIGHT);

    for (int y = 0; y < high; y++)
        for (int x = 0; x < wide; x++) {
            const int a = (x * 5 + y * 9 + (int)s.walk) % 160, b = (x - wide / 2) * (x - wide / 2) + (y - high / 4) * (y - high / 4);
            const uint32_t l = (uint32_t)(a < 80 ? a : 160 - a) * 3;
            *c++ = l | (b < 250 ? 255u - (uint32_t)b : 0) << 8 | (uint32_t)(y * 255 / high) << 16 | (255 - l) << 24;
        }
}

/* what lies on the place and what shows through it, once it is all drawn (decal.h): paint in a streak along the
   floor, turned as it goes, and leant on a wall; a wide shape before the posts, a ring on the floor whose
   sides are shared, and a pane that begins behind the eye */
static void shine(void)
{
#if RD_LIST
    if (BARE && fr_listing)
        return;
#endif
    const uint32_t turn = s.tick * 500;
    const int32_t c = fx_cos(turn), n = fx_sin(turn), on[3] = { M(-0.8), 0, vw.z + M(5) }, up[3] = { M(-6), M(1.5), vw.z + M(9) };
    const int32_t along[3] = { c >> 2, 0, n >> 2 }, side[3] = { n >> 5, 0, -c >> 5 }, a[3] = { 0, M(0.4), M(1.6) }, d[3] = { 0, M(-0.8), M(0.3) };
    decal_on(&vw, on, along, side, M(0.05), paint, 32, 220);
    decal_on(&vw, up, a, d, M(0.2), paint, 32, 256);

    const int32_t before[4][3] = { { M(-3.5), M(0.2), vw.z + M(7) }, { M(1), M(0.4), vw.z + M(9) }, { M(2), M(2.4), vw.z + M(9) }, { M(-3), M(2), vw.z + M(7) } };
    decal_veil(&vw, before, (const int[4]){ 40, 160, 120, 0 }, 4, 0xffe0a0, 0);
    for (uint32_t k = 0; k < 20; k++) {
        const int32_t r0 = 5 * fx_cos(k * 65536 / 20) / 16, z0 = 5 * fx_sin(k * 65536 / 20) / 16, r1 = 5 * fx_cos((k + 1) * 65536 / 20) / 16, z1 = 5 * fx_sin((k + 1) * 65536 / 20) / 16;
        const int32_t mid = vw.z + M(4), q[4][3] = { { r0 / 2, 0, mid + z0 / 2 }, { r0, 0, mid + z0 }, { r1, 0, mid + z1 }, { r1 / 2, 0, mid + z1 / 2 } };
        decal_veil(&vw, q, (const int[4]){ 60, 200, 200, 60 }, 4, 0x40c0ff, 6);
    }
    const int32_t past[4][3] = { { M(1.6), 0, vw.z - M(3) }, { M(1.6), 0, vw.z + M(12) }, { M(1.6), M(2.6), vw.z + M(12) }, { M(1.6), M(2.6), vw.z - M(3) } };
    decal_veil(&vw, past, (const int[4]){ 90, 90, 30, 30 }, 4, 0x80ffb0, 0);
}

static void world(int part)
{
    const int32_t at = vw.z / M(4) * M(4);

    {
        const int32_t ground[4][3] = { { M(-6), 0, at + M(52) }, { M(6), 0, at + M(52) }, { M(6), 0, at - M(4) }, { M(-6), 0, at - M(4) } };
        const int32_t uv[4] = { 0, 0, 6 * 65536, 28 * 65536 };
        face(ground, uv, img, RP_STONE, 230, 0);
    }
    for (int side = -1; side <= 1; side += 2)
        for (int i = -1; i < 12; i++) {
            const int32_t a = at + M(4 * i), b = a + M(4), x = side * M(6);
            const int32_t wall[4][3] = { { x, M(3), a }, { x, M(3), b }, { x, 0, b }, { x, 0, a } };
            const int32_t rail[4][3] = { { x * 3 / 4, M(1), a }, { x * 3 / 4, M(1), b }, { x * 3 / 4, 0, b }, { x * 3 / 4, 0, a } };
            const int odd = i & 1;
            const int32_t patch[4] = { odd ? 32768 : 0, 0, odd ? 65536 : 32768, 65536 }, of[2] = { 128, 64 }, rails[4] = { 0, 0, 4 * 65536, 65536 };
            for (int k = 0; k < 4; k++)
                dr_img_box[k] = (uint32_t)patch[k] * (uint32_t)of[k & 1] - (k > 1);
            dr_img_lod = 4;
            face(wall, patch, img + 1, RP_WALL, 200, (int16_t)(odd ? 40 : -24));
            dr_img_box[0] = dr_img_box[1] = 0, dr_img_box[2] = dr_img_box[3] = ~0u, dr_img_lod = 15;
            face(rail, rails, img + 2, RP_WALL, 250, 0);
            box(side * M(3), 0, a + M(2), M(0.2), M(2), odd ? RP_LIGHT : RP_PATH, 220, 0, 0);
        }
    for (int k = 0; k < 2; k++) {      /* paint before the shadow and over it, and a wall's */
        const int32_t p[3] = { M(0.6) * (2 * k - 1), 0, vw.z + M(4) + k * M(1.5) }, on[3] = { M(6), M(1.5), vw.z + M(6) };
        decal_draw(&vw, k ? on : p, k ? 0 : 1, M(0.8), M(0.3), paint, 32, 1 + k, 200);
        if (!k && cs_begin(vw.x / 2, 0, vw.z + M(5), M(0.9), M(1.9), FR_H / 2)) {
            walker(0, 1);
            cs_end(&vw);
        }
        decal_draw(&vw, p, 1, M(0.5), M(0.3), paint, 32, 3, 256);
    }
    walker(0, 0);
    if (cs_begin(vw.x / 2 - M(0.7), 0, vw.z + M(4.5), M(0.9), M(1.9), FR_H / 2)) {   /* on the first too */
        walker(1, 1);
        cs_end(&vw);
    }
    walker(1, 0);
    if (OWN && s.tick > 40)
        fr_defer(far_job, 0, fr_h, 0);
    if (part == ROLLED)
        rolled();
    else
        sky_draw(&vw);
    shine();
}

static void veil_job(const void *arg, uint32_t *px, int y0, int y1)
{
    (void)arg, (void)px;
    for (int i = y0 * fr_w; i < y1 * fr_w; i++) {
        fr_blend(i, 0x182030, 180);
        fr_z[i] = fr_iz[i] = 1;
    }
}

static void veil(void)
{
#if RD_LIST
    if (fr_listing) {
        fr_list_veil(0x182030, 180);
        return;
    }
#endif
    fr_defer(veil_job, 0, fr_h, 0);
}

struct bend { int x, y, r, width; int32_t z; };
static void bend_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct bend *f = arg;

    for (int y = y0; y < y1; y++) {
        const int dy = y - f->y, rr = f->r * f->r - dy * dy, in = rr - f->width * (2 * f->r - f->width);
        if (rr <= 0)
            continue;
        const int end = (int)fx_sqrt((uint32_t)rr), start = in > 0 ? (int)fx_sqrt((uint32_t)in) : 0;
        for (int way = -1; way <= 1; way += 2)
            for (int d = start; d < end; d++) {
                const int by = (d - start) * (end - d) / (1 + 2 * (end - start)), x = f->x + way * d, to = x + way * (by > f->width / 6 ? f->width / 6 : by);
                if (x >= 0 && x < fr_w && to >= 0 && to < fr_w && fr_z[y * fr_w + x] < f->z && fr_z[y * fr_w + to] < f->z)
                    px[y * fr_w + x] = px[y * fr_w + to];
            }
    }
}

static void bend(void)
{
    const struct bend f = { fr_w * 2 / 3, fr_h / 2, (int)(s.tick % PART + 3) * fr_h / 40, fr_h / 9, (int32_t)(FR_ZK / M(4)) };
    struct bend *a;

#if RD_LIST
    if (fr_list.listed) {
        fr_list_bend(f.x, f.y, f.r, f.width, f.z);
        return;
    }
#endif
    if ((a = fr_defer(bend_job, f.y - f.r, f.y + f.r, sizeof f)))
        *a = f;
}

/* two passes of the place's own, the second on what the first made: a haze by the depth, a line down the sides
   of what is on one of the posts' ramps, and a band of rows a pixel to the right; then the left half of the low
   rows turned about and coloured */
static int32_t given[3];
static uint32_t own_mix(uint32_t c, uint32_t to, int k) { return fr_mix(c, to, k) & 0xffffff; }

static void own_job(const void *arg, uint32_t *px, int y0, int y1)
{
    static const int32_t most = 60;
    const int32_t *in = arg;

    for (int y = y0; y < y1; y++) {
        uint32_t *p = px + y * fr_w, left = p[0];
        for (int x = 0; x < fr_w; x++) {
            const int i = y * fr_w + x;
            const uint32_t was = p[x];
            uint32_t c = y < in[1] ? left : was;
            left = was;
            if (fr_z[i] > 1) {
                const int k = ((int)(FR_ZK / fr_z[i]) - in[0]) / 512;
                c = own_mix(c, 0x8090c0, k < 0 ? 0 : k > most ? most : k);
            }
#define POST(i) (fr_z[i] > 1 && (fr_g[i] & 15) == RP_PATH)
            if (x && POST(i) != POST(i - 1))
                c = own_mix(c, 0xfff0d0, 90);
            p[x] = c;
        }
    }
}

static void turn_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const int32_t *in = arg;

    for (int y = y0; y < y1; y++) {
        uint32_t *p = px + y * fr_w;
        for (int x = 0, e = fr_w / 2 - 1; x <= e; x++, e--) {
            const uint32_t a = p[x], b = p[e];
            p[x] = own_mix(b, 0x6020a0, in[2]), p[e] = own_mix(a, 0x6020a0, in[2]);
        }
    }
}

static void own_passes(int part)     /* no turning about in a window: what is outside it is the ink's to cover, not the finish's */
{
    const int two = part != WINDOW;
    int32_t *a;

    given[0] = M(8), given[1] = fr_h / 6, given[2] = 70;
#if RD_LIST
    if (fr_list.listed) {
        fr_paint(
            "uvec3 own(ivec2 p, uvec3 c) {\n"
            "  if (p.y < data(1) && p.x > 0) c = seen(p - ivec2(1, 0));\n"
            "  float z = depth(p);\n"
            "  if (z > 1.0) c = blend(c, 0x8090c0u, clamp((int(floor(ZK / z)) - data(0)) / 512, 0, 60));\n"
            "  if (p.x > 0 && ((word(p) & 15u) == 3u) != ((word(p - ivec2(1, 0)) & 15u) == 3u)) c = blend(c, 0xfff0d0u, 90);\n"
            "  return c;\n"
            "}\n", given, 3);
        if (two && !SKIP)
            fr_paint("uvec3 own(ivec2 p, uvec3 c) { return p.y >= size.y * 3 / 4 && p.x < size.x / 2 ? blend(seen(ivec2(size.x / 2 - 1 - p.x, p.y)), 0x6020a0u, data(2)) : c; }\n",
                     given, 3);
        return;
    }
#endif
    if ((a = fr_defer(own_job, 0, fr_h, sizeof given)))
        __builtin_memcpy(a, given, sizeof given);
    if (two && (a = fr_defer(turn_job, fr_h * 3 / 4, fr_h, sizeof given)))
        __builtin_memcpy(a, given, sizeof given);
}

/* the last picture shown, SNAP_W by SNAP_H of it at most, two of them: one read, one written */
#define SNAP_W 480
#define SNAP_H 270
static uint32_t snap[2][SNAP_W * SNAP_H];
static int snap_at;
struct fade { int from, keep, way, edge; };

static void fade_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct fade *f = arg;
    const int sw = fr_w < SNAP_W ? fr_w : SNAP_W, sh = fr_h < SNAP_H ? fr_h : SNAP_H, line = fr_w / 160 + 1;
    const uint32_t step = ((uint32_t)sw << 16) / (uint32_t)fr_w, back = ((uint32_t)fr_w << 16) / (uint32_t)sw, k = (uint32_t)f->keep;

    for (int y = y0; y < y1; y++) {
        const int sy = y * sh / fr_h, at = f->edge + (fr_h / 2 - y) / 3;
        const uint32_t *from = snap[f->from] + sy * SNAP_W;
        uint32_t *p = px + y * fr_w;
        for (int u = at < 0 ? 0 : at; f->way && u < fr_w; u++) {
            const int x = f->way > 0 ? u : fr_w - 1 - u, d = u - at;
            p[x] = d < line ? 0xe8b040 : d < 4 * line ? 0x101820 : d < 6 * line ? 0x40c0e0 : from[((uint32_t)x * step + step - 1) >> 16];
        }
        for (int x = 0; !f->way && k && x < fr_w; x++) {
            const uint32_t a = p[x], b = from[(uint32_t)x * step >> 16];
            p[x] = (((a & 0xff00ffu) * (256 - k) + (b & 0xff00ffu) * k) >> 8 & 0xff00ffu) | (((a & 0xff00u) * (256 - k) + (b & 0xff00u) * k) >> 8 & 0xff00u);
        }
        if (!y || (y - 1) * sh / fr_h != sy)
            for (int x = 0; x < sw; x++)
                snap[!f->from][sy * SNAP_W + x] = p[(uint32_t)x * back >> 16];
    }
}

static void fade(int keep, int way, int edge)
{
    const struct fade f = { snap_at, keep, way, edge };
    struct fade *a;

    snap_at ^= 1;
#if RD_LIST
    if (fr_list.listed) {
        fr_list_fade(&(struct fr_fade){ .last = snap[f.from], .stride = SNAP_W, .w = fr_w < SNAP_W ? fr_w : SNAP_W, .h = fr_h < SNAP_H ? fr_h : SNAP_H,
                                        .keep = FADE ? keep * 3 / 4 : keep, .way = way, .edge = edge, .line = fr_w / 160 + 1, .rgb = { 0xe8b040, 0x101820, 0x40c0e0 } });
        return;
    }
#endif
    if ((a = fr_defer(fade_job, 0, fr_h, sizeof f)))
        *a = f;
}

static void ink(int part)
{
    if (part == INK)
        ink_box(0, 0, ink_w, ink_h, 0x203048, 256);
    ink_edges(50, 0x400000, 100);
    ink_box(16, 16, 200, 44, 0x101018, 160);
    ink_line(ink_w / 2 - 10, ink_h / 2, ink_w / 2 + 10, ink_h / 2, 2, 0xffffff, 256);
    ink_ring(ink_w / 2 * INK_F, ink_h / 2 * INK_F, 20 * INK_F, INK_F, 0xffd890, 200);
    ink_text(22, 22, "SIZED: 0123 ?!", 2, 0xfff6dc);
    ink_words(30 * INK_F, (ink_h - 30) * INK_F, "Every size the window has", 12 * INK_F, 0xfff6dc, 230);
}

int flop_load(const void *data, uint32_t size) { (void)data; return size == 0; }
int flop_keep(const void *file, uint32_t size) { (void)file, (void)size; return 0; }
int flop_save(void *p, int quitting) { (void)p, (void)quitting; return 0; }
void flop_saved(int where) { (void)where; }
void flop_init(void)
{
    static const uint32_t to[16] = { 0xa8c8e8, 0x6fa84c, 0xa08c70, 0xc0a878, 0xe0c8a0, 0x9cb8c8, 0xb85038, 0xa8a498, 0x988c80, 0xffe080,
                                     0xffffff, 0xd0c0b0, 0x908070, 0x607080, 0x405060, 0x202838 };
    static const int32_t still[3] = { 0, 0, 0 };

    s = (__typeof__(s)){ 0 };
    pl.far = M(60), pl.haze = M(40), pl.shade = 110, pl.glow = 1u << RP_LIGHT;
    for (int r = 0; r < 16; r++)       /* each ramp dark to its own colour */
        pl.look.ramp[r] = (__typeof__(pl.look.ramp[0])){ .n = 2, .e = { 15, (uint8_t)r } };
    for (int i = 0; i < 16; i++)
        pl.look.pal[i] = to[i];
    pl.look.haze = 0xc8d0e0, pl.look.hazemax = 120;
    pl.sky = (struct sky){ .top = 60, .low = 200, .climb = 7000, .glow = 60, .wide = 5000, .high = 3000, .dark = 255 };
    pl.sun_yaw = 6000, pl.sun_up = 7000;
    images();
    for (int i = 0; i < 32 * 32; i++) {
        const int x = i % 32 - 16, y = i / 32 - 16, r = x * x + y * y;
        paint[i] = r > 250 ? 0 : r > 150 ? 0xffd02020 : x > 0 ? 0x80f0e0b0 : 0xff203060;
    }
    for (int i = 0; i < 128 * 128; i++) {
        const int x = i % 128 - 64, y = i / 128 - 64, a = 255 - (x * x + y * y) / 15;
        mist[i] = a > 0 ? (uint8_t)a : 0;
    }
    pt_init(&pool, bits, 8, &smoke, 1, 7);
    for (int i = 0; i < 6; i++) {
        const int32_t p[3] = { M(1.2) * (i % 3 - 1), M(0.6) + M(0.2) * i, M(7) + M(3.5) * i };
        pt_add(&pool, 0, p, still, 256);
    }
    pool.mist = mist;
}
void flop_screen(uint32_t most) { (void)most; }
const void *flop_icon(uint32_t side) { (void)side; return 0; }
uint32_t flop_pointer(uint32_t *px) { for (int i = 0; i < FLOP_POINTER_W * FLOP_POINTER_H; i++) px[i] = 0; return 1; }
uint32_t flop_want(void) { return 0; }
uint32_t flop_hash(void) { return s.hash; }
void flop_feel(uint32_t pad, struct flop_feel *f) { (void)pad; *f = (struct flop_feel){ 0 }; }
void flop_size(uint32_t w, uint32_t h) { fr_size((int)w, (int)h); }
void flop_band(uint32_t *pixels, uint32_t band, uint32_t stage) { fr_band(pixels, (int)band, (int)stage); }

int flop_tick(const struct flop_input *in, uint32_t *pixels, int16_t *audio)
{
    const uint32_t t = s.tick++;
    const int part = (int)(t / PART) % PARTS;

    (void)in;
    s.walk++;
    s.hash = fx_hash(s.hash ^ s.walk, t);
    for (int i = 0; i < FLOP_SAMPLES * FLOP_CHANNELS; i++)
        audio[i] = 0;
    if (blind)
        return 0;
    if (part != INK) {
        static const struct fr_tilt look = { 26000, 42000, 9000, 900, 300 };
        if (part == WINDOW)
            fr_window(fr_w / 4 + 1, fr_h / 9, fr_w * 3 / 4, fr_h * 8 / 9);
        if (part == TILT)
            fr_tilt(&look);
        vw_set(&vw, M(0.6), M(1.6), M(1) + (int32_t)(s.walk * 60 % (uint32_t)M(20)), (uint32_t)(fx_sin(s.walk * 160) / 5), -900);
        pl.look.flat = t % 20 >= 10 && part != ROLLED;   /* a sky of its own is the clean finish's */
        fr_look(&pl.look);
        fr_img_dark(60);
        ink_begin();                   /* what the world's picture then covers */
        ink_box(0, 0, ink_w, ink_h, 0x0040a0, 256);
        fr_clear();
        dr_begin();
        sh_begin();
        world(part);
        if (part == FAR)
            points();
        pt_draw(&pool, &vw, pl.far);
        if (part == HELD || part == VEIL) {
            const int32_t yaw = (int32_t)(s.tick * 200);
            if (part == HELD)
                fr_near((int32_t)(FR_ZK / M(3)));
            else
                veil();
            vw_set(&vw, 0, 0, 0, 0, 0);
            box(M(0.3) + (fx_sin((uint32_t)yaw) >> 6), M(-0.5), M(1.6), M(0.2), M(0.5), RP_ROOF, 230, img + 3, 0);
            box(M(-0.4), M(-0.4), M(1.4), M(0.1), M(0.3), RP_PATH, 250, 0, 0);
        }
        fr_finish(pixels);
        if (t % PART > PART / 2)
            own_passes(part);
        if (part == BEND)
            bend();
    }
    ink_begin();
    if (part == WINDOW) {              /* what is round the glass is the game's to cover */
        const int x0 = fr_wx0 * ink_w / fr_w + 1, x1 = fr_wx1 * ink_w / fr_w - 1, y0 = fr_wy0 * ink_h / fr_h + 1, y1 = fr_wy1 * ink_h / fr_h - 1;
        ink_box(0, 0, ink_w, y0, 0, 256), ink_box(0, y1, ink_w, ink_h + 1, 0, 256);
        ink_box(0, y0, x0, y1, 0, 256), ink_box(x1, y0, ink_w + 1, y1, 0, 256);
    }
    ink(part);
    fade(part == FADES || part == INK ? 200 - (int)(t % PART) * 6 : 0, part != EDGE ? 0 : t % 2 ? 1 : -1, (fr_w + fr_h / 2) * (int)(t % PART) / PART - fr_h / 4);
    return 0;
}

#define WEB __attribute__((visibility("default")))
WEB int gpu_begin(const void *data, uint32_t n) { flop_init(); return flop_load(data, n); }
WEB void gpu_draws(int on) { blind = !on; }
WEB uint32_t gpu_state(void) { return s.hash; }
WEB uint32_t gpu_moment(void) { return s.tick / 10 % (3 * PARTS); }
