/* yapper.h: pond, the family's third member: a speech synthesizer in
   freestanding C that speaks with a voice learnt from recordings of a
   woman, CMU ARCTIC's slt. Its API is drop's, so any member can take
   another's place.

   Text goes in. Out come 44.1 kHz mono samples, how far through the text
   the voice has got, and whether its mouth is open. The text becomes
   sounds, each with its length and pitch (puddle's front end and prosody,
   or a phrase table). Each sound's spectrum comes from units learnt from
   slt: the mel-cepstrum and the voicing of every sound between its
   neighbours, averaged over an hour of her speech, the detail averaging
   smooths away given back. A pulse train and noise,
   mixed band by band, go through an MLSA filter (Imai 1983) that the
   mel-cepstrum drives, at 16 kHz, then up to 44.1 kHz. By default a man is slt pitched
   down and warped by tract. With optional speakers built in, speaker
   names one, or with speaker 0 the YAP_WOMAN bit and pitch select the
   nearest matching speaker (see NOTES.md).

   Integer math only: the same calls give the same samples on every machine.
   No C library, no allocation. All state lives in a yapper the caller
   owns, so any number of voices can talk at once.

   Threads: a yapper is not thread-safe. Call all of one voice's functions
   from one thread, or behind one lock. To start a line while the audio
   callback plays another, say it into a spare yapper and swap the pointer
   the callback reads. (lake and sea make the first sentence inside
   yap_say, so there it belongs on a worker thread, not in the callback.) */

#ifndef YAPPER_POND_H
#define YAPPER_POND_H

#include <stdint.h>

#define YAP_VERSION 20001       /* 2.0.1: major * 10000 + minor * 100 + patch */
#define YAP_SIZE    "pond"

/* Built with -DYAP_PREFIX=pond_ (any prefix), every name below that links
   carries it: pond_yap_say, pond_yap_man and so on, in pond's sources and
   in yours. Two sizes built with different prefixes link into one program,
   each used from its own source files. */
#ifdef YAP_PREFIX
#define YAP_JOIN_(a, b) a##b
#define YAP_JOIN(a, b)  YAP_JOIN_(a, b)
#define yap_man     YAP_JOIN(YAP_PREFIX, yap_man)
#define yap_woman   YAP_JOIN(YAP_PREFIX, yap_woman)
#define yap_child   YAP_JOIN(YAP_PREFIX, yap_child)
#define yap_elder   YAP_JOIN(YAP_PREFIX, yap_elder)
#define yap_giant   YAP_JOIN(YAP_PREFIX, yap_giant)
#define yap_robot   YAP_JOIN(YAP_PREFIX, yap_robot)
#define yap_reset   YAP_JOIN(YAP_PREFIX, yap_reset)
#define yap_phrases YAP_JOIN(YAP_PREFIX, yap_phrases)
#define yap_say     YAP_JOIN(YAP_PREFIX, yap_say)
#define yap_mix     YAP_JOIN(YAP_PREFIX, yap_mix)
#define yap_render  YAP_JOIN(YAP_PREFIX, yap_render)
#define yap_reached YAP_JOIN(YAP_PREFIX, yap_reached)
#define yap_mouth   YAP_JOIN(YAP_PREFIX, yap_mouth)
#define yap_busy    YAP_JOIN(YAP_PREFIX, yap_busy)
#define yap_hush    YAP_JOIN(YAP_PREFIX, yap_hush)
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define YAP_RATE   44100        /* samples per second */
#define YAP_TEXT   1024         /* bytes of text a yap_say takes, at most */
#define YAP_SEGS   1536         /* sounds and pauses a text can make, at most */

/* style bits. */
enum {
    YAP_WOMAN    = 1,           /* women's vowel formants, not men's scaled */
    YAP_ASPIRATE = 2,           /* air through the glottis, in time with it */
    YAP_PARALLEL = 4,           /* formants side by side, not in a cascade */
    YAP_SMOOTH   = 8            /* a glottis that closes smoothly */
};

/* A voice. Every field is used as given; yap_say clamps a few to keep the
   arithmetic in range. */
typedef struct yap_voice {
    uint16_t pitch;     /* speaking pitch in Hz, 20 to 1000 */
    uint8_t  range;     /* the tune's width, 256ths of the pitch */
    uint8_t  pace;      /* each sound's length in percent: smaller is quicker */
    uint8_t  tract;     /* the formants' scale: 128 is a grown man's, 150 slt's, a woman's */
    uint8_t  oq;        /* unused by pond */
    uint8_t  tilt;      /* brightness, /256: 128 is slt's, lower is darker */
    uint8_t  breath;    /* breath in the voice, /256 */
    uint8_t  flutter;   /* how much the pitch wanders, /256 */
    uint8_t  tremor;    /* an old voice's 5.5 Hz shake, /256 */
    uint8_t  volume;    /* /256 */
    uint16_t b1;        /* unused by pond */
    uint8_t  soft;      /* unused by pond */
    uint8_t  style;     /* YAP_WOMAN: a woman's units, if the model has both kinds; the rest unused by pond */
    uint8_t  pause;     /* phrase pauses in percent, with a breath now and then; 0: short, even pauses */
    uint8_t  radio;     /* 0, or 1 to 3: over a radio channel, each stronger */
    uint8_t  speaker;   /* 0, the nearest in pitch (above); 1 slt, 2 bdl, 3 rms, 4 clb, 5 ksp, if built in */
    uint8_t  reserved;  /* 0: room to grow, where 0 will mean what it does now */
} yap_voice;

extern const yap_voice yap_man, yap_woman, yap_child, yap_elder, yap_giant, yap_robot;

/* One sound or pause, as the stages hand it on (internal.h says what each
   field holds). */
struct yap_seg {
    uint8_t  ph, stress, flags, punct, tp, amp;
    uint16_t pos, ms, f0[2];
};

/* A voice's state. Its fields are private: size it, place it, and use the
   functions below. */
typedef struct yapper {
    yap_voice       v;
    const uint8_t  *table;
    uint32_t        table_size, len, nseg, at;
    int32_t         busy, who;   /* who: the speaker (model.h's md_spk) */
    /* the synth's: the sound at, its next, and where in them */
    uint32_t        nx, left, segn, tick, seed, phase, inc, pamp, tail;
    uint32_t        an_seg, an_t, an_k, fa_t, fb_t, now;    /* the pitch's anchors */
    int32_t         fa, fb, wob[2], trem, hushed, lvl, alpha, aa, gain, dgain, radio, rsq, rtail;
    int32_t         pts[2][12][31];         /* the points of the sound at and the next */
    int32_t         ed[31];                 /* the last point of the sound before */
    uint32_t        edn;                    /* and how long before this one's start, 16 kHz samples */
    int32_t         b[25], db[25], hv[31], hn[31], ex[32], nz[32];
    uint32_t        exat, rnum, rint, rhave;
    int32_t         rin[16], rq[5][4];
    int64_t         d1[16], d2[7 * 26 + 8], hp[2][4];
    struct yap_seg  seg[YAP_SEGS];
    char            page[YAP_TEXT + 1];
} yapper;

/* Silence, and every part of the state as new, phrase table included. Call
   it once before anything else. */
void     yap_reset(yapper *y);

/* Use a phrase table (FORMAT.md) from now on, or none with table 0. The
   table is not copied: keep it alive while it is in use. Returns 0, or -1
   if the table is malformed, in which case none is used. */
int      yap_phrases(yapper *y, const uint8_t *table, uint32_t size);

/* Start saying the first n bytes of text, or up to a NUL, at most YAP_TEXT.
   It replaces whatever was being said. What is in brackets, ( ) or [ ], is
   not said: "(quietly)" is how, not what. Returns how many bytes it took:
   n, or fewer at a NUL or past YAP_TEXT; 0 if v or text is 0. */
int      yap_say(yapper *y, const yap_voice *v, const char *text, uint32_t n);

/* The next n samples: added into mix at gain/256 (256 is full scale), or
   written to out, clipped to 16 bits. Silence once the voice is done. */
void     yap_mix(yapper *y, int32_t *mix, uint32_t n, int32_t gain);
void     yap_render(yapper *y, int16_t *out, uint32_t n);

/* How many bytes of the text the voice has begun, each word with the
   punctuation after it; once it is done, the whole text. A text that makes
   more than YAP_SEGS sounds and pauses is said up to there, and then
   reached ends at the last word said. */
uint32_t yap_reached(const yapper *y);

/* 1 while a vowel is sounding: the mouth is open. */
int      yap_mouth(const yapper *y);

/* 1 while there is sound to come. */
int      yap_busy(const yapper *y);

/* Fade out over about 20 ms. */
void     yap_hush(yapper *y);

#ifdef __cplusplus
}
#endif

#endif
