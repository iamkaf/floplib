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
     playable meanwhile.
   - Its work comes from an arena of TN_WORK bytes, and Tine's room and
     convolution keep 16 MB of their own: about 45 MB is enough for a
     77-second piece. A piece the arena or the pool cannot hold, or whose
     bank is damaged, never plays.
   - Given TN_KEEP bytes that hold every template of a bank, each is made
     once for all its pieces (tine_keep), and a piece after the first
     starts and renders sooner; tn_reset forgets them.

   Every number here is the same on every machine: the work is counted,
   never timed, so a replay renders, holds and plays alike. The state is
   one struct, hashed by tn_hash (sound/music.c folds it into mu_hash);
   the samples are what the bank says they are, and not hashed. A game
   sets MU_TINE in its manifest, and TN_WORK, TN_PCM, TN_KEEP and
   TN_BUDGET to change them, and compiles this file, with -O2 (it includes tine/). */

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
#define TN_PIECES 16                   /* pieces rendered, at most */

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

#endif
