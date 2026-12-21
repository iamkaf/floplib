/* hand.c: what is in the player's hand (base/hand.h), for tests/hand:
   each use of the keys, the mouse and a pad held to what hand.h says.
   Prints "FAIL ..." and exits 1 for anything that does not hold. */

#include <stdio.h>
#include <string.h>
#include "base/hand.h"

static int fails;

static void check(int ok, const char *what)
{
    if (!ok)
        printf("FAIL %s\n", what), fails++;
}

int main(void)
{
    struct flop_input none, in;

    memset(&none, 0, sizeof none);
    in = none;
    check(hand_used(&in, HAND_NEW) == HAND_NEW, "nothing there, nothing used: still new");
    check(hand_used(&in, FLOP_KIND_DUALSENSE) == FLOP_KIND_DUALSENSE, "nothing used: the hand is kept");

    in.pads = 2, in.pad[1].kind = FLOP_KIND_DUALSENSE;
    check(hand_used(&in, HAND_NEW) == FLOP_KIND_DUALSENSE, "a pad there from the start is in hand");
    check(hand_used(&in, HAND_KEYS) == HAND_KEYS, "a pad that only lies there takes no hand from the keys");
    in.pad[1].lx = 6000;
    check(hand_used(&in, HAND_KEYS) == HAND_KEYS, "a stick off its middle by a little is not a use");
    in.pad[1].lx = -32768;
    check(hand_used(&in, HAND_KEYS) == FLOP_KIND_DUALSENSE, "a stick leant left is");
    in.pad[1].lx = 0, in.pad[1].rt = 255;
    check(hand_used(&in, HAND_KEYS) == FLOP_KIND_DUALSENSE, "a trigger is");
    in.pad[1].rt = 0, in.pad[1].buttons = FLOP_PAD_A;
    check(hand_used(&in, HAND_KEYS) == FLOP_KIND_DUALSENSE, "a button is");
    in.pad[1].kind = FLOP_KIND_NONE;
    check(hand_used(&in, HAND_KEYS) == FLOP_KIND_GENERIC, "a pad of no known kind is a generic one");
    in.keys[FLOP_KEY_ENTER >> 3] |= 1 << (FLOP_KEY_ENTER & 7);
    check(hand_used(&in, HAND_KEYS) == FLOP_KIND_GENERIC, "both at once are the pad");
    in.pads = 0;
    check(hand_used(&in, FLOP_KIND_GENERIC) == HAND_KEYS, "a key takes the hand, and a slot with no pad gives none");

    in = none, in.mouse = FLOP_MOUSE_AT | FLOP_MOUSE_SHOWN, in.x = 40;
    check(hand_used(&in, FLOP_KIND_GENERIC) == FLOP_KIND_GENERIC, "a pointer that is only there is not a use");
    in.mouse |= FLOP_MOUSE_LEFT;
    check(hand_used(&in, FLOP_KIND_GENERIC) == HAND_KEYS, "a click is");
    in = none, in.wheel = -1;
    check(hand_used(&in, FLOP_KIND_GENERIC) == HAND_KEYS, "the wheel is");
    in = none, in.dx = 3;
    check(hand_used(&in, FLOP_KIND_GENERIC) == HAND_KEYS, "a captured mouse moved is");

    check(!strcmp(hand_name(FLOP_KIND_DUALSENSE, FLOP_PAD_B), "CIRCLE") && !strcmp(hand_name(FLOP_KIND_GENERIC, FLOP_PAD_B), "B"), "the right button's names");
    check(!strcmp(hand_name(FLOP_KIND_DUALSENSE, HAND_RT), "R2") && !strcmp(hand_name(FLOP_KIND_GENERIC, HAND_RT), "RT"), "the right trigger's names");
    in = none, in.pads = 1, in.pad[0].kind = FLOP_KIND_GENERIC, in.pad[0].vendor = FLOP_VENDOR_SONY, in.pad[0].buttons = FLOP_PAD_A;
    check(hand_used(&in, HAND_KEYS) == HAND_PLAYSTATION, "a DualShock, by its maker, has Sony's shapes");
    in.pad[0].vendor = FLOP_VENDOR_NINTENDO;
    check(hand_used(&in, HAND_KEYS) == HAND_NINTENDO, "a Nintendo pad its own letters");
    in.pad[0].vendor = FLOP_VENDOR_MICROSOFT;
    check(hand_used(&in, HAND_KEYS) == HAND_XBOX, "an Xbox pad");
    in.pad[0].vendor = 0;
    check(hand_used(&in, HAND_KEYS) == HAND_XBOX, "and one whose maker is not known");
    check(!strcmp(hand_name(HAND_NINTENDO, FLOP_PAD_A), "B") && !strcmp(hand_name(HAND_NINTENDO, FLOP_PAD_B), "A")
          && !strcmp(hand_name(HAND_NINTENDO, FLOP_PAD_X), "Y") && !strcmp(hand_name(HAND_NINTENDO, FLOP_PAD_Y), "X"), "Nintendo's face buttons, by where they are");
    check(!strcmp(hand_name(HAND_NINTENDO, HAND_RT), "ZR") && !strcmp(hand_name(HAND_NINTENDO, FLOP_PAD_LB), "L")
          && !strcmp(hand_name(HAND_NINTENDO, FLOP_PAD_START), "+") && !strcmp(hand_name(HAND_NINTENDO, FLOP_PAD_LS), "LS"), "and its others");
    check(!hand_name(HAND_KEYS, FLOP_PAD_A) && !hand_name(FLOP_KIND_GENERIC, FLOP_PAD_UP), "no name for the keys, nor for the d-pad's ways");
    in = none, in.pads = 2, in.pad[1].kind = FLOP_KIND_GENERIC, in.pad[1].vendor = FLOP_VENDOR_SONY;
    check(!strcmp(hand_back(&in, HAND_PLAYSTATION), "SHARE"), "a DualShock's Back is Share");
    in.pad[1].kind = FLOP_KIND_DUALSENSE;
    check(!strcmp(hand_back(&in, HAND_PLAYSTATION), "CREATE"), "a DualSense's is Create");
    in.pads = 3, in.pad[0].kind = FLOP_KIND_GENERIC, in.pad[0].vendor = FLOP_VENDOR_MICROSOFT;
    check(!strcmp(hand_back(&in, HAND_PLAYSTATION), "CREATE") && !strcmp(hand_back(&in, HAND_XBOX), "VIEW")
          && !strcmp(hand_back(&in, HAND_NINTENDO), "-") && !hand_back(&in, HAND_KEYS), "another's by its own maker, none for the keys");
    if (!fails)
        puts("hand: the keys, the mouse and the pads, each as it is used");
    return fails != 0;
}
