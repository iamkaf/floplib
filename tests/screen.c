/* tests/screen.c: Alt+Enter and F11 (base/screen.h), by the events a shell
   gives it. tests/screen builds and runs it, and again with
   GAME_OWN_SCREEN, where neither is the shell's. */
#include <stdio.h>
#include "base/screen.h"

static struct screen s;
static uint8_t held[32];
static int fails;

static void is(int ok, const char *what) { if (!ok) printf("FAIL tests/screen: %s\n", what), fails++; }
/* as the shells do: an event that is not the shell's counts in held */
static int key(uint32_t k, int down)
{
    if (screen_key(&s, k, down, held)) return 1;
    held[k >> 3] = (uint8_t)(down ? held[k >> 3] | 1u << (k & 7) : held[k >> 3] & ~(1u << (k & 7)));
    return 0;
}

int main(void)
{
    const uint32_t win = FLOP_WANT_WINDOW | 2u << 8, other = GAME_OWN_SCREEN ? win : 2u << 8;
    is(screen_want(&s, win, 3) == win, "no key, and not what the core asks for");
    is(!key(FLOP_KEY_ENTER, 1) && !key(FLOP_KEY_ENTER, 0), "Enter alone is the core's");
    is(!key(FLOP_KEY_ENTER, 1) && !key(FLOP_KEY_LALT, 1) && !key(FLOP_KEY_ENTER, 1), "Alt after Enter, held, is no Alt+Enter");
    is(!key(FLOP_KEY_ENTER, 0) && screen_want(&s, win, 3) == win, "Enter let go is the core's, as its press was");
#if GAME_OWN_SCREEN
    is(!key(FLOP_KEY_ENTER, 1) && !key(FLOP_KEY_ENTER, 0) && !key(FLOP_KEY_F(11), 1) && !key(FLOP_KEY_F(11), 0), "a key taken from a core that asks for both");
    is(screen_want(&s, win, 3) == other && screen_want(&s, 0, 3) == 0, "a core's own screen changed");
#else
    is(key(FLOP_KEY_ENTER, 1) && screen_want(&s, win, 3) == other, "Alt+Enter: the whole screen, its Enter not the core's");
    is(key(FLOP_KEY_ENTER, 1) && !key(FLOP_KEY_LALT, 0) && key(FLOP_KEY_ENTER, 1) && screen_want(&s, win, 3) == other,
       "held, it repeats: one press, not the core's with Alt let go either");
    __builtin_memset(held, 0, sizeof held);        /* the window changed under it, and the focus went and came */
    is(key(FLOP_KEY_ENTER, 1) && screen_want(&s, win, 3) == other, "and not when the focus went and came");
    is(key(FLOP_KEY_ENTER, 0) && !key(FLOP_KEY_ENTER, 1) && !key(FLOP_KEY_ENTER, 0), "let go, Enter is the core's again");
    is(key(FLOP_KEY_F(11), 1) && key(FLOP_KEY_F(11), 1) && key(FLOP_KEY_F(11), 0) && screen_want(&s, win, 3) == win, "F11: back in the window");
    is(!key(FLOP_KEY_RALT, 1) && key(FLOP_KEY_ENTER, 1) && key(FLOP_KEY_ENTER, 0) && !key(FLOP_KEY_RALT, 0) && screen_want(&s, win, 3) == other,
       "the right Alt too");
    is(screen_want(&s, 2u << 8, 3) == 2u << 8 && screen_want(&s, win, 3) == win, "the core's own setting has the last word");
    /* a core that has the whole screen from the start, and gives no window's size */
    s = (struct screen){ 0, 0, 0 };
    is(!(screen_want(&s, FLOP_WANT_POINTER, 3) & 1), "the whole screen, as asked");
    is(key(FLOP_KEY_F(11), 1) && key(FLOP_KEY_F(11), 0) && screen_want(&s, FLOP_WANT_POINTER, 3) == (FLOP_WANT_POINTER | FLOP_WANT_WINDOW | 3u << 8),
       "its window the largest that fits");
    is(screen_want(&s, 0, 1) >> 8 == 1 && screen_want(&s, 0, 0) >> 8 == 1, "a window's size of 0");
#endif
    if (!fails) printf("ok   screen: Alt+Enter and F11 %s\n", GAME_OWN_SCREEN ? "left to a core that takes them" : "switch, and never reach the core");
    return !!fails;
}
