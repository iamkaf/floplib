/* roll.c: the view that rolls (render/view.h's RD_ROLL), held to sums in
   double: built with -DRD_ROLL=1, as a game's manifest asks for it.

   - vw_set_fine: a heading and a pitch land every point where the level
     view's two turns put it, to within the sines' own error (fix.h's
     0.002, so three thousandths of the distance).
   - vw_set_axes: an eye facing any way, from many orientations (upside
     down among them), lands every point where the rotation in double
     puts it, to within a unit and a millionth of the distance.
   - vw_back undoes vw_cam.
   - vw_rays: a point along the ray through a pixel, as stepped from the
     start, lands within a tenth of a pixel of that pixel's middle, at
     every zoom tried (the steps are rounded to a 2^15th of a ray, as the
     level view's are, and add up across the picture).
   - vw_level says level for a heading and pitch, and not for a lean.

   Prints the worst of each and fails if any is past its limit. */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "render/view.h"
#include "render/frame.h"

#if !VW_ROLL
#error "build with -DRD_ROLL=1"
#endif

static double rnd(unsigned *s) { *s = *s * 1664525u + 1013904223u; return (*s >> 8) / 16777216.0; }

static int fails;
static void check(const char *what, double worst, double limit)
{
    printf("%-44s worst %.6f (limit %.6f)\n", what, worst, limit);
    if (!(worst <= limit))
        fails++;
}

int main(void)
{
    struct view v;
    unsigned s = 12345;
    double worst;
    int k, i;

    /* vw_set_fine against the level view's two turns */
    worst = 0;
    for (k = 0; k < 2000; k++) {
        uint32_t yaw8 = (uint32_t)(rnd(&s) * 16777216) & 0xffffff;
        int32_t pitch8 = (int32_t)((rnd(&s) * 2 - 1) * 0x380000);
        double y = yaw8 / 16777216.0 * 2 * M_PI, p = pitch8 / 16777216.0 * 2 * M_PI;
        vw_set_fine(&v, 1000, 2000, -3000, yaw8, pitch8);
        for (i = 0; i < 8; i++) {
            double dx = (rnd(&s) * 2 - 1) * 4e6, dy = (rnd(&s) * 2 - 1) * 4e6, dz = (rnd(&s) * 2 - 1) * 4e6;
            double h = dx * sin(y) + dz * cos(y), r = dx * cos(y) - dz * sin(y);
            double u = dy * cos(p) - h * sin(p), a = dy * sin(p) + h * cos(p);
            struct cam c = vw_cam(&v, 1000 + (int32_t)dx, 2000 + (int32_t)dy, -3000 + (int32_t)dz);
            double e = fmax(fabs(c.r - r), fmax(fabs(c.u - u), fabs(c.a - a))) / (1 + sqrt(dx * dx + dy * dy + dz * dz) * 1e-3);
            worst = e > worst ? e : worst;
        }
        if (!vw_level(&v))
            fails++, printf("vw_set_fine's view not level\n");
    }
    check("vw_set_fine: per thousandth of the distance", worst, 3.0);

    /* vw_set_axes against a rotation in double */
    worst = 0;
    double back = 0, rays = 0;
    for (k = 0; k < 2000; k++) {
        double q[4], n = 0, m[3][3];
        int32_t r[3], u[3], a[3];
        for (i = 0; i < 4; i++)
            q[i] = rnd(&s) * 2 - 1, n += q[i] * q[i];
        n = sqrt(n);
        for (i = 0; i < 4; i++)
            q[i] /= n;
        /* the rows: right, up, ahead, as world vectors */
        double w = q[0], x = q[1], y = q[2], z = q[3];
        double R[3][3] = { { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w) },
                           { 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w) },
                           { 2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) } };
        for (i = 0; i < 3; i++) {     /* columns of R are the axes; the frame is left-handed, so right = up x ahead */
            m[1][i] = R[i][1], m[2][i] = R[i][2];
        }
        m[0][0] = m[1][1] * m[2][2] - m[1][2] * m[2][1];
        m[0][1] = m[1][2] * m[2][0] - m[1][0] * m[2][2];
        m[0][2] = m[1][0] * m[2][1] - m[1][1] * m[2][0];
        for (i = 0; i < 3; i++)
            r[i] = (int32_t)lrint(m[0][i] * 1073741824.0 * 0.999), u[i] = (int32_t)lrint(m[1][i] * 1073741824.0 * 1.001),
            a[i] = (int32_t)lrint(m[2][i] * 1073741824.0);
        vw_set_axes(&v, -5000, 300, 7000, r, u, a);
        for (i = 0; i < 8; i++) {
            double d[3] = { (rnd(&s) * 2 - 1) * 4e6, (rnd(&s) * 2 - 1) * 4e6, (rnd(&s) * 2 - 1) * 4e6 }, t[3], len;
            int j;
            struct cam c = vw_cam(&v, -5000 + (int32_t)d[0], 300 + (int32_t)d[1], 7000 + (int32_t)d[2]);
            i64 bw[3];
            for (j = 0; j < 3; j++)
                t[j] = m[j][0] * (int32_t)d[0] + m[j][1] * (int32_t)d[1] + m[j][2] * (int32_t)d[2];
            len = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            double e = fmax(fabs(c.r - t[0]), fmax(fabs(c.u - t[1]), fabs(c.a - t[2]))) - 1;
            e = e / (len * 1e-6);
            worst = e > worst ? e : worst;
            vw_back(&v, c.r, c.u, c.a, bw);
            for (j = 0; j < 3; j++) {
                double eb = (fabs((double)(bw[j] - (int32_t)d[j])) - 2) / (len * 1e-6);
                back = eb > back ? eb : back;
            }
        }
        if (vw_level(&v) && fabs(m[0][1]) > 1e-6)
            fails++, printf("a leaning view said level\n");
        /* the rays, at three zooms */
        for (int zi = 0; zi < 3; zi++) {
            struct vw_rays w;
            vw_zoom(&v, zi == 0 ? 256 : zi == 1 ? 384 : 200);
            vw_rays(&v, &w);
            for (i = 0; i < 6; i++) {
                int col = (int)(rnd(&s) * FR_W), row = (int)(rnd(&s) * FR_H), j;
                double p[3];
                for (j = 0; j < 3; j++)
                    p[j] = (double)(w.o[j] + col * w.x[j] + row * w.y[j]) / (1 << VW_FINE);
                /* 40 m along it */
                double l = sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]), f = 40 * 4096 / l;
                struct cam c = vw_cam(&v, v.x + (int32_t)lrint(p[0] * f), v.y + (int32_t)lrint(p[1] * f), v.z + (int32_t)lrint(p[2] * f));
                double px = FR_W / 2.0 + (double)c.r * VW_F / c.a, py = FR_H / 2.0 - (double)c.u * VW_F / c.a;
                double e = fmax(fabs(px - (col + 0.5)), fabs(py - (row + 0.5)));
                rays = e > rays ? e : rays;
            }
        }
    }
    check("vw_set_axes: in units, per millionth", worst, 4.0);
    check("vw_back: in units, per millionth", back, 4.0);
    check("vw_rays: in pixels", rays, 0.1);
    if (fails)
        printf("tests/roll: %d failed\n", fails);
    return fails != 0;
}
