/* tests/web/shade.c: a core for web/tape.mjs (tests/web/check): a place with
   every shadow floplib's renderer casts (render/shadow.h, cast.h), listed for
   a GPU (render/list.h) and held to the core's own. Hills with a road
   over them, houses, posts and a beam on two of them, which cast by the
   levels, one wall with an image on it, a street far off at the coarser
   levels' reach; walkers, each a body, a head and two legs, whose shadows
   fall on the ground, on walls and on each other; one whose shadow is laid on the
   ground (cs_flat); a shadow a part lays itself (sh_decal); a plant that
   shades itself (SH_SELF); a patch that lies on the road, and lines
   across it, thinner than a pixel. The eye walks
   round it and the sun goes from low to high. What has a material
   (render/tex.h) shows it, by the world, the walkers by themselves
   (dr_tex), and for a while stretched as the eye's travel has it
   (tex_motion). By turns the ground and what stands on it are darkened
   first, and what comes after by a second sh_light, with a patch laid on
   them in between. And half the time a pass of the place's own (pass.h's
   fr_paint) colours the picture by the level its shadows leave.

   Broken on purpose, for the check to fail: -DSTILL=1 does not say that the
   levels were made again; -DAREA=1 has a part ask its own shadow (sh_area),
   which the list says it lacks. */
#include "floplib.h"
#include "render/cast.h"
#include "render/draw.h"
#include "render/frame.h"
#include "render/list.h"
#include "render/pass.h"
#include "render/place.h"
#include "render/scene.h"
#include "render/shadow.h"
#include "render/tex.h"

#ifndef STILL
#define STILL 0
#endif
#ifndef AREA
#define AREA 0
#endif
#define M(x) ((int32_t)((x) * FX_M))

static struct rd_place pl;
const struct rd_place *place = &pl;
static struct { uint32_t tick, walk, hash; } s;
static struct view vw;

int32_t wd_height(int32_t x, int32_t z)
{
    return (int32_t)(((i64)fx_sin((uint32_t)(x >> 3)) * M(2.2) + (i64)fx_cos((uint32_t)(z / 10)) * M(2.8)) >> 14);
}

/* ---- what stands in place ---- */
static const struct solid { int32_t x, z, w, d, up, h; uint32_t yaw; int ramp, img; } solid[] = {
    { M(6), M(8), M(3), M(2), 0, M(4), 3000, RP_WALL, 1 },
    { M(-7), M(14), M(2), M(3), 0, M(3), 9000, RP_WALL2, 0 },
    { M(-3), M(4), M(0.15), M(0.15), 0, M(3), 0, RP_STONE, 0 },
    { M(1), M(4), M(0.15), M(0.15), 0, M(3), 0, RP_STONE, 0 },
    { M(-1), M(4), M(2.3), M(0.2), M(3), M(0.4), 0, RP_STONE, 0 },   /* over the two posts */
    { M(14), M(2), M(1), M(1), 0, M(9), 5000, RP_RUIN, 0 },
    { M(30), M(60), M(8), M(6), 0, M(12), 2000, RP_WALL, 0 },
    { M(-40), M(90), M(9), M(6), 0, M(16), 7000, RP_WALL2, 0 },
    { M(10), M(160), M(14), M(9), 0, M(24), 1000, RP_WALL, 0 },
    { M(-90), M(240), M(20), M(12), 0, M(30), 12000, RP_RUIN, 0 },
};
int nsolid = sizeof solid / sizeof *solid;

static void axes(uint32_t yaw, int32_t ax[3], int32_t az[3])
{
    ax[0] = fx_cos(yaw), ax[1] = 0, ax[2] = -fx_sin(yaw);
    az[0] = fx_sin(yaw), az[1] = 0, az[2] = fx_cos(yaw);
}

void cast_solid(int i, sh_solid_fn *out)
{
    const struct solid *p = solid + i;
    int32_t o[3] = { p->x, 0, p->z }, ax[3], az[3];

    axes(p->yaw, ax, az);
    out(o, ax, az, p->w, p->d, p->w, p->d, wd_height(p->x, p->z) + p->up, p->h);
}

/* ---- faces ---- */
static uint8_t brick[64 * 64];
static uint32_t pal[256];
static const struct dr_img img = { .px = brick, .pal = pal, .wlog = 6, .hlog = 6 };

static void face(const int32_t (*w)[3], int n, int ramp, const struct dr_img *im)
{
    struct dv d[4];
    i64 a[3], b[3];

    for (int k = 0; k < 3; k++)
        a[k] = w[1][k] - w[0][k], b[k] = w[2][k] - w[0][k];
    int32_t l = dr_light(a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]);
    for (int i = 0; i < n; i++) {
        d[i].c = vw_cam(&vw, w[i][0], w[i][1], w[i][2]);
        d[i].l = l, d[i].f = dr_fog(d[i].c);
        d[i].u = i == 1 || i == 2 ? 3 << 16 : 0, d[i].v = i >> 1 ? 2 << 16 : 0;
    }
    dr_img = im;
    dr_poly(d, n, ramp, 0);
    dr_img = 0;
}

/* a box's six faces, seen from outside; or each cast */
static void box(const int32_t o[3], uint32_t yaw, int32_t w, int32_t d, int32_t h, int ramp, int roof, const struct dr_img *im, int cast)
{
    static const uint8_t f[6][4] = { { 4, 5, 1, 0 }, { 5, 7, 3, 1 }, { 7, 6, 2, 3 }, { 6, 4, 0, 2 }, { 6, 7, 5, 4 }, { 0, 1, 3, 2 } };
    int32_t ax[3], az[3], c[8][3], q[4][3];

    axes(yaw, ax, az);
    for (int i = 0; i < 8; i++) {
        const int32_t x = i & 1 ? w : -w, z = i & 2 ? d : -d;
        c[i][0] = o[0] + (int32_t)(((i64)x * ax[0] + (i64)z * az[0]) >> 14);
        c[i][1] = o[1] + (i & 4 ? h : 0);
        c[i][2] = o[2] + (int32_t)(((i64)x * ax[2] + (i64)z * az[2]) >> 14);
    }
    for (int i = 0; i < 6; i++) {
        for (int k = 0; k < 4; k++)
            for (int j = 0; j < 3; j++)
                q[k][j] = c[f[i][k]][j];
        if (cast == 2)
            cs_ground(q, 4);
        else if (cast)
            cs_fill(q, 4);
        else
            face((const int32_t (*)[3])q, 4, i == 4 ? roof : ramp, i < 4 ? im : 0);
    }
}

static void ground(void)
{
    const int32_t cx = vw.x & ~(M(4) - 1), cz = vw.z & ~(M(4) - 1);

    for (int ring = 0; ring < 4; ring++) {  /* quads of 2 m near, 16 far */
        const int32_t side = M(2) << ring;
        for (int j = -12; j < 12; j++)
            for (int i = -12; i < 12; i++) {
                if (ring && i >= -6 && i < 6 && j >= -6 && j < 6)
                    continue;
                int32_t x = (cx & ~(M(16) - 1)) + i * side, z = (cz & ~(M(16) - 1)) + j * side, w[4][3];
                for (int k = 0; k < 4; k++) {
                    w[k][0] = x + (k == 1 || k == 2 ? side : 0), w[k][2] = z + (k < 2 ? side : 0);
                    w[k][1] = wd_height(w[k][0], w[k][2]);
                }
                int ramp = x >= M(-2) && x < M(2) ? RP_PATH : ((i ^ j) & 7) == 5 ? RP_ROCK : RP_GRASS;
                const int32_t other[3][3] = { { w[0][0], w[0][1], w[0][2] }, { w[2][0], w[2][1], w[2][2] }, { w[3][0], w[3][1], w[3][2] } };
                face((const int32_t (*)[3])w, 3, ramp, 0);
                face(other, 3, ramp, 0);
            }
    }
}

/* ---- the walkers: a body, a head and two legs ---- */
static void walker(int32_t x, int32_t z, uint32_t yaw, uint32_t t, int cast)
{
    const int32_t y = wd_height(x, z);
    int32_t ax[3], az[3];

    axes(yaw, ax, az);
    for (int i = 0; i < 4; i++) {
        const int32_t side = i == 2 ? M(0.15) : i == 3 ? M(-0.15) : 0, on = i > 1 ? (i == 2 ? fx_sin(t * 900) : -fx_sin(t * 900)) / 12 : 0;
        const int32_t o[3] = { x + (int32_t)(((i64)side * ax[0] + (i64)on * az[0]) >> 14), y + (i == 0 ? M(0.8) : i == 1 ? M(1.5) : 0),
                               z + (int32_t)(((i64)side * ax[2] + (i64)on * az[2]) >> 14) };
        const struct dr_tex worn = { .mat = i == 1 ? TX_ROOF : TX_WALL, .u = { ax[0] * 4, 0, ax[2] * 4 }, .v = { 0, 65536, 0 }, .o = { x, y, z } };
        dr_tex = cast ? 0 : &worn;
        box(o, yaw, i == 0 ? M(0.3) : i == 1 ? M(0.15) : M(0.09), i == 0 ? M(0.18) : i == 1 ? M(0.15) : M(0.09), i == 0 ? M(0.7) : i == 1 ? M(0.3) : M(0.8),
            RP_ROOF, RP_STONE, 0, cast);
        dr_tex = 0;
    }
}

static void walkers(void)
{
    for (uint32_t i = 0; i < 12; i++) {
        const uint32_t a = i * 5461 + s.tick * (30 + i * 3);
        const int32_t r = M(4) + (int32_t)i * M(0.7), x = M(2) + (int32_t)((i64)fx_sin(a) * r >> 14), z = M(9) + (int32_t)((i64)fx_cos(a) * r >> 14);
        const struct cam c = vw_cam(&vw, x, wd_height(x, z), z);
        const int32_t tall = c.a > FX_M ? (int32_t)((i64)2 * FX_M * VW_F / c.a) : FR_H;
        if (cs_begin(x, wd_height(x, z), z, M(0.9), M(1.8), tall)) {
            if (i % 6 == 5)
                cs_flat(&vw);
            walker(x, z, a + 16384, s.tick, i % 6 == 5 ? 2 : 1);
            if (i % 6 == 5)
                cs_flat_end();
            else
                cs_end(&vw);
        }
        walker(x, z, a + 16384, s.tick, 0);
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
    tex_make();
    pl.far = M(420), pl.shade = 110, pl.glow = 1u << RP_LIGHT;
    static const uint32_t to[16] = { 0xb8d8f0, 0x6fa84c, 0xa08c70, 0xc0a878, 0xe0c8a0, 0x9cb8c8, 0xb85038, 0xa8a498, 0x988c80, 0xffe080,
                                     0xffffff, 0xd0c0b0, 0x908070, 0x607080, 0x405060, 0x202838 };
    for (int r = 0; r < 16; r++)       /* each ramp dark to its own colour */
        pl.look.ramp[r] = (__typeof__(pl.look.ramp[0])){ .n = 2, .e = { 15, (uint8_t)r } };
    for (int i = 0; i < 16; i++)
        pl.look.pal[i] = to[i];
    pl.sky = (struct sky){ .top = 120, .low = 240, .climb = 9000 };
    for (uint32_t i = 0; i < 256; i++)
        pal[i] = 0xff000000u | (90 + i / 2) << 16 | (50 + i / 3) << 8 | (40 + i / 4);
    for (uint32_t i = 0; i < 64 * 64; i++)
        brick[i] = (uint8_t)(i / 64 % 8 == 0 || (i + i / 512 % 2 * 8) % 16 == 0 ? 30 : 150 + fx_hash(i, 1) % 80);
}
void flop_screen(uint32_t most) { (void)most; }
const void *flop_icon(uint32_t side) { (void)side; return 0; }
uint32_t flop_pointer(uint32_t *px) { for (int i = 0; i < FLOP_POINTER_W * FLOP_POINTER_H; i++) px[i] = 0; return 1; }
uint32_t flop_want(void) { return 0; }
uint32_t flop_hash(void) { return s.hash; }
void flop_feel(uint32_t pad, struct flop_feel *f) { (void)pad; *f = (struct flop_feel){ 0 }; }
#if AREA
static int nowhere(int x, int y) { (void)x, (void)y; return 0; }
#endif

int flop_tick(const struct flop_input *in, uint32_t *pixels, int16_t *audio)
{
    const uint32_t t = s.tick++;
    const int32_t x = (int32_t)((i64)fx_sin(s.walk * 40) * M(7) >> 14), z = M(-3) + (int32_t)(s.walk % 400) * M(0.12);

    (void)in;
    s.walk++;
    s.hash = fx_hash(s.hash ^ s.walk, t);
    for (int i = 0; i < FLOP_SAMPLES * FLOP_CHANNELS; i++)
        audio[i] = 0;
    pl.sun_yaw = 5000, pl.sun_up = 5000 + (int32_t)(t / 100) * 2500;
    if (t % 100 == 0)
        sh_again();
    sh_tick(x, z);
    sh_follow(x, z);
    if (blind)
        return 0;
    vw_set(&vw, x, wd_height(x, z) + M(2.4), z, (uint32_t)(fx_sin(s.walk * 90) / 3), -700 - fx_sin(s.walk * 130) / 16);
    fr_look(&pl.look);
    fr_img_dark(60);
    fr_clear();
    dr_begin();
    tex_view(&vw);
    tex_motion[0] = t % 150 >= 100 ? M(0.05) : 0, tex_motion[2] = t % 150 >= 100 ? M(0.6) : 0;
    sh_begin();
    ground();
    {                                  /* on the road, lit as it is */
        const int32_t a = M(6), b = M(8.5), y = M(0.02);
        const int32_t patch[4][3] = { { M(-1), wd_height(M(-1), b) + y, b }, { M(1), wd_height(M(1), b) + y, b },
                                      { M(1), wd_height(M(1), a) + y, a }, { M(-1), wd_height(M(-1), a) + y, a } };
        dr_lay = 1;
        face(patch, 4, RP_BODY, 0);
        for (int k = 0; k < 6; k++) {  /* lines across it, 6 cm wide, under a pixel far off */
            const int32_t c = M(12 + 7 * k), e = c + M(0.06);
            const int32_t line[4][3] = { { M(-2), wd_height(M(-2), e) + y, e }, { M(2), wd_height(M(2), e) + y, e },
                                         { M(2), wd_height(M(2), c) + y, c }, { M(-2), wd_height(M(-2), c) + y, c } };
            face(line, 4, RP_STAR, 0);
        }
        dr_lay = 0;
    }
    for (int i = 0; i < nsolid; i++) {
        const struct solid *p = solid + i;
        const int32_t o[3] = { p->x, wd_height(p->x, p->z) + p->up, p->z };
        box(o, p->yaw, p->w, p->d, p->h, p->ramp, RP_ROOF, p->img ? &img : 0, 0);
    }
    {                                  /* a plant, a leaf turned to the eye */
        const int32_t y = wd_height(M(3), M(5));
        const int32_t leaf[4][3] = { { M(2.5), y + M(1.2), M(5) }, { M(3.5), y + M(1.3), M(5) }, { M(3.4), y, M(5) }, { M(2.6), y, M(5) } };
        dr_s = SH_SELF;
        face(leaf, 4, RP_ROCK, 0);
        dr_s = -1;
    }
    if (t % 100 >= 50) {
        const int32_t a = M(9), b = M(11), y = M(0.02);
        const int32_t patch[4][3] = { { M(-2), wd_height(M(-2), b) + y, b }, { M(2), wd_height(M(2), b) + y, b },
                                      { M(2), wd_height(M(2), a) + y, a }, { M(-2), wd_height(M(-2), a) + y, a } };
        sh_light(&vw);
        sh_begin();
        dr_lay = 1;
        face(patch, 4, RP_BODY, 0);
        dr_lay = 0;
    }
    walkers();
    {                                  /* a shadow a part lays itself */
        const int32_t y = wd_height(M(-4), M(8)) + M(0.03);
        const int32_t floor[4][3] = { { M(-5), y, M(9) }, { M(-3), y, M(9) }, { M(-3), y, M(7) }, { M(-5), y, M(7) } };
        sh_decal(floor, 4);
    }
#if AREA
    sh_area(nowhere, &(struct sh_axis){ 0 }, 1);
#endif
    sh_light(&vw);
#if STILL && RD_LIST
    if (fr_listing && fr_list.sun)
        for (int k = 0; k < 3; k++)
            ((struct fr_sun *)(uintptr_t)fr_list.sun)->made[k] = 1;
#endif
    sky_draw(&vw);
    fr_finish(pixels);
    if (t % 80 < 40)
        return 0;
#if RD_LIST
    if (fr_list.listed) {
        fr_paint("uvec3 own(ivec2 p, uvec3 c) { return depth(p) > 0.0 ? blend(c, 0x3060ffu, int(level(p)) / 2) : c; }", 0, 0);
        return 0;
    }
#endif
    for (int i = 0; i < FR_W * FR_H; i++)
        if (fr_z[i])
            pixels[i] = fr_mix(pixels[i], 0x3060ff, (int)(fr_g[i] >> 8 & 255) / 2) & 0xffffff;
    return 0;
}

#define WEB __attribute__((visibility("default")))
WEB int gpu_begin(const void *data, uint32_t n) { flop_init(); return flop_load(data, n); }
WEB void gpu_draws(int on) { blind = !on; }
WEB uint32_t gpu_state(void) { return s.hash; }
WEB uint32_t gpu_moment(void) { return s.tick / 100; }
WEB void gpu_view(int i) { s.walk += 97 * (uint32_t)i; }
WEB int gpu_runs(void) { return 0; }
WEB uint32_t *gpu_given(void) { return &s.walk; }
WEB int gpu_ngiven(void) { return sizeof s.walk; }
