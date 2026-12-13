/* decal.c: project a square of colour onto the depth buffer. */
#include "decal.h"
#include "frame.h"

struct stamp {
    struct vw_rays rays;
    int32_t offset[3], depth, r;
    int x0, x1, axis, side, turns, opacity;
    const uint32_t *image;
};

static void paint(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct stamp *s = arg;
    int n = s->axis, u = n == 0 ? 2 : 0, v = n == 1 ? 2 : 1;
    const struct vw_rays *d = &s->rays;
    int w = s->side;
    i64 texels = ((i64)w << 29) / s->r;
    (void)px;
    for (int y = y0; y < y1; y++) {
        i64 rn = d->o[n] + d->y[n] * y, ru = d->o[u] + d->y[u] * y, rv = d->o[v] + d->y[v] * y;
        for (int x = s->x0; x < s->x1; x++, rn += d->x[n], ru += d->x[u], rv += d->x[v]) {
            int i = y * FR_W + x;
            int32_t z = fr_z[i];
            if (z <= 1)
                continue;
            /* The ray is Q30 and FR_ZK is 2^38. Compare in inverse
               depth first: a wall or a floor seen edge-on can have a
               very large bounding box with almost no paint in it. */
            i64 h = (i64)s->offset[n] * z + rn * 256, limit = (i64)s->depth * z;
            if (h < -limit || h > limit)
                continue;
            i64 a = FR_ZK / z;
            i64 dx = s->offset[u] + ((ru * a) >> 30);
            i64 dy = s->offset[v] + ((rv * a) >> 30);
            if (dx < -s->r || dx >= s->r || dy < -s->r || dy >= s->r)
                continue;
            int tx = (int)(((dx + s->r) * texels) >> 30);
            int ty = (int)(((dy + s->r) * texels) >> 30);
            if (v == 1)
                ty = w - 1 - ty;
            if (s->turns & 1) {
                int t = tx;
                tx = ty, ty = w - 1 - t;
            }
            if (s->turns & 2)
                tx = w - 1 - tx, ty = w - 1 - ty;
            uint32_t c = s->image[ty * w + tx];
            unsigned alpha = (c >> 24) * s->opacity / 255;
            if (alpha)
                fr_blend(i, c, alpha);
        }
    }
}

void decal_draw(const struct view *v, const int32_t p[3], int axis, int32_t r, int32_t depth,
                const uint32_t *image, int side, int turns, int opacity)
{
    if (axis < 0 || axis > 2 || r <= 0 || depth < 0 || !image || side <= 0 || opacity <= 0)
        return;
    int x0 = FR_W, y0 = FR_H, x1 = 0, y1 = 0, behind = 0;
    for (int j = 0; j < 8; j++) {
        int32_t q[3];
        for (int k = 0; k < 3; k++)
            q[k] = p[k] + (j & (1 << k) ? 1 : -1) * (axis == k ? depth : r);
        struct cam c = vw_cam(v, q[0], q[1], q[2]);
        if (c.a < VW_NEAR) {
            behind++;
            continue;
        }
        int x = FR_W / 2 + (int)((i64)c.r * VW_F / c.a);
        int y = FR_H / 2 - (int)((i64)c.u * VW_F / c.a);
        if (x - 2 < x0) x0 = x - 2;
        if (y - 2 < y0) y0 = y - 2;
        if (x + 3 > x1) x1 = x + 3;
        if (y + 3 > y1) y1 = y + 3;
    }
    if (behind == 8)
        return;
    if (behind)
        x0 = y0 = 0, x1 = FR_W, y1 = FR_H;
    if (x0 < 0) x0 = 0;
    if (x1 > FR_W) x1 = FR_W;
    if (x0 >= x1)
        return;
    struct stamp *s = fr_defer(paint, y0, y1, sizeof *s);
    if (s) {
        vw_depth_rays(v, &s->rays);
        /* Normalize the rays once, starting at the first column.
           Carry enough fractional bits for the full width of a frame. */
        for (int k = 0; k < 3; k++) {
            struct vw_rays *d = &s->rays;
            d->o[k] = (d->o[k] + d->x[k] * x0) * 32768 / VW_F;
            d->x[k] = d->x[k] * 32768 / VW_F;
            d->y[k] = d->y[k] * 32768 / VW_F;
        }
        s->offset[0] = v->x - p[0], s->offset[1] = v->y - p[1], s->offset[2] = v->z - p[2];
        s->x0 = x0, s->x1 = x1, s->r = r, s->depth = depth, s->axis = axis;
        s->side = side, s->turns = turns, s->image = image, s->opacity = opacity > 256 ? 256 : opacity;
    }
}
