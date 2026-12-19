/* sound/tine.c: Tine's pieces rendered a slice a tick (tine.h says how a
   game uses them). The decoder is tine/'s, built here with them: it keeps
   one render at a time, its job at the start of the arena. */

#include "../tine/tine.c"
#include "tine.h"
#include "sfx.h"

struct tn_slot {
    int32_t n;                         /* its recording's number */
    uint32_t at, frames;               /* its samples' place in the pool, and how many */
    uint32_t ready;                    /* frames playable from its start */
    uint8_t queued, done, dead, spare; /* dead: never to play */
};

static struct {
    struct tn_slot s[TN_PIECES];
    int32_t slots, used;               /* slots taken; frames of the pool taken */
    int32_t job;                       /* the slot rendering, or -1 */
    int32_t need;                      /* the slot wanted first, or -1 */
    int32_t slices;                    /* the render's, done */
} t = { .job = -1, .need = -1 };

static const uint8_t *tn_sec;          /* the section the slots are of, never hashed */
static uint64_t tn_work[TN_WORK / 8];
static int16_t tn_out[TN_PCM];
#if TN_KEEP
static uint64_t tn_keep[TN_KEEP / 8];  /* the bank's templates, between its pieces */
#else
#define tn_keep 0
#endif

#if TN_AWAY
static struct {
    int32_t on;                        /* 0: rendered here; 1: by a worker; 2: here until the worker's end of the next slice comes */
    int32_t have;                      /* a slice's end given, not yet taken */
    int32_t r;                         /* tine_step's answer after it */
    uint32_t ready;                    /* tine_ready's */
    uint32_t forget;                   /* what was kept is to be forgotten before the next render */
    uint32_t serial;                   /* the last render's number */
} tn_afar;
/* tn_asked's: the renders since what was kept was last forgotten, the
   newest last, each as the worker is asked it. Keep them while away too:
   the core needs the same history to take over from the worker. */
static struct {
    int32_t n;
    uint32_t a[TN_LOG][9];
    uint8_t slot[TN_LOG];
} tn_log;
#endif

static uint32_t tn_u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static void tn_forget(void)
{
    tine_keep(tn_keep, TN_KEEP);
#if TN_AWAY
    tn_afar.forget = 1, tn_afar.have = 0, tn_log.n = 0;
#endif
}

void tn_reset(void)
{
    memset(&t, 0, sizeof t);
    t.job = t.need = -1;
    tn_sec = 0;
    tn_forget();                       /* what was kept too, so a replay renders alike */
}

uint32_t tn_hash(void)
{
    const uint8_t *p = (const uint8_t *)&t;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < sizeof t; i++)
        h = (h ^ p[i]) * 0x01000193u;
    return h;
}

/* the slots, emptied when the section is another */
static void tn_section(void)
{
    if (tn_sec != sfx_section()) {
        tn_reset();
        tn_sec = sfx_section();
    }
}

static int tn_slot(int n)
{
    tn_section();
    for (int i = 0; i < t.slots; i++)
        if (t.s[i].n == n)
            return i;
    return -1;
}

int tn_want(int n)
{
    const uint8_t *e = sfx_entry(n);
    int i = tn_slot(n);
    if (i >= 0)
        return t.s[i].dead ? -1 : (t.s[i].queued = 1, 0);
    if (!e || e[16] != 3 || t.slots >= TN_PIECES || tn_u32(e + 4) > TN_PCM - (uint32_t)t.used)
        return -1;
    i = t.slots++;
    t.s[i].n = n, t.s[i].at = (uint32_t)t.used, t.s[i].frames = tn_u32(e + 4), t.s[i].queued = 1;
    t.used += (int32_t)t.s[i].frames;
    return 0;
}

void tn_need(int n) { t.need = n < 0 ? -1 : tn_slot(n); }

/* a render begun, its job in the arena: 0, or -1 when the piece can never
   play: damaged, bigger than the arena, or of another length in the bank */
static int tn_bad;
static void tn_start(const uint8_t *bank, uint32_t len, int which, int16_t *out, uint32_t frames)
{
    tn_bad = tine_start(bank, len, which, out, frames, tn_work, sizeof tn_work) == (int64_t)frames ? 0 : -1;
}

/* a slice of it: tine_step's answer, and how much is ready after it */
static int tn_slice(int64_t budget, uint32_t *ready)
{
    int r = tn_bad ? -1 : tine_step(tn_work, budget);
    *ready = r ? 0 : (uint32_t)tine_ready(tn_work);
    return r;
}

#if TN_AWAY
/* Replay just the slices taken, even of a render left unfinished: they
   decide which templates and room the next piece finds ready. */
static void tn_replay(void)
{
    uint32_t ready;
    tine_keep(tn_keep, TN_KEEP);
    for (int i = 0; i < tn_log.n; i++) {
        const uint32_t *a = tn_log.a[i];
        const struct tn_slot *s = t.s + tn_log.slot[i];
        uint32_t slices = i + 1 < tn_log.n ? tn_log.a[i + 1][8] : (uint32_t)t.slices;
        tn_start(tn_sec + tn_u32(sfx_entry(s->n)) + 4, a[2], (int)a[3], tn_out + s->at, a[4]);
        for (uint32_t j = 0; j < slices; j++)
            if (tn_slice(TN_BUDGET, &ready))
                break;
    }
}
#endif

/* slot i's render begun, here or away */
static void tn_begin(int i)
{
    struct tn_slot *s = t.s + i;
    const uint8_t *e = sfx_entry(s->n), *bank = tn_sec + tn_u32(e);
    int which = e[22] | e[23] << 8;
#if TN_AWAY
    /* noted as the worker is asked it, here too, so a worker can take over
       later by doing again every render since what was kept was forgotten */
    if (tn_log.n == TN_LOG)
        tn_away(0);                    /* back here while the history still fits */
    if (tn_afar.on)
        tn_afar.on = 1;
    if (tn_log.n >= 0) {
        uint32_t *a = tn_log.a[tn_log.n];
        tn_log.slot[tn_log.n++] = (uint8_t)i;
        a[8] = (uint32_t)t.slices;
        a[0] = tn_afar.serial += tn_afar.serial + 1 ? 1 : 2;   /* never 0 */
        a[1] = (uint32_t)(uintptr_t)(bank + 4), a[2] = tn_u32(bank), a[3] = (uint32_t)which, a[4] = s->frames;
        a[5] = tn_afar.forget, a[6] = TN_BUDGET, a[7] = (uint32_t)(uintptr_t)(tn_out + s->at);
        tn_afar.forget = 0, tn_afar.have = 0;
    }
#endif
    t.job = i, t.slices = 0;
#if TN_AWAY
    if (tn_afar.on)
        return;
#endif
    tn_start(bank + 4, tn_u32(bank), which, tn_out + s->at, s->frames);
}

void tn_step(int64_t budget)
{
    struct tn_slot *s;
    uint32_t ready;
    int r, was;
    tn_section();
    was = t.job;
    if (t.need >= 0 && (t.s[t.need].done || t.s[t.need].dead))
        t.need = -1;
    if (t.job >= 0 && t.need >= 0 && t.job != t.need)
        t.job = was = -1;              /* left for the one wanted now; what it made stays */
    for (int i = -1; t.job < 0 && i < t.slots; i++) {
        int k = i < 0 ? t.need : i;
        if (k >= 0 && t.s[k].queued && !t.s[k].done && !t.s[k].dead)
            tn_begin(k);
    }
    if (was < 0)
        return;                        /* only begun, or nothing to render */
    s = t.s + t.job;
#if TN_AWAY
    if (budget != TN_BUDGET)
        tn_away(0);                    /* the log counts equal slices only */
    if (tn_afar.on == 1 && !tn_afar.have)
        tn_away(0);                    /* a tick the page did not hold: the render comes back here */
    if (tn_afar.on && tn_afar.have)    /* taking over, the first end given: the worker's from now */
        r = tn_afar.r, ready = tn_afar.ready, tn_afar.have = 0, tn_afar.on = 1;
    else
#endif
        r = tn_slice(budget, &ready);
    t.slices++;
    if (r == 1) {
        s->done = 1, s->ready = s->frames, t.job = -1;
    } else if (r < 0) {
        s->dead = 1, t.job = -1;
    } else {
        if (ready > s->frames - 1)
            ready = s->frames - 1;     /* all of it only once it is whole */
        if (ready > s->ready)
            s->ready = ready;
    }
}

const int16_t *tn_pcm(int n, uint32_t *ready)
{
    int i = tn_slot(n);
    if (i < 0 || t.s[i].dead)
        return 0;
    *ready = t.s[i].ready;
    return tn_out + t.s[i].at;
}

#if TN_AWAY
int tn_away(int on)
{
    if (on) {
        if (!tn_afar.on && tn_log.n >= 0)
            tn_afar.on = t.job >= 0 ? 2 : 1, tn_afar.have = 0;
        return tn_afar.on != 0;
    }
    if (tn_afar.on == 1 && tn_sec == sfx_section())
        tn_replay();                   /* between pieces too: the next may use what was kept */
    tn_afar.on = tn_afar.have = 0, tn_log.n = -1;
    return 0;
}

const uint32_t *tn_asked(void) { return (const uint32_t *)&tn_log; }
int tn_waits(void)
{
    if (!tn_afar.on || t.job < 0 || tn_afar.have)
        return 0;
    return tn_afar.on == 1 ? t.slices + 1 : -(t.slices + 1);
}
void tn_give(int r, uint32_t ready) { tn_afar.r = r, tn_afar.ready = ready, tn_afar.have = 1; }

static uint32_t tn_far_ready;          /* the worker's instance: what its last slice left ready */
int16_t *tn_begin_here(const uint8_t *p, uint32_t len, int which, uint32_t frames, int32_t kept)
{
    if (kept < 0)
        tine_keep(tn_keep, TN_KEEP);
    else
        tine_keep_first((uint32_t)kept);
    tn_start(p, len, which, tn_out, frames);
    return tn_bad ? 0 : tn_out;
}
int tn_slice_here(int32_t budget) { return tn_slice(budget, &tn_far_ready); }
uint32_t tn_ready_here(void) { return tn_far_ready; }
int32_t tn_kept_here(void) { return (int32_t)tine_kept(); }
#endif
