/* pass.c: what a game lays over a whole frame (pass.h), on the frame's
   buffers or kept for a GPU (list.h's struct fr_op, web/gpu.js, which
   does these sums over again: change both). */

#include "game.h"
#include "pass.h"
#include "frame.h"
#include "../base/fix.h"

#if RD_BANDS
#error "render/pass.c is for a picture drawn at once, not in bands (frame.h)"
#endif

static int least(int a, int b) { return a < b ? a : b; }
static int most(int a, int b) { return a > b ? a : b; }

/* ---- an image over what is drawn ---- */

void fr_lay(const struct view *v, const struct fr_laid *l)
{
    const int n = l->axis, u = n == 0 ? 2 : 0, w = n == 1 ? 2 : 1;   /* the box's thickness; across the image; down it */
    int x0 = FR_W, y0 = FR_H, x1 = 0, y1 = 0;
    struct vw_rays d;

    for (int j = 0; j < 8; j++) {
        int32_t q[3];
        for (int k = 0; k < 3; k++)
            q[k] = l->p[k] + (j >> k & 1 ? 1 : -1) * (k == n ? l->depth : l->r);
        struct cam c = vw_cam(v, q[0], q[1], q[2]);
        if (c.a < VW_NEAR)
            return;
        i64 x = FR_W / 2 + (i64)c.r * VW_F / c.a, y = FR_H / 2 - (i64)c.u * VW_F / c.a;
        x0 = x < x0 ? (int)x : x0, x1 = x > x1 ? (int)x : x1;
        y0 = y < y0 ? (int)y : y0, y1 = y > y1 ? (int)y : y1;
    }
    x0 = most(x0, 0), y0 = most(y0, 0), x1 = least(x1, FR_W - 1), y1 = least(y1, FR_H - 1);
    if (x0 > x1 || y0 > y1)
        return;
    /* Where what is at a pixel lies: the eye and its ray, Q30, times how
       far ahead it is. */
    vw_depth_rays(v, &d);
    for (int k = 0; k < 3; k++)
        d.o[k] = d.o[k] * 32768 / VW_F, d.x[k] = d.x[k] * 32768 / VW_F, d.y[k] = d.y[k] * 32768 / VW_F;
    const int32_t off[3] = { v->x - l->p[0], v->y - l->p[1], v->z - l->p[2] };
    const i64 r = l->r, texels = ((i64)l->side << 29) / r;
#if RD_LIST
    if (fr_listing) {
        struct fr_op *o = fr_list_op(FR_OP_LAY, x0, y0, x1 + 1, y1 + 1);
        const int to[3] = { u, w, n };
        if (o) {
            for (int k = 0; k < 3; k++)
                o->v[k] = (int32_t)(d.o[to[k]] >> 2), o->v[3 + k] = (int32_t)(d.x[to[k]] >> 2), o->v[6 + k] = (int32_t)(d.y[to[k]] >> 2), o->v[9 + k] = off[to[k]];
            o->v[12] = l->r, o->v[13] = l->depth, o->v[14] = l->side, o->v[15] = l->at - l->p[n];
            o->v[16] = l->light | l->pane << 8 | (w == 1) << 9;
            o->img = l->img;
        }
        return;
    }
#endif
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            int i = y * FR_W + x;
            int32_t z = fr_z[i];
            if (z <= 1 || fr_iz[i] != z)
                continue;
            i64 ru = d.o[u] + d.x[u] * x + d.y[u] * y, rw = d.o[w] + d.x[w] * x + d.y[w] * y, rn = d.o[n] + d.x[n] * x + d.y[n] * y;
            i64 h = (i64)off[n] * z + rn * 256, lim = (i64)l->depth * z, du, dw;
            if (h < -lim || h > lim)
                continue;
            if (l->pane && rn) {
                i64 s = l->at - l->p[n] - off[n];
                du = off[u] + ru * s / rn, dw = off[w] + rw * s / rn;
            } else {
                i64 a = FR_ZK / z;
                du = off[u] + (ru * a >> 30), dw = off[w] + (rw * a >> 30);
            }
            if (du < -r || du >= r || dw < -r || dw >= r)
                continue;
            int tx = (int)((du + r) * texels >> 30), ty = (int)((dw + r) * texels >> 30);
            uint32_t c = l->img[(w == 1 ? l->side - 1 - ty : ty) * l->side + tx], al = c >> 24;
            if (!al)
                continue;
            uint32_t o = fr_ic[i], m = o & 0xff000000u, g = fr_g[i], lv = g >> 8 & 255;
            for (int sh = 0; sh < 24; sh += 8)
                m |= ((o >> sh & 255) * (255 - al) + (c >> sh & 255) * al) / 255 << sh;
            fr_ic[i] = m;
            lv = (lv * (255 - al) + l->light * al) / 255;
            fr_g[i] = (g & ~0xff00u) | lv << 8;
        }
}

/* ---- a hole, and what is drawn through it ---- */

static uint8_t mask[FR_MAX_W * FR_MAX_H];
static int32_t depth[FR_MAX_W * FR_MAX_H];

int fr_open(const struct dv *d, int n, int ramp)
{
    const struct dr_img *img = dr_img;

    dr_img = 0;
#if RD_LIST
    if (fr_listing) {
        uint32_t was = fr_list.ntri;
        fr_list_cut(FR_CUT_HOLE);
        dr_poly(d, n, ramp, DR_OWN | DR_FLAT);
        dr_img = img;
        if (fr_list.ntri == was) {
            fr_list_uncut();
            return 0;
        }
        fr_list_cut(FR_CUT_IN);
        return 1;
    }
#endif
    uint8_t *mark = dr_mark;
    dr_mark = mask;
    dr_box[0] = FR_W, dr_box[1] = FR_H;
    dr_box[2] = dr_box[3] = 0;
    dr_poly(d, n, ramp, DR_OWN | DR_FLAT);
    dr_mark = mark;
    dr_img = img;
    if (!dr_box[3])
        return 0;
    /* behind the hole nothing is drawn yet; all else is nearer than anything */
    for (int i = 0; i < FR_W * FR_H; i++)
        depth[i] = fr_z[i], fr_z[i] = mask[i] ? 0 : INT32_MAX;
    return 1;
}

void fr_shut(void)
{
#if RD_LIST
    if (fr_listing) {
        fr_list_cut(FR_CUT_OUT);
        return;
    }
#endif
    for (int i = 0; i < FR_W * FR_H; i++) {
        if (!mask[i])
            fr_z[i] = depth[i];
        mask[i] = 0;
    }
}

/* ---- the shadows under what stands on a floor ---- */

/* each in the eye's own level frame: right, ahead, and how far below */
static struct shadow { int32_t r, h, y, radius, strength; } kept[96];
static int nkept;

void fr_shadow(const struct view *v, int32_t x, int32_t y, int32_t z, int32_t radius, int strength)
{
    i64 dx = x - v->x, dz = z - v->z;
    struct shadow p = { (int32_t)((dx * v->cy - dz * v->sy) >> 14), (int32_t)((dx * v->sy + dz * v->cy) >> 14), v->y - y, radius, strength };

    if (p.y > 0 && radius > 0 && nkept < (int)(sizeof kept / sizeof *kept))
        kept[nkept++] = p;
}

#if RD_LIST
/* the box on the picture a shadow lies in: its square's corners, or all of it with one behind the eye */
static void shadow_box(const struct view *v, const struct shadow *p, int b[4])
{
    b[0] = FR_W, b[1] = FR_H, b[2] = b[3] = 0;
    for (int j = 0; j < 4; j++) {
        i64 h = p->h + (j & 1 ? p->radius : -p->radius), r = p->r + (j & 2 ? p->radius : -p->radius);
        i64 a = (h * v->cp - (i64)p->y * v->sp) >> 14, u = (h * v->sp + (i64)p->y * v->cp) >> 14;
        if (a < VW_NEAR) {
            b[0] = b[1] = 0, b[2] = FR_W, b[3] = FR_H;
            return;
        }
        i64 x = FR_W / 2 + r * VW_F / a, y = FR_H / 2 + u * VW_F / a;
        x = x < 0 ? 0 : x > FR_W ? FR_W : x, y = y < 0 ? 0 : y > FR_H ? FR_H : y;
        b[0] = least(b[0], (int)x), b[1] = least(b[1], (int)y), b[2] = most(b[2], (int)x), b[3] = most(b[3], (int)y);
    }
    b[0] = most(b[0] - 2, 0), b[1] = most(b[1] - 2, 0), b[2] = least(b[2] + 2, FR_W), b[3] = least(b[3] + 2, FR_H);
}
#endif

void fr_shadows(const struct view *v)
{
    for (int j = 0; j < nkept; j++) {
        struct shadow p = kept[j];
        const int32_t r2 = p.radius * p.radius;
#if RD_LIST
        if (fr_listing) {
            int b[4];
            shadow_box(v, &p, b);
            struct fr_op *o = b[0] < b[2] && b[1] < b[3] ? fr_list_op(FR_OP_SHADOW, b[0], b[1], b[2], b[3]) : 0;
            if (o)
                o->v[0] = p.r, o->v[1] = p.h, o->v[2] = p.y, o->v[3] = p.radius, o->v[4] = p.strength, o->v[5] = v->sp, o->v[6] = v->cp;
            continue;
        }
#endif
        /* A row of a level floor is one depth. What is on it is darkened,
           its image and all, and not what stands before it. */
        for (int row = 0; row < FR_H; row++) {
            int down = (2 * row + 1 - FR_H) * v->cp - 2 * VW_F * v->sp;
            if (down <= 0)
                continue;
            i64 deep = (i64)p.y * (2 * VW_F) * FX_ONE / down;
            if (deep < VW_NEAR || deep > 40 * FX_M)
                continue;
            int a = (int)deep;
            int dh = (int)(((i64)a * FX_ONE + (i64)p.y * v->sp) / v->cp - p.h);
            if (dh >= p.radius || dh <= -p.radius)
                continue;
            int x0 = most(0, FR_W / 2 + (p.r - p.radius) * VW_F / a - 1);
            int x1 = least(FR_W, FR_W / 2 + (p.r + p.radius) * VW_F / a + 1);
            int z = (int)(FR_ZK / a);
            for (int x = x0; x < x1; x++) {
                int i = row * FR_W + x, off = fr_z[i] - z;
                if (off > z / 200 || off < -(z / 200))
                    continue;
                int dx = (2 * x + 1 - FR_W) * a / (2 * VW_F) - p.r;
                int d = dx * dx + dh * dh;
                if (d >= r2)
                    continue;
                int k = (int)((i64)(r2 - d) * 256 / r2);
                int l = fr_g[i] >> 8 & 255;
                fr_g[i] -= (uint32_t)((i64)l * p.strength * k * k >> 24) << 8;
            }
        }
    }
    nkept = 0;
}

/* ---- the finished picture ---- */

#if RD_LIST
/* what comes next is done before anything but a fr_paint is */
static void in_order(void)
{
    if (fr_list.nop > fr_list.finished && fr_list.op[fr_list.nop - 1].kind != FR_OP_PAINT)
        fr_list.lacks |= FR_LACKS_ORDER;
}

void fr_paint(const char *glsl, const void *data, int n)
{
    struct fr_op *o;

    if (!fr_list.listed)
        return;
    in_order();
    o = fr_list_op(FR_OP_PAINT, 0, 0, 0, 0);
    if (o)
        o->img = (const uint32_t *)glsl, o->v[0] = (int32_t)(uintptr_t)data, o->v[1] = n;
}
#endif

static int spared(uint32_t c, const struct fr_spare *s)
{
    return (c >> 8 & 255) >= s->green && (c & 255) < s->blue && (c >> 16 & 255) < s->red;
}

void fr_dim(uint32_t *px, int x0, int y0, int x1, int y1, int keep, const struct fr_spare *spare)
{
    x0 = most(x0, 0), y0 = most(y0, 0), x1 = least(x1, FR_W), y1 = least(y1, FR_H);
    if (x0 >= x1 || y0 >= y1)
        return;
#if RD_LIST
    if (fr_list.listed) {              /* the GPU's picture by the op; what the game has laid, here */
        struct fr_op *o = fr_list_op(FR_OP_DIM, x0, y0, x1, y1);
        if (o)
            o->v[0] = keep, o->v[1] = spare ? spare->green : 256, o->v[2] = spare ? spare->red : 0, o->v[3] = spare ? spare->blue : 0;
        for (int y = y0; y < y1; y++)
            for (uint32_t *p = px + y * FR_W + x0, *e = p + x1 - x0; p < e; p++)
                if (*p != FR_CLEAR && !(spare && !(*p >> 24) && spared(*p, spare)))
                    *p = (*p & 0xff000000u) | (fr_keep(*p, (uint32_t)keep) & 0xffffff);
        return;
    }
#endif
    for (int y = y0; y < y1; y++)
        for (uint32_t *p = px + y * FR_W + x0, *e = p + x1 - x0; p < e; p++)
            if (!spare || !spared(*p, spare))
                *p = fr_keep(*p, (uint32_t)keep);
}

void fr_toward(uint32_t *px, const struct fr_hue *h)
{
    const int of = h->of;
    int show = 0;                      /* how much of the GPU's picture shows through a pixel, of 256 */

#if RD_LIST
    if (fr_list.listed) {
        struct fr_op *o = fr_list_op(FR_OP_TOWARD, 0, 0, FR_W, FR_H);
        if (o)
            for (int k = 0; k < 3; k++)
                o->v[k] = h->to[k], o->v[3 + k] = h->by[k], o->v[6] = of;
    }
#endif
    for (int i = 0; i < FR_W * FR_H; i++) {
        uint32_t c = px[i];
        int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
#if RD_LIST
        if (fr_list.listed) {
            if (c == FR_CLEAR)
                continue;
            show = (int)(c >> 24) + (int)(c >> 31);
        }
#endif
        r += (h->to[0] * (256 - show) / 256 - r) * h->by[0] / of;
        g += (h->to[1] * (256 - show) / 256 - g) * h->by[1] / of;
        b += (h->to[2] * (256 - show) / 256 - b) * h->by[2] / of;
        px[i] = (RD_LIST ? c & 0xff000000u : 0) | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
    }
}

static int32_t clamp(int32_t a, int32_t lo, int32_t hi) { return a < lo ? lo : a > hi ? hi : a; }

/* fr_grade's sums, of one pixel's colour at (x, y); web/gpu.js does them again */
static uint32_t graded(uint32_t c, int32_t x, int32_t y, const struct fr_grade *g)
{
    int32_t ch[3] = { (int32_t)(c >> 16 & 255), (int32_t)(c >> 8 & 255), (int32_t)(c & 255) };
    const int32_t l = (ch[0] * 77 + ch[1] * 150 + ch[2] * 29) >> 8;
    for (int k = 0; k < 3; k++) {
        int32_t u = l + ((ch[k] - l) * g->sat >> 8);
        ch[k] = clamp(128 + ((u - 128) * g->contrast >> 8), 0, 255);
    }
    if (g->tint) {
        int32_t at = clamp((l - g->bright) * 256 / (g->bright_span ? g->bright_span : 1), 0, 256)
                   * clamp((g->high - y) * 256 / (g->high_span ? g->high_span : 1), 0, 256) >> 8;
        int32_t f = clamp(y * 256 / (g->low_y ? g->low_y : 1), 0, 256);
        for (int k = 0; k < 3; k++) {
            int32_t t = g->top[k] + ((g->low[k] - g->top[k]) * f >> 8);
            ch[k] -= (ch[k] - (ch[k] * t >> 8)) * at * g->tint >> 11;
        }
    }
    if (g->most) {
        int32_t dx = (x - g->cx) * 256 / g->rx, dy = (y - g->cy) * 256 / g->ry;
        int32_t d = (dx * dx + (dy * dy * g->tall >> 8)) >> 8;
        int32_t v = clamp((d - g->from) * g->most / g->span, 0, g->most);
        for (int k = 0; k < 3; k++)
            ch[k] += (g->edge[k] - ch[k]) * v >> 8;
    }
    if (g->wmost) {
        int32_t dx = x - g->wx, dy = y - g->wy;
        int32_t w = clamp(g->wmost - (dx * dx + dy * dy * g->wtall) / g->wdiv, 0, g->wmost);
        for (int k = 0; k < 3; k++)
            ch[k] += w * g->warm[k] / g->of;
    }
    return (uint32_t)clamp(ch[0], 0, 255) << 16 | (uint32_t)clamp(ch[1], 0, 255) << 8 | (uint32_t)clamp(ch[2], 0, 255);
}

#if RD_LIST
static int32_t pair(int a, int b) { return (int32_t)((uint32_t)(uint16_t)a | (uint32_t)(uint16_t)b << 16); }
static int32_t rgb(const uint8_t c[3], int top) { return (int32_t)((uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2] | (uint32_t)top << 24); }
#endif

void fr_grade(uint32_t *px, const struct fr_grade *g)
{
#if RD_LIST
    if (fr_list.listed) {              /* the GPU's picture by the op; what the game has laid, here */
        struct fr_op *o = fr_list_op(FR_OP_GRADE, 0, 0, FR_W, FR_H);
        if (o) {
            const int32_t v[14] = { pair(g->sat, g->contrast), rgb(g->top, g->bright), rgb(g->low, g->bright_span),
                                    pair(g->high, g->high_span), pair(g->low_y, g->tint), rgb(g->edge, g->of),
                                    pair(g->cx, g->cy), pair(g->rx, g->ry), pair(g->tall, g->from), pair(g->span, g->most),
                                    rgb(g->warm, 0), pair(g->wx, g->wy), pair(g->wtall, g->wmost), g->wdiv };
            for (int k = 0; k < 14; k++)
                o->v[k] = v[k];
        }
        for (int y = 0; y < FR_H; y++)
            for (int x = 0; x < FR_W; x++) {
                uint32_t c = px[y * FR_W + x], show = (c >> 24) + (c >> 31), own = 256 - show;
                if (c == FR_CLEAR || !own)
                    continue;
                if (!show) {
                    px[y * FR_W + x] = graded(c, x, y, g);
                    continue;
                }
                /* its own colour, as if all of it, graded, and as much of it again */
                uint32_t r = (c >> 16 & 255) * 256 / own, gg = (c >> 8 & 255) * 256 / own, b = (c & 255) * 256 / own;
                uint32_t d = graded((r > 255 ? 255 : r) << 16 | (gg > 255 ? 255 : gg) << 8 | (b > 255 ? 255 : b), x, y, g);
                px[y * FR_W + x] = (c & 0xff000000u) | ((d >> 16 & 255) * own >> 8) << 16 | ((d >> 8 & 255) * own >> 8) << 8 | ((d & 255) * own >> 8);
            }
        return;
    }
#endif
    for (int y = 0; y < FR_H; y++)
        for (int x = 0; x < FR_W; x++)
            px[y * FR_W + x] = graded(px[y * FR_W + x], x, y, g);
}

/* ---- a sheet of liquid ---- */

static uint32_t blend(uint32_t c, uint32_t b, int32_t t)   /* t of 256 of the way to b; the top byte none */
{
    t = clamp(t, 0, 256);
    return ((((c & 0xff00ff) * (uint32_t)(256 - t) + (b & 0xff00ff) * (uint32_t)t) >> 8) & 0xff00ff)
         | ((((c & 0x00ff00) * (uint32_t)(256 - t) + (b & 0x00ff00) * (uint32_t)t) >> 8) & 0x00ff00);
}

static int32_t root(i64 v) { return v <= 0 ? 0 : (int32_t)fx_sqrt((uint64_t)v); }

void fr_sea(const struct view *v, uint32_t *px, const struct fr_sea *s)
{
    struct vw_rays rs;
    vw_depth_rays(v, &rs);
    /* the rays' length ahead: the same for every pixel of depth rays */
    i64 dm[3];
    for (int k = 0; k < 3; k++)
        dm[k] = (rs.o[k] + rs.x[k] * (FR_W / 2) + rs.y[k] * (FR_H / 2)) >> (VW_FINE + 4);
    struct cam mc = vw_cam(v, (int32_t)(v->x + dm[0]), (int32_t)(v->y + dm[1]), (int32_t)(v->z + dm[2]));
    const i64 ahead = mc.a > 0 ? mc.a : 1;         /* Q12 m a ray's length */
    const i64 h = (i64)v->y - s->y;                /* the eye over the surface, Q12 m: < 0 under */
    const int under = h < 0;
    const i64 nh = -h;
    const int32_t tick = s->tick;
#define ON_DISC(x, y) (s->rad && ((x) - s->cx) * ((x) - s->cx) + ((y) - s->cy) * ((y) - s->cy) <= s->rad * s->rad)

#if RD_LIST
    if (fr_list.listed) {              /* the GPU's picture by the op; the rays shifted to fit a word */
        static uint32_t below[FR_MAX_W * FR_MAX_H];   /* the game's own pixels laid before it, under it */
        struct fr_op *o = fr_list_op(FR_OP_SEA, 0, 0, FR_W, FR_H), *m = o ? fr_list_op(FR_OP_SEA_MORE, 0, 0, 0, 0) : 0;
        if (o && m) {
            for (int i = 0; i < FR_W * FR_H; i++)
                below[i] = px[i], px[i] = FR_CLEAR;
            o->img = below;
            i64 most = 1;
            for (int k = 0; k < 3; k++) {
                i64 a[3] = { rs.o[k], rs.x[k] * FR_W, rs.y[k] * FR_H };
                for (int j = 0; j < 3; j++)
                    most = a[j] < 0 && -a[j] > most ? -a[j] : a[j] > most ? a[j] : most;
            }
            int shift = 0;
            while (most >> shift >= (i64)1 << 29)
                shift++;
            o->v[0] = (int32_t)h, o->v[1] = (int32_t)ahead, o->v[2] = shift;
            for (int k = 0; k < 3; k++)
                o->v[3 + k] = (int32_t)(rs.o[k] >> shift), o->v[6 + k] = (int32_t)(rs.x[k] >> shift), o->v[9 + k] = (int32_t)(rs.y[k] >> shift);
            o->v[12] = tick, o->v[13] = s->clear, o->v[14] = s->murk;
            o->v[15] = (int32_t)((uint32_t)(uint16_t)s->cx | (uint32_t)(uint16_t)s->cy << 16), o->v[16] = s->rad;
            const int32_t more[9] = { s->a, (int32_t)s->crest, (int32_t)s->trough, (int32_t)s->deep, (int32_t)s->far,
                                      (int32_t)s->glint, (int32_t)s->fleck, v->x, v->z };
            for (int k = 0; k < 9; k++)
                m->v[k] = more[k];
        }
        return;
    }
#endif
    for (int y = 0; y < FR_H; y++) {
        /* the rays along the row, stepped: the unshifted ray at its first pixel and its step across */
        i64 r0[3];
        for (int k = 0; k < 3; k++)
            r0[k] = rs.o[k] + rs.y[k] * y;
        /* a row all looking up from over the surface meets none of it */
        if (!under && r0[1] >= 0 && r0[1] + rs.x[1] * (FR_W - 1) >= 0)
            continue;
        int have = 0;
        int32_t graze = 0;
        i64 a_hit = 0;
        uint32_t base = 0, glint = 0;
        for (int x = 0; x < FR_W; x++, r0[0] += rs.x[0], r0[1] += rs.x[1], r0[2] += rs.x[2]) {
            int i = y * FR_W + x;
            i64 d[3] = { r0[0] >> (VW_FINE + 4), r0[1] >> (VW_FINE + 4), r0[2] >> (VW_FINE + 4) };
            int32_t z = fr_z[i];
            if (!under) {
                if (d[1] >= 0) {
                    have = 0;
                    continue;
                }
                /* drawn over the surface, told before any division: the surface's depth along the ray,
                   h ahead / -d[1], past what was drawn's, FR_ZK / z */
                if (z && h * ahead * z >= FR_ZK * -d[1]) {
                    have = 0;
                    continue;
                }
                if (!have || !(x & 1)) {
                    i64 q = (nh << 16) / d[1];   /* the eye's height over the ray's drop, Q16 */
                    a_hit = ahead * q >> 16;
                    i64 hx = v->x + (d[0] * q >> 16), hz = v->z + (d[2] * q >> 16);
                    i64 dl = root(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    graze = 256 - clamp((int32_t)(-d[1] * 256 / (dl ? dl : 1)), 0, 256);   /* 256 skimming */
                    /* two drifting waves hundreds of metres long, lighter on their crests */
                    int32_t wv = fx_sin((uint32_t)((hx >> 4) + (hz >> 5) + tick * 300) & 0xffff)
                               + fx_sin((uint32_t)((hz >> 4) - (hx >> 6) - tick * 230) & 0xffff);
                    base = blend(s->trough, s->crest, 128 + wv / 256);
                    glint = fx_hash((uint32_t)(hx >> 13), (uint32_t)(hz >> 13) * 31u + (uint32_t)(tick >> 3));
                    have = 1;
                }
                /* drawn over the surface: past 1 km, never under it */
                if (z && (a_hit > (i64)FX_M * 1000 || a_hit * z >= FR_ZK))
                    continue;
                /* what was drawn's depth, Q12 m (far for none): `clear` or more under the surface is as deep
                   as the tint goes, told without the division (the disc reads it) */
                i64 a_pix = !z ? (i64)FX_M * 400 : (a_hit + s->clear) * z <= FR_ZK && !ON_DISC(x, y) ? a_hit + s->clear : FR_ZK / z;
                if (a_hit >= a_pix)
                    continue;
                uint32_t col = base;
                if (!z) {
                    px[i] = blend(col, s->far, clamp((int32_t)(a_hit / (FX_M / 2)), 0, 230) * graze / 256);
                    continue;
                }
                col = blend(col, s->far, graze * graze >> 9);
                if ((glint & 1023) < 3)
                    col = blend(col, s->glint, 200);
                else if ((glint & 511) < 6)
                    col = blend(col, s->fleck, 150);
                i64 deep = a_pix - a_hit;      /* how far under the surface what was drawn is, along the ray */
                int32_t t = clamp((int32_t)(deep * 256 / s->clear), 0, 256);
                if (a_pix <= s->a && ON_DISC(x, y))
                    t /= 3;
                col = blend(col, s->deep, t * 3 / 4);
                px[i] = blend(px[i], col, 110 + t * 145 / 256);
            } else {
                /* the eye under it: what is seen through it, the farther the murkier, `murk` or more as murky
                   as it goes, told without the division (the disc reads it) */
                i64 a_pix = !z ? (i64)FX_M * 400 : (i64)s->murk * z <= FR_ZK && !ON_DISC(x, y) ? (i64)s->murk : FR_ZK / z;
                i64 w = a_pix;
                if (d[1] > 0 && nh * ahead < (i64)s->murk * d[1] && nh * ahead < w * d[1]) {   /* the surface nearer than both */
                    i64 a_up = nh * ahead / d[1];
                    if (a_up < w)
                        w = a_up;
                }
                /* lighter near the eye, so what is a few metres ahead reads */
                int32_t t = clamp((int32_t)(w * 256 / s->murk), 0, 256);
                if (a_pix <= s->a && ON_DISC(x, y))
                    t = t * 2 / 3;
                uint32_t col = blend(s->trough, s->deep, t);
                px[i] = blend(px[i], col, 40 + (t * t >> 8) * 216 / 256);
            }
        }
    }
#undef ON_DISC
}

void fr_light(const struct view *v, uint32_t *px, const struct fr_lit *l)
{
    const int n = least(l->n, FR_LAMPS);
    struct { struct cam c; i64 reach; } at[FR_LAMPS];
    static uint32_t none[FR_MAX_H];

    for (int i = 0; i < n; i++)
        at[i].c = vw_cam(v, l->lamp[i].x, l->lamp[i].y, l->lamp[i].z), at[i].reach = l->lamp[i].reach;
#if RD_LIST
    if (fr_list.listed) {              /* the lamps after it, two an op, on no pixels of their own */
        struct fr_op *o = fr_list_op(FR_OP_LIGHT, 0, 0, FR_W, FR_H);
        if (o)
            o->v[0] = n, o->v[1] = l->all[0], o->v[2] = l->all[1], o->v[3] = l->all[2], o->v[4] = (int32_t)l->none[0], o->v[5] = (int32_t)l->none[1];
        for (int i = 0; i < n; i++) {
            if (!(i & 1) && !(o = fr_list_op(FR_OP_LAMPS, 0, 0, 0, 0)))
                return;
            int32_t *to = o->v + 1 + (i & 1) * 8;
            to[0] = at[i].c.r, to[1] = at[i].c.u, to[2] = at[i].c.a, to[3] = l->lamp[i].reach;
            for (int j = 0; j < 3; j++)
                to[4 + j] = l->lamp[i].by[j];
        }
        return;
    }
#endif
    for (int y = 0; y < FR_H; y++)     /* each row's where nothing is drawn */
        for (int k = 0; k < 24; k += 8)
            none[y] = (k ? none[y] : 0) | ((l->none[0] >> k & 255) * (uint32_t)(FR_H - 1 - y) + (l->none[1] >> k & 255) * (uint32_t)y) / (FR_H - 1) << k;
    for (int y = 0; y < FR_H; y += 2)
        for (int x = 0; x < FR_W; x += 2) {
            const int32_t z = fr_z[y * FR_W + x];
            int32_t g[3] = { l->all[0], l->all[1], l->all[2] };
            if (z > 0) {               /* where it is, in the eye's frame */
                i64 a = FR_ZK / z, r = (2 * x - FR_W + 2) * a / (2 * VW_F), u = (FR_H - 2 - 2 * y) * a / (2 * VW_F);
                for (int i = 0; i < n; i++) {
                    i64 reach = at[i].reach, dr = r - at[i].c.r, du = u - at[i].c.u, da = a - at[i].c.a, d, rr = reach * reach;
                    if (dr > reach || dr < -reach || du > reach || du < -reach || da > reach || da < -reach || (d = dr * dr + du * du + da * da) >= rr)
                        continue;
                    int32_t k = (int32_t)(256 - d * 256 / rr);
                    k = k * k >> 8;
                    for (int j = 0; j < 3; j++)
                        g[j] += l->lamp[i].by[j] * k >> 8;
                }
            }
            for (int j = 0; j < 4; j++) {
                int i = (y + (j >> 1)) * FR_W + x + (j & 1);
                uint32_t c = px[i], o = 0;
                for (int k = 0; k < 3; k++)
                    o = o << 8 | (uint32_t)least((int32_t)(c >> (16 - 8 * k) & 255) * g[k] >> 8, 255);
                px[i] = fr_z[i] ? o : none[y + (j >> 1)];
            }
        }
}

/* ---- from one picture to the next ---- */

static uint32_t last[FR_MAX_W * FR_MAX_H];
#if RD_LIST
static uint32_t holds;                 /* pictures kept so far, the last of them in `last` if drawn: a list names it by its number */
static int32_t drawn;
#endif

void fr_hold(const uint32_t *px)
{
#if RD_LIST
    holds++, drawn = !fr_list.listed;
    if (fr_list.listed) {
        struct fr_op *o = fr_list_op(FR_OP_HOLD, 0, 0, 0, 0);
        if (o)
            o->v[0] = (int32_t)holds;
        return;
    }
#endif
    for (int i = 0; i < FR_W * FR_H; i++)
        last[i] = px[i];
}

void fr_held(uint32_t *px, int32_t zoom, int up, int keep)
{
#if RD_LIST
    if (fr_list.listed) {
        struct fr_op *o = fr_list_op(FR_OP_HELD, 0, 0, 0, 0);
        if (o)
            o->v[0] = (int32_t)holds, o->v[1] = zoom, o->v[2] = up, o->v[3] = keep;
        return;
    }
    if (!drawn)
        keep = 0;
#endif
    for (int y = 0; y < FR_H; y++)
        for (int x = 0; x < FR_W; x++) {
            int lx = FR_W / 2 + (int)((i64)(x - FR_W / 2) * zoom >> 16), ly = FR_H / 2 + (int)((i64)(y - FR_H / 2) * zoom >> 16);
            px[y * FR_W + x] = fr_mix(fr_keep(px[y * FR_W + x], (uint32_t)up), last[ly * FR_W + lx], keep) & 0xffffff;
        }
}

void fr_under(uint32_t *px)
{
#if RD_LIST
    if (fr_list.listed) {
        struct fr_op *o = fr_list_op(FR_OP_HELD, 0, 0, 0, 0);
        if (o)
            o->v[0] = (int32_t)holds, o->v[1] = 65536, o->v[2] = o->v[3] = 256, o->v[4] = 1;
        for (int i = 0; i < FR_W * FR_H; i++)
            px[i] = FR_CLEAR;          /* what was laid on this one goes with it */
        return;
    }
    const int none = !drawn;
#else
    const int none = 0;
#endif
    for (int i = 0; i < FR_W * FR_H; i++)
        px[i] = none ? 0 : last[i];
}

#if RD_LIST
void fr_list_glow(const struct fr_glow *k)
{
    struct fr_op *o;

    in_order();                        /* only the finish's own picture is gathered, or a fr_paint's */
    o = fr_list_op(FR_OP_GLOW, 0, 0, FR_W, FR_H);
    if (!o)
        return;
    o->v[0] = k->over, o->v[1] = k->warm_under, o->v[2] = k->warm, o->v[3] = k->cool;
    for (int c = 0; c < 3; c++)
        o->v[4 + c] = k->warm_by[c], o->v[7 + c] = k->cool_by[c];
}
#endif
