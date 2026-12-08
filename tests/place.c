/* place.c: a sound placed in 3D (sound/place.h), for tests/place: holds
   sp_hear to what place.h says, and prints a trace that must be the same
   built by gcc and by clang.

   - at the ear, or straight ahead: as loud on each side, the middle 4096;
   - to the right, louder on the right, and the left still keeps some;
   - within `near`, as loud as at `near`; twice as far past it, half;
   - farther, darker; behind, darker and a little quieter than ahead;
   - closing, higher; going away, lower; still, as it is; held within an
     octave either way;
   - the ticks to arrive: 343 m in a second;
   - the ear turned, the sound turns with it.

   It prints what fails, and "place: all held" with a hash of every
   number it saw. Hosted; place.c is compiled as a game's core would. */

#include <stdio.h>
#include "base/fix.h"
#include "sound/place.h"

static int fails;
static uint32_t seen = 0x811c9dc5u;

static void check(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        fails++;
    }
}

static struct sp_heard hear(const struct sp_ear *e, int32_t x, int32_t y, int32_t z, const int32_t *v, int32_t near)
{
    int32_t p[3] = { x, y, z };
    struct sp_heard h;

    sp_hear(e, p, v, near, &h);
    printf("%d %d %d: %d %d cut %d pitch %d ticks %d dist %d\n", x, y, z, h.gain[0], h.gain[1], h.cut, h.pitch, h.ticks, h.dist);
    for (int k = 0; k < 5; k++) {
        int32_t n = ((const int32_t *)&h)[k];
        for (int b = 0; b < 4; b++)
            seen = (seen ^ (uint8_t)(n >> (8 * b))) * 0x01000193u;
    }
    return h;
}

int main(void)
{
    const int32_t M = FX_M, near = 30 * FX_M;
    struct sp_ear e = { { 0, 0, 0 }, { { FX_ONE, 0, 0 }, { 0, FX_ONE, 0 }, { 0, 0, FX_ONE } }, { 0, 0, 0 } };
    struct sp_heard a, b, c;
    int32_t closing[3] = { 0, 0, -100 * 65536 }, away[3] = { 0, 0, 100 * 65536 }, fast[3] = { 0, 0, -900 * 65536 };

    a = hear(&e, 0, 0, 0, 0, near);
    check(a.gain[0] == 4096 && a.gain[1] == 4096 && a.pitch == 65536 && a.cut == 65536, "at the ear: the middle, as it is");
    a = hear(&e, 0, 0, 20 * M, 0, near);
    check(a.gain[0] == a.gain[1] && a.gain[0] > 4000 && a.gain[0] <= 4096, "ahead, within near: the middle, all of it");
    b = hear(&e, 0, 0, 30 * M, 0, near);
    check(b.gain[0] == a.gain[0], "within near: as loud as at near");
    c = hear(&e, 0, 0, 60 * M, 0, near);
    check(c.gain[0] * 2 >= b.gain[0] - 2 && c.gain[0] * 2 <= b.gain[0] + 2, "twice as far past near: half");
    check(c.cut < b.cut, "farther: darker");
    a = hear(&e, 0, 0, 2000 * M, 0, near);
    check(a.cut < 65536 / 4, "2 km: the air takes the high end");
    check(a.ticks >= 2000 * 60 / 343 - 1 && a.ticks <= 2000 * 60 / 343 + 1, "the ticks to arrive: 343 m a second");

    a = hear(&e, 30 * M, 0, 0, 0, near);
    check(a.gain[1] > a.gain[0] && a.gain[0] > 4096 / 8, "to the right: louder right, the left keeps some");
    b = hear(&e, -30 * M, 0, 0, 0, near);
    check(b.gain[0] == a.gain[1] && b.gain[1] == a.gain[0], "to the left: the right's mirror");
    a = hear(&e, 0, 0, 100 * M, 0, near);
    b = hear(&e, 0, 0, -100 * M, 0, near);
    check(b.cut < a.cut && b.gain[0] < a.gain[0], "behind: darker and quieter than ahead");

    a = hear(&e, 0, 0, 300 * M, closing, near);
    check(a.pitch > 65536, "closing: higher");
    b = hear(&e, 0, 0, 300 * M, away, near);
    check(b.pitch < 65536, "going away: lower");
    c = hear(&e, 0, 0, 300 * M, fast, near);
    check(c.pitch == 131072, "faster than sound toward it: an octave up at most");
    e.v[2] = 100 * 65536;              /* the ear closing on a still sound */
    a = hear(&e, 0, 0, 300 * M, 0, near);
    check(a.pitch > 65536, "the ear closing: higher");
    e.v[2] = 0;

    /* the ear turned a quarter to the right: what was to its right is ahead */
    {
        struct sp_ear t = { { 0, 0, 0 }, { { 0, 0, -FX_ONE }, { 0, FX_ONE, 0 }, { FX_ONE, 0, 0 } }, { 0, 0, 0 } };
        a = hear(&t, 30 * M, 0, 0, 0, near);
        check(a.gain[0] == a.gain[1], "the ear turned: the sound turns with it");
        a = hear(&t, 0, 0, 30 * M, 0, near);
        check(a.gain[0] > a.gain[1], "the ear turned: ahead is now on the left");
    }

    if (fails)
        return 1;
    printf("place: all held %08x\n", seen);
    return 0;
}
