/* base/gain.h: the game's sound at its gain, GAME_GAIN in the manifest:
   the dB every shell turns the core's sound by on its way to the speakers,
   so each game on floplib plays as loud as the next (tools/loud/mix
   measures a game's mix and says what to set). The core never sees it: its
   samples, and the hash over them, are the same with any gain.

   FLOP_GAIN_Q   the gain as a multiplier in Q12 (4096 is 0 dB), worked out
                 by the compiler: FLOP_GAIN_OF(GAME_GAIN)
   FLOP_GAIN_OF(dB)  10^(dB/20) in Q12, as e^(dB ln10/20): its eighth root
                 by six terms of e's series, then squared three times
   flop_gain(s)  a tick's samples, FLOP_SAMPLES * FLOP_CHANNELS of them, at
                 the gain, rounded and held to 16 bits; nothing without a
                 GAME_GAIN

   GAME_GAIN is from -24 to +12 dB; within it the multiplier is within
   one part in 4096 of the true one. */

#ifndef FLOP_GAIN_H
#define FLOP_GAIN_H

#include "../floplib.h"

#define FLOP_GAIN_E8_(y) (1 + (y) * (1 + (y) / 2 * (1 + (y) / 3 * (1 + (y) / 4 * (1 + (y) / 5 * (1 + (y) / 6))))))
#define FLOP_GAIN_SQ_(a) ((a) * (a))
#define FLOP_GAIN_OF(db) ((int32_t)(4096 * FLOP_GAIN_SQ_(FLOP_GAIN_SQ_(FLOP_GAIN_SQ_( \
                          FLOP_GAIN_E8_((db) * 0.11512925464970229 / 8)))) + 0.5))

#ifdef GAME_GAIN
#define FLOP_GAIN_Q FLOP_GAIN_OF(GAME_GAIN)

static inline void flop_gain(int16_t *s)
{
    static const int32_t q = FLOP_GAIN_Q;   /* an initializer: worked out when compiled */
    for (int i = 0; i < FLOP_SAMPLES * FLOP_CHANNELS; i++) {
        int32_t v = (s[i] * q + 2048) >> 12;
        s[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}
#else
#define FLOP_GAIN_Q 4096
#define flop_gain(s) ((void)(s))
#endif

#endif
