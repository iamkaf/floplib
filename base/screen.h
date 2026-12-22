/* base/screen.h: Alt+Enter and F11, for the shells: each press switches
   between the window and the whole screen, over what the core asks for
   (floplib.h's flop_want), and neither press reaches the core: its Enter is
   nobody's choice in a menu. A core whose own setting for it changes has
   the last word again. A core that takes the two keys itself says so in its
   manifest, GAME_OWN_SCREEN 1, and the shells then leave them to it. */

#ifndef BASE_SCREEN_H
#define BASE_SCREEN_H

#include "../floplib.h"

#ifndef GAME_OWN_SCREEN
#define GAME_OWN_SCREEN 0
#endif

struct screen {
    uint8_t spent;                /* the shell's own keys, still down: 1 Enter, 2 F11 */
    uint8_t flip;                 /* 1: the other of what the core asks for */
    uint8_t was;                  /* what it asked for last */
};

/* A key's event, k its usage, before it is counted in held, the keys down:
   1 where it is the shell's, not the core's. A key held repeats, and is
   one press until it is let go. */
static inline int screen_key(struct screen *s, uint32_t k, int down, const uint8_t *held)
{
    uint8_t m = k == FLOP_KEY_ENTER ? 1 : k == FLOP_KEY_F(11) ? 2 : 0, mine = s->spent & m;
    if (GAME_OWN_SCREEN || !m) return 0;
    if (!down) s->spent &= (uint8_t)~m;
    if (!down || mine) return mine;
    if (held[k >> 3] >> (k & 7) & 1) return 0;   /* the core's already: Alt came after it */
    if (m == 1 && !(held[FLOP_KEY_LALT >> 3] >> (FLOP_KEY_LALT & 7) & 1) && !(held[FLOP_KEY_RALT >> 3] >> (FLOP_KEY_RALT & 7) & 1))
        return 0;
    s->spent |= m;
    s->flip ^= 1;
    return 1;
}

/* What the shell shows for the core's flop_want: w with the keys' switch on
   it, and a window's size where the core, having never asked for one, gives
   none: most, the largest that fits. */
static inline uint32_t screen_want(struct screen *s, uint32_t w, uint32_t most)
{
    if (GAME_OWN_SCREEN) return w;
    if ((w & FLOP_WANT_WINDOW) != s->was) s->was = w & FLOP_WANT_WINDOW, s->flip = 0;
    w ^= s->flip;
    return w >> 8 & 255 ? w : w | (most ? most : 1) << 8;
}

#endif
