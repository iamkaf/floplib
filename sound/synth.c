/* sound/synth.c: the music (synth.h), sample by sample, in integers.

   The section, little-endian, as pack/tunes.py makes it:
     u32 rate                the FLOP_RATE it was made for
     u32 inc[12]             a phase step (a turn is 2^32) for each note of
                             MIDI's octave 120 to 131 at that rate; a note
                             an octave lower, half
     u8  instruments, each 48 bytes:
       u8 wave (SINE .. NOISE below), u8 0, u16 gain (Q12)
       u32 attack            the envelope's rise a sample, Q24 of full
       u32 decay             its fall toward the sustain, a multiplier a sample, Q30
       u32 sustain           Q24 of full
       u32 release           its fall once let go, a multiplier a sample, Q30
       u32 ratio             the bending sine's pitch over the note's, Q16
       u32 index             how far it bends the phase at full envelope:
                             a turn is 2^32, times its Q14 sine, >> 14
       u32 detune            the second oscillator's pitch over the note's, Q16; 0 none
       u16 lo, hi            the low-pass's coefficient, Q16: lo at no
                             envelope, hi at full (65535 open)
       u16 vib, 0            the vibrato's depth, Q16 of the note's step
       u32 vrate             its phase step
       u32 0
     u8  pieces, each:
       its name, NUL-ended
       u32 step              samples a step
       u16 left, right       the echo's delays, samples (each < SY_ECHO)
       u16 feedback, wet, damp   Q16: how much of the echo goes round
                             again, how much of it is heard, and the
                             low-pass in its loop
       u8  channels, each:
         u8 instrument, i8 pan (-127 left .. 127 right), u16 gain (Q12)
         u8 layer (0 always heard, 1 .. 7 as sy_layers says), u8 0
         u16 steps, then a byte each: 0 the note before held on, 1 a
         rest (let go), else MIDI's note + 2 */

#include "floplib.h"
#include "base/fix.h"
#include "sound/synth.h"

enum { SINE, TRIANGLE, SQUARE, SAW, NOISE };

struct inst {
    uint8_t wave;
    uint16_t gain, lo, hi, vib;
    uint32_t attack, decay, sustain, release, ratio, index, detune, vrate;
};
struct chan { uint8_t inst, layer; int8_t pan; uint16_t gain, steps; const uint8_t *step; };
struct piece {
    const char *name;
    uint32_t step;
    uint16_t left, right, feedback, wet, damp;
    uint8_t nchan;
    struct chan chan[SY_CHANNELS];
};

static uint32_t inc[12];
static struct inst inst[SY_INSTRUMENTS];
static struct piece piece[SY_PIECES];
static int ninst, npieces;

static struct {                        /* the state: hashed, and new with sy_reset */
    struct voice {
        uint8_t stage, note, pad[2];   /* stage: 0 silent, 1 rising, 2 falling to the sustain, 3 let go */
        int32_t env, lp;               /* env Q24 */
        uint32_t ph, ph2, mph, vph;
    } v[SY_CHANNELS][2];
    uint8_t cur[SY_CHANNELS];          /* each channel's voice sounding now */
    uint16_t pos[SY_CHANNELS];         /* its step */
    int16_t now, next, room;           /* the piece playing, the one asked for (-1 none), the last that played: its echo */
    uint32_t at;                       /* samples into the step */
    int32_t fade, fade_by;             /* the piece's own level, Q24, and its fall a sample while another waits */
    int32_t level, aim, level_by;      /* the whole music's level, Q24, its aim and its step a sample */
    int32_t lay[SY_CHANNELS];          /* each channel's layer's level, Q24 */
    int32_t lay_by;                    /* their step a sample */
    uint32_t mask;                     /* the layers heard */
    uint32_t seed;
    int32_t dl, dr;                    /* the echo's low-passes */
    uint16_t w;                        /* where the echo writes */
    int16_t echo[2][SY_ECHO];
} s;

/* ---------------------------------------------------------------- load */

static const uint8_t *rp, *rend;
static int bad;

static uint32_t take(int n)
{
    uint32_t v = 0;
    if (rend - rp < n) {
        bad = 1;
        return 0;
    }
    for (int i = 0; i < n; i++)
        v |= (uint32_t)*rp++ << (8 * i);
    return v;
}

int sy_load(const uint8_t *p, uint32_t n)
{
    rp = p, rend = p + n, bad = 0;
    ninst = npieces = 0;
    if (!p || take(4) != FLOP_RATE)
        return 1;
    for (int k = 0; k < 12; k++)
        inc[k] = take(4);
    ninst = (int)take(1);
    if (ninst > SY_INSTRUMENTS)
        return ninst = 0, 1;
    for (int i = 0; i < ninst; i++) {
        struct inst *t = inst + i;
        t->wave = (uint8_t)take(1), take(1), t->gain = (uint16_t)take(2);
        t->attack = take(4), t->decay = take(4), t->sustain = take(4), t->release = take(4);
        t->ratio = take(4), t->index = take(4), t->detune = take(4);
        t->lo = (uint16_t)take(2), t->hi = (uint16_t)take(2), t->vib = (uint16_t)take(2), take(2);
        t->vrate = take(4), take(4);
        if (t->wave > NOISE || !t->attack)
            bad = 1;
    }
    npieces = (int)take(1);
    if (bad || npieces > SY_PIECES)
        return npieces = 0, 1;
    for (int k = 0; k < npieces; k++) {
        struct piece *q = piece + k;
        q->name = (const char *)rp;
        while (rp < rend && *rp)
            rp++;
        if (rp++ >= rend)
            return npieces = 0, 1;
        q->step = take(4);
        q->left = (uint16_t)take(2), q->right = (uint16_t)take(2);
        q->feedback = (uint16_t)take(2), q->wet = (uint16_t)take(2), q->damp = (uint16_t)take(2);
        q->nchan = (uint8_t)take(1);
        if (q->nchan > SY_CHANNELS || !q->step || q->left >= SY_ECHO || q->right >= SY_ECHO || !q->left || !q->right)
            bad = 1;
        for (int c = 0; !bad && c < q->nchan; c++) {
            struct chan *h = q->chan + c;
            h->inst = (uint8_t)take(1), h->pan = (int8_t)take(1), h->gain = (uint16_t)take(2);
            h->layer = (uint8_t)take(1), take(1);
            h->steps = (uint16_t)take(2);
            h->step = rp;
            if (h->inst >= ninst || h->layer > 7 || !h->steps || rend - rp < h->steps)
                bad = 1;
            else
                rp += h->steps;
        }
        if (bad)
            return npieces = 0, 1;
    }
    return rp != rend ? (npieces = 0, 1) : 0;
}

int sy_pieces(void) { return npieces; }

int sy_find(const char *name)
{
    for (int k = 0; k < npieces; k++) {
        const char *a = piece[k].name, *b = name;
        while (*a && *a == *b)
            a++, b++;
        if (*a == *b)
            return k;
    }
    return -1;
}

/* ---------------------------------------------------------------- play */

void sy_reset(void)
{
    uint8_t *p = (uint8_t *)&s;
    for (uint32_t i = 0; i < sizeof s; i++)
        p[i] = 0;
    s.now = s.next = s.room = -1;
    s.level = s.aim = 1 << 24;
    s.seed = 0x9e3779b9u;
    s.mask = 1, s.lay_by = 1 << 24;
}

void sy_layers(uint32_t mask, int ticks)
{
    s.mask = mask | 1;
    s.lay_by = ticks > 0 ? (1 << 24) / (ticks * FLOP_SAMPLES) + 1 : 1 << 24;
}

int sy_playing(void) { return s.next; }

void sy_play(int n, int ticks)
{
    n = n >= 0 && n < npieces ? n : -1;
    if (n == s.next)
        return;
    s.next = (int16_t)n;
    s.fade_by = ticks > 0 ? (1 << 24) / (ticks * FLOP_SAMPLES) + 1 : 1 << 24;
}

void sy_level(int q12, int ticks)
{
    s.aim = q12 << 12;
    s.level_by = ticks > 0 ? (s.aim - s.level) / (ticks * FLOP_SAMPLES) : s.aim - s.level;
    if (!s.level_by)
        s.level_by = s.aim > s.level ? 1 : -1;
}

static void let_go(struct voice *v)
{
    if (v->stage)
        v->stage = 3;
}

/* Each channel's step at s.pos: a note begun on the other voice, the one before let go; a rest; or held. */
static void steps(const struct piece *q)
{
    for (int c = 0; c < q->nchan; c++) {
        uint8_t b = q->chan[c].step[s.pos[c]];
        struct voice *v;
        if (!b)
            continue;
        let_go(&s.v[c][s.cur[c]]);
        if (b == 1)
            continue;
        s.cur[c] ^= 1;
        v = &s.v[c][s.cur[c]];
        *v = (struct voice){ 0 };
        v->stage = 1, v->note = (uint8_t)(b - 2);
    }
}

static void start(int n)
{
    for (int c = 0; c < SY_CHANNELS; c++) {
        let_go(&s.v[c][0]), let_go(&s.v[c][1]);
        s.pos[c] = 0;
    }
    s.now = (int16_t)n, s.at = 0, s.fade = 1 << 24;
    for (int c = 0; n >= 0 && c < piece[n].nchan; c++)
        s.lay[c] = s.mask >> piece[n].chan[c].layer & 1 ? 1 << 24 : 0;
    if (n >= 0)
        s.room = (int16_t)n, steps(piece + n);
}

static int32_t wave(int w, uint32_t ph)
{
    switch (w) {
    case SINE:
        return fx_sin(ph >> 16) * 2;
    case TRIANGLE: {
        uint32_t t = ph >> 16;
        return (int32_t)(t < 32768 ? t : 65535 - t) * 2 - 32768;
    }
    case SQUARE:
        return ph >> 31 ? -24000 : 24000;
    case SAW:
        return (int32_t)(ph >> 16) - 32768;
    }
    s.seed = s.seed * 1664525u + 1013904223u;
    return (int32_t)(s.seed >> 16) - 32768;
}

/* One sample of a voice, Q15, or 0 once it has fallen silent. */
static int32_t sound(struct voice *v, const struct inst *t)
{
    uint32_t step = inc[v->note % 12] >> (10 - v->note / 12 > 0 ? 10 - v->note / 12 : 0), off = 0;
    int32_t x, c;

    switch (v->stage) {
    case 1:
        v->env += (int32_t)t->attack;
        if (v->env >= 1 << 24)
            v->env = 1 << 24, v->stage = 2;
        break;
    case 2:
        v->env = (int32_t)t->sustain + (int32_t)((i64)(v->env - (int32_t)t->sustain) * t->decay >> 30);
        break;
    case 3:
        v->env = (int32_t)((i64)v->env * t->release >> 30);
        if (v->env < 1 << 10)
            return v->stage = 0, v->env = 0, 0;
        break;
    default:
        return 0;
    }
    if (t->vib) {
        v->vph += t->vrate;
        step += (uint32_t)((i64)step * t->vib * fx_sin(v->vph >> 16) >> 30);
    }
    v->ph += step;
    if (t->index) {
        v->mph += (uint32_t)((uint64_t)step * t->ratio >> 16);
        off = (uint32_t)((i64)fx_sin(v->mph >> 16) * (int32_t)(t->index >> 8) * (v->env >> 8) >> 22);
    }
    x = wave(t->wave, v->ph + off);
    if (t->detune) {
        v->ph2 += (uint32_t)((uint64_t)step * t->detune >> 16);
        x = (x + wave(t->wave, v->ph2 + off)) / 2;
    }
    c = t->lo + (int32_t)(((int32_t)t->hi - t->lo) * (i64)(v->env >> 8) >> 16);
    v->lp += (int32_t)((i64)(x - v->lp) * c >> 16);
    return (int32_t)((i64)v->lp * (v->env >> 9) >> 15);
}

void sy_render(int32_t *lr, int n)
{
    const struct piece *q;

    for (int i = 0; i < n; i++) {
        int32_t l = 0, r = 0, el, er;
        if (s.next != s.now) {         /* another asked for: this one fades, then it begins */
            s.fade -= s.fade_by;
            if (s.fade <= 0 || s.now < 0)
                start(s.next);
        }
        if (s.level != s.aim) {
            s.level += s.level_by;
            if ((s.level_by > 0 && s.level > s.aim) || (s.level_by < 0 && s.level < s.aim))
                s.level = s.aim;
        }
        q = s.now >= 0 ? piece + s.now : 0;
        if (q && ++s.at >= q->step) {
            s.at = 0;
            for (int c = 0; c < q->nchan; c++)
                s.pos[c] = (uint16_t)((s.pos[c] + 1) % q->chan[c].steps);
            steps(q);
        }
        for (int c = 0; q && c < q->nchan; c++) {
            const struct chan *h = q->chan + c;
            const struct inst *t = inst + h->inst;
            int32_t o = 0;
            int32_t want = s.mask >> h->layer & 1 ? 1 << 24 : 0;
            for (int k = 0; k < 2; k++)
                o += sound(&s.v[c][k], t);
            if (s.lay[c] != want)      /* its layer easing in or out */
                s.lay[c] = s.lay[c] < want ? (s.lay[c] + s.lay_by > want ? want : s.lay[c] + s.lay_by)
                                           : (s.lay[c] - s.lay_by < want ? want : s.lay[c] - s.lay_by);
            o = (int32_t)((i64)o * t->gain * h->gain >> 24);
            o = (int32_t)((i64)o * s.lay[c] >> 24);
            l += o * (128 - h->pan) >> 8, r += o * (128 + h->pan) >> 8;
        }
        {                              /* the piece's fade and the music's level */
            i64 k = (i64)(s.fade < 0 ? 0 : s.fade) * s.level >> 24;
            l = (int32_t)(l * k >> 24), r = (int32_t)(r * k >> 24);
        }
        if (s.room >= 0) {             /* the echo, the two sides crossed; it rings on after a piece */
            const struct piece *e = piece + s.room;
            uint16_t al = (uint16_t)((s.w - e->left) & (SY_ECHO - 1)), ar = (uint16_t)((s.w - e->right) & (SY_ECHO - 1));
            el = s.echo[0][al], er = s.echo[1][ar];
            s.dl += (int32_t)((i64)(r + ((i64)er * e->feedback >> 16) - s.dl) * e->damp >> 16);
            s.dr += (int32_t)((i64)(l + ((i64)el * e->feedback >> 16) - s.dr) * e->damp >> 16);
            s.echo[0][s.w] = (int16_t)(s.dl > 32767 ? 32767 : s.dl < -32768 ? -32768 : s.dl);
            s.echo[1][s.w] = (int16_t)(s.dr > 32767 ? 32767 : s.dr < -32768 ? -32768 : s.dr);
            s.w = (uint16_t)((s.w + 1) & (SY_ECHO - 1));
            l += (int32_t)((i64)el * e->wet >> 16), r += (int32_t)((i64)er * e->wet >> 16);
        }
        lr[2 * i] += l, lr[2 * i + 1] += r;
    }
}

uint32_t sy_hash(void)
{
    const uint8_t *p = (const uint8_t *)&s;
    uint32_t h = 0x811c9dc5u;

    for (uint32_t i = 0; i < sizeof s; i++)
        h = (h ^ p[i]) * 0x01000193u;
    return h;
}
