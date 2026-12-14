/* sound/sfx.h: sound effects for the core, in integers: sounds made from
   recipes and sounds played from recordings, many at once, each placed in
   3D (place.h), the same from gcc and clang.

   - A recipe is up to SFX_LAYERS layers, each a tone, a noise or a struck
     metal, sweeping in pitch or corner over its life, with a delay, a rise
     (straight, or a swell: a 60 dB fall reversed) and a fall of 60 dB, or
     held until it is stopped. The kinds: sine, triangle, saw and square;
     white noise low-, band- or high-passed through a filter that sweeps;
     sfxr's held noise (each value held for a period of the pitch: low a
     rumble, high a hiss with grit); and FM, a sine bent by another at a
     ratio of its pitch. A game keeps its recipes in a table of its own
     (sfx_recipes) and plays each by its number.
   - A recording is a sound of the data file's section that pack/sounds.c
     makes from WAVs: mono, Opus at 48 kHz (opus.h: a quarter of mu-law's
     bytes or less, its rate given or picked by pack/pick.h), or 8-bit
     mu-law (G.711) for a short click or step, or 4-bit IMA ADPCM where
     that holds, at the rate it was made at, played once or looped,
     resampled to FLOP_RATE at the pitch it is started at, through a cubic
     (Catmull-Rom) between its samples. sfx_load takes the section,
     checked whole before anything is read from it; sfx_find gives a
     recording's number by its name, SFX_RECORDING plus its place.
   - Every sound has a class of floplib's sound standard (tools/loud/
     standard.txt), a level set by the meter, a priority, a pitch spread
     drawn at each start (vary, in percent either way), a send to the room
     and a near: within it, it is as loud as it is measured; past it, it
     falls as place.h says, darker and to its side. A near of 0 is never
     placed: the player's own, in the middle.
   - SFX_VOICES play at once. A start takes a free voice, or else the one
     of the lowest priority, the furthest through its life of those; if
     every voice is of a higher priority than the new sound, the new sound
     is not played. So a game gives the player's gun and an enemy's warning
     a high priority, and a far casing a low one, and the casing can never
     take their voices.
   - The room: a shared reverberation that each sound sends a share to
     (four combs and two all-passes a side, Freeverb's, in integers), for
     a game whose sounds live in a space. SFX_ROOM 0 leaves it out.
   - A scatter starts a sound now and then over a bed, at random intervals
     and, if asked, at random places around the ear: drips, knocks, a far
     door (sfx_scatter).
   - The whole of the effects can be muffled (a low-pass that eases in and
     out, for a muffled moment) and held under a ceiling by a limiter of
     their own, so a burst of fire that overlaps itself never clips;
     sfx_limit is that limiter, for a game's whole mix as well.

   The units are place.h's: places Q12 m, speeds Q16 m/s; a pitch Q16
   (65536 as it is); a gain and a level Q12 (4096 as it is). Every call
   changes one struct, reset by sfx_reset and hashed by sfx_hash, and
   nothing else but each voice's Opus decoder (whose state holds a
   pointer, so it is not hashed; what it decodes is): no allocation, no
   clock, no floating point. Random draws
   (a start's noise, its pitch spread, a scatter's interval and place)
   come from the state that sfx_random names, sfx's own unless the game
   gives its own. A game sets SFX_VOICES, SFX_LAYERS and SFX_ROOM in its
   manifest to change them, and SFX_OPUS to play Opus recordings. The core
   compiles sound/sfx.c and sound/place.c, and with SFX_OPUS sound/opus.c
   too (about 31 KB packed), with a decoder of 9.2 KB a voice beside the
   state; without it, a section with Opus in it is refused.

   The helpers that recipes are made of (a sine, exponentials, a
   state-variable filter, a soft knee) are here too, for a game's own
   sounds that are not recipes (an engine, the wind). */

#ifndef SFX_H
#define SFX_H

#include <stdint.h>
#include "../floplib.h"
#include "place.h"

#ifndef SFX_VOICES
#define SFX_VOICES 32                  /* sounds at once */
#endif
#ifndef SFX_LAYERS
#define SFX_LAYERS 8                   /* layers a recipe */
#endif
#ifndef SFX_ROOM
#define SFX_ROOM 1                     /* the room: 0 leaves it out, and its 57 KB of state at 48 kHz */
#endif
#ifndef MU_TINE
#define MU_TINE 0                      /* 1: a section may hold Tine's music (sound/tine.h) */
#endif
#ifndef SFX_OPUS
#define SFX_OPUS 0                     /* 1: Opus recordings play (sound/opus.c) */
#endif
#define SFX_BLOCK     32               /* envelopes and sweeps are worked out a block of frames at a time */
#define SFX_SCATTERS  4
#define SFX_RECORDING 0x400            /* a sound's number at or past this is a recording's */
#define SFX_HOLD      0xffff           /* a layer's fall: held at full until the voice is stopped */
#define SFX_SWELL     1                /* a layer's shape: its rise a 60 dB fall reversed, slow then all at once */

/* floplib's standard's classes; a level under a voice, a soft knee and a
   ceiling go by them */
enum { SFX_NEAR, SFX_FAR, SFX_UI, SFX_BED, SFX_WIND, SFX_MUSIC, SFX_VOICE, SFX_GUN, SFX_FOLEY, SFX_SCORE, SFX_CLASSES };

/* a layer's kind */
enum { SFX_OFF, SFX_SINE, SFX_TRI, SFX_SAW, SFX_LOW, SFX_BAND, SFX_FM, SFX_SQUARE, SFX_HIGH, SFX_HELD };

struct sfx_layer {
    uint8_t kind;
    uint8_t q;                         /* noise: the filter's damping, /64 (128: none, 16: it rings); FM: the modulator's ratio, /16 */
    uint8_t index;                     /* FM: its depth at full, /16 radians */
    uint8_t shape;                     /* SFX_SWELL, or 0 */
    int16_t gain;                      /* /4096 of full scale */
    uint16_t f0, f1;                   /* Hz: a tone's pitch, a filter's corner, a held noise's rate, from f0 to f1 over its life */
    uint16_t at, rise, fall;           /* ms: when it begins, its rise, its fall of 60 dB (SFX_HOLD: none) */
};

struct sfx_recipe {
    uint8_t cls;                       /* SFX_NEAR ... */
    uint8_t pri;                       /* its priority: a higher one is never stolen for it */
    uint8_t vary;                      /* its pitch spread, % either way, drawn at each start; 0 none */
    uint8_t room;                      /* its send to the room, /256 */
    uint16_t near;                     /* m: as loud as it is within this; 0 never placed */
    uint16_t vol;                      /* /4096: its level, set by the meter */
    struct sfx_layer l[SFX_LAYERS];    /* kind SFX_OFF: none */
};

void sfx_reset(void);                  /* silence: nothing playing, the room empty, every class at 4096 */
void sfx_recipes(const struct sfx_recipe *table, int n);   /* the game's recipes, numbered 0 to n - 1; kept, not copied */
/* The recordings' section (pack/sounds.c's bytes): 0, or non-zero if it is
   damaged, when no recording plays. Kept, not copied. */
int  sfx_load(const uint8_t *p, uint32_t n);
int  sfx_find(const char *name);       /* a recording's number, SFX_RECORDING + its place; -1 if none */
const uint8_t *sfx_entry(int n);       /* recording n's entry in the section (sfx.c says its bytes), for music.c; 0 if none */
const uint8_t *sfx_section(void);      /* the section sfx_load kept, or 0 */
void sfx_random(uint32_t *state);      /* where random draws come from: the game's own state, or 0 for sfx's own */
void sfx_ear(const struct sp_ear *e);  /* where the ear is: before the tick's starts, and each tick */
void sfx_class(int cls, int32_t q12);  /* a class's level, Q12: under a voice, as the standard says */
void sfx_mute(uint32_t classes);       /* bit c: sounds of class c are silent, each stopped as it comes to play (a harness's, to hear one alone) */

/* Sound n (a recipe's number, or a recording's) at p moving at v (0: the
   player's own, unplaced), at pitch (Q16) and gain (Q12): its voice's
   number, or -1 if it is too far to hear or every voice outranks it. */
int  sfx_start(int n, const int32_t p[3], const int32_t v[3], int32_t pitch, int32_t gain);
void sfx_stop(int voice, int ticks);   /* faded out over ticks (0: at once); a voice that has ended is left alone */
void sfx_move(int voice, const int32_t p[3], const int32_t v[3]);
void sfx_level(int voice, int32_t gain);
int  sfx_playing(int voice);           /* whether it still plays */

/* Scatter s (0 to SFX_SCATTERS - 1) starts sound n (-1: none) every lo to
   hi ticks, at gain, within spread (Q12 m) of the ear either way across
   and ahead (0: unplaced), at the sound's own pitch spread. */
void sfx_scatter(int s, int n, int lo, int hi, int32_t gain, int32_t spread);

/* The room: feedback (Q16, under 0.98), its darkness (Q16), its size (Q8,
   256 a hall, at most 512) and how much of it is heard (Q12); a wet of 0
   is no room. */
void sfx_room(int32_t feedback, int32_t damp, int32_t size, int32_t wet);
void sfx_muffle(int32_t cut, int ticks);   /* a one-pole's step (Q16, 65536 open) eased to over ticks */
void sfx_ceiling(int32_t peak);        /* the effects' own limiter: their peak held under this; 0 none */

/* This tick's effects, n stereo frames, added into lr (left, right, ...):
   each voice placed again once, then played. Once a tick. */
void sfx_render(int32_t *lr, int n);
uint32_t sfx_hash(void);

/* A limiter: n stereo frames of lr held under ceil, in place, a block of
   SFX_BLOCK frames at a time: down at once, back over about 40 ms. gain
   is its state, Q16; start it at 65536. */
void sfx_limit(int32_t *lr, int n, int32_t ceil, int32_t *gain);

/* ---------------------------------------------------------------- the helpers */

static inline uint32_t sfx_lcg(uint32_t *s) { return *s = *s * 1664525u + 1013904223u; }
static inline int32_t sfx_noise(uint32_t *s) { return (int32_t)(sfx_lcg(s) >> 16) - 32768; }
static inline int32_t sfx_clip16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

/* a sine of a 32-bit phase, Q15: a parabola corrected to within 0.1 % */
static inline int32_t sfx_sine(uint32_t ph)
{
    int32_t x = (int32_t)ph >> 16, y;
    y = (int32_t)((int64_t)x * (32768 - (x < 0 ? -x : x)) >> 13);
    y += (int32_t)(((int64_t)(((int64_t)y * (y < 0 ? -y : y)) >> 15) - y) * 7373 >> 15);
    return y > 32767 ? 32767 : y < -32767 ? -32767 : y;
}
static inline int32_t sfx_tri(uint32_t ph)
{
    uint32_t t = ph >> 16;
    return (int32_t)(t < 32768 ? t : 65535 - t) * 2 - 32768;
}
static inline int32_t sfx_saw(uint32_t ph) { return (int32_t)(ph >> 16) - 32768; }

/* 2^(x / 65536), Q16; x within +-15 octaves */
static inline uint32_t sfx_exp2(int32_t x)
{
    int32_t i = x >> 16;
    uint32_t f = (uint32_t)x & 0xffff, m = 65536 + (uint32_t)(((uint64_t)f * (43024 + ((uint64_t)f * 22512 >> 16))) >> 16);
    return i >= 0 ? m << i : m >> -i;
}
/* log2 of v, Q16 */
static inline int32_t sfx_log2(uint32_t v)
{
    int n = 31;
    uint32_t f;
    if (!v)
        return -(32 << 16);
    while (!(v >> n))
        n--;
    f = (uint32_t)(((uint64_t)v << 16 >> n) - 65536);   /* the mantissa's fraction, Q16 */
    return (n - 16) * 65536 + (int32_t)((uint64_t)f * (88250 - ((uint64_t)f * 22714 >> 16)) >> 16);
}
/* a phase's step a sample for hz_q8 (Hz, Q8) */
static inline uint32_t sfx_step(int32_t hz_q8) { return (uint32_t)((uint64_t)(uint32_t)hz_q8 * (4294967296ull / FLOP_RATE) >> 8); }

/* a state-variable filter, Chamberlin's: the step for a corner, Q16 (its corner held under 7 kHz) */
static inline int32_t sfx_svf_f(int32_t hz)
{
    hz = hz < 20 ? 20 : hz > 7000 ? 7000 : hz;
    return (int32_t)((int64_t)2 * sfx_sine((uint32_t)((uint64_t)(uint32_t)hz * (2147483648ull / FLOP_RATE))) * 2);   /* 2 sin(pi f / rate), Q16 */
}
struct sfx_svf { int32_t low, band; };
/* the next sample x through it at step f and damping q (Q16): its low and band in s, its high returned */
static inline int32_t sfx_svf_run(struct sfx_svf *s, int32_t x, int32_t f, int32_t q)
{
    int32_t high;
    s->low += (int32_t)((int64_t)f * s->band >> 16);
    high = x - s->low - (int32_t)((int64_t)q * s->band >> 16);
    s->band += (int32_t)((int64_t)f * high >> 16);
    if (s->band > 1 << 22 || s->band < -(1 << 22) || s->low > 1 << 22 || s->low < -(1 << 22))
        s->band = s->low = 0;          /* never runs away */
    return high;
}

/* x's crest rounded off under ceil: straight to three quarters of it, then bending toward it, never past */
static inline int32_t sfx_soft(int32_t x, int32_t ceil)
{
    int32_t a = x < 0 ? -x : x, knee = ceil * 3 / 4, room = ceil - knee;
    if (a <= knee)
        return x;
    a = knee + (int32_t)((int64_t)(a - knee) * room / (a - knee + room));
    return x < 0 ? -a : a;
}

#endif
