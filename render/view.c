/* view.c: the camera (view.h). */

#include "game.h"
#include "view.h"
#include "frame.h"

#ifdef GAME_MAX_W
int vw_f = 320;                        /* view.h: frame.h's fr_size sets it */
#endif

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
   half a pixel, and things on the picture were seen to step. */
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
#if VW_ROLL
    {                                  /* the rows vw_cam's two turns make, from the same sines, in Q30 */
        i64 sy = v->sy22, cy = v->cy22, sp = v->sp22, cp = v->cp22;
        int32_t r[3] = { (int32_t)(cy << 8), 0, (int32_t)(-sy << 8) };
        int32_t u[3] = { (int32_t)(-sy * sp >> 14), (int32_t)(cp << 8), (int32_t)(-cy * sp >> 14) };
        int32_t a[3] = { (int32_t)(sy * cp >> 14), (int32_t)(sp << 8), (int32_t)(cy * cp >> 14) };
        vw_set_axes(v, x, y, z, r, u, a);
        v->yaw = yaw8 >> 8 & 0xffff;   /* as asked, not as worked back */
        v->pitch = pitch8 >> 8;
        return;
    }
#endif
    vw_zoom(v, 256);
}

#if VW_ROLL
/* v of length one, Q30, from w of any length under 2^31 a side */
static void unit(i64 *w)
{
    uint64_t n;
    i64 big = 0;
    int k;

    for (k = 0; k < 3; k++)
        big = w[k] > big ? w[k] : -w[k] > big ? -w[k] : big;
    while (big >= (i64)1 << 31)        /* room to square */
        w[0] >>= 1, w[1] >>= 1, w[2] >>= 1, big >>= 1;
    n = fx_sqrt((uint64_t)(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]));
    if (!n) {
        w[0] = w[1] = 0, w[2] = (i64)1 << 30;
        return;
    }
    for (k = 0; k < 3; k++)
        w[k] = (w[k] << 30) / (i64)n;
}

void vw_set_axes(struct view *v, int32_t x, int32_t y, int32_t z, const int32_t right[3], const int32_t up[3],
                 const int32_t ahead[3])
{
    i64 a[3] = { ahead[0], ahead[1], ahead[2] }, u[3], r[3];
    int k;

    (void)right;                       /* only its side: up and ahead make it */
    unit(a);
    r[0] = ((i64)up[1] * a[2] - (i64)up[2] * a[1]) >> 30;   /* right = up x ahead (the frame is left-handed) */
    r[1] = ((i64)up[2] * a[0] - (i64)up[0] * a[2]) >> 30;
    r[2] = ((i64)up[0] * a[1] - (i64)up[1] * a[0]) >> 30;
    if (!r[0] && !r[1] && !r[2])       /* up along ahead: the right given */
        r[0] = right[0], r[1] = right[1], r[2] = right[2];
    unit(r);
    u[0] = (a[1] * r[2] - a[2] * r[1]) >> 30;   /* up = ahead x right */
    u[1] = (a[2] * r[0] - a[0] * r[2]) >> 30;
    u[2] = (a[0] * r[1] - a[1] * r[0]) >> 30;
    unit(u);
    v->x = x, v->y = y, v->z = z;
    for (k = 0; k < 3; k++) {
        v->m[0][k] = (int32_t)((r[k] + 128) >> 8);
        v->m[1][k] = (int32_t)((u[k] + 128) >> 8);
        v->m[2][k] = (int32_t)((a[k] + 128) >> 8);
    }
    /* the heading and pitch of ahead, and their sines, for what reads them (sky.c) */
    v->yaw = fx_angle(a[0] >> 8, a[2] >> 8);
    v->pitch = fx_tilt8(a[1] >> 8, fx_sqrt((uint64_t)((a[0] >> 8) * (a[0] >> 8) + (a[2] >> 8) * (a[2] >> 8)))) >> 8;
    v->sy22 = fx_sin22(v->yaw << 8), v->cy22 = fx_sin22((v->yaw << 8) + 0x400000);
    v->sp22 = fx_sin22((uint32_t)v->pitch << 8), v->cp22 = fx_sin22(((uint32_t)v->pitch << 8) + 0x400000);
    v->sy = v->sy22 >> 8, v->cy = v->cy22 >> 8, v->sp = v->sp22 >> 8, v->cp = v->cp22 >> 8;
    vw_zoom(v, 256);
}
#endif

void vw_look_at(struct view *v, int32_t x, int32_t y, int32_t z, int32_t tx, int32_t ty, int32_t tz)
{
    i64 dx = (i64)tx - x, dy = (i64)ty - y, dz = (i64)tz - z;
    i64 h = (i64)fx_sqrt((uint64_t)(dx * dx + dz * dz));
    uint32_t p = fx_atan2_8(dy, h);    /* h >= 0: within a quarter turn of level, either way */

    vw_set_fine(v, x, y, z, fx_atan2_8(dx, dz), (int32_t)(p << 8) >> 8);
}

void vw_zoom(struct view *v, int32_t zoom)
{
    v->zoom = zoom < 128 ? 128 : zoom;
    v->rcy = (int32_t)((i64)v->cy22 * v->zoom >> 8);
    v->rsy = (int32_t)((i64)v->sy22 * v->zoom >> 8);
    v->ucp = (int32_t)((i64)v->cp22 * v->zoom >> 8);
    v->usp = (int32_t)((i64)v->sp22 * v->zoom >> 8);
#if VW_ROLL
    for (int k = 0; k < 3; k++) {
        v->mz[0][k] = (int32_t)((i64)v->m[0][k] * v->zoom >> 8);
        v->mz[1][k] = (int32_t)((i64)v->m[1][k] * v->zoom >> 8);
    }
#endif
}

/* vw_cam backwards, for a direction. */
struct dir vw_ray(const struct view *v, int col, int row)
{
    i64 r = (2 * col - FR_W + 1) * 64, u = (FR_H - 1 - 2 * row) * 64,
        a = v->zoom != 256 ? (i64)2 * VW_F * 64 * v->zoom >> 8 : 2 * VW_F * 64;
#if VW_ROLL
    i64 w[3];
    struct dir d;

    vw_back(v, r, u, a, w);
    d.x = (int32_t)w[0], d.y = (int32_t)w[1], d.z = (int32_t)w[2];
    return d;
#else
    i64 h = (a * v->cp - u * v->sp) >> 14;
    struct dir d;

    d.y = (int32_t)((u * v->cp + a * v->sp) >> 14);
    d.x = (int32_t)((r * v->cy + h * v->sy) >> 14);
    d.z = (int32_t)((h * v->cy - r * v->sy) >> 14);
    return d;
#endif
}

/* vw_cam backwards, for a direction (r, u, a) in the eye's frame: each
   turn divided by its own scale, as draw.c's unturn, since the sines are
   within 0.002 of the truth and no more; vw_ray's are not, and are off
   by over a pixel at a corner of the picture looking steeply up or down. */
static void unturn(const struct view *v, i64 r, i64 u, i64 a, i64 *w)
{
#if VW_ROLL
    vw_back(v, r, u, a, w);            /* the rows are of length one */
#else
    i64 ky = ((i64)v->sy22 * v->sy22 + (i64)v->cy22 * v->cy22) >> 22, kp = ((i64)v->sp22 * v->sp22 + (i64)v->cp22 * v->cp22) >> 22;
    i64 h = (a * v->cp22 - u * v->sp22) / kp;   /* by vw_cam's own sines, Q22 */

    w[1] = (u * v->cp22 + a * v->sp22) / kp;
    w[0] = (r * v->cy22 + h * v->sy22) / ky;
    w[2] = (h * v->cy22 - r * v->sy22) / ky;
#endif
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
