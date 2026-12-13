/* names.h: the names puddle's sources share with each other, each with
   puddle's prefix, so that nothing of puddle's but the API (yapper.h) can
   meet a name of another size's, or of yours, in one program. Not part of
   the API. */

#ifndef PUDDLE_NAMES_H
#define PUDDLE_NAMES_H

#define mp_front         puddle_mp_front
#define mp_text          puddle_mp_text
#define mp_prosody       puddle_mp_prosody
#define mp_synth_start   puddle_mp_synth_start
#define mp_synth_control puddle_mp_synth_control
#define mp_synth_sample  puddle_mp_synth_sample
#define mp_noise         puddle_mp_noise

#endif
