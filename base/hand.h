/* base/hand.h: what is in the player's hand, for the prompts: whatever was
   last used, the keys and the mouse or a pad, and what a pad's buttons have
   printed on them, so that a game names the buttons its player is looking
   at. Header only; whole numbers, no state of its own: the game keeps one
   int, HAND_NEW at the start, and each tick

       hand = hand_used(in, hand);

   Above 0 it is what the buttons of the pad in hand have printed on them,
   by its maker (flop_pad's vendor): HAND_PLAYSTATION's shapes, which
   render/text.h's tx_pad takes, HAND_NINTENDO's letters, B at the bottom
   and A on the right, or else HAND_XBOX's; 0 or less, the prompts name
   keys.

   A pad is used while a button of it is down, or a trigger or a stick is
   past a third; the keys, while one is down, or a mouse button is, or the
   wheel turns, or the mouse moves while the game has it captured. A
   pointer that only moved is not a use (a nudged desk), nor is a pad that
   only lies there. Both at once are the pad. Before anything is used, a pad
   that is there is in hand, so a machine with one built in shows its
   buttons from the first screen. */

#ifndef BASE_HAND_H
#define BASE_HAND_H

#include "../floplib.h"

#define HAND_NEW  (-1)                 /* nothing used yet */
#define HAND_KEYS 0

#define HAND_XBOX        FLOP_KIND_GENERIC
#define HAND_PLAYSTATION FLOP_KIND_DUALSENSE   /* a DualSense, a DualShock, any of Sony's */
#define HAND_NINTENDO    3

static inline int hand_kind(const struct flop_pad *p)
{
    return p->kind == FLOP_KIND_DUALSENSE || p->vendor == FLOP_VENDOR_SONY ? HAND_PLAYSTATION
         : p->vendor == FLOP_VENDOR_NINTENDO ? HAND_NINTENDO : HAND_XBOX;
}

/* Whether a pad is being used now. */
static inline int hand_pad(const struct flop_pad *p)
{
    const int stick[4] = { p->lx, p->ly, p->rx, p->ry };
    int used = p->buttons || p->more & FLOP_MORE_TOUCHPAD || p->lt > 85 || p->rt > 85;

    for (int k = 0; k < 4; k++)
        used |= stick[k] > 11000 || stick[k] < -11000;
    return used;
}

static inline int hand_used(const struct flop_input *in, int hand)
{
    int keys = in->mouse & ~(FLOP_MOUSE_AT | FLOP_MOUSE_SHOWN) || in->wheel || in->dx || in->dy;

    for (int n = 0; n < FLOP_PADS; n++) {
        if (in->pads >> n & 1 && hand_pad(&in->pad[n]))
            return hand_kind(&in->pad[n]);
    }
    for (unsigned k = 0; k < sizeof in->keys; k++)
        keys |= in->keys[k];
    if (keys)
        return HAND_KEYS;
    for (int n = 0; hand < 0 && n < FLOP_PADS; n++)
        if (in->pads >> n & 1)
            return hand_kind(&in->pad[n]);
    return hand;
}

/* A button's name on a pad of that hand, in words of capitals: FLOP_PAD_A,
   the lowest, is "CROSS" on Sony's, "A" on an Xbox-style pad and "B" on
   Nintendo's, FLOP_PAD_RB "R1", "RB" and "R". The triggers have no bit, so they are HAND_LT and HAND_RT. 0
   for the d-pad's ways, which a game names or draws its own way, for more
   than one button, and with the keys in hand. */
#define HAND_LT 0x10000u
#define HAND_RT 0x20000u
static inline const char *hand_name(int hand, uint32_t button)
{
    int ds = hand == HAND_PLAYSTATION;

    if (hand <= 0)
        return 0;
    if (hand == HAND_NINTENDO)
        switch (button) {
        case FLOP_PAD_A:     return "B";
        case FLOP_PAD_B:     return "A";
        case FLOP_PAD_X:     return "Y";
        case FLOP_PAD_Y:     return "X";
        case FLOP_PAD_LB:    return "L";
        case FLOP_PAD_RB:    return "R";
        case HAND_LT:        return "ZL";
        case HAND_RT:        return "ZR";
        case FLOP_PAD_START: return "+";
        case FLOP_PAD_BACK:  return "-";
        }
    switch (button) {
    case FLOP_PAD_A:     return ds ? "CROSS" : "A";
    case FLOP_PAD_B:     return ds ? "CIRCLE" : "B";
    case FLOP_PAD_X:     return ds ? "SQUARE" : "X";
    case FLOP_PAD_Y:     return ds ? "TRIANGLE" : "Y";
    case FLOP_PAD_LB:    return ds ? "L1" : "LB";
    case FLOP_PAD_RB:    return ds ? "R1" : "RB";
    case HAND_LT:        return ds ? "L2" : "LT";
    case HAND_RT:        return ds ? "R2" : "RT";
    case FLOP_PAD_LS:    return ds ? "L3" : "LS";
    case FLOP_PAD_RS:    return ds ? "R3" : "RS";
    case FLOP_PAD_START: return ds ? "OPTIONS" : "MENU";
    case FLOP_PAD_BACK:  return ds ? "CREATE" : "VIEW";
    default:             return 0;
    }
}

/* The Back button's name. Sony has printed two: "SHARE" on a DualShock,
   "CREATE" on a DualSense, which is hand_name's, so this one looks at the
   pads: the first of Sony's says which. Any other hand's is hand_name's,
   0 with the keys. */
static inline const char *hand_back(const struct flop_input *in, int hand)
{
    for (int n = 0; hand == HAND_PLAYSTATION && n < FLOP_PADS; n++)
        if (in->pads >> n & 1 && hand_kind(&in->pad[n]) == HAND_PLAYSTATION)
            return in->pad[n].kind == FLOP_KIND_DUALSENSE ? "CREATE" : "SHARE";
    return hand_name(hand, FLOP_PAD_BACK);
}

#endif
