/* sound/music.h: music from Opus recordings, in integers, the same from gcc
   and clang: pieces of layers, looping, faded and crossfaded, at a rate.

   - A piece is what pack/sounds.c makes of a loop sheet (pack/sounds.py
     says how one is written): its first layer, named as the sheet's line
     is, and the layers that follow it, each an Opus recording of its own
     length. A plain Opus recording is a piece of one layer.
   - Its layers play on one clock: every layer starts at frame 0 together,
     and each runs round its own loop (from its loop in to its loop out)
     as the clock passes it, even while it is silent; one that plays once
     ends at its end. So a 5 s drum loop and a 10 s brass cycle stay on the
     beat of a 40 s bed for as long as the piece plays.
   - Each layer has a gain the game fades (mu_fade): a combat loop's drums
     come in as a fight heats up. A piece starts with its first layer at
     full and the rest silent. A silent layer is not decoded at all, only
     counted on; it is decoded again from where the clock has got to when
     it is faded in, so a piece costs only what is heard.
   - Two pieces at most play at once: mu_play fades the new one in and the
     one playing out, over the ticks it is given. A third, mu_over's,
     plays once over them, a sting over the music: a game dips the music
     under it with mu_fade if it wants.
   - A rate (mu_rate) plays every piece faster or slower, its pitch with
     it: 50/51 is a radio's late-night drag. Each layer is resampled to
     the game's rate through a cubic (Catmull-Rom), as sfx.c's recordings
     are; at a rate of 1 at 48 kHz it is the decoded samples exactly.

   - A piece can be Tine's instead (MU_TINE, sound/tine.h): music as a
     score, rendered as the game runs. It is one layer, and it waits,
     silent and its clock still, until its start is rendered; the piece
     it replaces plays on meanwhile, and only then fades out. mu_prepare
     renders a piece ahead, before it is played.

   It plays the recordings of the section sfx_load took (sound/sfx.h), so
   a game links sound/sfx.c, built with SFX_OPUS, and sound/opus.c with
   it: each layer keeps a decoder (9.2 KB) beside the state. Every call
   changes one struct, reset by mu_reset and hashed by mu_hash, and the
   decoders, which hold a pointer and are not hashed; what they decode
   is. A game sets MU_LAYERS in its manifest to change it. Gains are Q12
   (4096 as recorded), the rate Q16 (65536 as recorded). */

#ifndef MUSIC_H
#define MUSIC_H

#include <stdint.h>
#include "../floplib.h"

#ifndef MU_LAYERS
#define MU_LAYERS 4                    /* layers a piece: those past it are not played */
#endif
#define MU_PIECES 2                    /* pieces at once: the one fading in and the one fading out */
#ifndef MU_TINE
#define MU_TINE 0                      /* 1: Tine's pieces play (sound/tine.c) */
#endif

void mu_reset(void);                   /* silence: nothing playing, at a rate of 1 and a level of 4096 */
/* Piece n (sfx_find's number of its first layer) faded in over ticks (0:
   at once), and the one playing faded out as long: 0, or -1 if n is not
   an Opus recording (or a Tine piece, with MU_TINE), when nothing changes. The piece playing already is
   left as it is. */
int  mu_play(int n, int ticks);
/* mu_play, but n goes on from where it left off, if it is the piece
   stopped last or the one that played before this: a level's music after
   a visit to a menu's, and the menu's at the next. Every layer is where
   it had got to when it was last heard, on the one clock, as loud as it
   was or was fading to, and goes round its loop as it would have. Still
   fading out, it is faded in again from there. Any other piece, one that
   had played to its end, or one of another section, starts as mu_play
   starts it. The player remembers those two pieces by itself, until
   mu_reset: a game keeps nothing. Give it ticks to fade in over, as it
   starts in the middle of a sound. */
int  mu_resume(int n, int ticks);
void mu_stop(int ticks);               /* discard a pending start and fade out the audible piece over ticks */
/* Piece n once over the music, its first layer from its start at gain
   (Q12) to its end, never round again: the pieces playing go on under it
   as they were, and mu_play, mu_stop and mu_fade leave it alone. One at a
   time: another replaces it at once. A Tine piece waits, silent, until
   its start is rendered, which is once the music playing has all it
   needs. 0, or -1 if n is not a piece, as mu_play. */
int  mu_over(int n, int32_t gain);
void mu_fade(int layer, int32_t gain, int ticks);   /* layer 0 .. of the piece playing to gain over ticks */
void mu_rate(int32_t rate, int ticks); /* every piece's rate eased to rate (Q16, 1/4 to 4) over ticks */
void mu_level(int32_t gain);           /* the music's own level, under the meter's (each layer's vol) */
int  mu_playing(void);                 /* the piece playing (its number), or -1 */
/* This tick's music, n stereo frames, added into lr (left, right, ...).
   Once a tick. */
void mu_render(int32_t *lr, int n);
uint32_t mu_hash(void);
#if MU_TINE
/* Tine's piece n rendered ahead, after those asked for before it: 0, or
   -1 if it is not Tine's or the pool cannot hold it */
int  mu_prepare(int n);
/* Tine's piece n as mu_play, but held at its start until mu_go, to
   start it on a tick of the game's own (a beat). The audible piece
   plays on, taking render priority when its lead runs low. Both fades
   begin on release. 0, or -1 for non-Tine or a failed mu_play. */
int  mu_cue(int n, int ticks);
int  mu_cued(void);                    /* the piece cued: 1 its start not yet ready, 2 ready to go; 0 none */
void mu_go(void);                      /* the piece cued plays, from this tick's mu_render on */
#endif

#endif
