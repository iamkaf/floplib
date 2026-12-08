/* view.c: the camera (view.h). */

#include "game.h"
#include "view.h"
#include "frame.h"

#ifdef FLOP_DEV
struct view vw_seen;
int vw_seen_own;
#endif

void vw_set(struct view *v, int32_t x, int32_t y, int32_t z, uint32_t yaw, int32_t pitch)
{
    vw_set_fine(v, x, y, z, (yaw & 0xffff) << 8, (int32_t)((uint32_t)pitch << 8));
}

/* The sines between the table's entries (fix.h's fx_sin8): a camera
   turning slowly by the table's own stood still for frames, then jumped
   half a pixel (Kaf, K-1224: "I can see the objects stepping"). */
void vw_set_fine(struct view *v, int32_t x, int32_t y, int32_t z, uint32_t yaw8, int32_t pitch8)
{
    v->x = x;
    v->y = y;
    v->z = z;
    v->yaw = yaw8 >> 8 & 0xffff;
    v->pitch = pitch8 >> 8;
    v->sy22 = fx_sin22(yaw8);
    v->cy22 = fx_sin22(yaw8 + 0x400000);
    v->sp22 = fx_sin22((uint32_t)pitch8);
    v->cp22 = fx_sin22((uint32_t)pitch8 + 0x400000);
    v->sy = v->sy22 >> 8;              /* fx_sin8's */
    v->cy = v->cy22 >> 8;
    v->sp = v->sp22 >> 8;
    v->cp = v->cp22 >> 8;
    vw_zoom(v, 256);
}

void vw_zoom(struct view *v, int32_t zoom)
{
    v->zoom = zoom < 128 ? 128 : zoom;
    v->rcy = (int32_t)((i64)v->cy22 * v->zoom >> 8);
    v->rsy = (int32_t)((i64)v->sy22 * v->zoom >> 8);
    v->ucp = (int32_t)((i64)v->cp22 * v->zoom >> 8);
    v->usp = (int32_t)((i64)v->sp22 * v->zoom >> 8);
}

/* vw_cam backwards, for a direction. */
struct dir vw_ray(const struct view *v, int col, int row)
{
    i64 r = (2 * col - FR_W + 1) * 64, u = (FR_H - 1 - 2 * row) * 64,
        a = v->zoom != 256 ? (i64)2 * VW_F * 64 * v->zoom >> 8 : 2 * VW_F * 64;
    i64 h = (a * v->cp - u * v->sp) >> 14;
    struct dir d;

    d.y = (int32_t)((u * v->cp + a * v->sp) >> 14);
    d.x = (int32_t)((r * v->cy + h * v->sy) >> 14);
    d.z = (int32_t)((h * v->cy - r * v->sy) >> 14);
    return d;
}

/* vw_cam backwards, for a direction (r, u, a) in the eye's frame: each
   turn divided by its own scale, as draw.c's unturn, since the sines are
   within 0.002 of the truth and no more; vw_ray's are not, and are off
   by over a pixel at a corner of the picture looking steeply up or down. */
static void unturn(const struct view *v, i64 r, i64 u, i64 a, i64 *w)
{
    i64 ky = ((i64)v->sy22 * v->sy22 + (i64)v->cy22 * v->cy22) >> 22, kp = ((i64)v->sp22 * v->sp22 + (i64)v->cp22 * v->cp22) >> 22;
    i64 h = (a * v->cp22 - u * v->sp22) / kp;   /* by vw_cam's own sines, Q22 */

    w[1] = (u * v->cp22 + a * v->sp22) / kp;
    w[0] = (r * v->cy22 + h * v->sy22) / ky;
    w[2] = (h * v->cy22 - r * v->sy22) / ky;
}

/* The rays through the pixels as a start and two steps, VW_FINE bits
   finer than vw_ray's (view.h): vw_cam's own, backwards, and linear in the
   pixel, so each step is exact but for one rounding. */
void vw_rays(const struct view *v, struct vw_rays *r)
{
    const i64 f = (i64)1 << VW_FINE;

    unturn(v, (1 - FR_W) * 64 * f, (FR_H - 1) * 64 * f,
           v->zoom != 256 ? 2 * VW_F * 64 * f * v->zoom >> 8 : 2 * VW_F * 64 * f, r->o);   /* ahead longer, narrowed; shorter, widened */
    unturn(v, 128 * f, 0, 0, r->x);    /* a pixel across: 128 along the eye's right */
    unturn(v, 0, -128 * f, 0, r->y);   /* a pixel down: 128 down the eye's up */
}

/* The inverse depth on a drawn face measures camera-ahead metres. Give
   its ray the usual forward length even through an aimed or widened lens. */
void vw_depth_rays(const struct view *v, struct vw_rays *r)
{
    vw_rays(v, r);
    if (v->zoom != 256)
        for (int k = 0; k < 3; k++) {
            r->o[k] = r->o[k] * 256 / v->zoom;
            r->x[k] = r->x[k] * 256 / v->zoom;
            r->y[k] = r->y[k] * 256 / v->zoom;
        }
}
