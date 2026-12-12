/* cast.c: a body's own shadow (render/cast.h), held to sums done here: a
   square held over a floor, its outline cast by a sun at a slant, shades
   the pixels whose floor lies in the square's shadow and no others, but
   for those within a band of its edge, as wide as the mask lets the edge
   stray, and near its corners, which any mask rounds off: a sixth of a
   cell in the clean picture (RD_CLEAN, where a cell holds how much of it
   the outline covers), a cell otherwise (the cells' staircase). And the
   square filled as two triangles shades it the same, no seam along their
   shared edge.

   tests/cast builds it by gcc and by clang, with RD_CLEAN and without, and
   runs each. It prints what fails, how far the edge strayed, and "cast:
   all held". */

#include <math.h>
#include <stdio.h>
#include "render/cast.h"
#include "render/draw.h"
#include "render/frame.h"
#include "picture.h"
#include "render/place.h"
#include "render/shadow.h"

struct rd_place pl;
const struct rd_place *place = &pl;
int sh_on, sh_off;
void sh_dir(int32_t d[3]) { d[0] = 0, d[1] = 16384, d[2] = 0; }
void sh_decal_now(const struct view *v, const int32_t (*w)[3], int n) { (void)v, (void)w, (void)n; }

static uint8_t dark[FR_W * FR_H];      /* the pixels the cast shaded */
void sh_dark(uint32_t *g) { dark[g - fr_g] = 1; }

static uint32_t px[FR_W * FR_H];
static const uint8_t tex[1] = { 0 };
static uint32_t pal[1] = { 0xff808080u };
static struct dr_img img = { tex, pal, 0, 0, 0, 0, 0 };
static struct view vw;
static int fails;

#define UP  50.0                       /* the sun's height, degrees */
#define YAW 30.0                       /* and heading, from ahead (z) towards x */
#define CELL (1.0 / 32)                /* the mask's cell for a body px = 100 tall (cast.c), metres, */
#define FOOT (CELL / sin(UP * M_PI / 180))   /* and the most of the floor it covers, stretched along the light */

static void fail(const char *what, int x, int y)
{
    if (fails++ < 10)
        printf("FAIL %s at (%d, %d)\n", what, x, y);
}

static struct dv corner(double x, double y, double z)
{
    struct dv d;

    d.c = vw_cam(&vw, (int32_t)lrint(x * FX_M), (int32_t)lrint(y * FX_M), (int32_t)lrint(z * FX_M));
    d.l = 255, d.f = 0, d.u = d.v = 0;
    return d;
}

/* The square's corners, metres: 1.2 m across, turned 20 degrees, 0.8 m over the floor (y -1), 5 m ahead. */
static void square(double (*q)[3])
{
    double a = 20 * M_PI / 180;
    int k;

    for (k = 0; k < 4; k++) {
        double s = (k == 0 || k == 3) ? -0.6 : 0.6, t = k < 2 ? -0.6 : 0.6;
        q[k][0] = s * cos(a) - t * sin(a), q[k][1] = -0.2, q[k][2] = 5 + s * sin(a) + t * cos(a);
    }
}

/* Cast the square (as one outline, or as two triangles) on the floor; then
   each pixel of the floor against its shadow: how far inside it (+) or out
   (-) of the shadow's outline its floor lies, metres. */
static void cast(int halves, double *worst, int *counted)
{
    double q[4][3], f[4][2], L[3] = { sin(YAW * M_PI / 180) * cos(UP * M_PI / 180), sin(UP * M_PI / 180), cos(YAW * M_PI / 180) * cos(UP * M_PI / 180) };
    double band = (RD_CLEAN ? 1.0 / 6 : 1.0) * FOOT, turn;
    int32_t w[4][3];
    struct dv d[4];
    int x, y, k;

    square(q);
    for (k = 0; k < 4; k++) {          /* each corner down the light to the floor */
        double s = (q[k][1] + 1) / L[1];
        f[k][0] = q[k][0] - s * L[0], f[k][1] = q[k][2] - s * L[2];
        w[k][0] = (int32_t)lrint(q[k][0] * FX_M), w[k][1] = (int32_t)lrint(q[k][1] * FX_M), w[k][2] = (int32_t)lrint(q[k][2] * FX_M);
    }
    /* the outline's winding on the floor: each edge's inside on the side its sign says */
    turn = (f[1][0] - f[0][0]) * (f[2][1] - f[0][1]) - (f[1][1] - f[0][1]) * (f[2][0] - f[0][0]) > 0 ? -1 : 1;
    fr_clear();
    dr_begin();
    sh_on = 1;                         /* the light pass to come (dr_begin clears it) */
    dr_img = &img;
    d[0] = corner(-4, -1, 9), d[1] = corner(4, -1, 9), d[2] = corner(4, -1, 1), d[3] = corner(-4, -1, 1);
    dr_poly(d, 4, 1, 0);
    dr_img = 0;
    for (k = 0; k < FR_W * FR_H; k++)
        dark[k] = 0;
    if (!cs_begin(0, -FX_M, 5 * FX_M, FX_M * 4 / 10, FX_M * 9 / 10, 100))
        fail("no sun to cast by", 0, 0);
    if (halves) {
        int32_t a[3][3] = { { w[0][0], w[0][1], w[0][2] }, { w[1][0], w[1][1], w[1][2] }, { w[2][0], w[2][1], w[2][2] } };
        int32_t b[3][3] = { { w[0][0], w[0][1], w[0][2] }, { w[2][0], w[2][1], w[2][2] }, { w[3][0], w[3][1], w[3][2] } };
        cs_fill(a, 3);
        cs_fill(b, 3);
    } else
        cs_fill(w, 4);
    cs_end(&vw);
    fr_finish(px);
    remember(px);
    for (int i = 0; i < FR_W * FR_H; i++)
        pictures = flop_fnv(pictures, dark[i], 1);
    for (y = FR_H / 2 + 1; y < FR_H; y++) {
        double z = VW_F / (y + 0.5 - FR_H / 2.0);
        for (x = 0; x < FR_W; x++) {
            double xx = (x + 0.5 - FR_W / 2) / VW_F * z, in = 1e9;
            int i = y * FR_W + x;
            if (z < 1.2 || z > 8.8)
                continue;
            for (k = 0; k < 4; k++) {  /* how far inside each edge, the least of them */
                const double *a = f[k], *b = f[(k + 1) & 3];
                double ex = b[0] - a[0], ez = b[1] - a[1], n = sqrt(ex * ex + ez * ez);
                double e = turn * ((xx - a[0]) * ez - (z - a[1]) * ex) / n;
                in = e < in ? e : in;
            }
            for (k = 0; k < 4; k++)        /* near a corner, two cells: left out */
                if (hypot(xx - f[k][0], z - f[k][1]) < 2 * FOOT)
                    break;
            if (k < 4)
                continue;
            if (dark[i] != (in > 0) && fabs(in) > *worst)
                *worst = fabs(in);
            if (fabs(in) < band)
                continue;
            (*counted)++;
            if (dark[i] != (in > 0))
                fail(in > 0 ? (halves ? "in the shadow of two triangles, not shaded (a seam)" : "in the shadow, not shaded")
                            : "out of the shadow, shaded", x, y);
        }
    }
}

int main(void)
{
    int k, counted = 0;
    double worst = 0;

    for (k = 0; k < FR_RAMPS; k++)
        pl.look.ramp[k].n = 1;
    pl.sun_up = (int32_t)lrint(UP * 65536 / 360), pl.sun_yaw = (uint32_t)lrint(YAW * 65536 / 360), pl.shade = 128, pl.far = 4000 * FX_M;
    fr_look(&pl.look);
    vw_set(&vw, 0, 0, 0, 0, 0);
    cast(0, &worst, &counted);
    cast(1, &worst, &counted);
    if (counted < 2000)
        fail("too few pixels of the floor near the shadow", counted, 0);
    printf("cast: the edge strayed at most %.3f m (%.2f of a cell on the floor)%s\n", worst, worst / FOOT,
           RD_CLEAN ? ", in the clean picture" : "");
    fails += changed(RD_CLEAN ? 0x5dbd203du : 0x093a348du);
    printf(fails ? "cast: %d failed\n" : "cast: all held\n", fails);
    return fails != 0;
}
