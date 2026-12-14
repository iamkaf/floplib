/* clip.c: the clip player (model/clip.h) on a model, for tests/test.py:
   it holds the player to what clip.h says, and prints a line a step of
   every node's pose, which must be the same built by gcc and by clang.

     clip MODEL.flm

   For each animation: a clip that loops is where it was one length on,
   and never past its end; one that does not ends once, on the step that
   reaches its end, and holds its last pose. Then a fade from each clip
   to the next: at its start the pose is the clip faded from, at its end
   the clip faded to, and between, each translation lies between the
   two. Prints "FAIL ..." for anything that does not hold. Hosted; the
   player and the reader are compiled as a game's core would. */

#include <stdio.h>
#include <string.h>
#include "../model/flm.c"
#include "../model/clip.c"

#define MAXN 4096
static struct flm_trs pose[MAXN], from[MAXN], a[MAXN], b[MAXN];
static int fails;

static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
    const uint8_t *q = p;

    while (n--)
        h = (h ^ *q++) * 16777619u;
    return h;
}

static void fail(const char *what, int anim)
{
    printf("FAIL %s (animation %d)\n", what, anim);
    fails++;
}

static int alike(const struct flm_trs *p, const struct flm_trs *q, int n)
{
    return !memcmp(p, q, sizeof *p * (size_t)n);
}

int main(int argc, char **argv)
{
    static uint8_t data[1 << 24];
    struct flm m;
    struct flc c;
    FILE *f;
    size_t n;
    int i, k, ends;
    const uint32_t dt = 65536 / 60;    /* a tick at 60 Hz */

    if (argc != 2 || !(f = fopen(argv[1], "rb")))
        return 2;
    n = fread(data, 1, sizeof data, f);
    fclose(f);
    if (n > 6 && (data[4] == 3 || data[4] == 4)) {   /* versions 3 and 4: unpacked into version 2 first */
        static uint8_t v2[1 << 24];
        static uint32_t work[1 << 20];
        uint32_t words, size = flm_unpacked(data, (uint32_t)n, &words);
        if (!size || flm_unpack(data, (uint32_t)n, v2, sizeof v2, work, sizeof work / 4))
            return 2;
        memcpy(data, v2, size);
        n = size;
    }
    if (flm_open(&m, data, (uint32_t)n) || m.nodes > MAXN)
        return 2;
    for (i = 0; i < m.animations; i++) {
        struct flm_anim an;
        uint32_t h = 2166136261u, len;
        flm_anim(&m, i, &an);
        len = flc_length(&m, i);
        if (flc_find(&m, an.name) > i || len != an.length)
            fail("found by name, its length", i);
        flc_start(&c, &m, i);
        ends = 0;
        for (k = 0; k < 400; k++) {    /* over six seconds */
            ends += flc_step(&c, dt);
            if (c.t > len)
                fail("past its end", i);
            flc_pose(&c, pose, from);
            h = fnv(h, pose, sizeof *pose * (size_t)m.nodes);
        }
        if (an.loop) {
            flc_start(&c, &m, i);
            flc_step(&c, dt * 7);
            flc_pose(&c, a, from);
            flc_step(&c, len);
            flc_pose(&c, b, from);
            if (ends || c.done || !alike(a, b, m.nodes))
                fail("a loop is where it was a length on", i);
        } else if (ends != (len > 0) || !c.done || c.t != len) {
            fail("ends once, held at its end", i);
        }
        printf("clip %d \"%s\" loop %d length %u ends %d poses %08x\n", i, an.name, an.loop, len, ends, h);
    }
    for (i = 0; i < m.animations; i++) {   /* a fade from each to the next (the rest pose after the last) */
        int to = i + 1 < m.animations ? i + 1 : FLM_NONE;
        uint32_t fade = dt * 15, h = 2166136261u;
        flc_start(&c, &m, i);
        flc_step(&c, dt * 5);
        flc_pose(&c, a, from);
        flc_play(&c, to, fade);
        flc_pose(&c, pose, from);
        if (!alike(pose, a, m.nodes))
            fail("a fade starts where the clip faded from was", i);
        for (k = 0; k < 15; k++) {     /* a quarter second, the fade's length */
            struct flc old = { &m, i, FLM_NONE, 0, 0, 0, 0, 0 }, now = { &m, to, FLM_NONE, 0, 0, 0, 0, 0 };
            int j, e;
            flc_step(&c, dt);
            flc_pose(&c, pose, from);
            h = fnv(h, pose, sizeof *pose * (size_t)m.nodes);
            old.t = c.fade_len ? c.from_t : 0, now.t = c.t;
            flc_pose(&old, a, from);
            flc_pose(&now, b, from);
            if (c.fade_len)
                for (j = 0; j < m.nodes; j++)
                    for (e = 0; e < 3; e++) {
                        int32_t lo = a[j].t[e] < b[j].t[e] ? a[j].t[e] : b[j].t[e], hi = a[j].t[e] ^ b[j].t[e] ^ lo;
                        if (pose[j].t[e] < lo - 1 || pose[j].t[e] > hi + 1)
                            fail("a fade lies between its two clips", i);
                    }
        }
        if (c.fade_len || !alike(pose, b, m.nodes))
            fail("a fade ends on the clip faded to", i);
        printf("fade %d to %d poses %08x\n", i, to, h);
    }
    return fails ? 1 : 0;
}
