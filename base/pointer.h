/* base/pointer.h: whether the mouse's pointer is hidden, for the shells: it
   is from a pad's use (hand.h's hand_pad) until the mouse is used again, by
   a button or by moving more than POINTER_FAR pixels from where it lay as
   the pad was last used, so a knock on the table does not show it. Hidden,
   the core is told it is off the window (floplib.h's FLOP_MOUSE_AT). */

#ifndef BASE_POINTER_H
#define BASE_POINTER_H

#include "hand.h"

#define POINTER_FAR 8

struct pointer {
    int hidden;
    int lay, x, y;                /* where the mouse lay, once known */
};

/* After each tick's input is gathered: in is the tick's, pads and mouse
   buttons; x and y are the mouse's in pixels of the window or the screen,
   where known. Whether the pointer is hidden. */
static int pointer_hides(struct pointer *h, const struct flop_input *in, int known, int x, int y)
{
    int used = 0;
    for (int i = 0; i < FLOP_PADS; i++)
        used |= in->pads >> i & 1 && hand_pad(&in->pad[i]);
    if (used)
        h->hidden = 1, h->lay = 0;
    else if (in->mouse & ~(FLOP_MOUSE_AT | FLOP_MOUSE_SHOWN))
        h->hidden = 0;
    if (h->hidden && known) {
        if (!h->lay) h->lay = 1, h->x = x, h->y = y;
        x -= h->x, y -= h->y;
        if (!used && x * x + y * y > POINTER_FAR * POINTER_FAR) h->hidden = 0;
    }
    return h->hidden;
}

#endif
