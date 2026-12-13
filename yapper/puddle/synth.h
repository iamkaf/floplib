/* synth.h: puddle's synth, between yapper.c and synth.c. Not part of the API.

   yapper.c makes the segments, then calls mp_synth_start once, and for each
   control step of BLK samples mp_synth_control, then mp_synth_sample for
   each of its samples. */

#ifndef PUDDLE_SYNTH_H
#define PUDDLE_SYNTH_H

#include "internal.h"

#define BLK 35                  /* samples a control step: 0.8 ms */

/* Ready to say y->seg[0 .. y->nseg - 1] in voice y->v. */
void    mp_synth_start(yapper *y);

/* One control step: on to the next segment once this one is done, and the
   parameters for the next BLK samples. */
void    mp_synth_control(yapper *y);

/* One sample, before the voice's volume. */
int32_t mp_synth_sample(yapper *y);

/* The next noise sample, from y->seed: 16 signed bits. */
int32_t mp_noise(yapper *y);

#endif
