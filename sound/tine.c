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
} t = { .job = -1, .need = -1 };

static const uint8_t *tn_sec;          /* the section the slots are of, never hashed */
static uint64_t tn_work[TN_WORK / 8];
static int16_t tn_out[TN_PCM];
#if TN_KEEP
static uint64_t tn_keep[TN_KEEP / 8];  /* the bank's templates, between its pieces */
#else
#define tn_keep 0
#endif

static uint32_t tn_u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

void tn_reset(void)
{
    memset(&t, 0, sizeof t);
    t.job = t.need = -1;
    tn_sec = 0;
    tine_keep(tn_keep, TN_KEEP);   /* what was kept forgotten too, so a replay renders alike */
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

/* slot i's render begun: its job in the arena, or the slot dead */
static void tn_begin(int i)
{
    struct tn_slot *s = t.s + i;
    const uint8_t *e = sfx_entry(s->n), *bank = tn_sec + tn_u32(e);
    int which = e[22] | e[23] << 8;
    int64_t got = tine_start(bank + 4, tn_u32(bank), which, tn_out + s->at, s->frames, tn_work, sizeof tn_work);
    if (got != (int64_t)s->frames) /* damaged, or bigger than the arena; or the bank says another length */
        s->dead = 1;
    else
        t.job = i;
}

void tn_step(int64_t budget)
{
    struct tn_slot *s;
    int r;
    tn_section();
    if (t.need >= 0 && (t.s[t.need].done || t.s[t.need].dead))
        t.need = -1;
    if (t.job >= 0 && t.need >= 0 && t.job != t.need)
        t.job = -1;                    /* left for the one wanted now; what it made stays */
    for (int i = -1; t.job < 0 && i < t.slots; i++) {
        int k = i < 0 ? t.need : i;
        if (k >= 0 && t.s[k].queued && !t.s[k].done && !t.s[k].dead)
            tn_begin(k);
    }
    if (t.job < 0)
        return;
    s = t.s + t.job;
    r = tine_step(tn_work, budget);
    if (r == 1) {
        s->done = 1, s->ready = s->frames, t.job = -1;
    } else if (r < 0) {
        s->dead = 1, t.job = -1;
    } else {
        int64_t ready = tine_ready(tn_work);
        if (ready > (int64_t)s->frames - 1)
            ready = (int64_t)s->frames - 1;   /* all of it only once it is whole */
        if (ready > (int64_t)s->ready)
            s->ready = (uint32_t)ready;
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
