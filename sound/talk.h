/* sound/talk.h: who speaks and what they say, for a game whose people
   talk. The cast and the lines come from the data file's section that
   pack/words.py makes (its docstring says the bytes): each speaker a
   Yapper voice (yapper/), a name, what they are and a colour for their
   name card; each line an id, who says it and its words, with a phrase
   table of every line that Yapper's compiler made at the build. Lines are
   said one at a time, the rest waiting in turn, and the words can be
   shown as far as the voice has got. A game finds a line by its id, so
   the words are data: a line that is not there is not said.

   The state is one struct, reset by tk_reset and hashed by tk_hash: the
   same calls give the same samples from gcc and clang. Yapper speaks at
   44.1 kHz; tk_render resamples it to the game's FLOP_RATE in integers.
   The core compiles sound/talk.c and yapper/yapper.c. */

#ifndef TALK_H
#define TALK_H

#include <stdint.h>

#define TK_SPEAKERS 8
#ifndef TK_LINES
#define TK_LINES    160                /* a game that has more sets it in its manifest */
#endif

struct tk_speaker {
    const char *id, *name, *role;
    uint32_t rgb;
};
extern struct tk_speaker tk_cast[TK_SPEAKERS];
extern int tk_ncast;

int  tk_load(const uint8_t *p, uint32_t n);   /* the section's bytes: 0, or non-zero if damaged */
/* Silence, the queue empty. plain 1: every voice as if in the room with
   the player, its `radio` set aside; 0: each as its voice has it. */
void tk_reset(int plain);
/* Say the line of that id when the one before it is done (queued, at most
   three waiting; a line already waiting is not queued twice): 1 if queued. */
int  tk_say(const char *id);
int  tk_say_now(const char *id);       /* the same, ahead of what is waiting, and the one speaking hushed */
/* id.N for n: the Nth of a set, or the one it comes round to (n wraps over the set) */
int  tk_say_n(const char *id, uint32_t n);
int  tk_has(const char *id);           /* a line of that id exists */
void tk_tick(void);                    /* each tick: the next line, when it is time */
void tk_render(int32_t *mono, int n);  /* this tick's voice at FLOP_RATE: n samples added into mono */
int  tk_busy(void);                    /* a line being said, or waiting */
/* what to show: the speaker (-1: nobody yet), the line's text and how
   much of it is said; the ticks since it ended (0 while speaking) */
int  tk_showing(const char **text, int *reached, int *after);
uint32_t tk_hash(void);

#endif
