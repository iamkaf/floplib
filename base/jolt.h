/* jolt.h: the feel of a blow, for any game (jolt.c): the game's time
   held (a hit-stop) and slowed (a slow motion), a view shaken, and a pad's
   thumps, played as a haptic waveform where the pad has one and as rumble
   where it has not.

   Integers only, and the same from every compiler: a core's state may hold
   each of these and hash it. Nothing here draws, sounds or reads a pad; a
   game asks what each tick comes to and does it.

   - Time (struct fj_time): fj_stop holds the game a few ticks, as a blow
     lands; fj_slow slows it, as a fight's last blow lands, and eases back.
     fj_tick says how fast this tick runs, Q16: 0 held, 65536 at full
     speed. A game moves its world by that much of a tick.
   - A shake (struct fj_shake): fj_shake adds to how hard it shakes, Q16 of
     the most, and it dies away by itself; fj_shake_tick gives this tick's
     offset on three axes, each Q16 of the most (-65536 .. 65536), which a
     game scales to its own view: so far across, so far up, so far rolled.
     It goes as the square of what is left, so a light blow barely stirs
     the view and a heavy one jolts it; each axis is two sines at
     frequencies no multiple of one another, so it never settles into a
     beat.
   - A pad (struct fj_pad): fj_thump starts a thump, a tone at hz that dies
     away over ms, on the left side, the right or both; fj_pad_tick, once
     a tick, makes the tick's waveform at the rate the pad plays its haptics
     (floplib.h's flop_pad.haptics; 0 for a pad without), and its rumble;
     fj_pad_feel puts either into the flop_feel a core hands its shell. A
     pad that plays a waveform gets it and still motors (a DualSense's
     rumble silences its haptics); any other gets the thumps as rumble, a
     low one in the heavy motor and a high one in the light. */

#ifndef JOLT_H
#define JOLT_H

#include <stdint.h>
#include "../floplib.h"

struct fj_time {
    uint16_t stop;                     /* ticks still held */
    uint16_t slow, of;                 /* ticks still slowed, of how many */
    uint16_t spare;
    uint32_t rate;                     /* the slow's rate, Q16 */
};

void     fj_stop(struct fj_time *t, uint32_t ticks);   /* held so many ticks, or what is left if longer */
void     fj_slow(struct fj_time *t, uint32_t ticks, uint32_t rate);   /* at rate (Q16) half the ticks, then back */
uint32_t fj_tick(struct fj_time *t);   /* this tick's speed, Q16: 0 held, 65536 full */

struct fj_shake {
    uint32_t power;                    /* Q16 of the most */
    uint32_t fall;                     /* how much it loses a tick, Q16; 0: the most dies in a third of a second */
    uint32_t t;                        /* ticks it has shaken */
};

void fj_shake(struct fj_shake *s, uint32_t power);     /* more, held to the most */
void fj_shake_tick(struct fj_shake *s, int32_t out[3]);   /* this tick's offset: across, up, rolled; Q16 */

#define FJ_THUMPS 6                    /* at once; a new one takes the place of the faintest */
#define FJ_RATE   6000                 /* the highest haptic rate played (a DualSense's is 3,000) */
#define FJ_FRAMES (FJ_RATE / FLOP_HZ + 1)

struct fj_pad {
    struct {
        uint32_t ph, hz;               /* its phase, 1/2^32 of a turn; its tone */
        uint32_t age, len;             /* 1/65536 s */
        int32_t amp;                   /* at its start, of 32767 */
        uint8_t side;                  /* 0 both, 1 left, 2 right */
    } v[FJ_THUMPS];
    int16_t wave[2 * FJ_FRAMES];       /* this tick's, left then right */
    uint8_t heavy, light;              /* this tick's rumble, for a pad without a waveform */
    uint8_t sounding;                  /* the waveform holds a thump */
    uint16_t frames;                   /* its frames this tick */
};

void fj_thump(struct fj_pad *p, uint32_t hz, uint32_t strength, uint32_t ms, int side);   /* strength 0 .. 255 */
void fj_pad_tick(struct fj_pad *p, uint32_t rate);     /* once a tick: rate, the pad's haptics, or 0 */
void fj_pad_feel(const struct fj_pad *p, struct flop_feel *f);   /* the waveform or the rumble, into f */

#endif
