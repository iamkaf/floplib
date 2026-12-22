/* particle.c: particles (particle.h). */

#include "../floplib.h"
#include "particle.h"
#include "draw.h"
#include "list.h"

#define STEP (16 * FLOP_HZ)            /* Q16 m/s to Q12 m a tick */

static int32_t clampi_pt(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

static uint32_t rnd(struct pt_pool *f)
{
    f->seed = f->seed * 1664525u + 1013904223u;
    return f->seed >> 8;               /* 24 bits */
}

/* -range .. range, evenly */
static int32_t either(struct pt_pool *f, int32_t range)
{
    return (int32_t)((i64)range * ((int32_t)(rnd(f) & 0xffff) - 32768) >> 15);
}

void pt_init(struct pt_pool *f, struct pt_bit *bit, int n, const struct pt_kind *kind, int nkinds, uint32_t seed)
{
    f->bit = bit, f->n = n, f->kind = kind, f->nkinds = nkinds, f->seed = seed;
    f->mist = 0;
    f->wind[0] = f->wind[1] = f->wind[2] = 0;
    pt_clear(f);
}

void pt_clear(struct pt_pool *f)
{
    for (int i = 0; i < f->n; i++)
        f->bit[i].life = 0;
    f->next = 0, f->drawn = 0;
}

/* a free slot, or the one furthest through its life */
static int slot(struct pt_pool *f)
{
    int i, best = 0;
    uint32_t most = 0;

    for (i = 0; i < f->n; i++) {
        int k = (f->next + i) % f->n;
        if (!f->bit[k].life) {
            f->next = (k + 1) % f->n;
            return k;
        }
    }
    for (i = 0; i < f->n; i++) {
        uint32_t s = (uint32_t)f->bit[i].age * 65536u / f->bit[i].life;
        if (s >= most)
            most = s, best = i;
    }
    return best;
}

/* a particle's life and look as kind k begins it */
static void begin(struct pt_pool *f, struct pt_bit *b, int k)
{
    const struct pt_kind *t = f->kind + k;
    int32_t life = t->life + (int32_t)((i64)t->life * either(f, t->vary) >> 8);

    b->kind = (uint8_t)k;
    b->age = 0;
    b->life = (uint16_t)clampi_pt(life, 1, 0xffff);
}

int pt_add(struct pt_pool *f, int k, const int32_t p[3], const int32_t v[3], int size)
{
    struct pt_bit *b;
    int i;

    if (k < 0 || k >= f->nkinds || f->n <= 0)
        return -1;
    i = slot(f);
    b = f->bit + i;
    for (int c = 0; c < 3; c++)
        b->p[c] = b->e[c] = p[c], b->v[c] = v ? v[c] : 0;
    begin(f, b, k);
    size += (int32_t)((i64)size * either(f, f->kind[k].vary) >> 8);
    b->size = (uint16_t)clampi_pt(size, 1, 0xffff);
    b->turn = (uint16_t)rnd(f);
    b->spin = (int16_t)either(f, 1800);
    b->seed = (uint8_t)(rnd(f) >> 4);
    return i;
}

void pt_burst(struct pt_pool *f, int k, const int32_t p[3], const int32_t v[3], int n, int32_t spread, int32_t scatter,
              int size)
{
    for (int i = 0; i < n; i++) {
        int32_t q[3], w[3], d[3], len;
        for (int c = 0; c < 3; c++)    /* a way, any way: a point in a cube, made a direction */
            d[c] = either(f, 16384);
        len = (int32_t)fx_sqrt((uint64_t)((i64)d[0] * d[0] + (i64)d[1] * d[1] + (i64)d[2] * d[2]));
        if (len < 1024)
            d[0] = len = 16384;
        for (int c = 0; c < 3; c++) {
            int32_t u = (int32_t)(((i64)d[c] << 14) / len);   /* Q14, length one */
            int32_t how = (int32_t)(rnd(f) & 0xffff);           /* how far along it, 0 .. 1 */
            w[c] = (v ? v[c] : 0) + (int32_t)(((i64)spread * u >> 14) * (32768 + how / 2) / 65536);
            q[c] = p[c] + (int32_t)((i64)scatter * u >> 14) * (int32_t)(rnd(f) & 0xff) / 256;
        }
        pt_add(f, k, q, w, size);
    }
}

int pt_line(struct pt_pool *f, int k, const int32_t a[3], const int32_t b[3], const int32_t v[3], int size)
{
    int i = pt_add(f, k, a, v, size);

    if (i >= 0)
        for (int c = 0; c < 3; c++)
            f->bit[i].e[c] = b[c];
    return i;
}

void pt_tick(struct pt_pool *f)
{
    for (int i = 0; i < f->n; i++) {
        struct pt_bit *b = f->bit + i;
        const struct pt_kind *t;
        int32_t d[3];
        if (!b->life)
            continue;
        t = f->kind + b->kind;
        b->v[1] += t->rise;
        for (int c = 0; c < 3; c++) {
            b->v[c] = (int32_t)((i64)b->v[c] * t->drag >> 16);
            d[c] = (b->v[c] + (t->wind ? f->wind[c] : 0)) / STEP;
            b->p[c] += d[c], b->e[c] += d[c];
        }
        b->turn = (uint16_t)(b->turn + b->spin);
        if (t->trail >= 0 && t->every && b->age % t->every == 0) {
            pt_add(f, t->trail, b->p, 0, b->size);   /* put ahead of this one, it moves this tick too */
            t = f->kind + b->kind;
        }
        if (++b->age >= b->life) {
            if (t->next >= 0 && t->next < f->nkinds)
                begin(f, b, t->next);
            else
                b->life = 0;
        }
    }
}

int pt_live(const struct pt_pool *f)
{
    int n = 0;

    for (int i = 0; i < f->n; i++)
        n += f->bit[i].life != 0;
    return n;
}

uint32_t pt_digest(const struct pt_pool *f, uint32_t h)
{
    for (int i = 0; i < f->n; i++) {
        const struct pt_bit *b = f->bit + i;
        const uint32_t w[] = { (uint32_t)b->p[0], (uint32_t)b->p[1], (uint32_t)b->p[2], (uint32_t)b->v[0], (uint32_t)b->v[1],
                               (uint32_t)b->v[2], (uint32_t)b->age << 16 | b->life, (uint32_t)b->kind << 16 | b->size };
        if (!b->life)
            continue;
        for (unsigned k = 0; k < sizeof w / sizeof *w; k++)
            h = (h ^ w[k]) * 16777619u;
    }
    return h;
}

/* ---------------------------------------------------------------- drawing */

/* the eye's right, up and toward it, world vectors, Q14 */
static void eye_axes(const struct view *v, int32_t ax[3][3])
{
#if VW_ROLL
    for (int c = 0; c < 3; c++)
        ax[0][c] = v->m[0][c] >> 8, ax[1][c] = v->m[1][c] >> 8, ax[2][c] = -(v->m[2][c] >> 8);
#else
    ax[0][0] = v->cy, ax[0][1] = 0, ax[0][2] = -v->sy;
    ax[1][0] = -(v->sy * v->sp >> 14), ax[1][1] = v->cp, ax[1][2] = -(v->cy * v->sp >> 14);
    ax[2][0] = -(v->sy * v->cp >> 14), ax[2][1] = -v->sp, ax[2][2] = -(v->cy * v->cp >> 14);
#endif
}

static uint32_t polys;

static void poly(const struct dv *d, int n, int ramp)
{
    int any = 0, all = 31;

    for (int k = 0; k < n; k++)
        any |= dr_out(d[k].c), all &= dr_out(d[k].c);
    if (all)
        return;
    polys++;
    dr_poly_any(d, n, ramp, 0, any);
}

static struct dv corner(const struct view *v, const int32_t p[3], int32_t l, int32_t fade)
{
    struct dv d;

    d.c = vw_cam(v, p[0], p[1], p[2]);
    d.f = dr_fog(d.c);
    d.f += (255 - d.f) * fade >> 8;
    d.l = l < 0 ? 0 : l > 255 ? 255 : l;
    d.u = d.v = 0;
    return d;
}

/* p + a * x + b * y, x and y Q12 m, a and b Q14 */
static void off(int32_t o[3], const int32_t p[3], const int32_t *a, int32_t x, const int32_t *b, int32_t y)
{
    for (int c = 0; c < 3; c++)
        o[c] = p[c] + (int32_t)(((i64)a[c] * x + (i64)b[c] * y) >> 14);
}

/* a triangle's light from the sun, the normal its corners make, turned to the eye */
static int32_t lit(const int32_t *a, const int32_t *b, const int32_t *c, const int32_t *eye)
{
    i64 e1[3] = { (b[0] - a[0]) >> 4, (b[1] - a[1]) >> 4, (b[2] - a[2]) >> 4 };
    i64 e2[3] = { (c[0] - a[0]) >> 4, (c[1] - a[1]) >> 4, (c[2] - a[2]) >> 4 };
    i64 n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };

    while (n[0] > (1ll << 40) || n[0] < -(1ll << 40) || n[1] > (1ll << 40) || n[1] < -(1ll << 40) || n[2] > (1ll << 40)
           || n[2] < -(1ll << 40))
        n[0] >>= 4, n[1] >>= 4, n[2] >>= 4;
    if (n[0] * eye[0] + n[1] * eye[1] + n[2] * eye[2] < 0)
        n[0] = -n[0], n[1] = -n[1], n[2] = -n[2];
    return dr_light(n[0], n[1], n[2]);
}

/* a glow's level k sixteenths from its rim's darkest, or PT_CLEAR's (glow 2): a fifth as much darker */
static int32_t dimmed(int32_t l, int k, int glow)
{
    return glow > 1 ? l - l * (16 - k) / 80 : l * k / 16;
}

/* A ball of facets round p, radius r: a ring of n round a middle pushed toward the eye, or two rings when
   rings is 2, or one flat polygon when 0. glow: its middle at level l and its rim darker (2: a little); else each facet
   at l times its light. */
static void ball(const struct view *v, const int32_t ax[3][3], const struct pt_bit *b, int32_t r, int32_t l, int32_t fade,
                 int ramp, int glow, int rings)
{
    enum { N = 8 };
    int32_t rim[N][3], in[N][3], mid[3], s = b->seed;
    struct dv d[N];
    int n = rings ? N : 6, k;

    for (k = 0; k < n; k++) {
        uint32_t a = (uint32_t)(b->turn + k * 65536 / n) & 0xffff;
        int32_t lump = r + (int32_t)((i64)r * ((int32_t)(fx_hash((uint32_t)s, (uint32_t)k) & 63) - 24) >> 8);   /* -9% .. +15% */
        off(rim[k], b->p, ax[0], (int32_t)((i64)lump * fx_cos(a) >> 14), ax[1], (int32_t)((i64)lump * fx_sin(a) >> 14));
    }
    if (!rings) {                      /* a few pixels across: one face */
        for (k = 0; k < n; k++)
            d[k] = corner(v, rim[k], glow ? l : l * 3 / 4, fade);
        poly(d, n, ramp);
        return;
    }
    off(mid, b->p, ax[2], rings == 2 ? r : r * 4 / 5, ax[0], 0);
    if (rings == 2)
        for (k = 0; k < n; k++) {
            uint32_t a = (uint32_t)(b->turn + k * 65536 / n + 32768 / n) & 0xffff;
            int32_t q = r * 5 / 8, t[3];
            off(t, b->p, ax[0], (int32_t)((i64)q * fx_cos(a) >> 14), ax[1], (int32_t)((i64)q * fx_sin(a) >> 14));
            off(in[k], t, ax[2], r * 3 / 4, ax[0], 0);
        }
    for (k = 0; k < n; k++) {
        int j = (k + 1) % n;
        struct dv t[3];
        if (rings == 1) {
            int32_t ll = glow ? -1 : l * lit(mid, rim[k], rim[j], ax[2]) >> 8;
            t[0] = corner(v, mid, glow ? l : ll, fade);
            t[1] = corner(v, rim[k], glow ? dimmed(l, 9, glow) : ll, fade);
            t[2] = corner(v, rim[j], glow ? dimmed(l, 9, glow) : ll, fade);
            poly(t, 3, ramp);
            continue;
        }
        {                              /* the middle to the inner ring, then the inner ring to the rim */
            int32_t ll = glow ? -1 : l * lit(mid, in[k], in[j], ax[2]) >> 8;
            t[0] = corner(v, mid, glow ? l : ll, fade);
            t[1] = corner(v, in[k], glow ? dimmed(l, 13, glow) : ll, fade);
            t[2] = corner(v, in[j], glow ? dimmed(l, 13, glow) : ll, fade);
            poly(t, 3, ramp);
        }
        {
            int32_t ll = glow ? -1 : l * lit(in[k], rim[j], rim[k], ax[2]) >> 8;
            t[0] = corner(v, in[k], glow ? dimmed(l, 13, glow) : ll, fade);
            t[1] = corner(v, rim[j], glow ? dimmed(l, 8, glow) : ll, fade);
            t[2] = corner(v, rim[k], glow ? dimmed(l, 8, glow) : ll, fade);
            poly(t, 3, ramp);
        }
        {
            int32_t ll = glow ? -1 : l * lit(in[k], in[j], rim[j], ax[2]) >> 8;
            t[0] = corner(v, in[k], glow ? dimmed(l, 13, glow) : ll, fade);
            t[1] = corner(v, in[j], glow ? dimmed(l, 13, glow) : ll, fade);
            t[2] = corner(v, rim[j], glow ? dimmed(l, 8, glow) : ll, fade);
            poly(t, 3, ramp);
        }
    }
}

/* a strip from a to b, w (Q12 m) either side, facing the eye */
static void strip(const struct view *v, const int32_t a[3], const int32_t b[3], int32_t w, int32_t la, int32_t lb,
                  int32_t fade, int ramp)
{
    struct dv d[4];
    i64 dx, dy, len;
    int32_t ox, oy;

    d[0] = corner(v, a, la, fade), d[1] = corner(v, b, lb, fade);
    if (d[0].c.a < VW_NEAR || d[1].c.a < VW_NEAR)
        return;
    dx = (i64)d[1].c.r * d[0].c.a - (i64)d[0].c.r * d[1].c.a;   /* its way on the picture, up to scale */
    dy = (i64)d[1].c.u * d[0].c.a - (i64)d[0].c.u * d[1].c.a;
    while (dx > (1ll << 30) || dx < -(1ll << 30) || dy > (1ll << 30) || dy < -(1ll << 30))
        dx >>= 1, dy >>= 1;
    len = fx_sqrt((uint64_t)(dx * dx + dy * dy));
    if (!len)
        return;
    {                                  /* never thinner than a pixel and a quarter (draw.h's dr_floor) */
        int32_t m = dr_floor(d[0].c.a < d[1].c.a ? d[0].c.a : d[1].c.a, v->zoom);
        w = w > m ? w : m;
    }
    w = (int32_t)((i64)w * v->zoom >> 8);
    ox = (int32_t)(-dy * 16384 / len), oy = (int32_t)(dx * 16384 / len);
    d[2] = d[1], d[3] = d[0];
    d[0].c.r += (int32_t)((i64)ox * w >> 14), d[0].c.u += (int32_t)((i64)oy * w >> 14);
    d[1].c.r += (int32_t)((i64)ox * w >> 14), d[1].c.u += (int32_t)((i64)oy * w >> 14);
    d[2].c.r -= (int32_t)((i64)ox * w >> 14), d[2].c.u -= (int32_t)((i64)oy * w >> 14);
    d[3].c.r -= (int32_t)((i64)ox * w >> 14), d[3].c.u -= (int32_t)((i64)oy * w >> 14);
    poly(d, 4, ramp);
}

/* a shard: a flat triangle tumbling, its light flickering as it turns */
static void shard(const struct view *v, const int32_t ax[3][3], const struct pt_bit *b, int32_t r, int32_t l, int32_t fade,
                  int ramp)
{
    static const int32_t reach[3] = { 256, 180, 140 };
    int32_t q[3][3], squash = fx_cos((uint32_t)(b->turn * 3 / 2 + b->seed * 97) & 0xffff), lv;
    struct dv d[3];

    for (int k = 0; k < 3; k++) {
        uint32_t a = (uint32_t)(b->turn + k * 21845 + (b->seed & 15) * 600) & 0xffff;
        int32_t s = r * reach[(k + b->seed) % 3] >> 8;
        off(q[k], b->p, ax[0], (int32_t)((i64)s * fx_cos(a) >> 14),
            ax[1], (int32_t)((i64)s * fx_sin(a) >> 14) * (squash < 0 ? -squash : squash) >> 14);
    }
    lv = l * (96 + (squash < 0 ? -squash : squash) * 160 / 16384) >> 8;
    for (int k = 0; k < 3; k++)
        d[k] = corner(v, q[k], lv, fade);
    poly(d, 3, ramp);
}

static int32_t radius(const struct pt_bit *b, const struct pt_kind *t, int age)
{
    int g = t->bloom ? 256 - ((256 - age) * (256 - age) >> 8) : age;
    int32_t r = t->r0 + (int32_t)((i64)(t->r1 - t->r0) * g >> 8);
    return (int32_t)((i64)r * b->size >> 8);
}

#if RD_BANDS
struct mist {
    const uint8_t *mask, *clear;       /* clear: empties (below), or 0 */
    int x, y, r, dx, dy, alpha, front, back;
    uint32_t rgb;
};

/* The steps k, 0 .. n, at which a + k * d is in 0 .. (128 << 14) - 1: from *lo to before *hi. */
static void within(i64 a, i64 d, int n, int *lo, int *hi)
{
    const i64 end = 128 << 14;
    i64 l, h;

    if (d > 0)
        l = a >= 0 ? 0 : (-a + d - 1) / d, h = a >= end ? 0 : (end - a + d - 1) / d;
    else if (d < 0)
        l = a < end ? 0 : (a - end) / -d + 1, h = a < 0 ? 0 : a / -d + 1;
    else
        l = 0, h = a >= 0 && a < end ? n : 0;
    l = l > n ? n : l, h = h > n ? n : h;
    *lo = (int)l, *hi = (int)(h < l ? l : h);
}

/* A mask's empties: 1 where the texel and those its bilinear sample
   reads beside it (right, below, and both, within the mask) are all 0, so
   the sprite is clear there whichever way it is sampled. Kept for the
   first few masks met, by their bytes (a mask may be changed in place),
   made in the tick, read by the bands. */
static struct { int used; uint8_t mask[128 * 128], clear[128 * 128]; } empties[4];

static const uint8_t *mist_clear(const uint8_t *mask)
{
    int k;

    for (k = 0; k < 4 && empties[k].used; k++)
        if (!__builtin_memcmp(empties[k].mask, mask, sizeof empties[k].mask))
            return empties[k].clear;
    if (k == 4)
        return 0;                      /* more masks than kept: sampled as ever */
    empties[k].used = 1;
    __builtin_memcpy(empties[k].mask, mask, sizeof empties[k].mask);
    for (int y = 0; y < 128; y++)
        for (int x = 0; x < 128; x++) {
            const uint8_t *p = mask + y * 128 + x;
            empties[k].clear[y * 128 + x] = !p[0] && (x == 127 || !p[1]) && (y == 127 || !p[128]) && (x == 127 || y == 127 || !p[129]);
        }
    return empties[k].clear;
}

static void mist_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct mist *m = arg;
    int left = m->x - m->r, right = m->x + m->r;
    (void)px;
    if (left < 0) left = 0;
    if (right > FR_W) right = FR_W;
    if (right <= left)
        return;
    for (int y = y0; y < y1; y++) {
        int u = (64 << 14) + (left - m->x) * m->dx + (y - m->y) * m->dy;
        int v = (64 << 14) + (y - m->y) * m->dx - (left - m->x) * m->dy;
        int lu, hu, lv, hv;
        /* only the run of the row inside the mask's square: the pixels
           each side of it were passed over one by one */
        within(u, m->dx, right - left, &lu, &hu);
        within(v, -(i64)m->dy, right - left, &lv, &hv);
        int lo = lu > lv ? lu : lv, hi = hu < hv ? hu : hv;
        u += lo * m->dx, v -= lo * m->dy;
        for (int x = left + lo; x < left + hi; x++, u += m->dx, v -= m->dy) {
            int i = y * FR_W + x;
            if (fr_z[i] >= m->front || (m->clear && m->clear[(v >> 14) * 128 + (u >> 14)]))
                continue;
            const uint8_t *p = m->mask + (v >> 14) * 128 + (u >> 14);
            int a = *p;
            if (m->r > 64 && u < 127 << 14 && v < 127 << 14) {
                int l = (u >> 6) & 255, t = (v >> 6) & 255;
                int top = a * (256 - l) + p[1] * l;
                int bottom = p[128] * (256 - l) + p[129] * l;
                a = (top * (256 - t) + bottom * t) >> 16;
            }
            a = a * m->alpha >> 8;
            /* Fade through a surface instead of cutting the sprite
               along a sharp line at its centre. */
            if (a && fr_z[i] > m->back)
                a = (int)((i64)a * (m->front - fr_z[i]) / (m->front - m->back));
            if (a)
                fr_blend_fast(i, m->rgb, (unsigned)a);
        }
    }
}

static void mist_draw(const struct pt_pool *f, const struct view *v, int32_t far)
{
    const uint8_t *clear = 0;
    int asked = 0;

    for (int i = 0; i < f->n; i++) {
        const struct pt_bit *b = f->bit + i;
        if (!b->life)
            continue;
        const struct pt_kind *t = f->kind + b->kind;
        if (t->shape != PT_MIST)
            continue;
        struct cam c = vw_cam(v, b->p[0], b->p[1], b->p[2]);
        if (c.a < VW_NEAR || c.a > far)
            continue;
        int age = b->age * 256 / b->life;
        int r = radius(b, t, age);
        if (r < 1 || c.a <= r)
            continue;
        int w = (int)((i64)r * VW_F * v->zoom / 256 / c.a);
        int x = FR_W / 2 + (int)((i64)c.r * VW_F / c.a);
        int y = FR_H / 2 - (int)((i64)c.u * VW_F / c.a);
        if (w < 1 || x + w <= 0 || x - w >= FR_W)
            continue;
        int alpha = t->l0 + (t->l1 - t->l0) * age / 256;
        if (t->fade && age > t->fade)
            alpha = alpha * (256 - age) / (256 - t->fade);
        /* Thin out when the eye moves into the cloud. */
        if (c.a < 3 * r)
            alpha = alpha * (c.a - r) / (2 * r);
        if (!alpha)
            continue;
#if RD_LIST
        struct mist now, *m = fr_listing ? &now : fr_defer(mist_job, y - w, y + w, sizeof *m);
#else
        struct mist *m = fr_defer(mist_job, y - w, y + w, sizeof *m);
#endif
        if (!m)
            continue;
        uint32_t turn = (uint16_t)(b->seed * 256 + (i64)b->spin * b->age / 8);
        m->x = x, m->y = y, m->r = w;
        m->dx = fx_cos(turn) * 64 / w, m->dy = fx_sin(turn) * 64 / w;
        m->front = (int)(FR_ZK / clampi_pt(c.a - r, VW_NEAR, c.a));
        m->back = (int)(FR_ZK / (c.a + r));
#if RD_LIST
        if (fr_listing) {              /* kept (list.h's FR_OP_MIST) */
            const int x0 = x - w < 0 ? 0 : x - w, y0 = y - w < 0 ? 0 : y - w, x1 = x + w > FR_W ? FR_W : x + w, y1 = y + w > FR_H ? FR_H : y + w;
            struct fr_op *o = y0 < y1 ? fr_list_op(FR_OP_MIST, x0, y0, x1, y1) : 0;
            if (o) {
                const int32_t to[9] = { m->x, m->y, m->r, m->dx, m->dy, alpha, m->front, m->back, (int32_t)fr_colour(t->ramp, 255) };
                __builtin_memcpy(o->v, to, sizeof to);
                o->img = (const uint32_t *)(const void *)f->mist;
            }
            continue;
        }
#endif
        if (!asked)
            clear = mist_clear(f->mist), asked = 1;
        m->mask = f->mist, m->clear = clear, m->alpha = alpha, m->rgb = fr_colour(t->ramp, 255);
    }
}
#endif

void pt_draw(struct pt_pool *f, const struct view *v, int32_t far)
{
    int32_t ax[3][3];

    polys = 0;
    eye_axes(v, ax);
    for (int i = 0; i < f->n; i++) {
        const struct pt_bit *b = f->bit + i;
        const struct pt_kind *t;
        struct cam c;
        int32_t age, r, l, fade, px;
        if (!b->life)
            continue;
        t = f->kind + b->kind;
        if (t->shape == PT_MIST)
            continue;
        c = vw_cam(v, b->p[0], b->p[1], b->p[2]);
        if (c.a > far)
            continue;
        age = (int32_t)((uint32_t)b->age * 256 / b->life);   /* 0 .. 255 through its life */
        r = radius(b, t, age);
        l = t->l0 + (t->l1 - t->l0) * age / 256;
        fade = t->fade && age > t->fade ? (age - t->fade) * 255 / (256 - t->fade) : 0;
        if (t->shape == PT_SPARK || t->shape == PT_RIBBON) {
            int32_t e[3], ce = vw_cam(v, b->e[0], b->e[1], b->e[2]).a, a = c.a < ce ? c.a : ce, w = r * 24;
            if (t->shape == PT_RIBBON && a < w) {   /* a strip by the eye narrows away, as a ball shrinks */
                if (a < w / 3)
                    continue;
                r = (int32_t)((i64)r * (a - w / 3) / (w - w / 3));
            }
            if (t->shape == PT_SPARK)
                for (int k = 0; k < 3; k++)
                    e[k] = b->p[k] - b->v[k] * 3 / (2 * STEP);
            strip(v, b->p, t->shape == PT_SPARK ? e : b->e, r, l, t->shape == PT_SPARK ? l / 2 : l, fade, t->ramp);
            continue;
        }
        if (c.a < r * (t->shape == PT_BALL ? 3 : 2))   /* so near it would fill the picture: gone, */
            continue;
        if (t->shape == PT_BALL && c.a < r * 8)   /* and smoke shrinking away as the eye comes to it: a fog to the
                                                     sky's colour would be a flat shape where the sky is not that */
            r = (int32_t)((i64)r * (c.a - r * 3) / (r * 5));
        if (dr_out(c) && (c.a < r || dr_out((struct cam){ c.r - (c.r > 0 ? r * 2 : -r * 2), c.u - (c.u > 0 ? r * 2 : -r * 2), c.a })))
            continue;                  /* wholly out of view */
        px = (int32_t)((i64)r * VW_F * v->zoom / 256 / c.a);   /* its radius on the picture, pixels */
        if (t->shape == PT_SHARD)
            shard(v, ax, b, r, l, fade, t->ramp);
        else
            ball(v, ax, b, r, l, fade, t->ramp, t->shape == PT_GLOW ? 1 : t->shape == PT_CLEAR ? 2 : 0, px < 3 ? 0 : px < 28 ? 1 : 2);
    }
#if RD_BANDS
    if (f->mist)
        mist_draw(f, v, far);
#endif
    f->drawn = polys;
}
