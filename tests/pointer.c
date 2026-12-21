/* tests/pointer.c: whether the mouse's pointer is hidden (base/pointer.h), over
   a player's use of both. tests/pointer builds and runs it. */
#include <stdio.h>
#include "base/pointer.h"

static struct pointer h;
static struct flop_input in;
static int fails;

static void is(int want, int known, int x, int y, const char *what)
{
    if (pointer_hides(&h, &in, known, x, y) != want) printf("FAIL tests/pointer: %s\n", what), fails++;
}

int main(void)
{
    is(0, 1, 100, 100, "the mouse is in hand from the start");
    in.pad[1].buttons = FLOP_PAD_A;
    is(0, 1, 100, 100, "a slot with no pad in it was read");
    in.pads = 2;
    is(1, 1, 100, 100, "a pad's button did not take over");
    in.pad[1].buttons = 0;
    is(1, 1, 104, 97, "a nudge took over");
    is(1, 1, 100, 108, "8 pixels took over");
    is(0, 1, 100, 109, "9 pixels did not");
    is(0, 1, 100, 100, "the pad at rest took back over");
    in.pad[1].lx = 9000;
    is(0, 1, 100, 100, "a drifting stick took over");
    in.pad[1].lx = -32768;
    is(1, 1, 100, 100, "a stick did not take over");
    is(1, 1, 400, 100, "the mouse took over from a stick held");
    in.pad[1].lx = 0;
    is(1, 1, 400, 100, "where the mouse lay is where it was as the pad was last used");
    in.mouse = FLOP_MOUSE_AT | FLOP_MOUSE_SHOWN;
    is(1, 1, 400, 100, "the pointer's own bits took over");
    in.mouse |= FLOP_MOUSE_LEFT;
    is(0, 1, 400, 100, "a mouse button did not take over");
    in.mouse = 0;
    in.pad[1].rt = 200;
    is(1, 0, 0, 0, "a trigger did not take over, the mouse captured");
    in.pad[1].rt = 0;
    is(1, 0, 0, 0, "let go, it was not in hand still");
    is(1, 1, 700, 700, "the mouse first known took over");
    is(0, 1, 720, 700, "and moved, did not");
    if (!fails) puts("ok   the pointer goes as a pad is used, and comes back with the mouse");
    return !!fails;
}
