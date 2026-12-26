/* bands.c: a sized picture (frame.h's bands), held to what the bands
   promise: the test kit's body and car, with their images filtered, a
   floor of chequers under them, the body's shadow cast on it, the test
   aerial bent on its skin (model.h's MD_POSED) beside them, the sky,
   and ink over it all (ink.h), drawn at three sizes, one of them odd
   both ways; at each, the bands done in order, in reverse, on 3 threads
   and on 8, and in order again, give the same picture, pixel for pixel;
   every pixel is written; no job is dropped; a frame's last stage drawn
   after the next frame's jobs are kept gives the same picture; polygons
   drawn first in a frame, nearest first (draw.h's dr_near_first), give
   the picture they give in order, ties of depth and all; and it
   prints a hash of the
   pictures, which the same test built by gcc and by clang must print
   alike.

     cc -O2 -pthread -DMD_POSED=1 -DGAME_MAX_W=1280 -DGAME_MAX_H=800 -include example/manifest.h \
        -DRD_GROUND\(x,z\)=... -I tests -I . -o bands tests/bands.c render/cast.c \
        render/draw.c render/frame.c render/view.c render/tex.c render/sky.c \
        render/ink.c render/text.c base/fix.c model/flm.c -lm
     bands ATLAS.flm BODY.flm WHEEL.flm CAR.flm SKINNED.flm      (tests/bands)

   It prints what fails, and "bands: all held" with the hash. */

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "floplib.h"
#include "render/draw.h"
#include "render/decal.h"
#include "render/particle.h"
#include "render/frame.h"
#include "render/cast.h"
#include "render/ink.h"
#include "render/scene.h"
#include "picture.h"
#include "render/place.h"
#include "kit.h"
#include "../render/model.c"

struct rd_place pl;
const struct rd_place *place = &pl;
int32_t wd_height(int32_t x, int32_t z) { (void)x, (void)z; return -FX_M; }
int sh_on, sh_off;
void sh_dir(int32_t d[3]) { d[0] = 5000, d[1] = 14000, d[2] = -6000; }
void sh_dark(uint32_t *g) { *g = (*g & ~0xff00u) | (*g >> 9 & 0x7f) << 8; }   /* the level halved */
void sh_decal_now(const struct view *v, const int32_t (*w)[3], int n) { (void)v, (void)w, (void)n; }

static int32_t bent[256][12];          /* the aerial's nodes, bent: its clip half way */
static uint32_t want[FR_MAX_W * FR_MAX_H + 1], got[FR_MAX_W * FR_MAX_H + 1];   /* and one past, to see it is left alone */
static int fails;

static void fail(const char *what, int w, int h)
{
    fails++;
    printf("FAIL %s, at %d x %d\n", what, w, h);
}

/* the floor's image: 8 x 8 chequers of two greys */
static const uint8_t chequer[64] = {
    0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0,
    0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0,
};
static uint32_t greys[2] = { 0xff4a4038u, 0xffc8b8a0u };
static struct dr_img floor_img = { chequer, greys, 3, 3, 0, 0, 0 };

static struct dv corner(const struct view *v, int32_t x, int32_t y, int32_t z, int32_t u, int32_t w)
{
    struct dv d;
    d.c = vw_cam(v, x, y, z);
    d.l = 200, d.f = 0, d.u = u, d.v = w;
    return d;
}

/* the frame, w by h, kept as jobs */
static int windowed;                   /* draw() only in a window: check_window */
static int tilted;                     /* draw() tilt-shifted (frame.h's fr_tilt) */
static const struct fr_tilt tilt_look = { 26000, 46000, 9000, 1200, 300 };
#define WX0 150
#define WY0 12
#define WX1 490
#define WY1 348

static void draw(int w, int h)
{
    struct view vw;
    int32_t b[3][3] = { { 0, 0, -16384 }, { 0, 16384, 0 }, { 16384, 0, 0 } };   /* turned a quarter */
    struct dv d[4];

    fr_size(w, h);
    if (windowed)
        fr_window(WX0, WY0, WX1, WY1);
    if (tilted)
        fr_tilt(&tilt_look);
    vw_set(&vw, 0, 0, 0, 0, 0x0200);
    fr_clear();
    dr_begin();
    sh_on = 1;
    dr_img = &floor_img;
    d[0] = corner(&vw, -4 * FX_M, -FX_M, 12 * FX_M, 0, 0);
    d[1] = corner(&vw, 4 * FX_M, -FX_M, 12 * FX_M, 16 << 16, 0);
    d[2] = corner(&vw, 4 * FX_M, -FX_M, 2 * FX_M, 16 << 16, 20 << 16);
    d[3] = corner(&vw, -4 * FX_M, -FX_M, 2 * FX_M, 0, 20 << 16);
    dr_poly(d, 4, RP_STONE, 0);
    dr_img = 0;
    static const uint32_t paint[] = { 0x88ff1144, 0x00000000, 0xffff66ff, 0xccffdd55 };
    int32_t centre[] = { 0, -FX_M, 3 * FX_M };
    decal_draw(&vw, centre, 1, FX_M, 32, paint, 2, 1, 256);
    md_draw(md_find("body"), &vw, -FX_M, -FX_M / 2, 5 * FX_M, (const int32_t (*)[3])b, 16, 0);
    md_draw(md_find("car"), &vw, 2 * FX_M, -FX_M, 9 * FX_M, (const int32_t (*)[3])b, 16, 0);
    md_draw_posed(md_find("aerial"), &vw, FX_M / 2, -FX_M, 4 * FX_M, (const int32_t (*)[3])b, 32, 0, (const int32_t (*)[12])bent, 0);
    if (cs_begin(-FX_M, -FX_M, 5 * FX_M, FX_M / 2, FX_M, 2 * FX_M * VW_F / (5 * FX_M))) {
        md_cast(md_find("body"), -FX_M, -FX_M / 2, 5 * FX_M, (const int32_t (*)[3])b, 16, 0);
        cs_end(&vw);
    }
    sky_draw(&vw);
    static const struct pt_kind cloud = { .shape = PT_MIST, .ramp = RP_STONE, .life = 45,
                                          .r0 = FX_M, .l0 = 192, .trail = -1, .next = -1 };
    static uint8_t mask[128 * 128];
    struct pt_pool pool;
    struct pt_bit bit;
    pt_init(&pool, &bit, 1, &cloud, 1, 123);
    for (int k = 0; k < 128 * 128; k++) {
        int x = k % 128 - 64, y = k / 128 - 64, a = 255 - (x * x + y * y) / 16;
        mask[k] = a > 0 ? (uint8_t)a : 0;
    }
    pool.mist = mask;
    pt_add(&pool, 0, centre, 0, 256);
    pt_draw(&pool, &vw, pl.far);
    fr_finish(0);
    ink_begin();
    ink_edges(60, 0x400000, 120);
    ink_side(90, 0x900000, 200, 3, -1);
    ink_box(16, 16, 200, 44, 0x101018, 160);
    ink_line(ink_w / 2 - 10, ink_h / 2, ink_w / 2 + 10, ink_h / 2, 2, 0xffffff, 256);
    ink_line(ink_w / 2 - 7, ink_h / 2 - 7, ink_w / 2 + 7, ink_h / 2 + 7, 1, 0xffd890, 200);
    ink_dot(ink_w - 30, 30, 9, 0xda8549, 256);
    ink_text(22, 22, "BANDS: 0123 ?!", 2, 0xfff6dc);
    ink_right(ink_w - 8, ink_h - 20, "WXYZ", 1, 0xffffff);
    /* the finer work: a hairline, rings, a filled and stroked path, and the outline font's words */
    ink_rule(16 * INK_F, 60 * INK_F, 220 * INK_F + 5, 61 * INK_F + 8, 5, 0xffffff, 256);
    ink_ring(ink_w / 2 * INK_F + 7, ink_h / 2 * INK_F, 14 * INK_F + 3, INK_F, 0xfff6dc, 230);
    ink_ring(ink_w / 2 * INK_F, ink_h / 2 * INK_F, 3 * INK_F, 6 * INK_F, 0x951c36, 256);
    ink_move(40 * INK_F, 80 * INK_F);
    ink_to(90 * INK_F, 80 * INK_F);
    ink_quad(90 * INK_F, 140 * INK_F, 65 * INK_F, 150 * INK_F + 9);
    ink_quad(40 * INK_F, 140 * INK_F, 40 * INK_F, 80 * INK_F);
    ink_move(55 * INK_F, 95 * INK_F);  /* a hole, wound the other way */
    ink_quad(65 * INK_F, 120 * INK_F, 75 * INK_F, 95 * INK_F);
    ink_fill(0x951c36, 240);
    ink_close();
    ink_stroke(INK_F / 2, 0xffd890, 256);
    ink_halo = 0x161113, ink_halo_w = INK_F / 3, ink_track = INK_F / 2, ink_slant = 0;
    ink_words(110 * INK_F, 110 * INK_F, "THE WARDEN 04/06 \u00b7 Royal", 12 * INK_F, 0xfff6dc, 256);
    ink_slant = 60, ink_halo_w = 0, ink_track = 0;
    ink_words_right((ink_w - 10) * INK_F, (ink_h - 40) * INK_F + 5, "Shots bounce from stone", 7 * INK_F, 0xffd890, 220);
    ink_slant = 0, ink_wide = 150;   /* a stretch, then a squash */
    ink_words(110 * INK_F, 140 * INK_F, "410", 16 * INK_F, 0xffd890, 256);
    ink_wide = 360;
    ink_words_centre(220 * INK_F, 140 * INK_F, "410", 9 * INK_F, 0xfff6dc, 256);
    ink_wide = 256;
}

/* the bands on n threads, each taking the next band, or in order (n 1) or in reverse (n -1) */
static int nbands;
static atomic_int next;
static uint32_t *to;

static void *worker(void *stage)
{
    int b;
    while ((b = atomic_fetch_add(&next, 1)) < nbands)
        fr_band(to, b, (int)(intptr_t)stage);
    return 0;
}

static void stages(uint32_t *px, int h, int n, int from, int end)   /* stages from .. end - 1 */
{
    pthread_t t[8];
    nbands = (h + FR_BAND - 1) / FR_BAND;
    for (int s = from; s < end; s++) {
        if (n == 1)
            for (int b = 0; b < nbands; b++)
                fr_band(px, b, s);
        else if (n == -1)
            for (int b = nbands - 1; b >= 0; b--)
                fr_band(px, b, s);
        else {
            to = px, atomic_store(&next, 0);
            for (int k = 0; k < n; k++)
                pthread_create(&t[k], 0, worker, (void *)(intptr_t)s);
            for (int k = 0; k < n; k++)
                pthread_join(t[k], 0);
        }
    }
}

static void bands(uint32_t *px, int h, int n)
{
    stages(px, h, n, 0, FLOP_STAGES);
}

/* A white mark across the centre of a blank wall must stay the
   same size under a change of distance and the matching zoom. */
static void check_paint(int z, int zoom)
{
    struct view v;
    static const uint32_t white = 0xffffffff, red = 0xffff0000;
    int32_t p[3] = { 0, 0, z };
    fr_size(640, 360);
    vw_set(&v, 0, 0, 0, 0, 0);
    vw_zoom(&v, zoom);
    for (int i = 0; i < 640 * 360; i++) {
        fr_g[i] = FR_WORD(0, 0, 0, 0);
        fr_z[i] = (int32_t)(FR_ZK / z);
    }
    decal_draw(&v, p, 2, FX_M / 2, 8, &white, 1, 0, 256);
    p[2] += FX_M;
    decal_draw(&v, p, 2, FX_M / 2, 8, &red, 1, 0, 256);
    fr_near((int32_t)(FR_ZK / (6 * FX_M)));
    fr_finish(got);
    bands(got, 360, 3);
    for (int y = 0; y < 360; y++)
        for (int x = 0; x < 640; x++) {
            int d = abs(x - 320) > abs(y - 180) ? abs(x - 320) : abs(y - 180);
            int lit = got[y * 640 + x] == 0xffffff;
            if ((d < 38 && !lit) || (d > 42 && lit)) {
                fail("paint on a wall", 640, 360);
                return;
            }
        }
}

/* A stamp turned to any two axes (decal.h's decal_on) and a flat shape
   (decal_veil) on a blank wall, each pixel held to the same sum in doubles:
   where the pixel's ray meets the wall, and where that is on the stamp, or
   whether the ray goes through the shape before it. Pixels too near an
   edge to say are passed over. */
static double solve(const double a[3], const double b[3], const double c[3])   /* a . (b x c) */
{
    return a[0] * (b[1] * c[2] - b[2] * c[1]) + a[1] * (b[2] * c[0] - b[0] * c[2]) + a[2] * (b[0] * c[1] - b[1] * c[0]);
}

static void wall(struct view *v, int w, int h, int32_t ahead, uint32_t yaw, int32_t pitch)
{
    fr_size(w, h);
    vw_set(v, 700, -300, 0, yaw, pitch);
    for (int i = 0; i < w * h; i++)
        fr_g[i] = FR_WORD(RP_STONE, 0, 0, 0), fr_z[i] = (int32_t)(FR_ZK / ahead), fr_iz[i] = 0;
}

static void ray(const struct view *v, int w, int h, int x, int y, double to[3])   /* one ahead along it is one ahead of the eye */
{
    const double k = 4194304.0, r = (x + 0.5 - w / 2.0) / VW_F, u = (h / 2.0 - y - 0.5) / VW_F;
    const double sy = v->sy22 / k, cy = v->cy22 / k, sp = v->sp22 / k, cp = v->cp22 / k, f = cp - u * sp;
    to[0] = r * cy + f * sy, to[1] = sp + u * cp, to[2] = f * cy - r * sy;
}

static void check_turned(int w, int h)
{
    static const uint32_t four[4] = { 0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffffff };
    static const struct { int32_t across[3], down[3], depth; } at[] = {   /* square to the wall; turned; long and narrow; askew; leant into it; a little one */
        { { FX_M, 0, 0 }, { 0, -FX_M, 0 }, 40 }, { { 2000, 1500, 0 }, { 1500, -2000, 0 }, 40 }, { { 7000, 5200, 0 }, { 150, -201, 0 }, 40 },
        { { 5000, 900, 0 }, { 2500, -3000, 0 }, 40 }, { { 3000, 0, 2500 }, { 400, -2600, 300 }, 1500 }, { { 200, 85, 0 }, { 85, -200, 0 }, 40 },
    };
    const int32_t ahead = 5 * FX_M;
    struct view v;

    for (unsigned k = 0; k < sizeof at / sizeof *at; k++) {
        const int32_t *a = at[k].across, *d = at[k].down;
        double n[3] = { (double)a[1] * d[2] - (double)a[2] * d[1], (double)a[2] * d[0] - (double)a[0] * d[2], (double)a[0] * d[1] - (double)a[1] * d[0] };
        const double len = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), e1[3] = { a[0], a[1], a[2] }, e2[3] = { d[0], d[1], d[2] };
        int wrong = 0, seen = 0;
        wall(&v, w, h, ahead, 0x0500, 0x0300);
        double mid[3];
        ray(&v, w, h, w / 2 + 20, h / 2 - 9, mid);
        const int32_t p[3] = { v.x + (int32_t)(mid[0] * ahead), v.y + (int32_t)(mid[1] * ahead), v.z + (int32_t)(mid[2] * ahead) };
        decal_on(&v, p, a, d, at[k].depth, four, 2, 256);
        stages(got, h, 3, 0, 2);
        for (int i = 0; i < 3; i++)
            n[i] /= len;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const int i = y * w + x, on = fr_iz[i] == fr_z[i];
                double r[3], q[3];
                ray(&v, w, h, x, y, r);
                for (int j = 0; j < 3; j++)
                    q[j] = (&v.x)[j] + r[j] * ahead - p[j];
                const double s = solve(q, e2, n) / solve(e1, e2, n), t = solve(e1, q, n) / solve(e1, e2, n), off = fabs(q[0] * n[0] + q[1] * n[1] + q[2] * n[2]);
                const double soft = 0.02 + 25.0 * ahead / (at[k].depth > 1000 ? 3000 : 1 << 30) / FX_M, slack = k == 5 ? 0.1 : k == 2 ? 0.08 : soft;
                const int in = fabs(s) < 1 - slack && fabs(t) < 1 - slack && off < at[k].depth - 12, out = fabs(s) > 1 + slack || fabs(t) > 1 + slack || off > at[k].depth + 12;
                seen += in;
                if (in ? !on : out && on)
                    wrong++;
                else if (in && fabs(s) > slack && fabs(t) > slack && (fr_ic[i] & 0xffffff) != (four[(t > 0) * 2 + (s > 0)] & 0xffffff))
                    wrong++;
            }
        if (wrong || seen < 4) {
            printf("     stamp %u: %d of %d pixels wrong\n", k, wrong, seen);
            fail("a stamp turned to two axes", w, h);
        }
    }
}

static void check_veil(int w, int h)
{
    static const struct { int n; int32_t p[8][3]; } at[] = {
        { 4, { { -4096, -4096, 13312 }, { 4096, -8192, 16384 }, { 8192, 4096, 21504 }, { -4096, 8192, 16384 } } },   /* leaning, and part of it behind the wall */
        { 4, { { -3 * FX_M, -FX_M, -9 * FX_M }, { 3 * FX_M, -FX_M, -9 * FX_M }, { 3 * FX_M, -FX_M, 90 * FX_M }, { -3 * FX_M, -FX_M, 90 * FX_M } } },   /* a floor, from behind the eye on */
        { 8, { { 4096, 0, 9000 }, { 2896, 2896, 9000 }, { 0, 4096, 9000 }, { -2896, 2896, 9000 }, { -4096, 0, 9000 }, { -2896, -2896, 9000 }, { 0, -4096, 9000 }, { 2896, -2896, 9000 } } },
        { 3, { { -FX_M / 8, FX_M / 4, FX_M / 6 }, { 200 * FX_M, 90 * FX_M, 30 }, { 100 * FX_M, -100 * FX_M, 50 * FX_M } } },   /* its corners far past the picture */
    };
    static const int all[8] = { 128, 128, 128, 128, 128, 128, 128, 128 };
    const int32_t ahead = 9 * FX_M / 2;
    struct view v;

    for (unsigned k = 0; k < sizeof at / sizeof *at; k++) {
        const int32_t (*p)[3] = at[k].p;
        const int n = at[k].n;
        int wrong = 0, seen = 0;
        uint32_t half = 0;
        wall(&v, w, h, ahead, k == 1 ? 0x0100 : 0, k == 1 ? -0x0200 : 0);
        decal_veil(&v, p, all, n, 0xffffff, 0);
        stages(got, h, 3, 0, 2);
        double a[3], b[3];
        for (int j = 0; j < 3; j++)
            a[j] = (double)p[1][j] - p[0][j], b[j] = (double)p[2][j] - p[0][j];
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const int i = y * w + x, on = fr_iz[i] == fr_z[i];
                double r[3], c[3], least = 1e30, to;
                ray(&v, w, h, x, y, r);
                for (int j = 0; j < 3; j++)
                    c[j] = p[0][j] - (double)(&v.x)[j];
                to = solve(c, a, b) / solve(r, a, b);   /* how far ahead the ray meets the shape's plane */
                for (int e = 0; e < n; e++) {           /* and the side it is nearest to, as an angle from it: the ray against the plane through the eye and the side */
                    double s[3], t[3], m[3];
                    for (int j = 0; j < 3; j++)
                        s[j] = p[e][j] - (double)(&v.x)[j], t[j] = p[(e + 1) % n][j] - (double)(&v.x)[j];
                    m[0] = s[1] * t[2] - s[2] * t[1], m[1] = s[2] * t[0] - s[0] * t[2], m[2] = s[0] * t[1] - s[1] * t[0];
                    const double l = sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]), d = (r[0] * m[0] + r[1] * m[1] + r[2] * m[2]) / l * (solve(c, a, b) > 0 ? 1 : -1);
                    least = d < least ? d : least;
                }
                const double one = 1.2 / VW_F;
                const int in = to > VW_NEAR + 8 && least > one && to < ahead - 60, out = to < VW_NEAR - 8 || least < -one || to > ahead + 60;
                seen += in;
                if (in && !half)
                    half = fr_ic[i];
                if (in ? !on || fr_ic[i] != half : out && on)
                    wrong++;
            }
        if (wrong || seen < 100) {
            printf("     shape %u: %d of %d pixels wrong\n", k, wrong, seen);
            fail("a flat shape that shows through", w, h);
        }
    }
}

/* A frame drawn only in a window (frame.h's fr_window) is the same picture
   there whatever frame came before it: what lies outside the window is an
   earlier frame's, and nothing in the window may read it (the edges' pass
   held to the window as to the frame). */
static void check_window(void)
{
    static uint32_t a[640 * 360], b[640 * 360];
    draw(640, 360);                    /* before it, the same scene, whole */
    bands(a, 360, 1);
    windowed = 1, draw(640, 360), windowed = 0;
    bands(a, 360, 3);
    check_paint(4 * FX_M, 256);        /* before it, another picture */
    windowed = 1, draw(640, 360), windowed = 0;
    bands(b, 360, 3);
    for (int y = WY0; y < WY1; y++)
        if (memcmp(a + y * 640 + WX0, b + y * 640 + WX0, (WX1 - WX0) * sizeof *a)) {
            fail("a frame drawn in a window, after another frame", 640, 360);
            return;
        }
}

/* The next frame kept while the last one's last stage is still to draw
   (floplib.h: a shell behind its clock ticks the next under it): the
   last stage draws the picture it would have, and the next frame then
   draws as it would alone. */
static void check_overlap(void)
{
    static uint32_t a[640 * 360], b[640 * 360], c[640 * 360];
    windowed = 1, draw(640, 360), windowed = 0;
    bands(c, 360, 3);                  /* the next frame, alone: its window is its own */
    draw(640, 360);
    bands(a, 360, 3);
    draw(640, 360);
    stages(b, 360, 3, 0, FLOP_STAGES - 1);
    windowed = 1, draw(640, 360), windowed = 0;   /* the next frame's jobs, kept */
    stages(b, 360, 3, FLOP_STAGES - 1, FLOP_STAGES);
    if (memcmp(a, b, sizeof a))
        fail("the last stage drawn after the next frame was kept", 640, 360);
    bands(b, 360, 3);
    for (int y = WY0; y < WY1; y++)
        if (memcmp(c + y * 640 + WX0, b + y * 640 + WX0, (WX1 - WX0) * sizeof *c)) {
            fail("the next frame, kept under the last stage", 640, 360);
            return;
        }
}

/* A posed body built in an early job (model.h's md_early) draws what
   it draws built in the tick, at each size. */
static void check_early(void)
{
    static const int sizes[][2] = { { 640, 360 }, { 1001, 707 } };
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        int w = sizes[i][0], h = sizes[i][1];
        md_early = 0, draw(w, h), md_early = 1;
        bands(want, h, 3);
        draw(w, h);
        bands(got, h, 8);
        if (memcmp(got, want, (size_t)w * h * 4))
            fail("a posed body built in an early job draws another picture", w, h);
    }
}

/* Polygons drawn first in their frame, nearest first (draw.h's
   dr_near_first), draw what they draw in order, at each size: panels laid
   over panels, back to front, a smaller one on each and every other in
   the very plane of the one before it, nearer, so drawn before it (their
   depths' ties, which the one kept first wins), and a model (model.h's md_near_first) drawn first. */
static void near_scene(int w, int h, int order)
{
    struct view vw;

    fr_size(w, h);
    vw_set(&vw, 0, 0, 0, 0x0300, 0x0100);
    fr_clear();
    dr_begin();
    if (fr_kept() != fr_cleared())
        fail("nothing but the clear kept, and not where it was cleared", w, h);
    uint32_t from = fr_kept();
    dr_img = &floor_img;
    for (int k = 0; k < 18; k++) {     /* back to front, each smaller; every other in the plane of the last, lower */
        int32_t z = (22 - k + k % 2) * FX_M / 2, r = (22 - k) * FX_M / 10, x = (k % 5 - 2) * FX_M / 4;
        int32_t lo = k % 2 ? -r : -2 * r, hi = k % 2 ? 0 : r;   /* the second of a pair: its lower half, nearer */
        struct dv d[4];                /* tilted back: z grows by a quarter of y */
        d[0] = corner(&vw, x - r, lo, z + lo / 4, 0, 0);
        d[1] = corner(&vw, x - r, hi, z + hi / 4, 16 << 16, 0);
        d[2] = corner(&vw, x + r, hi, z + hi / 4, 16 << 16, 20 << 16);
        d[3] = corner(&vw, x + r, lo, z + lo / 4, 0, 20 << 16);
        dr_poly(d, 4, RP_STONE + k % 3, 0);
    }
    dr_img = 0;
    if (order) {
        fr_job *fn;
        void *first = fr_kept_arg(from, &fn);
        dr_near_first(from);
        if (fr_kept_arg(from, &fn) == first)
            fail("panels kept back to front, and not drawn nearest first", w, h);
    }
    sky_draw(&vw);
    fr_finish(0);
}

static void model_first(int w, int h, int order)
{
    struct view vw;
    int32_t b[3][3] = { { 0, 0, -16384 }, { 0, 16384, 0 }, { 16384, 0, 0 } };

    fr_size(w, h);
    vw_set(&vw, 0, 0, 0, 0, 0x0200);
    fr_clear();
    dr_begin();
    md_near_first = order;
    md_draw(md_find("car"), &vw, FX_M / 3, -FX_M, 4 * FX_M, (const int32_t (*)[3])b, 16, 0);
    md_near_first = 0;
    md_draw(md_find("body"), &vw, -FX_M, -FX_M / 2, 5 * FX_M, (const int32_t (*)[3])b, 16, 0);
    sky_draw(&vw);
    fr_finish(0);
}

static void check_near(void)
{
    static const int sizes[][2] = { { 640, 360 }, { 1001, 707 } };
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        int w = sizes[i][0], h = sizes[i][1];
        near_scene(w, h, 0);
        bands(want, h, 1);
        near_scene(w, h, 1);
        bands(got, h, 8);
        if (memcmp(got, want, (size_t)w * h * 4))
            fail("panels drawn nearest first draw another picture", w, h);
        model_first(w, h, 0);
        bands(want, h, 1);
        model_first(w, h, 1);
        bands(got, h, 3);
        if (memcmp(got, want, (size_t)w * h * 4))
            fail("a model drawn nearest first draws another picture", w, h);
    }
}

/* The tilt-shift (frame.h's fr_tilt), on a picture of three colours of
   its own: a left and a right half, and a strip across the top. Each row
   of the sharp band is the picture as drawn, its colours pushed from
   their lightness as the header says; each row of the whole blur is, far
   from where the colours meet, each colour as it is, its sum along the
   row the picture's (to a rounding a pixel), and where they meet, a step
   spread over as many pixels as the radius says, without going back; the
   spread grows away from the band and never shrinks; and a frame drawn in
   a window is not tilted. */
static const uint32_t tilt_pal[3] = { 0xc03020, 0x2040c0, 0x30a050 };
static void three(int w, int h, const struct fr_tilt *t, uint32_t *px)
{
    fr_size(w, h);
    if (t)
        fr_tilt(t);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            fr_g[y * w + x] = FR_WORD(y < h / 8 ? 2 : x < w / 2 ? 0 : 1, 0, 0, 0);
    fr_finish(0);
    bands(px, h, 3);
}

static uint32_t sat_of(uint32_t c, int s)   /* the header's words, as sums */
{
    int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255, l = (77 * r + 150 * g + 29 * b) >> 8, v[3] = { r, g, b };
    for (int k = 0; k < 3; k++) {
        int x = (l * 256 + (v[k] - l) * s) >> 8;
        v[k] = l * 256 + (v[k] - l) * s < 0 ? 0 : x > 255 ? 255 : x;
    }
    return (uint32_t)(v[0] << 16 | v[1] << 8 | v[2]);
}

static int spread(const uint32_t *row, int n, int step, uint32_t a, uint32_t b, int *back)
{
    int k = 0, last = -1;
    for (int i = 0; i < n; i++) {      /* pixels neither a nor b; and a step back towards a */
        uint32_t c = row[i * step];
        int d = (int)(c >> 16 & 255) - (int)(a >> 16 & 255);
        k += c != a && c != b;
        if (last >= 0 && abs(d) + 1 < abs(last))
            *back = 1;
        last = d;
    }
    return k;
}

static void check_tilt(void)
{
    static const int sizes[][2] = { { 640, 360 }, { 1001, 707 } };
    struct look lk = pl.look;
    lk.flat = 0;
    for (int k = 0; k < 3; k++)
        lk.pal[k] = tilt_pal[k], lk.ramp[k].n = 1, lk.ramp[k].e[0] = (uint8_t)k;
    fr_look(&lk);
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        int w = sizes[i][0], h = sizes[i][1], sharp = 0, whole = 0, grew = 0;
        for (int s = 256; s <= 300; s += 44) {
            struct fr_tilt t = { 29000, 40000, 6000, 1200, s };   /* the whole blur from row h * 23 / 65536 up */
            int top = (int)((int64_t)t.top * h >> 16), bottom = (int)((int64_t)t.bottom * h >> 16);
            int fall = (int)((int64_t)t.fall * h >> 16), r = (int)(((int64_t)t.blur * h >> 9) + 255) >> 8;
            int lo = 2 * (t.blur * h >> 16), hi = 4 * r + 6, prev = 0, back = 0;
            three(w, h, 0, want);
            three(w, h, &t, got);
            for (int y = 0; y < h; y++) {
                const uint32_t *p = want + y * w, *q = got + y * w;
                if (y > top && y < bottom - 1) {   /* where the smoothing left a colour as it is */
                    for (int x = 0; x < w; x++)
                        if ((p[x] == tilt_pal[0] || p[x] == tilt_pal[1]) && q[x] != sat_of(p[x], s)) {
                            fail("a row of the tilt's sharp band not as drawn", w, h);
                            goto next;
                        }
                    sharp++;
                }
                if (y >= h / 8 + hi && y < h - 1) {   /* the halves' step: the spread, which grows down */
                    int n = spread(q, w, 1, sat_of(tilt_pal[0], s), sat_of(tilt_pal[1], s), &back);
                    if (y > bottom && n < prev)
                        fail("the tilt's blur shrinks away from the band", w, h), back = 0;
                    if (y > bottom)
                        prev = n, grew += n > 0;
                    if (y > bottom + fall + 2) {
                        long sp[3] = { 0 }, sq[3] = { 0 };
                        for (int x = 0; x < w; x++)
                            for (int c = 0; c < 3; c++)
                                sp[c] += sat_of(p[x], s) >> (16 - 8 * c) & 255, sq[c] += q[x] >> (16 - 8 * c) & 255;
                        if (n < lo || n > hi)
                            printf("FAIL the tilt's whole blur spreads a step over %d pixels, not %d .. %d, at %d x %d\n",
                                   n, lo, hi, w, h), fails++;
                        for (int c = 0; c < 3; c++)
                            if (labs(sp[c] - sq[c]) > w)
                                fail("a blurred row's sum not the picture's", w, h);
                        for (int x = 0; x < w; x++)
                            if (abs(x - w / 2) > hi && q[x] != sat_of(p[x], s)) {
                                fail("a colour blurred with itself not itself", w, h);
                                break;
                            }
                        whole++;
                    }
                }
            }
            for (int x = 0; x < w; x += 7) {   /* the strip's step, down a column, in the whole blur above */
                int n = spread(got + x, h / 8 + hi, w, sat_of(tilt_pal[2], s), sat_of(x < w / 2 ? tilt_pal[0] : tilt_pal[1], s), &back);
                if ((x < w / 2 - hi || x > w / 2 + hi) && (n < lo || n > hi))
                    printf("FAIL the tilt's whole blur spreads a step down over %d pixels, not %d .. %d, at %d x %d\n",
                           n, lo, hi, w, h), fails++;
            }
            if (back)
                fail("the tilt's blur goes back across a step", w, h);
        next:;
        }
        if (!sharp || !whole || !grew)
            fail("the tilt's test sees no sharp row, no whole blur or no growing blur", w, h);
        printf("tilt-shift at %d x %d: %d sharp rows, %d wholly blurred held\n", w, h, sharp, whole);
    }
    fr_look(&pl.look);
    /* not in a window */
    {
        static uint32_t a[640 * 360], b[640 * 360];
        draw(640, 360), bands(a, 360, 1);
        windowed = 1, draw(640, 360), bands(a, 360, 3);
        draw(640, 360), bands(b, 360, 1);
        tilted = 1, draw(640, 360), tilted = 0, windowed = 0;
        bands(b, 360, 3);
        for (int y = WY0; y < WY1; y++)
            if (memcmp(a + y * 640 + WX0, b + y * 640 + WX0, (WX1 - WX0) * sizeof *a)) {
                fail("a frame in a window tilted", 640, 360);
                break;
            }
    }
}

int main(int argc, char **argv)
{
    static const int sizes[][2] = { { 640, 360 }, { 1001, 707 }, { 1280, 800 } };
    static const int ways[] = { -1, 3, 8, 1 };

    if (argc != 6) {
        fprintf(stderr, "usage: bands ATLAS.flm BODY.flm WHEEL.flm CAR.flm SKINNED.flm\n");
        return 2;
    }
    for (int k = 0; k < FR_RAMPS; k++)
        pl.look.ramp[k].n = 4, pl.look.ramp[k].e[0] = 1, pl.look.ramp[k].e[1] = 2, pl.look.ramp[k].e[2] = 4,
        pl.look.ramp[k].e[3] = 6;
    for (int k = 0; k < 16; k++)
        pl.look.pal[k] = (uint32_t)(k * 15) << 16 | (uint32_t)(k * 13) << 8 | (uint32_t)(k * 11);
    pl.look.flat = 1, pl.look.haze = 0xd0c0b0, pl.look.hazemax = 28;
    pl.far = 150 * FX_M, pl.haze = 120 * FX_M;
    pl.sun_yaw = 0x6b00, pl.sun_up = 0x1b00, pl.shade = 128;
    pl.sky = (struct sky){ .top = 110, .low = 255, .climb = 0x3700 };
    fr_look(&pl.look);
    if (md_load(blob, make_some(argv + 1, 5)) || md_n != 4)
        fail("the kit did not load", 0, 0);
    {
        static struct flm_trs pose[256];
        const struct flm *m = &md[md_find("aerial")].m;
        flm_rest(m, pose);
        flm_pose(m, 0, 65536 / 2, pose);
        flm_world(m, pose, bent);
    }
    md_cast_sun = 1;
    md_mipmap(3);
    dr_img_aniso = 4;

    for (unsigned i = 0; i < 2 * sizeof sizes / sizeof *sizes; i++) {   /* each size, then each tilt-shifted */
        int w = sizes[i % 3][0], h = sizes[i % 3][1], n = w * h, unwritten = 0, differ = 0, covered = 0;
        tilted = i >= 3;
        draw(w, h);
        memset(want, 0xff, sizeof want);
        bands(want, h, 1);
        for (int k = 0; k < n; k++)
            unwritten += want[k] >> 24 != 0;
        for (int k = 0; k < n; k++)
            covered += fr_z[k] != 0;
        if (unwritten)
            fail("pixels not written", w, h);
        if (covered < n / 8)
            fail("little drawn", w, h);
        if (want[n] != 0xffffffffu)
            fail("a pixel written past the picture", w, h);
        for (unsigned j = 0; j < sizeof ways / sizeof *ways; j++) {
            memset(got, 0xff, sizeof got);
            bands(got, h, ways[j]);
            differ = memcmp(got, want, (size_t)n * 4) != 0;
            if (differ)
                printf("FAIL the bands done %s give another picture, at %d x %d\n",
                       ways[j] == -1 ? "in reverse" : ways[j] == 1 ? "again" : ways[j] == 3 ? "on 3 threads" : "on 8 threads",
                       w, h),
                    fails++;
        }
        /* drawn again from the start: the same frame */
        draw(w, h);
        memset(got, 0xff, sizeof got);
        bands(got, h, 8);
        if (memcmp(got, want, (size_t)n * 4))
            fail("the frame drawn again gives another picture", w, h);
        uint32_t hs = FLOP_FNV;
        for (int k = 0; k < n; k++)
            hs = flop_fnv(hs, want[k], 4);
        pictures = flop_fnv(pictures, hs, 4);
        printf("%d x %d%s: %08x, %d of %d pixels drawn\n", w, h, tilted ? " tilt-shifted" : "", hs, covered, n);
    }
    tilted = 0;
    check_paint(4 * FX_M, 256);
    check_paint(8 * FX_M, 512);
    check_turned(640, 360), check_turned(1280, 384);
    check_veil(640, 360), check_veil(1280, 384);
    check_window();
    check_overlap();
    check_early();
    check_near();
    check_tilt();
    if (fr_dropped)
        fail("jobs dropped", 0, 0);
    if (fails)
        printf("bands: %d failed, hash %08x\n", fails, pictures);
    else
        printf("bands: all held, hash %08x\n", pictures);
    return fails != 0;
}
