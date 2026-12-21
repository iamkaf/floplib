/* sound/tine.h: Tine's music, rendered as the game runs, for sound/music.c.

   A Tine bank (tine/, copied from iamkaf/tine) holds music as a score: a
   piece of a minute is a few kilobytes on the disk, and some hundreds of
   milliseconds of a desktop's work to render into samples. So a game
   renders it a slice a tick, inside mu_render, and plays a piece as soon
   as its start is ready, while the rest renders on ahead of it:

   - Each piece is a recording of codec 3 in the section sfx_load took
     (pack/sounds.py's tine line). Its samples go into a pool (TN_PCM
     frames, 16-bit, mono at 48 kHz), where they stay for as long as the
     section is loaded, so a piece played again costs nothing.
   - One piece renders at a time, TN_BUDGET units of its work a tick (a
     unit is about half a nanosecond of a desktop's; one indivisible item
     of it is at most about a million). The piece mu_play started renders
     first; the rest wait in the order mu_prepare asked for them. A
     render left for one that is wanted now starts again from its
     beginning when it is next wanted, and what it had made stays
     playable meanwhile. The tick that takes a piece up only starts it;
     its slices are the ticks' after it.
   - Its work comes from an arena of TN_WORK bytes, and Tine's room and
     convolution keep 16 MB of their own: about 45 MB is enough for a
     77-second piece. A piece the arena or the pool cannot hold, or whose
     bank is damaged, never plays.
   - Given TN_KEEP bytes that hold every template of a bank, each is made
     once for all its pieces (tine_keep), and a piece after the first
     starts and renders sooner; tn_reset forgets them.
   - In a browser the work can be another thread's (TN_AWAY, below), the
     slices and so the sound and tn_hash the same.

   Every number here is the same on every machine: the work is counted,
   never timed, so a replay renders, holds and plays alike. The state is
   one struct, hashed by tn_hash (sound/music.c folds it into mu_hash);
   the samples are what the bank says they are, and not hashed. A game
   sets MU_TINE in its manifest, and TN_WORK, TN_PCM, TN_KEEP,
   TN_PIECES and TN_BUDGET to change them, and compiles this file, with -O2 (it includes tine/). */

#ifndef TINE_SOUND_H
#define TINE_SOUND_H

#include <stdint.h>

#ifndef TN_WORK
#define TN_WORK (48u << 20)            /* bytes of arena */
#endif
#ifndef TN_PCM
#define TN_PCM (1u << 22)              /* frames of rendered music: 87 s */
#endif
#ifndef TN_BUDGET
#define TN_BUDGET 2000000              /* units of work a tick */
#endif
#ifndef TN_KEEP
#define TN_KEEP 0                      /* bytes kept for a bank's templates (tine_keep), 0 for none */
#endif
#ifndef TN_LEAD
#define TN_LEAD 24000                  /* frames ready ahead before a piece starts (0.5 s) */
#endif
#ifndef TN_PIECES
#define TN_PIECES 16                   /* pieces rendered, at most */
#endif

void tn_reset(void);                   /* every render forgotten */
/* Recording n (sfx_find's number) queued to render: 0, or -1 if it is
   not Tine's or the pool cannot hold it. */
int  tn_want(int n);
/* n's render first, before any queued (-1: none); it stays first until it is done */
void tn_need(int n);
void tn_step(int64_t budget);          /* some of the work: one tick's */
/* n's samples: 0 if it has none (not wanted, or never to play); in
   *ready, how many from its start may be played now, and all of them
   only once it is whole (a looping piece's start takes its end's tail
   last) */
const int16_t *tn_pcm(int n, uint32_t *ready);
uint32_t tn_hash(void);

/* The render away from the game's thread, for a page (web/shell.html),
   where one thread runs the core and draws, and a slow phone has no time
   to spare in it. A worker of the page's holds a second instance of the
   module and does each render's slices there, as fast as it can, each
   TN_BUDGET units as a tick would do it; the page brings their samples
   into this instance's pool and hands the core one slice's end a tick.
   So a piece is ready on the tick it would be were it rendered here. A
   tick whose slice the worker has not done yet is one the page holds.
   Off until tn_away(1), before the first tick, and off again with
   tn_away(0). Each handover replays the renders since tn_reset, as far
   as each had come, to leave the same templates and room ready. Past
   TN_LOG renders or after a slice of any other budget, the core does
   the work and tn_away(1) says 0 until tn_reset.
   The worker can take over a render under way, so a game may render a
   piece's start in flop_init, here, as a desktop does, and play it from
   the first tick. Until the worker has caught up, the render under way
   goes on here, a slice a tick, and the first slice's end the page gives
   moves it away. */
#ifndef TN_AWAY
#ifdef __wasm__
#define TN_AWAY 1
#else
#define TN_AWAY 0
#endif
#endif
#if TN_AWAY
#ifndef TN_LOG
#define TN_LOG (2 * TN_PIECES)         /* renders kept for a handover, including restarts */
#endif
int  tn_away(int on);                  /* whether a worker renders now */
/* the renders wanted of the worker, the newest last: how many (an int32),
   then nine numbers for each: its number (never 0), the bank's address
   and bytes, the piece, its frames, whether what was kept is to be
   forgotten first, a slice's units, its samples' address here, and how
   many slices of the render before it the core took */
const uint32_t *tn_asked(void);
/* the slice whose end the next tick wants, counted from 1 in its render:
   n, and the tick waits for it; -n, taking over, when the tick does it
   here if it is not given; 0: none */
int  tn_waits(void);
void tn_give(int r, uint32_t ready);   /* a slice's end: tine_step's answer, and tine_ready's after it */
/* the worker's side: the render asked for begun, on a copy of the bank at
   p: its samples' address, or 0 where it can never play; then a slice,
   its answer and how much is ready. The worker does slices the core never
   takes of a render it leaves, and some fewer than it took of one it did
   again only to catch up, so it notes tn_kept_here after each, does any
   it lacks, and begins the next render from its note of the last the
   core took (kept; -1: everything kept forgotten). */
int16_t *tn_begin_here(const uint8_t *p, uint32_t len, int which, uint32_t frames, int32_t kept);
int  tn_slice_here(int32_t budget);
uint32_t tn_ready_here(void);
int32_t tn_kept_here(void);
#endif

#endif
