/* ux.c: how an interface works (render/ux.h), for tests/ux: the choice that
   goes round, each button on each device, a line of prompts, words in
   rows, a painted frame stretched, a meter, a wipe and numbers, held to
   what ux.h says. Prints "FAIL ..." and exits 1 for anything that does not
   hold; else a hash of all that moved, which gcc's build and clang's must
   print alike. */

#include <stdio.h>
#include <string.h>
#include "floplib.h"
#include "render/ux.h"

static int fails;
static uint64_t h = 1469598103934665603ull;

static void check(int ok, const char *what)
{
    if (!ok)
        printf("FAIL %s\n", what), fails++;
}
static void keep(int64_t v) { h = (h ^ (uint64_t)v) * 1099511628211ull; }

/* a look that writes down what it draws: letters half as wide as high, a button twice */
static struct { int x; char what[16]; } drawn[16];
static int drew;
static int words_w(const char *s, int size) { return (int)strlen(s) * size / 2; }
static void words(void *to, int x, int y, const char *s, int size)
{
    check(to == drawn && y == 50 && size == 8, "a look is handed the picture, the line's y and the size");
    drawn[drew].x = x, snprintf(drawn[drew++].what, 16, "%s", s);
}
static int button_w(const struct ux_button *b, int size) { return b->letters ? words_w(b->letters, size) + size : size * 2; }
static void button(void *to, int x, int y, const struct ux_button *b, int size)
{
    check(to == drawn && y == 50 && size == 8, "and so is its button");
    drawn[drew].x = x, snprintf(drawn[drew++].what, 16, "[%s%d]", b->letters ? b->letters : "", b->sign);
}
static const struct ux_look look = { words_w, words, button_w, button, 128, 512 };   /* 4 and 16 at size 8 */

static int is(struct ux_button b, int body, int sign, const char *letters)
{
    return b.body == body && b.sign == sign && (letters ? b.letters && !strcmp(b.letters, letters) : !b.letters);
}

static void buttons(void)
{
    const int xb = FLOP_KIND_GENERIC, ds = FLOP_KIND_DUALSENSE;

    check(is(ux_button(HAND_KEYS, FLOP_PAD_A, "Enter"), UX_KEY, UX_LETTERS, "Enter"), "a key shows its name");
    check(is(ux_button(HAND_NEW, FLOP_PAD_A, "Enter"), UX_KEY, UX_LETTERS, "Enter"), "nothing in hand yet shows the keys");
    check(is(ux_button(HAND_KEYS, 0, UX_K_SIDES), UX_KEY, UX_SIDES, 0), "two arrow keys");
    check(is(ux_button(HAND_KEYS, 0, UX_K_LMB), UX_MOUSE, UX_LMB, 0) && is(ux_button(HAND_KEYS, 0, UX_K_WHEEL), UX_MOUSE, UX_WHEEL, 0), "the mouse");
    check(is(ux_button(HAND_KEYS, FLOP_PAD_A, 0), UX_KEY, UX_LETTERS, 0), "no key, no letters");
    check(is(ux_button(xb, FLOP_PAD_A, "Enter"), UX_FACE, UX_LETTERS, "A") && is(ux_button(ds, FLOP_PAD_A, "Enter"), UX_FACE, UX_CROSS, 0), "the lowest face button");
    check(is(ux_button(ds, FLOP_PAD_B, 0), UX_FACE, UX_CIRCLE, 0) && is(ux_button(ds, FLOP_PAD_X, 0), UX_FACE, UX_SQUARE, 0)
          && is(ux_button(ds, FLOP_PAD_Y, 0), UX_FACE, UX_TRIANGLE, 0), "a DualSense's others by their shapes");
    check(ux_button(xb, FLOP_PAD_X, 0).place == 2 && ux_button(ds, FLOP_PAD_Y, 0).place == 3, "each in its place, for a colour");
    check(is(ux_button(xb, HAND_RT, 0), UX_TRIGGER, UX_LETTERS, "RT") && is(ux_button(ds, HAND_RT, 0), UX_TRIGGER, UX_LETTERS, "R2"), "a trigger");
    check(is(ux_button(xb, FLOP_PAD_LB, 0), UX_BUMPER, UX_LETTERS, "LB") && is(ux_button(ds, FLOP_PAD_LB, 0), UX_BUMPER, UX_LETTERS, "L1"), "a bumper");
    check(is(ux_button(xb, FLOP_PAD_START, 0), UX_SMALL, UX_LINES, 0) && is(ux_button(ds, FLOP_PAD_BACK, 0), UX_SMALL, UX_PAGES, 0), "the small ones");
    check(is(ux_button(xb, FLOP_PAD_UP, 0), UX_DPAD, UX_UP, 0) && is(ux_button(ds, FLOP_PAD_LEFT | FLOP_PAD_RIGHT, 0), UX_DPAD, UX_SIDES, 0)
          && is(ux_button(ds, 15, 0), UX_DPAD, UX_WAYS, 0), "the d-pad's ways");
    check(is(ux_button(HAND_NINTENDO, FLOP_PAD_A, 0), UX_FACE, UX_LETTERS, "B") && ux_button(HAND_NINTENDO, FLOP_PAD_A, 0).place == 0
          && is(ux_button(HAND_NINTENDO, FLOP_PAD_B, 0), UX_FACE, UX_LETTERS, "A"), "a Nintendo pad's lowest is B, its right A");
    check(is(ux_button(HAND_NINTENDO, FLOP_PAD_START, 0), UX_SMALL, UX_LETTERS, "+") && is(ux_button(HAND_NINTENDO, HAND_LT, 0), UX_TRIGGER, UX_LETTERS, "ZL"),
          "its plus and its triggers");
    check(is(ux_button(xb, UX_LSTICK, 0), UX_STICK, UX_LETTERS, "L") && ux_button(ds, FLOP_PAD_RS, 0).body == UX_STICK, "a stick, leant or pressed");
}

static void prompts(void)
{
    static const struct ux_ask a[] = {
        { FLOP_PAD_A, "Esc", "go" }, { FLOP_PAD_B, 0, "back" }, { 0, 0, "hold" }, { FLOP_PAD_X, "F", 0 }, { 0, "Q", "quit" },
    };
    static const struct { int x; const char *what; } keys[] = {   /* 5 letters' worth and so on, by the sums above */
        { 100, "[Esc0]" }, { 124, "go" }, { 148, "hold" }, { 168, "[F0]" }, { 196, "[Q0]" }, { 212, "quit" },
    }, pad[] = {
        { 100, "[1]" }, { 120, "go" }, { 144, "[2]" }, { 164, "back" }, { 196, "hold" }, { 216, "[3]" },
    };
    struct ux_box at[5];
    int x = ux_asks(&look, drawn, HAND_KEYS, a, 5, 100, 50, 8, at), same = drew == 6;

    for (int k = 0; k < 6 && same; k++)
        same = drawn[k].x == keys[k].x && !strcmp(drawn[k].what, keys[k].what);
    check(same, "the keys' prompts, each where the sums put it, one with no key left out");
    check(x == 228 && x - 100 == ux_asks_w(&look, HAND_KEYS, a, 5, 8), "a line is as wide as it measures");
    check(ux_in(at[0], 100, 57) && ux_in(at[0], 131, 50) && !ux_in(at[0], 132, 50) && !at[1].w && at[4].x == 196 && at[4].w == 32, "where each is, for a pointer");
    drew = 0, x = ux_asks(&look, drawn, FLOP_KIND_DUALSENSE, a, 5, 100, 50, 8, 0), same = drew == 6;
    for (int k = 0; k < 6 && same; k++)
        same = drawn[k].x == pad[k].x && !strcmp(drawn[k].what, pad[k].what);
    check(same, "and a pad's, from the same list");
    check(x - 100 == ux_asks_w(&look, FLOP_KIND_DUALSENSE, a, 5, 8), "as wide as they measure too");
}

static void rows(void)
{
    const char *s = "one two three\nfour  extraordinary x";
    static const char *const want[] = { "one two", "three", "four", "extraordinary", "x" };
    char row[32];
    int n, k = 0;

    for (; k < 6 && (n = ux_row(s, row, sizeof row, 28, 8, words_w)); s += n, k++)
        if (k < 5) {
            int len = (int)strlen(row);
            while (len && row[len - 1] == ' ')
                len--;
            check(len == (int)strlen(want[k]) && !memcmp(row, want[k], (size_t)len), "words broken into rows");
        }
    check(k == 5 && !*s, "every word in one of them");
    check(ux_row("ab cdef", row, 6, 100, 8, words_w) == 3 && row[0] == 'a' && row[1] == 'b' && row[2] <= ' ', "a row too short for a word leaves it for the next");
    check(ux_row("abcdefgh", row, 4, 100, 8, words_w) == 3 && !strcmp(row, "abc"), "and cuts one it can't ever hold");
}

static void slices(void)
{
    int up = 1, last = 0;

    for (int d = 0; d < 100; d++) {    /* 20 pixels, 4 and 6 kept, twice as large, over 100 */
        const int at = ux_slice(d, 100, 20, 4, 6, 2);
        up &= at >= last && at < 20, last = at;
        if (d < 8 || d >= 88)
            up &= at == (d < 8 ? d / 2 : 20 - 1 - (99 - d) / 2);
    }
    check(up && ux_slice(8, 100, 20, 4, 6, 2) == 4 && ux_slice(87, 100, 20, 4, 6, 2) == 13, "a frame's ends keep their size and its middle stretches");
    for (int n = 1; n < 24; n++)       /* no room for its middle, or for its ends */
        for (int d = 0; d < n; d++)
            check(ux_slice(d, n, 20, 4, 6, 2) >= 0 && ux_slice(d, n, 20, 4, 6, 2) < 20, "a frame too small stays in its picture");
}

static void meters(void)
{
    struct ux_meter m;
    const struct ux_pace snap = { 0, 2, 0, 255 };
    int ok = 1;

    ux_meter_now(&m, UX_FULL + 9);
    check(m.value == UX_FULL && m.shown == UX_FULL && m.trail == UX_FULL && !m.flash, "a new round's meter is there at once");
    ux_meter_set(&m, UX_FULL / 2, 0);
    check(m.way == -1 && m.flash == 255 && m.shown == UX_FULL, "a loss flashes");
    for (int t = 0; t < 30; t++) {
        const int32_t was = m.shown;
        ux_meter_tick(&m, 0), keep(m.shown), keep(m.trail), keep(m.flash);
        ok &= m.shown <= was && m.shown >= m.value && m.trail == UX_FULL;
    }
    check(ok && m.shown < UX_FULL / 2 + 16 && !m.flash, "shown eases to it while the trail stays");
    for (int t = 0; t < 120; t++)
        ux_meter_tick(&m, 0), keep(m.trail), ok &= m.trail >= m.shown;
    check(ok && m.trail == UX_FULL / 2, "then the trail drains to it");
    ux_meter_set(&m, UX_FULL * 3 / 4, 0), ux_meter_tick(&m, 0);
    check(m.way == 1 && m.trail == m.shown && m.shown > UX_FULL / 2, "a gain has no trail");
    ux_meter_set(&m, -5, &snap), ux_meter_tick(&m, &snap);
    check(!m.value && !m.shown && !m.flash && m.trail > 0, "a pace of the game's own: at once");
    ux_meter_tick(&m, &snap), ux_meter_tick(&m, &snap);
    check(!m.trail, "and its trail after two ticks");
    check(ux_of(1, 10) == 1 && ux_of(0, 10) == 0 && ux_of(UX_FULL, 10) == 10 && ux_of(UX_FULL / 2, 10) == 5, "one lamp stays lit while anything is left");
}

static void wipes(void)
{
    struct ux_wipe w = { 0, 0, 0, 0 };
    int turned = 0, whole = 0, ticks = 0;
    int32_t last = 0;

    check(!ux_wipe_tick(&w) && !ux_wipe_shut(&w), "no wipe covers nothing");
    ux_wipe_go(&w, 20, 5, 30);
    while (w.t && ticks++ < 200) {
        const int turn = ux_wipe_tick(&w);
        const int32_t s = ux_wipe_shut(&w);
        if (turn)
            turned++, check(s == UX_FULL, "the screen changes when it is covered whole");
        check(turned || s >= last, "it only shuts before that");
        whole += s == UX_FULL, last = s, keep(s);
    }
    check(turned == 1 && ticks == 56 && whole == 6, "once, held as long as asked, and over");
    ux_wipe_go(&w, 0, 0, 0);
    turned = 0;
    for (int t = 0; t < 4; t++)
        turned += ux_wipe_tick(&w);
    check(turned == 1 && !w.t, "one of no length still changes the screen");
}

static void words_of(void)
{
    char s[24];
    int past = 0;

    check(!strcmp(ux_num(s, 0, 0), "0") && !strcmp(ux_num(s, -42, 5), "  -42") && !strcmp(ux_num(s, INT32_MIN, 0), "-2147483648"), "numbers");
    check(!strcmp(ux_time(s, 0), "0:00.00") && !strcmp(ux_time(s, 61 * FLOP_HZ + FLOP_HZ / 2), "1:01.50") && strlen(ux_time(s, UINT32_MAX)) < 16, "times");
    check(ux_settle(-1, 90, 20) == 90 && ux_settle(0, 90, 20) == 90 && !ux_settle(20, 90, 20) && !ux_settle(999, 90, 20), "a thing lands and stays");
    for (int t = 0; t < 20; t++)
        past |= ux_settle(t, 90, 20) < 0, keep(ux_settle(t, 90, 20));
    check(past, "past its place on the way");
}

int main(void)
{
    check(ux_next(0, 3, -1, 7) == 2 && ux_next(2, 3, 1, 7) == 0 && ux_next(0, 4, 1, 9) == 3 && ux_next(1, 3, 1, 2) == 1 && ux_next(1, 3, 1, 0) == 1, "the choice goes round, past what can't be chosen");
    buttons(), prompts(), rows(), slices(), meters(), wipes(), words_of();
    if (!fails)
        printf("ux: all held, %016llx\n", (unsigned long long)h);
    return fails != 0;
}
