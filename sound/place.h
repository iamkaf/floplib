/* sound/place.h: a sound placed in 3D, as an ear there hears it.

   A game says where the ear is (its place, the way it faces and how fast
   it moves) and where a sound is (its place and how fast it moves), and
   sp_hear says how that sound is heard:

   - gain: each side's share, Q12 (4096 all of it). As loud as it is
     within `near` (the distance a game measures it at), and half as loud
     each time the distance doubles past it (6 dB, as a point in the open
     air falls). Panned by where it is across the ear, a quarter of a turn
     of equal power, narrowed so the far side always keeps some: a sound
     hard to one side is never only in one ear.
   - cut: the air's low-pass, a one-pole's step at FLOP_RATE, Q16 (65536
     open). Far off, the air takes the high end first: about 15 kHz at 30
     m, 4 kHz at 500 m, 1.2 kHz at 2 km. Behind the ear, darker still: a
     head shades what is behind it.
   - pitch: Q16 (65536 as it is): the Doppler shift, from how fast the ear
     and the sound close on each other along the line between them, at
     343 m/s, held within an octave either way. A fighter passes high and
     comes down.
   - ticks: how long the sound takes to arrive, in ticks at FLOP_HZ, for
     a game that would see a far burst before it hears it.
   - dist: the distance, Q12 m.

   The units are base/fix.h's: places Q12 m, speeds Q16 m/s, the ear's
   axes Q14 (FX_ONE one). Integers only: the same from gcc and clang, and
   no state, so it is the same whenever it is asked. sp_low is the
   one-pole that `cut` is for, and sp_pan the pan alone, for a sound with
   no place (the player's own engine, a little to one side). The core
   compiles sound/place.c. */

#ifndef PLACE_SOUND_H
#define PLACE_SOUND_H

#include <stdint.h>

struct sp_ear {
    int32_t p[3];                      /* Q12 m */
    int32_t ax[3][3];                  /* right, up, ahead: unit vectors, Q14 */
    int32_t v[3];                      /* Q16 m/s; zero for no Doppler */
};

struct sp_heard {
    int32_t gain[2];                   /* left, right, Q12 */
    int32_t cut;                       /* the air's one-pole step, Q16 */
    int32_t pitch;                     /* Q16 */
    int32_t ticks;                     /* how long it takes to arrive */
    int32_t dist;                      /* Q12 m */
};

/* The sound at p moving at v (0: still), measured at near (Q12 m), as
   the ear hears it. */
void sp_hear(const struct sp_ear *e, const int32_t p[3], const int32_t v[3], int32_t near, struct sp_heard *o);

/* each side's share, Q12, of a sound so far across: -16384 hard left .. 16384 hard right (Q14) */
void sp_pan(int32_t side, int32_t gain[2]);

/* a one-pole low-pass: its state, the next sample, its step (Q16, sp_heard's cut) */
static inline int32_t sp_low(int32_t *state, int32_t x, int32_t cut)
{
    *state += (int32_t)((int64_t)(x - *state) * cut >> 16);
    return *state;
}

#endif
