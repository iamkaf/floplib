/* sound/sfx.c: sound effects, recipes and recordings (sfx.h says what they
   are and how a game asks for them).

   The recordings' section, as pack/sounds.c makes it, little-endian:

     u16 count                          at most 1024
     count entries, 28 bytes each:
       u32 offset                       of its data, from the section's start
       u32 frames                       1 to 2^24
       u32 rate                         Hz, 4,000 to 96,000; Opus and Tine 48,000
       u16 vol                          its level, /4096
       u16 near                         m; 0 never placed
       u8  codec                        0 mu-law, 1 IMA ADPCM, 2 Opus, 3 Tine
       u8  flags                        bit 0: it loops; bits 4 to 7: the
                                        layers of its piece that follow it
                                        (sound/music.c)
       u8  class, pri, vary (%), room (/256)
       u16 piece                        Tine's: the bank's piece; 0 for
                                        the rest
       u32 loop                         the frame it loops from: 0 but
                                        for Opus, under frames
     count names, each ending in a NUL, in the entries' order
     the data: mu-law, a byte a frame (G.711); IMA ADPCM, the first frame
       whole (i16), its step's index (0 to 88) and a 0, then a nibble a
       frame, the low nibble first: 4 + frames / 2 bytes; Opus, a stream
       of sound/opus.h's, mono, op_packets(frames) packets; Tine, a u32
       of the bank's length and the bank (FORMAT.md in iamkaf/tine),
       which every piece of it shares, a piece that sound/tine.c renders
       for sound/music.c and that sfx_start does not play

   sfx_load checks every entry against the section before it keeps it, and
   every packet of a stream against it and the decoder, so no play reads
   outside it, whatever the bytes; a Tine bank only as far as its length
   (the decoder checks the rest as it renders it, and refuses a damaged
   one). */

#include "sfx.h"
#if SFX_OPUS
#include "opus.h"
#endif
#include "../base/fix.h"

_Static_assert(SFX_VOICES >= 1 && SFX_VOICES <= 256, "a voice's number holds its place in a byte");
_Static_assert(SFX_LAYERS >= 1 && SFX_LAYERS <= 16, "a recipe has 1 to 16 layers");

#define MOST     FLOP_SAMPLES          /* frames rendered at a time */
#define ENTRY    28
#define MOST_REC 1024                  /* recordings a section */
/* the room's lines, the longest each may be: Freeverb's, at 44.1 kHz, its size at most 2 */
#define COMB ((1617 + 23) * 2 * FLOP_RATE / 44100 + 1)
#define AP   ((556 + 23) * FLOP_RATE / 44100 + 1)

/* each class's soft knee, under its peak ceiling: near and what is as loud -6 dBFS, the rest -12, a bed -15, the wind -21 */
static const int16_t knee[SFX_CLASSES] = { 16000, 7800, 7800, 5600, 2900, 7800, 7800, 16000, 16000, 7800 };

struct lstate { uint32_t ph, ph2, seed; struct sfx_svf f; int32_t held; };
struct rec {
    uint32_t next;                     /* the frame decoded next; frames: past the end */
    uint32_t frac;                     /* where between w[1] and w[2], Q32 */
    uint32_t at;                       /* w[1]'s frame, counted on through every loop */
    int32_t w[4];                      /* the frames around it: at - 1 .. at + 2 */
    int32_t pred, index;               /* ADPCM's */
#if SFX_OPUS
    struct op_play op;                 /* Opus's: the packet decoded last */
#endif
};
struct voice {
    uint8_t live, gen, placed, cls, pri, room, loops, codec;
    uint16_t n;                        /* the sound's number */
    uint16_t spare;
    uint32_t t;                        /* frames since it began */
    int32_t p[3], v[3];                /* where it is and goes; v moves it */
    int32_t own, pitch, gain;          /* Q16 its own pitch; Q16 that times the air's; Q12 */
    int32_t g[2], air, airlow;         /* each side's share now (Q12), the air's step (Q16) and its state */
    int32_t fade, fall;                /* Q16: how much of it is left, and so much less each tick as it stops */
    union { struct lstate l[SFX_LAYERS]; struct rec r; } u;
};
struct scatter { int32_t n; int32_t lo, hi, left; int32_t gain, spread; };
#if SFX_ROOM
struct room {
    int32_t fb, damp, size, wet;
    uint16_t len[8], alen[4], ci[8], ai[4];
    int32_t st[8];
    int16_t comb[8][COMB], ap[4][AP];
};
#endif

static struct {
    uint32_t seed;
    struct sp_ear ear;
    int32_t level[SFX_CLASSES];
    uint32_t mute;
    int32_t limit, ceiling;
    int32_t cut, cut_to, cut_step, lo[2];
    struct scatter sc[SFX_SCATTERS];
    struct voice v[SFX_VOICES];
#if SFX_ROOM
    struct room room;
#endif
} s;

/* what the game gave, kept as given and never hashed: its addresses differ from build to build */
static const struct sfx_recipe *recipes;
static int nrecipes;
static const uint8_t *sec;
static uint32_t nrec;
static uint32_t *rng;
#if SFX_OPUS
/* each voice's Opus decoder: it holds a pointer, so it is kept apart from
   the hashed state; what it decodes is hashed, in the voice */
static struct op_dec1 dec[SFX_VOICES];
#define DEC(o) (dec + ((o) - s.v))
#else
struct op_dec1 { int unused; };        /* none: an Opus recording is refused at load */
#define DEC(o) ((struct op_dec1 *)0)
#endif

static uint32_t draw(void) { return sfx_lcg(rng ? rng : &s.seed); }
/* a + b, wrapping as the machine does, never C's overflow: a mix of hot sounds may pass 32 bits */
static int32_t add(int32_t a, int64_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | u16(p + 2) << 16; }

/* ---------------------------------------------------------------- the state */

static void zero(void *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        ((uint8_t *)p)[i] = 0;
}

#if SFX_ROOM
static const uint16_t combs[4] = { 1557, 1617, 1491, 1422 }, allpasses[2] = { 556, 441 };

static void room_size(int32_t size)
{
    struct room *r = &s.room;
    int32_t fb = r->fb, damp = r->damp, wet = r->wet;
    zero(r, sizeof *r);
    r->fb = fb, r->damp = damp, r->wet = wet, r->size = size;
    for (int k = 0; k < 8; k++) {
        int64_t n = (int64_t)(combs[k & 3] + (k >> 2) * 23) * size * FLOP_RATE / (44100 * 256);
        r->len[k] = (uint16_t)(n < 1 ? 1 : n > COMB ? COMB : n);
    }
    for (int k = 0; k < 4; k++) {
        int64_t n = (int64_t)(allpasses[k & 1] + (k >> 1) * 23) * FLOP_RATE / 44100;
        r->alen[k] = (uint16_t)(n < 1 ? 1 : n > AP ? AP : n);
    }
}
#endif

void sfx_reset(void)
{
    zero(&s, sizeof s);
    s.seed = 0x2545f491u;
    for (int c = 0; c < SFX_CLASSES; c++)
        s.level[c] = 4096;
    s.limit = 65536;
    s.cut = s.cut_to = 65536;
    for (int k = 0; k < SFX_SCATTERS; k++)
        s.sc[k].n = -1;
    s.ear.ax[0][0] = s.ear.ax[1][1] = s.ear.ax[2][2] = FX_ONE;
#if SFX_ROOM
    room_size(256);
#endif
}

uint32_t sfx_hash(void)
{
    const uint8_t *p = (const uint8_t *)&s;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < sizeof s; i++)
        h = (h ^ p[i]) * 0x01000193u;
    return h;
}

void sfx_recipes(const struct sfx_recipe *table, int n) { recipes = table, nrecipes = table ? n : 0; }
void sfx_random(uint32_t *state) { rng = state; }
void sfx_ear(const struct sp_ear *e) { s.ear = *e; }
void sfx_mute(uint32_t classes) { s.mute = classes; }
void sfx_ceiling(int32_t peak) { s.ceiling = peak < 0 ? 0 : peak; }

void sfx_class(int cls, int32_t q12)
{
    if (cls >= 0 && cls < SFX_CLASSES)
        s.level[cls] = q12;
}

void sfx_muffle(int32_t cut, int ticks)
{
    s.cut_to = cut < 1 ? 1 : cut > 65536 ? 65536 : cut;
    s.cut_step = ticks > 0 ? (s.cut_to - s.cut) / ticks : s.cut_to - s.cut;
    if (!s.cut_step)
        s.cut_step = s.cut_to > s.cut ? 1 : -1;
}

void sfx_room(int32_t feedback, int32_t damp, int32_t size, int32_t wet)
{
#if SFX_ROOM
    size = size < 16 ? 16 : size > 512 ? 512 : size;
    s.room.fb = feedback < 0 ? 0 : feedback > 64225 ? 64225 : feedback;
    s.room.damp = damp < 0 ? 0 : damp > 65535 ? 65535 : damp;
    s.room.wet = wet < 0 ? 0 : wet;
    if (size != s.room.size)
        room_size(size);
#else
    (void)feedback, (void)damp, (void)size, (void)wet;
#endif
}

/* ---------------------------------------------------------------- the recordings */

static const uint8_t *entry(uint32_t i) { return sec + 2 + ENTRY * i; }
static uint32_t stored(uint32_t codec, uint32_t frames) { return codec ? 4 + frames / 2 : frames; }
static uint32_t loop_of(const uint8_t *e) { return u32(e + 24); }
#if MU_TINE
/* a Tine entry's bank: within the section, at 48 kHz, its own piece and no layers following */
static int tine_bad(const uint8_t *p, uint32_t n, const uint8_t *e, uint32_t off)
{
    return u32(e + 8) != 48000 || loop_of(e) || (e[17] >> 4) || (uint64_t)off + 4 > n || u32(p + off) < 5
        || (uint64_t)off + 4 + u32(p + off) > n;
}
#endif

int sfx_load(const uint8_t *p, uint32_t n)
{
    uint32_t count, at;

    sec = 0, nrec = 0;
    if (!p || n < 2 || (count = u16(p)) > MOST_REC || 2 + (uint64_t)ENTRY * count > n)
        return 1;
    at = 2 + ENTRY * count;
    for (uint32_t i = 0; i < count; i++) {   /* the names, each ended within the section */
        while (at < n && p[at])
            at++;
        if (at++ >= n)
            return 1;
    }
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *e = p + 2 + ENTRY * i;
        uint32_t off = u32(e), frames = u32(e + 4), rate = u32(e + 8), codec = e[16], loop = loop_of(e);
        if (frames < 1 || frames > 1u << 24 || rate < 4000 || rate > 96000 || codec > 2 + MU_TINE || (e[17] & 0x0e)
            || i + (e[17] >> 4) >= count || e[18] >= SFX_CLASSES || off < at || off >= n)
            return 1;
#if MU_TINE
        if (codec == 3) {
            if (tine_bad(p, n, e, off))
                return 1;
            continue;
        }
#endif
#if SFX_OPUS
        if (codec == 2 ? rate != OP_RATE || loop >= frames || !op_check(p + off, n - off, op_packets(frames), 1)
                       : loop || (uint64_t)off + stored(codec, frames) > n || (codec && p[off + 2] > 88))
#else
        if (codec == 2 || loop || (uint64_t)off + stored(codec, frames) > n || (codec && p[off + 2] > 88))
#endif
            return 1;
    }
    sec = p, nrec = count;
    return 0;
}

const uint8_t *sfx_entry(int n)
{
    return sec && n >= SFX_RECORDING && (uint32_t)(n - SFX_RECORDING) < nrec ? entry((uint32_t)(n - SFX_RECORDING)) : 0;
}

const uint8_t *sfx_section(void) { return sec; }

int sfx_find(const char *name)
{
    const uint8_t *q;
    if (!sec)
        return -1;
    q = sec + 2 + ENTRY * nrec;
    for (uint32_t i = 0; i < nrec; i++) {
        const char *a = name;
        const uint8_t *b = q;
        while (*a && (uint8_t)*a == *b)
            a++, b++;
        if (!*a && !*b)
            return SFX_RECORDING + (int)i;
        while (*q++)
            ;
    }
    return -1;
}

static int32_t mulaw(uint32_t u)
{
    int32_t t;
    u = ~u;
    t = (int32_t)(((u & 0x0f) << 3) + 0x84) << ((u & 0x70) >> 4);
    return u & 0x80 ? 0x84 - t : t - 0x84;
}

static const int16_t steps[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
    27086, 29794, 32767,
};
static const int8_t moves[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

/* the next frame of recording e for a voice, by its decoder od: past the
   end, silence, or round again from its loop if it loops */
static int32_t frame(struct rec *r, struct op_dec1 *od, const uint8_t *e, int loops)
{
    uint32_t k = r->next, frames = u32(e + 4), codec = e[16];
    const uint8_t *d = sec + u32(e);
    int32_t x;

    if (k >= frames) {
        if (!loops)
            return 0;
        k = loop_of(e);
#if SFX_OPUS
        if (codec == 2)                /* the decoder started again at the loop */
            op_seek(&r->op, od, d, op_packets(frames), 1, k);
#endif
    }
#if SFX_OPUS
    if (codec == 2)
        x = op_next(&r->op, od, d, op_packets(frames), 0);
    else
#else
    (void)od;
#endif
    if (!codec)
        x = mulaw(d[k]);
    else if (!k) {
        r->pred = x = (int16_t)u16(d);
        r->index = d[2];
    } else {
        uint32_t nib = d[4 + (k - 1) / 2] >> ((k - 1) & 1) * 4 & 15;
        int32_t step = steps[r->index], diff = step >> 3;
        if (nib & 4) diff += step;
        if (nib & 2) diff += step >> 1;
        if (nib & 1) diff += step >> 2;
        x = r->pred + (nib & 8 ? -diff : diff);
        r->pred = x = x > 32767 ? 32767 : x < -32768 ? -32768 : x;
        r->index += moves[nib & 7];
        r->index = r->index < 0 ? 0 : r->index > 88 ? 88 : r->index;
    }
    r->next = k + 1;
    return x;
}

/* ---------------------------------------------------------------- starting and stopping */

static struct voice *voice_of(int id)
{
    struct voice *o;
    if (id < 0 || (id & 255) >= SFX_VOICES)
        return 0;
    o = s.v + (id & 255);
    return o->live && o->gen == (uint8_t)(id >> 8) ? o : 0;
}

int sfx_start(int n, const int32_t p[3], const int32_t v[3], int32_t pitch, int32_t gain)
{
    const struct sfx_recipe *r = 0;
    const uint8_t *e = 0;
    struct voice *o = s.v, *q;
    struct sp_heard h;
    uint32_t cls, pri, vary, room, near;
    uint8_t gen;

    if (n >= SFX_RECORDING && sec && (uint32_t)(n - SFX_RECORDING) < nrec) {
        e = entry((uint32_t)(n - SFX_RECORDING));
#if MU_TINE
        if (e[16] == 3)
            return -1;                 /* Tine: music.c's, rendered first */
#endif
        cls = e[18], pri = e[19], vary = e[20], room = e[21], near = u16(e + 14);
    } else if (n >= 0 && n < nrecipes) {
        r = recipes + n;
        cls = r->cls, pri = r->pri, vary = r->vary, room = r->room, near = r->near;
    } else
        return -1;
    if (cls >= SFX_CLASSES)
        return -1;
    if (p && near) {
        sp_hear(&s.ear, p, v, (int32_t)near * FX_M, &h);
        if ((int64_t)(h.gain[0] + h.gain[1]) * gain >> 12 < 24)
            return -1;                 /* too far to hear */
    } else
        p = 0;
    for (q = s.v; q < s.v + SFX_VOICES; q++)   /* a free voice, or the lowest, the one furthest through its life */
        if (!q->live || (o->live && (q->pri < o->pri || (q->pri == o->pri && q->t > o->t))))
            o = q;
        else if (!o->live)
            break;
    if (o->live && o->pri > pri)
        return -1;                     /* every voice outranks it */
    if (vary) {                        /* its own pitch, a little either way */
        int32_t d = (int32_t)(draw() >> 16) - 32768;
        pitch += (int32_t)((int64_t)pitch * d * (int32_t)vary / 100 >> 15);
    }
    gen = (uint8_t)(o->gen + 1 ? o->gen + 1 : 1);
    zero(o, sizeof *o);
    o->live = 1, o->gen = gen, o->n = (uint16_t)n;
    o->cls = (uint8_t)cls, o->pri = (uint8_t)pri, o->room = (uint8_t)room;
    o->own = pitch, o->pitch = pitch, o->gain = gain, o->fade = 65536;
    o->placed = p != 0;
    for (int k = 0; k < 3; k++)
        o->p[k] = p ? p[k] : 0, o->v[k] = p && v ? v[k] : 0;
    o->g[0] = o->g[1] = 4096, o->air = 65536;
    if (o->placed) {
        sp_hear(&s.ear, o->p, o->v, (int32_t)near * FX_M, &h);
        o->g[0] = h.gain[0], o->g[1] = h.gain[1], o->air = h.cut;
        o->pitch = (int32_t)((int64_t)pitch * h.pitch >> 16);
    }
    if (r)
        for (int k = 0; k < SFX_LAYERS; k++)
            o->u.l[k].seed = draw();
    else {
        o->loops = e[17] & 1, o->codec = e[16];
#if SFX_OPUS
        if (o->codec == 2)
            op_seek(&o->u.r.op, DEC(o), sec + u32(e), op_packets(u32(e + 4)), 1, 0);
#endif
        for (int k = 1; k < 4; k++)
            o->u.r.w[k] = frame(&o->u.r, DEC(o), e, o->loops);
    }
    return (int)(o - s.v) | gen << 8;
}

void sfx_stop(int id, int ticks)
{
    struct voice *o = voice_of(id);
    if (!o)
        return;
    if (ticks <= 0)
        o->live = 0;
    else
        o->fall = o->fade / ticks > 0 ? o->fade / ticks : 1;
}

void sfx_move(int id, const int32_t p[3], const int32_t v[3])
{
    struct voice *o = voice_of(id);
    if (o && o->placed)
        for (int k = 0; k < 3; k++)
            o->p[k] = p[k], o->v[k] = v ? v[k] : 0;
}

void sfx_level(int id, int32_t gain)
{
    struct voice *o = voice_of(id);
    if (o)
        o->gain = gain;
}

int sfx_playing(int id) { return voice_of(id) != 0; }

void sfx_scatter(int k, int n, int lo, int hi, int32_t gain, int32_t spread)
{
    struct scatter *c;
    if (k < 0 || k >= SFX_SCATTERS)
        return;
    c = s.sc + k;
    c->n = n < 0 ? -1 : n;
    c->lo = lo < 1 ? 1 : lo, c->hi = hi < c->lo ? c->lo : hi;
    c->gain = gain, c->spread = spread;
    c->left = c->n < 0 ? 0 : c->lo + (int32_t)(draw() % (uint32_t)(c->hi - c->lo + 1));
}

static void scatter_tick(void)
{
    for (int k = 0; k < SFX_SCATTERS; k++) {
        struct scatter *c = s.sc + k;
        int32_t p[3];
        if (c->n < 0 || --c->left > 0)
            continue;
        if (c->spread) {               /* somewhere across and ahead of the ear, or behind it */
            int32_t a = (int32_t)((int64_t)((int32_t)(draw() >> 16) - 32768) * c->spread >> 15);
            int32_t b = (int32_t)((int64_t)((int32_t)(draw() >> 16) - 32768) * c->spread >> 15);
            for (int j = 0; j < 3; j++)
                p[j] = s.ear.p[j] + (int32_t)(((int64_t)a * s.ear.ax[0][j] + (int64_t)b * s.ear.ax[2][j]) >> 14);
        }
        sfx_start(c->n, c->spread ? p : 0, 0, 65536, c->gain);
        c->left = c->lo + (int32_t)(draw() % (uint32_t)(c->hi - c->lo + 1));
    }
}

/* ---------------------------------------------------------------- playing */

/* a layer's envelope at frame t of the voice, Q16; -1 once it is over */
static int32_t envelope(const struct sfx_layer *l, uint32_t t)
{
    int64_t at = (int64_t)l->at * (FLOP_RATE / 1000), att = (int64_t)l->rise * (FLOP_RATE / 1000), len = (int64_t)l->fall * (FLOP_RATE / 1000);
    int64_t u = (int64_t)t - at;

    if (u < 0)
        return 0;
    if (u < att)
        return l->shape & SFX_SWELL ? (int32_t)sfx_exp2((int32_t)(-(int64_t)653138 * (att - u) / att))
                                    : (int32_t)(u * 65536 / att);
    u -= att;
    if (l->fall == SFX_HOLD)
        return 65536;
    if (u >= len)
        return -1;
    return (int32_t)sfx_exp2((int32_t)(-(int64_t)653138 * u / (len ? len : 1)));   /* 60 dB over its fall */
}

/* a layer's sweep at frame t: f0 to f1, evenly in pitch, over its life; Hz, Q8 */
static int32_t sweep(const struct sfx_layer *l, uint32_t t)
{
    int64_t life = (int64_t)(l->rise + l->fall) * (FLOP_RATE / 1000), u = (int64_t)t - (int64_t)l->at * (FLOP_RATE / 1000);
    int32_t lg;

    if (l->f0 == l->f1 || life <= 0)
        return l->f0 << 8;
    u = u < 0 ? 0 : u > life ? life : u;
    lg = sfx_log2(l->f1) - sfx_log2(l->f0);
    return (int32_t)((int64_t)l->f0 * sfx_exp2((int32_t)((int64_t)lg * u / life)) >> 8);
}

/* a recipe's voice, m frames, into mono: whether a layer is still alive */
static int recipe_block(struct voice *o, int32_t *mono, int m)
{
    const struct sfx_recipe *rc = recipes + o->n;
    int alive = 0;
    uint32_t t0 = o->t;

    for (int k = 0; k < SFX_LAYERS; k++) {
        const struct sfx_layer *l = rc->l + k;
        struct lstate *st = o->u.l + k;
        int32_t e0, e1, hz, f, q, gl;
        uint32_t step;
        int64_t depth = 0;
        if (l->kind == SFX_OFF)
            continue;
        e0 = envelope(l, t0), e1 = envelope(l, t0 + (uint32_t)m);
        if (e0 < 0)
            continue;
        alive = 1;
        e1 = e1 < 0 ? 0 : e1;
        if (e0 == 0 && e1 == 0)
            continue;
        hz = (int32_t)((int64_t)sweep(l, t0 + (uint32_t)m / 2) * o->pitch >> 16);
        step = sfx_step(hz);
        gl = (int32_t)(((int64_t)l->gain * o->gain >> 12) * rc->vol >> 12);
        f = sfx_svf_f(hz >> 8), q = (int32_t)l->q * 1024;
        if (l->kind == SFX_FM)
            depth = (int64_t)l->index * 42722830 * (e0 + e1) / 2 >> 16;   /* /16 radians as phase, at this envelope */
        for (int i = 0; i < m; i++) {
            int32_t x, e = e0 + (int32_t)((int64_t)(e1 - e0) * i / m);
            switch (l->kind) {
            case SFX_SINE: st->ph += step, x = sfx_sine(st->ph); break;
            case SFX_TRI: st->ph += step, x = sfx_tri(st->ph); break;
            case SFX_SAW: st->ph += step, x = sfx_saw(st->ph) * 3 / 4; break;
            case SFX_SQUARE: st->ph += step, x = st->ph >> 31 ? -24000 : 24000; break;
            case SFX_LOW: sfx_svf_run(&st->f, sfx_noise(&st->seed), f, q), x = st->f.low; break;
            case SFX_BAND: sfx_svf_run(&st->f, sfx_noise(&st->seed), f, q), x = (int32_t)((int64_t)st->f.band * q >> 16); break;
            case SFX_HIGH: x = sfx_svf_run(&st->f, sfx_noise(&st->seed), f, q) / 2; break;
            case SFX_HELD:             /* a new value at each turn of the phase */
                if (st->ph + step < st->ph)
                    st->held = sfx_noise(&st->seed);
                st->ph += step, x = st->held;
                break;
            case SFX_FM:               /* a carrier bent by a modulator at ratio/16 of its pitch */
                st->ph2 += (uint32_t)((uint64_t)step * l->q >> 4);
                st->ph += step;
                x = sfx_sine(st->ph + (uint32_t)(depth * sfx_sine(st->ph2) >> 15));
                break;
            default: x = 0; break;
            }
            mono[i] = add(mono[i], ((int64_t)x * e >> 16) * gl >> 12);
        }
    }
    for (int i = 0; i < m; i++)
        mono[i] = sfx_soft(mono[i], knee[o->cls]);
    return alive;
}

/* a recording's voice, m frames, into mono: whether it has frames left */
static int recording_block(struct voice *o, int32_t *mono, int m)
{
    const uint8_t *e = entry(o->n - SFX_RECORDING);
    struct rec *r = &o->u.r;
    uint32_t frames = u32(e + 4);
    int32_t pitch = o->pitch < 4096 ? 4096 : o->pitch > 16 << 16 ? 16 << 16 : o->pitch;
    uint64_t step = ((uint64_t)u32(e + 8) << 32) / FLOP_RATE * (uint32_t)pitch >> 16;
    int32_t gl = (int32_t)((int64_t)u16(e + 12) * o->gain >> 12);

    for (int i = 0; i < m; i++) {
        int64_t w0 = r->w[0], w1 = r->w[1], w2 = r->w[2], w3 = r->w[3], x = r->frac >> 16, y;
        uint64_t to;
        if (!o->loops && r->at > frames)
            return 0;
        /* Catmull-Rom, doubled: 2 w1 + x (w2 - w0) + x^2 (2 w0 - 5 w1 + 4 w2 - w3) + x^3 (w3 - w0 + 3 (w1 - w2)) */
        y = (w3 - w0 + 3 * (w1 - w2)) * x >> 16;
        y = (y + 2 * w0 - 5 * w1 + 4 * w2 - w3) * x >> 16;
        y = (y + w2 - w0) * x >> 16;
        y = (y + 2 * w1) >> 1;
        mono[i] = add(mono[i], y * gl >> 12);
        to = r->frac + step;
        r->frac = (uint32_t)to;
        for (to >>= 32; to; to--) {
            r->w[0] = r->w[1], r->w[1] = r->w[2], r->w[2] = r->w[3];
            r->w[3] = frame(r, DEC(o), e, o->loops);
            r->at++;
        }
    }
    return o->loops || r->at <= frames;
}

static int32_t bus[2 * MOST], wet[MOST];

/* a side's share (Q12) under its class's level (Q12) and its fade (Q16) */
static int32_t gain_of(int32_t g, int32_t level, int32_t fade) { return (int32_t)(((int64_t)g * level >> 12) * fade >> 16); }

static void voice_play(struct voice *o, int m, int first)
{
    int32_t d = s.level[o->cls], fade0 = o->fade, g0[2], g1[2];
    int dies = 0;

    if (first && o->fall) {
        o->fade -= o->fall;
        if (o->fade <= 0)
            o->fade = 0, dies = 1;
    }
    g0[0] = gain_of(o->g[0], d, fade0), g0[1] = gain_of(o->g[1], d, fade0);
    if (o->placed && first) {          /* where it is now, once a tick */
        struct sp_heard h;
        uint32_t near = o->n >= SFX_RECORDING ? u16(entry(o->n - SFX_RECORDING) + 14) : recipes[o->n].near;
        for (int k = 0; k < 3; k++)
            o->p[k] += o->v[k] / (16 * FLOP_HZ);
        sp_hear(&s.ear, o->p, o->v, (int32_t)near * FX_M, &h);
        o->g[0] = h.gain[0], o->g[1] = h.gain[1], o->air = h.cut;
        o->pitch = (int32_t)((int64_t)o->own * h.pitch >> 16);
    }
    g1[0] = gain_of(o->g[0], d, o->fade), g1[1] = gain_of(o->g[1], d, o->fade);
    for (int b = 0; b < m && o->live; b += SFX_BLOCK) {
        int32_t mono[SFX_BLOCK] = { 0 };
        int n = m - b < SFX_BLOCK ? m - b : SFX_BLOCK;
        int alive = o->n >= SFX_RECORDING ? recording_block(o, mono, n) : recipe_block(o, mono, n);
        for (int i = 0; i < n; i++) {
            int32_t x = o->placed ? sp_low(&o->airlow, mono[i], o->air) : mono[i];
            int32_t gl = (int32_t)(g0[0] + ((int64_t)g1[0] - g0[0]) * i / n), gr = (int32_t)(g0[1] + ((int64_t)g1[1] - g0[1]) * i / n);
            bus[2 * (b + i)] = add(bus[2 * (b + i)], (int64_t)x * gl >> 12);
            bus[2 * (b + i) + 1] = add(bus[2 * (b + i) + 1], (int64_t)x * gr >> 12);
            if (o->room)
                wet[b + i] = add(wet[b + i], (int64_t)x * ((int64_t)gl + gr) * o->room >> 21);
        }
        o->t += (uint32_t)n;
        g0[0] = g1[0], g0[1] = g1[1];
        o->live = (uint8_t)alive;
    }
    if (dies)
        o->live = 0;
}

#if SFX_ROOM
static void room_play(int m)
{
    struct room *r = &s.room;
    for (int i = 0; i < m; i++) {
        int32_t x = wet[i] >> 2;
        for (int side = 0; side < 2; side++) {
            int32_t y = 0;
            for (int c = 0; c < 4; c++) {
                int k = side * 4 + c, o = r->comb[k][r->ci[k]];
                int32_t in;
                r->st[k] = o + (int32_t)((int64_t)(r->st[k] - o) * r->damp >> 16);
                in = x + (int32_t)((int64_t)r->st[k] * r->fb >> 16);
                r->comb[k][r->ci[k]] = (int16_t)sfx_clip16(in);
                r->ci[k] = (uint16_t)(r->ci[k] + 1 == r->len[k] ? 0 : r->ci[k] + 1);
                y += o;
            }
            for (int a = side * 2; a < side * 2 + 2; a++) {
                int32_t o = r->ap[a][r->ai[a]];
                r->ap[a][r->ai[a]] = (int16_t)sfx_clip16(y + (o >> 1));
                r->ai[a] = (uint16_t)(r->ai[a] + 1 == r->alen[a] ? 0 : r->ai[a] + 1);
                y = o - y;
            }
            bus[2 * i + side] = add(bus[2 * i + side], (int64_t)y * r->wet >> 12);
        }
    }
}
#endif

static void render(int32_t *lr, int m, int first)
{
    for (int i = 0; i < 2 * m; i++)
        bus[i] = 0;
    for (int i = 0; i < m; i++)
        wet[i] = 0;
    if (first) {
        scatter_tick();
        if (s.cut != s.cut_to) {
            s.cut += s.cut_step;
            if ((s.cut_step > 0 && s.cut > s.cut_to) || (s.cut_step < 0 && s.cut < s.cut_to))
                s.cut = s.cut_to;
        }
    }
    for (int v = 0; v < SFX_VOICES; v++) {
        struct voice *o = s.v + v;
        if (!o->live)
            continue;
        if (s.mute >> o->cls & 1) {
            o->live = 0;
            continue;
        }
        voice_play(o, m, first);
    }
#if SFX_ROOM
    if (s.room.wet)
        room_play(m);
#endif
    if (s.cut < 65536)                 /* muffled */
        for (int i = 0; i < 2 * m; i++)
            bus[i] = sp_low(&s.lo[i & 1], bus[i], s.cut);
    else if (m)
        s.lo[0] = bus[2 * m - 2], s.lo[1] = bus[2 * m - 1];
    if (s.ceiling)
        sfx_limit(bus, m, s.ceiling, &s.limit);
    for (int i = 0; i < 2 * m; i++)
        lr[i] = add(lr[i], bus[i]);
}

void sfx_render(int32_t *lr, int n)
{
    for (int at = 0; at < n; at += MOST)
        render(lr + 2 * at, n - at < MOST ? n - at : MOST, at == 0);
}

void sfx_limit(int32_t *lr, int n, int32_t ceil, int32_t *gain)
{
    for (int b = 0; b < n; b += SFX_BLOCK) {
        int m = n - b < SFX_BLOCK ? n - b : SFX_BLOCK;
        int32_t peak = 0, want;
        for (int i = 0; i < 2 * m; i++) {
            int32_t a = lr[2 * b + i];
            a = a < 0 ? (a == INT32_MIN ? INT32_MAX : -a) : a;
            peak = a > peak ? a : peak;
        }
        want = (int32_t)((int64_t)peak * *gain >> 16) > ceil ? (int32_t)((int64_t)ceil * 65536 / peak) : *gain;
        if (want < *gain)
            *gain = want;              /* at once */
        else {
            *gain += (65536 - *gain) / 64 + (*gain < 65536);   /* back over about 40 ms */
            *gain = *gain > 65536 ? 65536 : *gain;
            if ((int32_t)((int64_t)peak * *gain >> 16) > ceil)
                *gain = (int32_t)((int64_t)ceil * 65536 / peak);   /* but never back past the ceiling */
        }
        *gain = *gain < 1 ? 1 : *gain > 65536 ? 65536 : *gain;
        for (int i = 0; i < 2 * m; i++)
            lr[2 * b + i] = (int32_t)((int64_t)lr[2 * b + i] * *gain >> 16);
    }
}
