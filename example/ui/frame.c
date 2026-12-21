/* frame.c: paints the storybook look's frame and writes it as the data
   file's section FRAM: SIDE by SIDE pixels, each red, green and blue; the
   renderer's pixels are 0x00RRGGBB. A carved, gilded moulding with a boss
   at each corner round a dark cloth, lit from the top left; book.c
   stretches it to any panel (render/ux.h's ux_slice), its corners as
   painted. It runs when the example is built. */

#include <math.h>
#include <stdio.h>

#define SIDE 96
#define EDGE 26.0                      /* the moulding's width */

static double clamp(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* how high the carving stands at (x, y) */
static double high(double x, double y)
{
    double u = fmin(x, SIDE - 1 - x), v = fmin(y, SIDE - 1 - y), d = fmin(u, v), h = 0, r;

    if (d < EDGE)                      /* two rolls and the hollow between */
        h = 5 * sqrt(clamp(1 - pow((d - 7) / 7, 2))) + 3 * sqrt(clamp(1 - pow((d - 21) / 5, 2)));
    r = hypot(u - 14, v - 14);
    if (r < 14)                        /* the corner's boss, with a flower of six on it */
        h = fmax(h, 8 * sqrt(clamp(1 - pow(r / 14, 2))) + 1.4 * cos(6 * atan2(v - 14, u - 14)) * clamp(r / 6) * clamp((13 - r) / 4));
    return h;
}

int main(void)
{
    printf("FRAM %d\n", SIDE * SIDE * 3);
    for (int y = 0; y < SIDE; y++)
        for (int x = 0; x < SIDE; x++) {
            const double d = fmin(fmin(x, SIDE - 1 - x), fmin(y, SIDE - 1 - y));
            const double gx = high(x + 1, y) - high(x - 1, y), gy = high(x, y + 1) - high(x, y - 1), n = sqrt(gx * gx + gy * gy + 4);
            double lit = clamp((-gx * 0.55 + -gy * 0.65 + 2 * 0.55) / n), rgb[3];
            if (d < EDGE || high(x, y) > 0.01) {
                const double shine = pow(lit, 9);
                rgb[0] = 46 + 172 * lit + 40 * shine, rgb[1] = 34 + 138 * lit + 74 * shine, rgb[2] = 8 + 44 * lit + 110 * shine;
            } else {                   /* the cloth, darker under the moulding */
                const double in = 0.55 + 0.45 * clamp((d - EDGE) / 12), weave = ((x ^ y) & 1) * 3;
                rgb[0] = 38 * in + weave, rgb[1] = 40 * in + weave, rgb[2] = 16 * in + weave;
            }
            for (int k = 0; k < 3; k++)
                putchar((int)(rgb[k] > 255 ? 255 : rgb[k]));
        }
    return 0;
}
