/* Kept in step with puddle/internal.h by hand; tests/drift.py checks it.
   Differences: mp_prosody's comment, as pond keeps a table's lengths and
   pitches. */
/* internal.h: how puddle's stages hand a text from one to the next. Not part
   of the API.

   yap_say copies the text to the page, blanks what is in brackets, and runs:

     mp_front    text -> segments: which sounds, stressed how, in which
                 words and phrases (front.c)
     mp_prosody  segments -> how long each is, its pitch and loudness, for
                 the voice (prosody.c)
     the synth   segments -> samples (yapper.c and what it calls)

   A segment is one sound or one pause. Every stage is integer math only, no
   C library, no allocation, and deterministic. */

#ifndef PUDDLE_INTERNAL_H
#define PUDDLE_INTERNAL_H

#include <stdint.h>

#include "yapper.h"
#include "names.h"       /* the internal names, with the size's prefix */

/* Sounds 0 to 39 are FORMAT.md's: the CMU dictionary's phones as flite
   names them, 0 to 15 vowels and diphthongs. Then: */
enum {
    MP_PAU    = 40,         /* silence between phrases */
    MP_BREATH = 41,         /* a breath drawn in */
    MP_SOUNDS = 42
};
#define MP_VOWEL(ph) ((ph) < 16)

/* mp_seg.flags */
enum {
    MP_WORD  = 1,           /* the first sound of a word */
    MP_SYL   = 2,           /* the first sound of a syllable */
    MP_FUNC  = 4,           /* in a function word: a, the, of, to, and... */
    MP_TABLE = 8,           /* from a phrase table: ms and tp are the table's */
    MP_EMPH  = 16           /* in a word written in capitals */
};

/* A pause's punct, what ended the phrase before it: '.' a statement, '!',
   '?' a yes-or-no question, 'w' a question that starts with a wh-word or
   "how" (it falls), ',', ';' (or ':'), 'e' an ellipsis or other trailing
   off. The last pause is the text's end. */

/* struct yap_seg, in yapper.h, since the state holds the segments:

     ph      the sound, below MP_SOUNDS
     stress  a vowel's: 0 unstressed, 1 primary, 2 secondary
     flags   MP_ bits
     punct   a pause's, as above; 0 on sounds
     tp      MP_TABLE: the table's pitch byte for a vowel, 128 + quarter
             semitones from the line's mean pitch; 0 none of its own. On a
             pause, its length from the timing record (FORMAT.md), 10 ms
             steps, 255 none
     amp     loudness, 128 as usual. From mp_front, on a pause with
             MP_TABLE, the timing record's loudness of the phrase before
             it, 128 + half dB
     pos     the bytes of text reached once it starts: yap_reached
     ms      its length in ms; 0 is skipped
     f0[2]   the pitch at its start and its end, Hz x 16; 0 none of its own */
typedef struct yap_seg mp_seg;

#define MP_SEGS YAP_SEGS

/* The segments of text, a NUL-terminated page of at most YAP_TEXT bytes
   with its brackets blanked, into s, at most max. Fills ph, stress, flags,
   punct and pos; with MP_TABLE, also ms (the table's, unscaled) and tp. The
   first segment is an MP_BREATH; every phrase ends in an MP_PAU, and a
   sentence after the first may start with an MP_BREATH that prosody keeps
   or drops. table: a phrase table yap_phrases accepted, or 0. Returns how
   many segments. */
int  mp_front(const char *text, const uint8_t *table, mp_seg *s, int max);

/* Each segment's ms, f0 and amp for the voice: its pitch, range, pace and
   pause. A table's lengths and pitches are kept, scaled by the pace and
   range. */
void mp_prosody(mp_seg *s, int n, const yap_voice *v);

#endif
