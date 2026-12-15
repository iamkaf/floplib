/* tests/gain.c: the game's gain (base/gain.h). Built with -DGAME_GAIN=G:
   FLOP_GAIN_OF within one part in 4096 of 10^(dB/20) from -24 to +12 dB a
   tenth at a time, and flop_gain at G on every sample value, each the
   multiplier's product rounded and held to 16 bits. Prints G's multiplier. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include "base/gain.h"

int main(void)
{
    static int16_t s[65536 + FLOP_SAMPLES * FLOP_CHANNELS];
    int bad = 0;
    for (int t = -240; t <= 120; t++) {
        double db = t / 10.0, want = 4096 * pow(10, db / 20);
        int32_t q = FLOP_GAIN_OF(db);
        if (fabs(q - want) > 1 + want / 4096)
            printf("FAIL gain: %g dB gives %d, not %.2f\n", db, (int)q, want), bad = 1;
    }
    for (int i = 0; i < 65536; i++)
        s[i] = (int16_t)(i - 32768);
    for (int i = 0; i < 65536; i += FLOP_SAMPLES * FLOP_CHANNELS)
        flop_gain(s + i);
    for (int i = 0; i < 65536; i++) {
        int32_t v = (int32_t)floor((i - 32768) * (double)FLOP_GAIN_Q / 4096 + 0.5);
        v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
        if (s[i] != v) {
            printf("FAIL gain: %d at %d is %d, not %d\n", i - 32768, (int)FLOP_GAIN_Q, s[i], (int)v);
            bad = 1;
            break;
        }
    }
    printf("%g dB: %d in Q12\n", (double)GAME_GAIN, (int)FLOP_GAIN_Q);
    return bad;
}
