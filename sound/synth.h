/* sound/synth.h: a small synthesizer for a game's music, in integers.

   A piece is up to SY_CHANNELS channels, each a line of steps that one
   instrument plays, looping at its own length: a step holds a note, holds
   the one before on, or rests. An instrument is an oscillator (a sine,
   triangle, square, saw or noise), bent by a second sine for a bell or a
   struck tone (FM), doubled a little out of tune for a choir or a pad,
   with a vibrato, an envelope (attack, decay to a sustain, release) and a
   low-pass that may open with the envelope, for a pluck. Each channel has
   two voices, so a note rings on as the next one begins, and the piece
   has an echo, a delay between the two sides that feeds back into itself
   through a low-pass, for its room. A channel may be one of a piece's
   layers (1 to 7; 0, the default, always plays): the game says which
   layers are heard, and each eases in or out while every channel keeps
   its place, so a mission's calm and its fight are one piece in step.

   The pieces and the instruments come from the data file's section that
   pack/tunes.py makes from a text the game writes (its docstring says
   both): every rate, time and pitch is worked out there for the game's
   FLOP_RATE, so the core only adds and multiplies. The same calls give the
   same samples from gcc and clang; the state is one struct, reset by
   sy_reset and hashed by sy_hash. The core compiles sound/synth.c. */

#ifndef SYNTH_H
#define SYNTH_H

#include <stdint.h>

#define SY_PIECES      16
#define SY_INSTRUMENTS 16
#define SY_CHANNELS    8
#define SY_ECHO        32768           /* the echo's longest delay, samples a side */

int  sy_load(const uint8_t *p, uint32_t n);   /* the section's bytes: 0, or non-zero if damaged or made for another rate */
int  sy_pieces(void);                  /* how many the section has */
int  sy_find(const char *name);        /* a piece by its name: its number, or -1 */
void sy_reset(void);                   /* silence: nothing playing, the echo empty */
/* Piece n (-1: none) from its start, once what is playing has faded out
   over `ticks` (0: at once); asked for again while it plays, nothing changes. */
void sy_play(int n, int ticks);
int  sy_playing(void);                 /* the piece playing or about to, or -1 */
void sy_level(int q12, int ticks);     /* the whole music's level, 4096 as the data has it, eased over ticks */
/* The layers heard: bit n for layer n (layer 0 is always), each eased in
   or out over ticks; a piece begins with the layers asked for at once. */
void sy_layers(uint32_t mask, int ticks);
/* FLOP_SAMPLES-sized or any n: n stereo frames added into lr (left, right, ...) */
void sy_render(int32_t *lr, int n);
uint32_t sy_hash(void);

#endif
