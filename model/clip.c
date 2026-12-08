/* clip.c: a model's clips played (clip.h). */

#include "clip.h"

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

int flc_find(const struct flm *m, const char *name)
{
    struct flm_anim a;
    int i;

    for (i = 0; i < m->animations; i++) {
        flm_anim(m, i, &a);
        if (same(a.name, name))
            return i;
    }
    return FLM_NONE;
}

uint32_t flc_length(const struct flm *m, int anim)
{
    struct flm_anim a;

    if (anim < 0 || anim >= m->animations)
        return 0;
    flm_anim(m, anim, &a);
    return a.length;
}

static int loops(const struct flm *m, int anim)
{
    struct flm_anim a;

    if (anim < 0 || anim >= m->animations)
        return 0;
    flm_anim(m, anim, &a);
    return a.loop;
}

void flc_start(struct flc *c, const struct flm *m, int anim)
{
    c->m = m;
    c->anim = anim < m->animations ? anim : FLM_NONE;
    c->from = FLM_NONE;
    c->t = c->from_t = 0;
    c->fade = c->fade_len = 0;
    c->done = 0;
}

void flc_play(struct flc *c, int anim, uint32_t fade)
{
    c->from = c->anim, c->from_t = c->t;
    c->anim = anim < c->m->animations ? anim : FLM_NONE;
    c->t = 0;
    c->fade = 0, c->fade_len = fade;
    c->done = 0;
}

/* t on by dt in clip anim: round again if it loops, else held at its end */
static uint32_t on(const struct flm *m, int anim, uint32_t t, uint32_t dt, int *end)
{
    uint32_t n = flc_length(m, anim);

    *end = 0;
    if (!n)
        return 0;
    if (loops(m, anim))
        return (uint32_t)(((uint64_t)t + dt) % n);
    if ((uint64_t)t + dt >= n) {
        *end = 1;
        return n;
    }
    return t + dt;
}

int flc_step(struct flc *c, uint32_t dt)
{
    int end, ignore, was = c->done;

    c->t = on(c->m, c->anim, c->t, dt, &end);
    c->done |= end || (c->anim == FLM_NONE);
    if (c->fade_len) {
        c->from_t = on(c->m, c->from, c->from_t, dt, &ignore);
        if ((uint64_t)c->fade + dt >= c->fade_len)
            c->fade = c->fade_len = 0;
        else
            c->fade += dt;
    }
    return c->done && !was;
}

void flc_pose(const struct flc *c, struct flm_trs *pose, struct flm_trs *from)
{
    flm_rest(c->m, pose);
    if (c->anim != FLM_NONE)
        flm_pose(c->m, c->anim, c->t, pose);
    if (c->fade_len) {
        flm_rest(c->m, from);
        if (c->from != FLM_NONE)
            flm_pose(c->m, c->from, c->from_t, from);
        /* from the old pose to the new: the share of the new grows with the fade */
        flm_mix(c->m, from, pose, (uint32_t)((uint64_t)c->fade * 65536 / c->fade_len));
        for (int i = 0; i < c->m->nodes; i++)
            pose[i] = from[i];
    }
}
