/* decal.c: colour laid over what is drawn, by its depth (decal.h). */
#include "decal.h"
#include "frame.h"
#include "list.h"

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
                fr_blend_fast(i, c, alpha);
        }
    }
}

/* Where a box's corners q are on the picture, and where its edges cross the
   nearest plane drawn when a corner lies nearer: only what is drawn
   is painted, and that lies ahead of the plane, inside the box. Corners a
   bit of their number apart are an edge's. b: x0, y0, x1, y1; 0 if it is
   not on the picture. */
static int box_on(const struct view *v, const int32_t (*q)[3], int b[4])
{
    int x0 = FR_W, y0 = FR_H, x1 = 0, y1 = 0, behind = 0;
    struct cam c[8];
    for (int j = 0; j < 8; j++) {
        c[j] = vw_cam(v, q[j][0], q[j][1], q[j][2]);
        behind += c[j].a < VW_NEAR;
    }
    if (behind == 8)
        return 0;
    for (int j = 0; j < 8 + 24; j++) {
        i64 cr, cu, ca;
        if (j < 8) {
            if (c[j].a < VW_NEAR)
                continue;
            cr = c[j].r, cu = c[j].u, ca = c[j].a;
        } else {                       /* edge e of the twelve: from corner i along bit b, each way */
            int e = (j - 8) >> 1, b = e >> 2, lo = e & 3, i = (lo & ((1 << b) - 1)) | (lo >> b << (b + 1));
            const struct cam *m = &c[(j & 1) ? i : i | 1 << b], *o = &c[(j & 1) ? i | 1 << b : i];
            if (m->a >= VW_NEAR || o->a < VW_NEAR)
                continue;
            i64 t = ((i64)(VW_NEAR - m->a) << 16) / (o->a - m->a);
            cr = m->r + (((i64)o->r - m->r) * t >> 16), cu = m->u + (((i64)o->u - m->u) * t >> 16), ca = VW_NEAR;
        }
        i64 x = FR_W / 2 + cr * VW_F / ca, y = FR_H / 2 - cu * VW_F / ca;
        x = x < -4 ? -4 : x > FR_W + 4 ? FR_W + 4 : x;
        y = y < -4 ? -4 : y > FR_H + 4 ? FR_H + 4 : y;
        if (x - 2 < x0) x0 = (int)x - 2;
        if (y - 2 < y0) y0 = (int)y - 2;
        if (x + 3 > x1) x1 = (int)x + 3;
        if (y + 3 > y1) y1 = (int)y + 3;
    }
    b[0] = x0 < 0 ? 0 : x0, b[1] = y0, b[2] = x1 > FR_W ? FR_W : x1, b[3] = y1;
    return b[0] < b[2];
}

/* the rays through the picture and the eye from p, as paint() wants them:
   the rays from column x0 on, with fractional bits enough for the full
   width of a frame */
static void rays_from(const struct view *v, const int32_t p[3], int x0, struct stamp *s)
{
    struct vw_rays *d = &s->rays;
    vw_depth_rays(v, d);
    for (int k = 0; k < 3; k++) {
        d->o[k] = (d->o[k] + d->x[k] * x0) * 32768 / VW_F;
        d->x[k] = d->x[k] * 32768 / VW_F;
        d->y[k] = d->y[k] * 32768 / VW_F;
    }
    s->offset[0] = v->x - p[0], s->offset[1] = v->y - p[1], s->offset[2] = v->z - p[2];
}

static void keep(const struct stamp *s, int y0, int y1)
{
#if RD_LIST
    if (fr_listing) {                  /* list.h's FR_OP_STAMP */
        const int axis = s->axis, to[3] = { axis == 0 ? 2 : 0, axis == 1 ? 2 : 1, axis };
        y0 = y0 < 0 ? 0 : y0, y1 = y1 > FR_H ? FR_H : y1;
        struct fr_op *o = y0 < y1 ? fr_list_op(FR_OP_STAMP, s->x0, y0, s->x1, y1) : 0;
        if (!o)
            return;
        for (int k = 0; k < 3; k++)
            o->v[k] = (int32_t)(s->rays.o[to[k]] >> 2), o->v[3 + k] = (int32_t)(s->rays.x[to[k]] >> 2),
            o->v[6 + k] = (int32_t)(s->rays.y[to[k]] >> 2), o->v[9 + k] = s->offset[to[k]];
        o->v[12] = s->r, o->v[13] = s->depth, o->v[14] = s->side;
        o->v[15] = (s->turns & 3) | s->opacity << 2 | (to[1] == 1) << 12;
        o->img = s->image;
        return;
    }
#endif
    struct stamp *to = fr_defer(paint, y0, y1, sizeof *to);
    if (to)
        *to = *s;
}

void decal_draw(const struct view *v, const int32_t p[3], int axis, int32_t r, int32_t depth,
                const uint32_t *image, int side, int turns, int opacity)
{
    int32_t q[8][3];
    int b[4];
    if (axis < 0 || axis > 2 || r <= 0 || depth < 0 || !image || side <= 0 || opacity <= 0)
        return;
    for (int j = 0; j < 8; j++)
        for (int k = 0; k < 3; k++)
            q[j][k] = p[k] + (j & (1 << k) ? 1 : -1) * (axis == k ? depth : r);
    if (!box_on(v, (const int32_t (*)[3])q, b))
        return;
    struct stamp s = { .depth = depth, .r = r, .x0 = b[0], .x1 = b[2], .axis = axis, .side = side, .turns = turns,
                       .opacity = opacity > 256 ? 256 : opacity, .image = image };
    rays_from(v, p, b[0], &s);
    keep(&s, b[1], b[3]);
}

static i64 dot(const i64 a[3], const i64 b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

static void cross(const i64 a[3], const i64 b[3], i64 to[3])
{
    for (int k = 0; k < 3; k++)
        to[k] = a[(k + 1) % 3] * b[(k + 2) % 3] - a[(k + 2) % 3] * b[(k + 1) % 3];
}

static int32_t turned(const i64 row[3], const i64 w[3]) { return (int32_t)(dot(row, w) >> 20); }

/* The rays and the eye turned into the image's own frame: x along it, y up
   it, both so long that its half is r either way, and z out of it. paint()
   then draws it as it draws one on axis 2. */
void decal_on(const struct view *v, const int32_t p[3], const int32_t across[3], const int32_t down[3], int32_t depth,
              const uint32_t *image, int side, int opacity)
{
    const i64 most = 128 * FX_M;
    i64 a[3], d[3], n[3], row[3][3], big = 0, r;
    int32_t q[8][3];
    int b[4], up = 0;

    if (depth < 0 || !image || side <= 0 || opacity <= 0)
        return;
    for (int k = 0; k < 3; k++) {
        a[k] = across[k], d[k] = down[k];
        if (a[k] > most || a[k] < -most || d[k] > most || d[k] < -most)
            return;
    }
    cross(a, d, n);
    for (int k = 0; k < 3; k++)
        big |= n[k] < 0 ? -n[k] : n[k];
    if (!big)
        return;                        /* along one line */
    while (big >> up >= 1 << 29)
        up++;
    while (up <= 0 && big << -up < 1 << 28)
        up--;
    for (int k = 0; k < 3; k++)
        n[k] = up > 0 ? n[k] >> up : n[k] * ((i64)1 << -up);
    const i64 len = (i64)fx_sqrt((uint64_t)dot(n, n));   /* the area of a quarter of it, shifted up */
    const i64 la = (i64)fx_sqrt((uint64_t)dot(a, a)), ld = (i64)fx_sqrt((uint64_t)dot(d, d)), longer = la > ld ? la : ld;
    for (int k = 0; k < 3; k++)
        n[k] = n[k] * (1 << 20) / len;
    cross(d, n, row[0]), cross(a, n, row[1]);   /* square to the other side: right along the image, and up it */
    for (int j = 0; j < 8; j++)
        for (int k = 0; k < 3; k++)
            q[j][k] = p[k] + (j & 1 ? across[k] : -across[k]) + (j & 2 ? down[k] : -down[k]) + (int32_t)((j & 4 ? 1 : -1) * n[k] * depth >> 20);
    if (!box_on(v, (const int32_t (*)[3])q, b))
        return;

    struct stamp world = { .x0 = 0 }, s = { .depth = depth, .x0 = b[0], .x1 = b[2], .axis = 2, .side = side,
                                            .opacity = opacity > 256 ? 256 : opacity, .image = image };
    rays_from(v, p, b[0], &world);
    const i64 eye[3] = { world.offset[0], world.offset[1], world.offset[2] };
    /* quarters of a unit across its lesser side; fewer where the picture is so wide that a list's rays (Q28) would not hold them */
    r = 4 * ((up > 0 ? len << up : len >> -up) / longer);
    for (r = r < 4 ? 4 : r;; r >>= 1) {
        i64 m[3][3];
        int fits = 1;
        for (int i = 0; i < 2; i++)
            for (int k = 0; k < 3; k++)
                m[i][k] = up > 0 ? row[i][k] * r / (len << up) : row[i][k] * r * ((i64)1 << -up) / len;
        for (int k = 0; k < 3; k++)
            m[2][k] = n[k];
        for (int i = 0; i < 3; i++) {
            s.rays.o[i] = dot(m[i], world.rays.o) >> 20, s.rays.x[i] = dot(m[i], world.rays.x) >> 20, s.rays.y[i] = dot(m[i], world.rays.y) >> 20;
            s.offset[i] = turned(m[i], eye);
            for (int c = 0; c < 4; c++) {
                const i64 at = s.rays.o[i] + (c & 1 ? s.rays.x[i] * (b[2] - b[0]) : 0) + (c & 2 ? s.rays.y[i] * FR_H : 0);
                fits &= at < (i64)1 << 33 && at > -((i64)1 << 33);
            }
        }
        if (fits || r < 2)
            break;
    }
    s.r = (int32_t)r;
    keep(&s, b[1], b[3]);
}

/* ---- a flat shape that shows through ---- */

struct veil {                          /* a triangle, its corners from the top down */
    int32_t x[3], y[3], z[3], a[3];    /* where, in 1/256 pixel; its depth, as fr_z's; how much of it, of 256 */
    uint32_t rgb;
};
struct edge { i64 x, z, a; };          /* where a side crosses a row; a in 1/65536 */

static struct edge crossing(const struct veil *t, int i, int j, int y)
{
    const i64 k = t->y[j] - t->y[i], m = y - t->y[i];
    return (struct edge){ t->x[i] + ((i64)t->x[j] - t->x[i]) * m / k, t->z[i] + ((i64)t->z[j] - t->z[i]) * m / k,
                          t->a[i] * 256 + (i64)(t->a[j] - t->a[i]) * 256 * m / k };
}

static void veil_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct veil *t = arg;
    (void)px;
    for (int row = y0; row < y1; row++) {
        const int y = row * 256 + 128;
        if (y < t->y[0] || y >= t->y[2])
            continue;
        const int k = y >= t->y[1];    /* the shorter sides' */
        struct edge l = crossing(t, 0, 2, y), r = crossing(t, k, k + 1, y);
        if (l.x > r.x) {
            const struct edge was = l;
            l = r, r = was;
        }
        int x = (int)((l.x + 127) >> 8), end = (int)((r.x + 127) >> 8);
        x = x < fr_wx0 ? fr_wx0 : x, end = end > fr_wx1 ? fr_wx1 : end;
        if (x >= end)
            continue;
        const i64 wide = r.x - l.x, in = x * 256 + 128 - l.x, dz = (r.z - l.z) * 256 / wide, da = (r.a - l.a) * 256 / wide;
        i64 z = l.z + (r.z - l.z) * in / wide, a = l.a + (r.a - l.a) * in / wide;
        for (int i = row * FR_W + x, last = row * FR_W + end; i < last; i++, z += dz, a += da)
            if (z > fr_z[i] && a > 255)
                fr_blend_fast(i, t->rgb, a > 65535 ? 256 : (unsigned)(a >> 8));
    }
}

struct veiled { i64 r, u, a, k; };

/* how far inside: before the eye; and in a square far larger than the picture, for what a corner's pixels can be */
static i64 inside(const struct veiled *c, int side)
{
    const i64 most = (i64)16384 * c->a;
    return side == 0 ? c->a - VW_NEAR : most + (side & 1 ? 1 : -1) * (side > 2 ? c->u : c->r) * VW_F;
}

void decal_veil(const struct view *v, const int32_t (*p)[3], const int *alpha, int n, uint32_t rgb, int nearer)
{
    struct veiled c[2][8 + 5];
    int from = 0;

    if (n < 3 || n > 8 || nearer < 0 || nearer > 1023)
        return;
    for (int i = 0; i < n; i++) {
        const struct cam e = vw_cam(v, p[i][0], p[i][1], p[i][2]);
        c[0][i] = (struct veiled){ e.r, e.u, e.a, alpha[i] < 0 ? 0 : alpha[i] > 256 ? 256 : alpha[i] };
    }
    for (int side = 0; side < 5; side++) {
        const struct veiled *in = c[from];
        struct veiled *out = c[!from];
        int m = 0, cut = 0;
        for (int i = 0; i < n; i++)
            cut |= inside(in + i, side) < 0;
        if (!cut)
            continue;
        for (int i = 0; i < n; i++) {
            const struct veiled *a = in + i, *b = in + (i + 1) % n;
            i64 da = inside(a, side), db = inside(b, side);
            if (da >= 0)
                out[m++] = *a;
            if ((da >= 0) != (db >= 0)) {
                if (da < 0) {          /* from the inside out, whichever way the side is gone along: two shapes' shared side is cut alike */
                    const struct veiled *was = a;
                    const i64 d = da;
                    a = b, b = was, da = db, db = d;
                }
                const i64 k = da * 65536 / (da - db);
                out[m++] = (struct veiled){ a->r + ((b->r - a->r) * k >> 16), a->u + ((b->u - a->u) * k >> 16), a->a + ((b->a - a->a) * k >> 16), a->k + ((b->k - a->k) * k >> 16) };
            }
        }
        n = m, from = !from;
        if (n < 3)
            return;
    }
    for (int i = 1; i + 1 < n; i++) {
        const struct veiled *o[3] = { c[from], c[from] + i, c[from] + i + 1 };
        struct veil t = { .rgb = rgb & 0xffffff };
        int32_t y[3], x0 = INT32_MAX, x1 = INT32_MIN;
        int by[3] = { 0, 1, 2 };
        for (int k = 0; k < 3; k++)
            y[k] = (int32_t)(FR_H * 128 - o[k]->u * VW_F * 256 / o[k]->a);
        for (int k = 0; k < 3; k++) {  /* the first two, the last two, the first two again */
            const int j = k & 1, was = by[j];
            if (y[was] > y[by[j + 1]])
                by[j] = by[j + 1], by[j + 1] = was;
        }
        for (int k = 0; k < 3; k++) {
            const struct veiled *e = o[by[k]];
            const i64 z = FR_ZK * 1024 / (e->a * (1024 - nearer));
            t.x[k] = (int32_t)(FR_W * 128 + e->r * VW_F * 256 / e->a), t.y[k] = y[by[k]];
            t.z[k] = z > INT32_MAX ? INT32_MAX : (int32_t)z, t.a[k] = (int32_t)e->k;
            x0 = t.x[k] < x0 ? t.x[k] : x0, x1 = t.x[k] > x1 ? t.x[k] : x1;
        }
        int top = t.y[0] >> 8, foot = (t.y[2] >> 8) + 1;
        top = top < fr_wy0 ? fr_wy0 : top, foot = foot > fr_wy1 ? fr_wy1 : foot;
        x0 >>= 8, x1 = (x1 >> 8) + 1;
        x0 = x0 < fr_wx0 ? fr_wx0 : x0, x1 = x1 > fr_wx1 ? fr_wx1 : x1;
        if (top >= foot || x0 >= x1)
            continue;
#if RD_LIST
        if (fr_listing) {              /* list.h's FR_OP_TRI */
            struct fr_op *to = fr_list_op(FR_OP_TRI, x0, top, x1, foot);
            _Static_assert(sizeof t <= sizeof to->v, "a triangle's words");
            if (to)
                __builtin_memcpy(to->v, &t, sizeof t);
            continue;
        }
#endif
        struct veil *to = fr_defer(veil_job, top, foot, sizeof t);
        if (to)
            *to = t;
    }
}
