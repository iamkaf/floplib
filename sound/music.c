/* sound/music.c: pieces of Opus layers on one clock (music.h says what they
   are and how a game asks for them). The layers are recordings of the
   section sfx.c took; sfx.c's header comment says an entry's bytes. */

#include "music.h"
#include "sfx.h"
#include "opus.h"
#if MU_TINE
#include "tine.h"
#endif

struct layer {
    uint16_t e;                        /* its entry's number, plus 1; 0 none */
    uint8_t loops, on;                 /* on: decoded, as it is heard or faded */
    uint32_t frames, loop, pos;        /* pos: its frame the clock shifts in next */
    int32_t gain, to, step;            /* Q12, eased a tick at a time */
    int32_t w[4];                      /* the frames around the clock: w[1] and w[2] either side */
    struct op_play op;
};
struct piece {
    int32_t n;                         /* its number: sfx_find's of its first layer */
    uint8_t live, layers;
    uint8_t held;                      /* Tine's: 2 waiting for its start, 1 for what follows; 0 playing */
    uint8_t cued;                      /* Tine's, mu_cue: 1 held at its start until it is ready, 2 ready, until mu_go */
    int32_t fade, fade_to, fade_step;  /* Q16 */
    uint32_t frac;                     /* where between w[1] and w[2], Q32 */
    struct layer l[MU_LAYERS];
};

static struct {
    struct piece p[MU_PIECES];
    int32_t newest;
    int32_t rate, rate_to, rate_step, level;
} s;

/* each layer's decoder, apart from the hashed state: it holds a pointer */
static struct op_dec1 dec[MU_PIECES][MU_LAYERS];
static const uint8_t *played;          /* the section the pieces are of, never hashed */

static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | u16(p + 2) << 16; }
static int32_t add(int32_t a, int64_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }

static void zero(void *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        ((uint8_t *)p)[i] = 0;
}

/* v eased toward to by step, never past it */
static int32_t ease(int32_t v, int32_t to, int32_t step)
{
    if (v == to)
        return v;
    v += step;
    return (step > 0 && v > to) || (step < 0 && v < to) ? to : v;
}
/* a step that eases from to to in ticks, rounded away from 0 so it gets there in them */
static int32_t step_of(int32_t from, int32_t to, int ticks)
{
    int32_t diff = to - from, d = ticks > 0 ? diff / ticks : diff;
    if (ticks > 0 && d * ticks != diff)
        d += diff > 0 ? 1 : -1;
    return d ? d : to > from ? 1 : -1;
}

void mu_reset(void)
{
    zero(&s, sizeof s);
    for (int k = 0; k < MU_PIECES; k++)
        s.p[k].n = -1;
    s.rate = s.rate_to = 65536;
    s.level = 4096;
    played = 0;
}

uint32_t mu_hash(void)
{
    const uint8_t *p = (const uint8_t *)&s;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < sizeof s; i++)
        h = (h ^ p[i]) * 0x01000193u;
#if MU_TINE
    h = (h ^ tn_hash()) * 0x01000193u;
#endif
    return h;
}

static const uint8_t *entry_of(const struct layer *l) { return sfx_entry(SFX_RECORDING + l->e - 1); }

/* the clock's next frame of layer l: its loop round again, or past the end of one that plays once, silence */
static int32_t next(struct layer *l, struct op_dec1 *d)
{
    const uint8_t *e = entry_of(l), *data = sfx_section() + u32(e);
    uint32_t packets = op_packets(l->frames);
#if MU_TINE
    if (e[16] == 3) {                  /* rendered: held until it is (piece_play) */
        uint32_t ready;
        const int16_t *x = tn_pcm(SFX_RECORDING + l->e - 1, &ready);
        if (l->pos >= l->frames) {
            if (!l->loops) {
                l->pos += l->pos < l->frames + 4;
                return 0;
            }
            l->pos = l->loop;
        }
        return x && l->pos < ready ? x[l->pos++] : (l->pos++, 0);
    }
#endif
    if (l->pos >= l->frames) {
        if (!l->loops) {
            l->pos += l->pos < l->frames + 4;   /* counted to its end and the cubic's frames past it */
            return 0;
        }
        l->pos = l->loop;
        if (l->on)
            op_seek(&l->op, d, data, packets, 1, l->pos);
    }
    l->pos++;
    return l->on ? op_next(&l->op, d, data, packets, 0) : 0;
}

static void shift(struct piece *p, int k)
{
    for (int j = 0; j < p->layers; j++) {
        struct layer *l = p->l + j;
        if (!l->e)
            continue;
        l->w[0] = l->w[1], l->w[1] = l->w[2], l->w[2] = l->w[3];
        l->w[3] = next(l, &dec[k][j]);
    }
}

int mu_play(int n, int ticks)
{
    const uint8_t *e = sfx_entry(n);
    struct piece *p, *old = s.p + s.newest;
    int k = 1 - s.newest;
#if MU_TINE
    if (e && e[16] == 3 && tn_want(n))
        return -1;                     /* the pool cannot hold it, or it is damaged */
    if (!e || (e[16] != 2 && e[16] != 3))
#else
    if (!e || e[16] != 2)
#endif
        return -1;
    if (old->live && old->n == n && old->fade_to > 0)
        return 0;
    if (old->live) {
        old->fade_to = 0;
        old->fade_step = step_of(old->fade, 0, ticks);
    }
    p = s.p + k;
    zero(p, sizeof *p);
    p->n = n, p->live = 1;
    p->layers = (uint8_t)(1 + (e[17] >> 4) < MU_LAYERS ? 1 + (e[17] >> 4) : MU_LAYERS);
    p->fade = ticks > 0 ? 0 : 65536, p->fade_to = 65536, p->fade_step = step_of(p->fade, 65536, ticks);
    played = sfx_section();
#if MU_TINE
    if (e[16] == 3) {                  /* one layer, primed when its start is rendered */
        struct layer *l = p->l;
        p->layers = 1, p->held = 2;
        l->e = (uint16_t)(n - SFX_RECORDING + 1);
        l->frames = u32(e + 4), l->loops = e[17] & 1;
        l->gain = l->to = 4096, l->on = 1;
        s.newest = k;
        return 0;
    }
#endif
    for (int j = 0; j < p->layers; j++) {
        struct layer *l = p->l + j;
        const uint8_t *le = sfx_entry(n + j);
        if (!le || le[16] != 2)
            continue;                  /* not Opus: silent */
        l->e = (uint16_t)(n + j - SFX_RECORDING + 1);
        l->frames = u32(le + 4), l->loop = u32(le + 24), l->loops = le[17] & 1;
        if (!j) {
            l->gain = l->to = 4096, l->on = 1;
            op_seek(&l->op, &dec[k][j], sfx_section() + u32(le), op_packets(l->frames), 1, 0);
        }
    }
    for (int i = 1; i < 4; i++)        /* w[1] .. w[3]: frames 0 to 2, every layer alike */
        shift(p, k);
    s.newest = k;
    return 0;
}

void mu_stop(int ticks)
{
    struct piece *p = s.p + s.newest;
    if (p->live) {
        p->fade_to = 0;
        p->fade_step = step_of(p->fade, 0, ticks);
    }
}

void mu_fade(int layer, int32_t gain, int ticks)
{
    struct piece *p = s.p + s.newest;
    struct layer *l;
    if (!p->live || layer < 0 || layer >= p->layers || !p->l[layer].e)
        return;
    l = p->l + layer;
    l->to = gain < 0 ? 0 : gain > 65535 ? 65535 : gain;
    l->step = step_of(l->gain, l->to, ticks);
    if (ticks <= 0)
        l->gain = l->to;
}

void mu_rate(int32_t rate, int ticks)
{
    s.rate_to = rate < 16384 ? 16384 : rate > 262144 ? 262144 : rate;
    s.rate_step = step_of(s.rate, s.rate_to, ticks);
    if (ticks <= 0)
        s.rate = s.rate_to;
}

void mu_level(int32_t gain) { s.level = gain < 0 ? 0 : gain; }

#if MU_TINE
int mu_cue(int n, int ticks)
{
    struct piece *p;
    if (mu_play(n, ticks))
        return -1;
    p = s.p + s.newest;
    if (p->held == 2)
        p->cued = 1;                   /* begun now, not the piece playing left as it is */
    return 0;
}

int mu_cued(void)
{
    const struct piece *p = s.p + s.newest;
    return p->live ? p->cued : 0;
}

void mu_go(void)
{
    s.p[s.newest].cued = 0;
}
#endif

int mu_playing(void)
{
    const struct piece *p = s.p + s.newest;
    return p->live && p->fade_to > 0 ? p->n : -1;
}

#if MU_TINE
static int waiting;                    /* the newest piece is held, as the tick begins: the other's fade waits for it */

/* A Tine piece's frames for this tick, rendered or not: 0 to play it, 1
   to hold it silent, its clock and fades where they are. It starts with
   TN_LEAD frames ready ahead of it, and stops to wait if its render falls
   behind, starting again as it started. */
static int held(struct piece *p, int k, int n, uint64_t step)
{
    struct layer *l = p->l;
    uint32_t ready;
    /* the frames it reads this tick: the three that prime it first, those the clock passes, and the lead to start */
    uint64_t want = l->pos + (p->held == 2 ? 3 : 0) + ((p->frac + step * (uint64_t)n) >> 32) + (p->held ? TN_LEAD : 0);
    if (!tn_pcm(SFX_RECORDING + l->e - 1, &ready)) {
        p->live = 0;                   /* never to play */
        return 1;
    }
    if (ready >= l->frames || ready >= want) {   /* ready is under frames until all of it is */
        if (p->cued) {
            p->cued = 2;               /* ready, held at its start until mu_go */
            return 1;
        }
        if (p->held == 2)
            for (int i = 1; i < 4; i++)   /* w[1] .. w[3]: frames 0 to 2 */
                shift(p, k);
        p->held = 0;
        return 0;
    }
    if (!p->fade_to)
        p->live = 0;                   /* fading out, and nothing more to play: ended */
    p->held = p->held ? p->held : 1;
    return 1;
}
#endif

static void piece_play(struct piece *p, int k, int32_t *lr, int n, uint64_t step)
{
    int64_t g[MU_LAYERS] = { 0 }, dg[MU_LAYERS] = { 0 };   /* each layer's gain times its level, Q12 << 16, and its slope a frame */
    int64_t f, df;
    int32_t f0 = p->fade, ended = 1;

#if MU_TINE
    if (p->l[0].e && entry_of(p->l)[16] == 3 && held(p, k, n, step))
        return;
#endif
#if MU_TINE
    if (!waiting || p == s.p + s.newest)   /* while the piece after it waits for its start, it plays on */
#endif
        p->fade = ease(p->fade, p->fade_to, p->fade_step);
    f = (int64_t)f0 << 16, df = ((int64_t)p->fade - f0) * 65536 / n;
    for (int j = 0; j < p->layers; j++) {
        struct layer *l = p->l + j;
        int32_t g0 = l->gain, vol;
        g[j] = dg[j] = 0;
        if (!l->e)
            continue;
        l->gain = ease(l->gain, l->to, l->step);
        if (!l->on && (l->gain || l->to)) {    /* faded in: decoded again from where the clock is */
            const uint8_t *e = entry_of(l);
            l->on = 1;
            op_seek(&l->op, &dec[k][j], sfx_section() + u32(e), op_packets(l->frames), 1,
                    l->pos < l->frames ? l->pos : l->loops ? l->loop : l->frames);
        }
        vol = (int32_t)((int64_t)u16(entry_of(l) + 12) * s.level >> 12);
        g[j] = ((int64_t)g0 * vol >> 12) << 16;
        dg[j] = ((((int64_t)l->gain * vol >> 12) << 16) - g[j]) / n;
    }
    for (int i = 0; i < n; i++) {
        int64_t acc = 0, x = p->frac >> 16;
        uint64_t to;
        for (int j = 0; j < p->layers; j++) {
            const struct layer *l = p->l + j;
            int64_t w0, w1, w2, w3, y;
            if (!l->on)
                continue;
            w0 = l->w[0], w1 = l->w[1], w2 = l->w[2], w3 = l->w[3];
            /* Catmull-Rom, doubled, as sfx.c's recordings */
            y = (w3 - w0 + 3 * (w1 - w2)) * x >> 16;
            y = (y + 2 * w0 - 5 * w1 + 4 * w2 - w3) * x >> 16;
            y = (y + w2 - w0) * x >> 16;
            y = (y + 2 * w1) >> 1;
            acc += y * (g[j] >> 16) >> 12;
            g[j] += dg[j];
        }
        acc = acc * (f >> 16) >> 16;
        f += df;
        lr[2 * i] = add(lr[2 * i], acc);
        lr[2 * i + 1] = add(lr[2 * i + 1], acc);
        to = p->frac + step;
        p->frac = (uint32_t)to;
        for (to >>= 32; to; to--)
            shift(p, k);
    }
    for (int j = 0; j < p->layers; j++) {
        struct layer *l = p->l + j;
        if (l->on && !l->gain && !l->to)
            l->on = 0;                 /* faded out: only counted on, until it is faded in */
        if (l->e && (l->loops || l->pos < l->frames + 4))
            ended = 0;
    }
    if (ended || (!p->fade && !p->fade_to))
        p->live = 0;
}

void mu_render(int32_t *lr, int n)
{
    uint64_t step;
    if (n <= 0)
        return;
    if (played != sfx_section()) {     /* another section: its pieces are gone */
        for (int k = 0; k < MU_PIECES; k++)
            s.p[k].live = 0;
        played = sfx_section();
    }
    s.rate = ease(s.rate, s.rate_to, s.rate_step);
    step = ((uint64_t)OP_RATE << 32) / FLOP_RATE * (uint32_t)s.rate >> 16;
#if MU_TINE
    {
        const struct piece *p = s.p + s.newest;
        tn_need(p->live && p->l[0].e && entry_of(p->l)[16] == 3 ? p->n : -1);   /* rendered first until it is whole */
        tn_step(TN_BUDGET);
        waiting = p->live && p->held;
    }
#endif
    for (int k = 0; k < MU_PIECES; k++)
        if (s.p[k].live)
            piece_play(s.p + k, k, lr, n, step);
}

#if MU_TINE
int mu_prepare(int n) { return tn_want(n); }
#endif
