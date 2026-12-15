/* fx.c: effects from a table (fx.h). */

#include "../floplib.h"
#include "fx.h"
#include "particle.h"

#define Q12 (FX_FINE * 1000 / FX_M)    /* fx_bit.p's units in 1/4096 m: 225000 */
#define PACE(v) ((i64)(v) * 15000 / 64)   /* Q16 m/s in fx_bit.v's units a tick */

#define FAR (1 << 29)                  /* Q12 m from the eye, 131 km: past it vw_cam's sums would not hold */
#define WIDEST ((1 << 23) - 1)         /* Q12 m, a radius, 2 km: past it particle.c's would not */

/* v, held to -most .. most */
static i64 within(i64 v, i64 most) { return v > most ? most : v < -most ? -most : v; }

/* ---- the rows ---- */

struct rd { const uint8_t *p, *end; int bad; };

static uint32_t byte(struct rd *r)
{
    if (r->p < r->end)
        return *r->p++;
    r->bad = 1;
    return 0;
}

static uint32_t num(struct rd *r)      /* seven bits a byte, the least first */
{
    uint32_t v = 0, b;
    int s = 0;

    do
        b = byte(r), v |= (b & 127) << s, s += 7;
    while (b & 128 && s < 28);
    return v;
}

static int32_t snum(struct rd *r)      /* signed: 0, -1, 1, -2 ... */
{
    uint32_t v = num(r);
    return (int32_t)(v >> 1) ^ -(int32_t)(v & 1);
}

static uint32_t opt(struct rd *r, uint32_t *mask, uint32_t none)   /* the next field, if the mask's next bit says it is there */
{
    uint32_t is = *mask & 1;

    *mask >>= 1;
    return is ? num(r) : none;
}

static void three(struct rd *r, uint32_t *mask, int16_t o[3])
{
    if (*mask & 1)
        for (int c = 0; c < 3; c++)
            o[c] = (int16_t)snum(r);
    *mask >>= 1;
}

int fx_load(struct fx_table *t, const uint8_t *rows, int n)
{
    struct rd r = { rows, rows + n, 0 };
    int emits = 0;

    t->nkinds = (int)byte(&r), t->neffects = (int)byte(&r);
    if (t->nkinds > FX_KINDS || t->neffects > FX_EFFECTS)
        return -1;
    for (int i = 0; i < t->nkinds; i++) {
        struct fx_kind *k = t->kind + i;
        uint32_t b = byte(&r), m = num(&r);
        k->shape = b & 7, k->ncol = (uint8_t)((b >> 3 & 3) + 1), k->grow = b >> 5 & 3;
        for (int c = 0; c < k->ncol; c++)
            k->col[c] = byte(&r) << 16, k->col[c] |= byte(&r) << 8, k->col[c] |= byte(&r);
        k->life[0] = (uint16_t)num(&r), k->life[1] = (uint16_t)(k->life[0] + num(&r));
        k->r[0] = (uint16_t)num(&r), k->r[1] = (uint16_t)num(&r);
        k->vary = (uint16_t)opt(&r, &m, 0);
        k->fade = (uint16_t)opt(&r, &m, 0);
        k->rise = (int16_t)(m & 1 ? snum(&r) : 0), m >>= 1;
        k->drag = (uint16_t)opt(&r, &m, 0);
        k->wind = (uint16_t)opt(&r, &m, 0);
        k->stretch = (uint16_t)opt(&r, &m, 3);
        k->next = (int16_t)(m & 1 ? (int)byte(&r) : -1);
        k->child = (int16_t)(m & 2 ? (int)byte(&r) : -1);
        k->every = (uint16_t)(m & 2 ? num(&r) : 1);
        k->tint = (uint8_t)(m & 4 ? byte(&r) : 0), k->own = m >> 3 & 1;
        if (k->shape >= FX_SHAPES || !k->life[0] || !k->every || k->next >= t->nkinds || k->child >= t->nkinds)
            return -1;
    }
    for (int i = 0; i < t->neffects; i++) {
        t->effect[i].loop = (uint16_t)num(&r), t->effect[i].seed = (uint16_t)num(&r);
        t->effect[i].n = (uint16_t)byte(&r), t->effect[i].first = (uint16_t)emits;
        if (t->effect[i].n > FX_EACH || emits + t->effect[i].n > FX_EMITS)
            return -1;
        for (int j = 0; j < t->effect[i].n; j++) {
            struct fx_emit *a = t->emit + emits++;
            uint32_t m;
            i64 len;
            *a = (struct fx_emit){ .dir = { 0, 1000, 0 } };
            a->kind = (uint8_t)byte(&r), m = num(&r);
            a->at = (uint16_t)opt(&r, &m, 0);
            a->span = (uint16_t)opt(&r, &m, 0);
            a->every = (uint16_t)opt(&r, &m, 1);
            a->count = (uint16_t)opt(&r, &m, 1);
            three(&r, &m, a->off), three(&r, &m, a->area), three(&r, &m, a->dir);
            a->spread = (uint16_t)opt(&r, &m, 0);
            if (m & 1)
                a->speed[0] = (uint16_t)num(&r), a->speed[1] = (uint16_t)num(&r);
            m >>= 1;
            a->inherit = (uint16_t)opt(&r, &m, 0);
            a->local = m & 1;
            len = fx_sqrt((uint64_t)(a->dir[0] * a->dir[0] + a->dir[1] * a->dir[1] + a->dir[2] * a->dir[2]) << 20);
            if (a->kind >= t->nkinds || !a->every || !len)
                return -1;
            for (int c = 0; c < 3; c++)
                a->dir[c] = (int16_t)(a->dir[c] * 1024ll * FX_ONE / len);
            a->off[0] = (int16_t)-a->off[0], a->dir[0] = (int16_t)-a->dir[0];   /* the file's x is the mount's left */
        }
    }
    return r.bad || r.p != r.end ? -1 : 0;
}

/* ---- a particle's life ---- */

/* a .. b, both ends: value `what` of a birth's chance, key */
static int32_t between(uint32_t key, uint32_t what, int32_t a, int32_t b)
{
    return a + (int32_t)((uint64_t)fx_hash(key, what) * (uint32_t)(b - a + 1) >> 32);
}

/* v, a vector of a mount's frame, as the world has it */
static void turned(i64 v[3], const struct fx_mount *m)
{
    i64 x = v[0] >> 6, y = v[1] >> 6, z = v[2] >> 6;   /* less what no picture shows, so that no life goes past 63 bits */

    for (int c = 0; c < 3; c++)
        v[c] = (m->turn[c][0] * x + m->turn[c][1] * y + m->turn[c][2] * z) >> 8;
}

/* where b is, and how it goes but for the wind, in the world */
static void in_world(const struct fx_pool *f, const struct fx_bit *b, i64 p[3], i64 v[3])
{
    const struct fx_mount *m = &f->run[b->run].m;

    for (int c = 0; c < 3; c++)
        p[c] = b->p[c], v[c] = b->v[c];
    if (!b->local)
        return;
    turned(p, m), turned(v, m);
    for (int c = 0; c < 3; c++)
        p[c] += (i64)m->at[c] * Q12, v[c] += PACE(m->v[c]);
}

/* A strip's newest knot knows whose it is, so that what ends it or takes
   its place can say so there: a particle's (its slot), an emitter's (-2 and
   down), or no one's any more (-1). */
static int16_t *ends(struct fx_pool *f, int owner)
{
    return owner >= 0 ? &f->bit[owner].tail : &f->run[(-2 - owner) / FX_EACH].e[(-2 - owner) % FX_EACH].tail;
}

/* the strip ended there: its next knot begins another */
static void breaks(struct fx_pool *f, int16_t *tail)
{
    if (*tail >= 0)
        f->bit[*tail].owner = -1;
    *tail = -1;
}

/* Knot i out of its strip, its neighbours joined; and the strip it leaves itself let go. */
static void leaves_strip(struct fx_pool *f, struct fx_bit *b)
{
    if (b->older >= 0)
        f->bit[b->older].newer = b->newer;
    if (b->newer >= 0)
        f->bit[b->newer].older = b->older;
    else if (b->owner != -1) {
        *ends(f, b->owner) = b->older;
        if (b->older >= 0)
            f->bit[b->older].owner = b->owner;
    }
    b->older = b->newer = b->owner = -1;
    breaks(f, &b->tail);
}

static void gone(struct fx_pool *f, struct fx_bit *b)
{
    leaves_strip(f, b);
    f->run[b->run].alive--;
    b->life = 0;
}

void fx_init(struct fx_pool *f, const struct fx_table *t, struct fx_bit *bit, int n)
{
    __builtin_memset(f, 0, sizeof *f);
    f->t = t, f->bit = bit, f->n = n;
    f->most[FX_MOST_STREAK] = 25, f->most[FX_MOST_RIBBON] = 70, f->most[FX_MOST_BALL] = 500;
    for (int i = 0; i < n; i++)
        bit[i].life = 0;
}

/* a free slot, or the one furthest through its life, ended (as particle.c's) */
static int slot(struct fx_pool *f)
{
    int i, k, best = 0;
    uint32_t most = 0;

    for (i = 0, k = f->next; i < f->n; i++, k++) {
        if (k >= f->n)
            k = 0;
        if (!f->bit[k].life) {
            f->next = k + 1;
            return k;
        }
    }
    for (i = 0; i < f->n; i++) {
        uint32_t s = f->bit[i].age * 65536u / f->bit[i].life;
        if (s >= most)
            most = s, best = i;
    }
    f->lost++;
    gone(f, f->bit + best);
    return best;
}

/* b begins as kind k */
static void begins(struct fx_pool *f, struct fx_bit *b, int k, uint32_t key, uint32_t size)
{
    const struct fx_kind *t = f->t->kind + k;
    uint64_t s = (uint64_t)size * (uint32_t)between(key, 2, 1000 - t->vary, 1000 + t->vary) / 1000;

    b->kind = (uint8_t)k, b->key = key, b->odd = f->tick & 1;
    b->age = 0, b->life = (uint16_t)between(key, 1, t->life[0], t->life[1]);
    b->size = s < 1 << 22 ? (uint32_t)s : 1 << 22;   /* a long line of children, each larger */
    b->tint = f->run[b->run].m.tint;
    b->seed = (uint8_t)fx_hash(key, 5);
    f->born++;
}

static const uint8_t one_texel;
static void leaves(struct fx_pool *f, int i);

/* One of kind k at p going v, `lent` of that its mount's, of a run's, the next knot of owner's strip if it is a ribbon */
static void born(struct fx_pool *f, int k, const i64 p[3], const i64 v[3], const int32_t lent[3], uint32_t key, uint32_t size, int run, int local, int owner)
{
    struct fx_bit *b;
    int i;

    if (f->n <= 0)
        return;
    i = slot(f), b = f->bit + i;
    for (int c = 0; c < 3; c++)
        b->p[c] = p[c], b->v[c] = v[c], b->lent[c] = lent[c];
    b->run = (int16_t)run, b->local = (uint8_t)local;
    f->run[run].alive++;
    b->turn = (uint16_t)fx_hash(key, 3), b->spin = (int16_t)between(key, 4, -1800, 1800);
    b->img = (struct dr_img){ .px = &one_texel, .pal = &b->rgb };
    b->older = b->newer = b->owner = b->tail = -1;
    if (f->t->kind[k].shape == FX_RIBBON && owner != i) {   /* i: the parent itself, ended for room */
        int16_t *tail = ends(f, owner);
        b->older = *tail;
        breaks(f, tail);
        if (b->older >= 0)
            f->bit[b->older].newer = (int16_t)i;
        *tail = (int16_t)i, b->owner = (int16_t)owner;
    }
    begins(f, b, k, key, size);
    leaves(f, i);
}

/* what it leaves where it is, if its age has come round to it: in the world, at rest */
static void leaves(struct fx_pool *f, int i)
{
    static const i64 rest[3];
    static const int32_t none[3];
    const struct fx_bit *b = f->bit + i;
    const struct fx_kind *t = f->t->kind + b->kind;
    i64 p[3], v[3];

    if (t->child < 0 || b->age % t->every)
        return;
    in_world(f, b, p, v);
    born(f, t->child, p, rest, none, fx_hash(b->key, 0x10000u + b->age), b->size, b->run, 0, i);
}

/* ---- effects ---- */

/* the play fx_start gave that name, or 0 once it is over */
static const struct fx_run *named(const struct fx_pool *f, int run)
{
    int i = run & 0xff;

    return run >= 0 && i < FX_RUNS && f->run[i].on && f->run[i].play == run >> 8 ? f->run + i : 0;
}

int fx_start(struct fx_pool *f, int e, const struct fx_mount *m, uint32_t play, int size)
{
    for (int i = 0; i < FX_RUNS && e >= 0 && e < f->t->neffects; i++) {
        struct fx_run *r = f->run + i;
        uint8_t last = r->play;
        if (r->on)
            continue;
        __builtin_memset(r, 0, sizeof *r);
        r->on = r->going = 1, r->effect = (uint8_t)e, r->play = last + 1;
        r->m = *m, r->size = size;
        r->seed = fx_hash(f->t->effect[e].seed, play);
        for (int k = 0; k < FX_EACH; k++)
            r->e[k].tail = -1;
        return r->play << 8 | i;
    }
    return -1;
}

void fx_move(struct fx_pool *f, int run, const struct fx_mount *m)
{
    if (named(f, run))
        f->run[run & 0xff].m = *m;
}

void fx_stop(struct fx_pool *f, int run)
{
    if (named(f, run))
        f->run[run & 0xff].going = 0;
}

int fx_on(const struct fx_pool *f, int run)
{
    return named(f, run) != 0;
}

/* a way within `spread` degrees of d, evenly over the cone, Q14 */
static void way(i64 o[3], const int16_t d[3], int spread, uint32_t key)
{
    int32_t t[3], b[3], half, unused, len, cs, sn;
    uint32_t a = fx_hash(key, 7);
    i64 w, s;

    for (int c = 0; c < 3; c++)
        o[c] = d[c];
    if (!spread)
        return;
    fx_turn((uint32_t)spread * 4096 / 45, &half, &unused);   /* half of it: 1 - cos(spread) is twice its sine squared */
    w = (i64)fx_hash(key, 6) * (2 * half * half) >> 32;      /* 1 - the way's cosine, Q28 */
    s = fx_sqrt((uint64_t)(w * ((2ll << 28) - w))) >> 14;    /* its sine, Q14 */
    w >>= 14;
    if (d[1] < 12000 && d[1] > -12000)
        t[0] = d[2], t[1] = 0, t[2] = -d[0];
    else
        t[0] = 0, t[1] = -d[2], t[2] = d[1];
    len = (int32_t)fx_sqrt((uint64_t)((i64)t[0] * t[0] + (i64)t[1] * t[1] + (i64)t[2] * t[2]));
    for (int c = 0; c < 3; c++)
        t[c] = t[c] * FX_ONE / len;
    b[0] = (d[1] * t[2] - d[2] * t[1]) >> 14, b[1] = (d[2] * t[0] - d[0] * t[2]) >> 14, b[2] = (d[0] * t[1] - d[1] * t[0]) >> 14;
    cs = (int32_t)(fx_cos(a) * s >> 14), sn = (int32_t)(fx_sin(a) * s >> 14);
    for (int c = 0; c < 3; c++)
        o[c] = (d[c] * (FX_ONE - w) + (i64)t[c] * cs + (i64)b[c] * sn) >> 14;
}

/* A birth of an emitter's, `back` of the n it gives now before the last of them: that share of the mount's way since it last gave any */
static void emits(struct fx_pool *f, int run, int which, int back, int n)
{
    struct fx_run *r = f->run + run;
    const struct fx_emit *a = f->t->emit + f->t->effect[r->effect].first + which;
    uint32_t key = fx_hash(fx_hash(r->seed, (uint32_t)which), r->e[which].births++);
    int32_t lent[3] = { 0 };
    i64 p[3], v[3], speed = (i64)between(key, 8, a->speed[0], a->speed[1]) * r->size;

    way(v, a->dir, a->spread, key);
    for (int c = 0; c < 3; c++) {      /* mm and mm/s, each times the size in thousandths, in fx_bit's units */
        p[c] = (i64)(a->off[c] + between(key, 9 + (uint32_t)c, -a->area[c], a->area[c])) * r->size * (FX_FINE / 200) / 5;
        v[c] = (v[c] * speed >> 14) * (FX_FINE / 2400) / 25;
    }
    if (!a->local) {
        turned(p, &r->m), turned(v, &r->m);
        for (int c = 0; c < 3; c++)
            p[c] += (i64)r->m.at[c] * Q12 - PACE(r->m.v[c]) * a->every * (1000 - a->inherit) / 1000 * back / n,
            v[c] += PACE(r->m.v[c]) * a->inherit / 1000, lent[c] = (int32_t)((i64)r->m.v[c] * a->inherit / 1000);
    }
    born(f, a->kind, p, v, lent, key, 65536, run, a->local, -2 - (run * FX_EACH + which));
}

static void runs(struct fx_pool *f, int run)
{
    struct fx_run *r = f->run + run;
    const struct fx_emit *a = f->t->emit + f->t->effect[r->effect].first;
    int n = f->t->effect[r->effect].n, loop = f->t->effect[r->effect].loop, left = 0, k;

    for (k = 0; r->going && k < n; k++, a++) {
        int32_t t = (int32_t)r->tick - a->at, births;
        left |= t < a->span;
        if (!r->m.amount || (loop && !r->tick && (a->at || a->span != loop)))
            breaks(f, &r->e[k].tail), r->e[k].joined = 0;
        if (t < 0 || (t && t >= a->span) || t % a->every)
            continue;
        r->e[k].credit += (uint32_t)a->count * (uint32_t)r->m.amount;
        births = (int)(r->e[k].credit / 1000), r->e[k].credit %= 1000;
        for (int i = births; i--;)
            emits(f, run, k, r->e[k].joined ? i : 0, births);
        r->e[k].joined = r->m.amount != 0;
    }
    r->tick++;
    if (loop)
        r->tick = r->tick < (uint32_t)loop ? r->tick : 0;
    else if (!left)
        r->going = 0;
    r->on = r->going || r->alive;
}

void fx_tick(struct fx_pool *f)
{
    f->tick++;
    for (int i = 0; i < f->n; i++) {
        struct fx_bit *b = f->bit + i;
        const struct fx_kind *t = f->t->kind + b->kind;
        const struct fx_run *r;
        i64 rise;
        if (!b->life || (!b->age && b->odd == (f->tick & 1)))   /* left by one before it, this tick */
            continue;
        r = f->run + b->run;
        rise = (i64)t->rise * r->size * (FX_FINE / 28800) / 125;
        if (b->local)                  /* up in the world, as its mount is turned */
            for (int c = 0; c < 3; c++)
                b->v[c] += r->m.turn[1][c] * rise >> 14;
        else
            b->v[1] += rise;
        for (int c = 0; c < 3; c++) {
            if (t->drag)
                b->v[c] = b->v[c] * (1000 - t->drag) / 1000, b->lent[c] = (int32_t)((i64)b->lent[c] * (1000 - t->drag) / 1000);
            /* held, as a minute's fall a hundred times its size, and what it becomes, and what that does, would pass 63 bits */
            b->p[c] = within(b->p[c] + b->v[c] + (b->local ? 0 : PACE(f->wind[c]) * t->wind / 1000), 1ll << 62);
        }
        b->turn = (uint16_t)(b->turn + b->spin);
        if (++b->age >= b->life) {
            if (t->next < 0) {
                gone(f, b);
                continue;
            }
            leaves_strip(f, b);
            in_world(f, b, b->p, b->v);
            if (b->local)
                __builtin_memcpy(b->lent, r->m.v, sizeof b->lent);
            b->local = 0;
            begins(f, b, t->next, fx_hash(b->key, 0x10000u + b->age), b->size);
        }
        leaves(f, i);
    }
    for (int i = 0; i < FX_RUNS; i++)
        if (f->run[i].on)
            runs(f, i);
}

int fx_live(const struct fx_pool *f)
{
    int n = 0;

    for (int i = 0; i < FX_RUNS; i++)
        n += f->run[i].alive;
    return n;
}

/* ---- drawing ---- */

static uint32_t mix(uint32_t a, uint32_t b, uint32_t k)   /* k of 256 of b */
{
    return (((a & 0xff00ff) * (256 - k) + (b & 0xff00ff) * k) >> 8 & 0xff00ff)
           | (((a & 0xff00) * (256 - k) + (b & 0xff00) * k) >> 8 & 0xff00);
}

/* How b looks now: its radius (Q12 m), its colour, and how far it has faded, 0 .. 254 */
static int32_t looks(const struct fx_pool *f, const struct fx_bit *b, uint32_t *rgb, int32_t *fade)
{
    const struct fx_kind *t = f->t->kind + b->kind;
    uint32_t age = b->age * 65536u / b->life, g = age, p = age * (t->ncol - 1u) >> 8, i = p >> 8, from = 65536 - t->fade * 65536u / 1000;
    uint32_t c[2];

    if (t->grow == FX_EARLY)
        g = 65536 - (uint32_t)((uint64_t)(65536 - age) * (65536 - age) >> 16);
    else if (t->grow == FX_LATE)
        g = (uint32_t)((uint64_t)age * age >> 16);
    for (uint32_t k = 0; k < 2; k++)
        c[k] = t->tint >> (i + k) & 1 ? b->tint : t->col[i + k];
    *rgb = mix(c[0], c[1], p & 255);
    *fade = age > from ? (int32_t)((age - from) * 255 / (65536 - from)) : 0;
    i64 r = ((i64)t->r[0] << 16) + ((i64)t->r[1] - t->r[0]) * g;   /* Q16 mm, then times the play's size, thousandths */
    return (int32_t)within((r * f->run[b->run].size / 16000000) * b->size >> 16, WIDEST);
}

/* the way from a to b on the picture added to o, Q14: 0 if it has none */
static int heads(i64 o[2], struct cam a, struct cam b)
{
    i64 x = (i64)b.r * a.a - (i64)a.r * b.a, y = (i64)b.u * a.a - (i64)a.u * b.a, len;

    while (x > (1ll << 30) || x < -(1ll << 30) || y > (1ll << 30) || y < -(1ll << 30))
        x >>= 1, y >>= 1;
    len = fx_sqrt((uint64_t)(x * x + y * y));
    if (!len)
        return 0;
    o[0] += x * 16384 / len, o[1] += y * 16384 / len;
    return 1;
}

struct end { struct cam c; i64 way[2]; int32_t w, l, fade; };

/* a piece from one end to the other, each as wide as it says, square to its own way: two that meet share their corners */
static void piece(struct fx_pool *f, const struct view *v, const struct end e[2], int ramp)
{
    struct dv d[4] = { 0 };
    int all = 31, any = 0;

    for (int k = 0; k < 2; k++, e++) {
        int32_t least = dr_floor(e->c.a, v->zoom);
        i64 w = (i64)(e->w > least ? e->w : least) * v->zoom >> 8, len = fx_sqrt((uint64_t)(e->way[0] * e->way[0] + e->way[1] * e->way[1]));
        if (!len || e->c.a < VW_NEAR)
            return;
        for (int s = -1; s < 2; s += 2) {
            struct dv *o = d + (s < 0 ? k : 3 - k);
            o->c = e->c, o->l = e->l;
            o->c.r += (int32_t)(s * e->way[1] * w / len), o->c.u -= (int32_t)(s * e->way[0] * w / len);
            o->f = dr_fog(o->c), o->f += (255 - o->f) * e->fade >> 8;
            any |= dr_out(o->c), all &= dr_out(o->c);
        }
    }
    if (all)
        return;
    f->drawn++;
    dr_poly_any(d, 4, ramp, DR_OWN, any);
}

/* p as the eye has it, and in Q12 m, held to FAR from it */
static struct cam seen(const struct view *v, const i64 p[3], int32_t q[3])
{
    const int32_t eye[3] = { v->x, v->y, v->z };

    for (int c = 0; c < 3; c++)
        q[c] = eye[c] + (int32_t)within(p[c] / Q12 - eye[c], FAR);
    return vw_cam(v, q[0], q[1], q[2]);
}

/* the radius r, Q12 m, no more than a pool's `most` of the picture lets it be drawn a from the eye, nor than half of a */
static int32_t narrow(const struct view *v, int32_t r, int32_t a, int most)
{
    i64 w = (i64)a * most * (FR_H * 16) / ((i64)VW_F * v->zoom * 125);

    w = w < a / 2 ? w : a / 2;
    return r < w ? r : (int32_t)w;
}

static struct cam eyed(const struct fx_pool *f, const struct view *v, const struct fx_bit *b)
{
    i64 p[3], u[3];
    int32_t q[3];

    in_world(f, b, p, u);
    return seen(v, p, q);
}

/* a knot: its way is its two pieces', halved */
static int knot(const struct fx_pool *f, const struct view *v, const struct fx_bit *b, struct end *e, uint32_t *rgb)
{
    e->c = eyed(f, v, b), e->way[0] = e->way[1] = 0, e->l = 255;
    e->w = narrow(v, looks(f, b, rgb, &e->fade), e->c.a, f->most[FX_MOST_RIBBON]);
    if (b->older >= 0)
        heads(e->way, eyed(f, v, f->bit + b->older), e->c);
    if (b->newer >= 0)
        heads(e->way, e->c, eyed(f, v, f->bit + b->newer));
    return e->c.a >= VW_NEAR;
}

void fx_draw(struct fx_pool *f, const struct view *v, int32_t far, int ramp)
{
    const struct dr_img *was = dr_img;
    int32_t share = dr_s;

    f->drawn = 0;
    for (int i = 0; i < f->n; i++) {
        struct fx_bit *b = f->bit + i;
        const struct fx_kind *t = f->t->kind + b->kind;
        struct end e[2];
        uint32_t rgb;
        i64 p[3], u[3];
        struct cam eye = { 0 };
        int32_t r = 0, fade, q[3];
        if (!b->life)
            continue;
        if (t->shape == FX_RIBBON) {
            uint32_t old;
            if (b->older < 0 || !knot(f, v, b, e, &rgb) || !knot(f, v, f->bit + b->older, e + 1, &old) || e[0].c.a > far)
                continue;
            b->rgb = mix(rgb, old, 128);
        } else {
            r = looks(f, b, &b->rgb, &fade);
            in_world(f, b, p, u);
            eye = seen(v, p, q);
            if (r < 1 || eye.a > far)
                continue;
        }
        dr_img = &b->img, dr_img_changed(&b->img);
        dr_s = t->shape == FX_BALL || t->shape == FX_SHARD ? share : 0;   /* what gives light takes no shadow */
        if (t->shape == FX_RIBBON)
            piece(f, v, e, ramp);
        else if (t->shape == FX_STREAK) {   /* back along the way it goes in the world, its drift on the wind too, or less its mount's part */
            e[0] = (struct end){ eye, { 0, 0 }, narrow(v, r, eye.a, f->most[FX_MOST_STREAK]), 255, fade };
            for (int c = 0; c < 3; c++)
                p[c] -= (u[c] - (t->own ? PACE((b->local ? f->run[b->run].m.v : b->lent)[c]) : 0) + (b->local ? 0 : PACE(f->wind[c]) * t->wind / 1000)) * t->stretch;
            eye = seen(v, p, q);
            e[1] = (struct end){ eye, { 0, 0 }, narrow(v, r, eye.a, f->most[FX_MOST_STREAK]), 230, fade };   /* its colour's nine tenths: darker, white is grey on a bright sky */
            if (heads(e[0].way, e[1].c, e[0].c)) {
                e[1].way[0] = e[0].way[0], e[1].way[1] = e[0].way[1];
                piece(f, v, e, ramp);
            }
        } else {                       /* particle.c's, as a pool of one, its age what its fade is there */
            r = narrow(v, r, eye.a, f->most[FX_MOST_BALL]);
            struct pt_kind k = { .shape = t->shape == FX_BALL ? PT_GIVEN : t->shape == FX_GLOW ? PT_CLEAR : PT_SHARD, .ramp = (uint8_t)ramp,
                                 .l0 = 255, .l1 = 255, .fade = 1, .r0 = r, .r1 = r };
            struct pt_bit s = { .p = { q[0], q[1], q[2] }, .age = (uint16_t)(fade + 1), .life = 256, .turn = b->turn, .size = 256, .seed = b->seed };
            struct pt_pool one = { .bit = &s, .n = 1, .kind = &k, .nkinds = 1 };
            pt_draw(&one, v, far);
            f->drawn += one.drawn;
        }
    }
    dr_img = was, dr_s = share;
}
