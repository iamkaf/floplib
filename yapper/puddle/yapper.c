/* yapper.c: puddle's API: its presets, the text's way through the stages,
   and the radio; see yapper.h and internal.h. The synth is synth.c.
   Freestanding C, no C library. */

#include "synth.h"

#define TICK 21                 /* control steps between checks for the end: 1/60 s */
#define TAG  0x31485059u        /* "YPH1", a phrase table's first four bytes */

/* ------------------------------------------------------------------ presets */

const yap_voice yap_man = {
    .pitch = 128, .range = 70, .pace = 95, .tract = 128, .oq = 150, .tilt = 255,
    .breath = 20, .flutter = 10, .volume = 219, .pause = 100,
};
const yap_voice yap_woman = {
    .pitch = 196, .range = 100, .pace = 90, .tract = 150, .oq = 150, .tilt = 255,
    .breath = 20, .flutter = 8, .volume = 151, .style = YAP_WOMAN, .pause = 100,
};
const yap_voice yap_child = {
    .pitch = 270, .range = 120, .pace = 86, .tract = 176, .oq = 200, .tilt = 56,
    .breath = 70, .flutter = 16, .volume = 130, .b1 = 200, .soft = 160,
    .style = YAP_WOMAN | YAP_SMOOTH, .pause = 100,
};
const yap_voice yap_elder = {
    .pitch = 132, .range = 44, .pace = 116, .tract = 132, .oq = 190, .tilt = 44,
    .breath = 130, .flutter = 16, .tremor = 40, .volume = 172, .style = YAP_SMOOTH,
    .pause = 120,
};
const yap_voice yap_giant = {
    .pitch = 70, .range = 26, .pace = 126, .tract = 96, .oq = 150, .tilt = 44,
    .breath = 60, .flutter = 4, .tremor = 6, .volume = 231, .style = YAP_SMOOTH,
    .pause = 130,
};
const yap_voice yap_robot = {
    .pitch = 110, .range = 0, .pace = 100, .tract = 124, .oq = 96, .tilt = 120,
    .volume = 196,
};

/* ------------------------------------------------------------------ the radio
   Over a channel (radio 1 to 3): the telephone band, 400 Hz to 3.4 kHz,
   four Butterworth stages, so the fundamental goes as it does on a radio; a
   transmitter's soft saturation; a faint carrier hiss in the band while it
   is keyed; a burst of squelch as it keys on and as it keys off.
   2 is a narrower band (600 Hz to 2.8 kHz), harder driven, with a louder
   carrier and the honk of a small speaker (a resonance at 1.7 kHz); 3 is
   harder still, with a plain carrier and the crackle of a weak signal.
   Each row: drive (/2), the limit, the carrier's shift, the honk (/8),
   crackle, make-up gain (/256). */
#define RADIO_ON  (44100 * 70 / 1000)           /* samples of squelch as the channel opens */
#define RADIO_OFF (44100 * 110 / 1000)          /* and as it closes, after the last word */
#define HP400 15737, -31474, 15737, -31448, 15115   /* Q14 */
static const int16_t radio_k[3][6] = {
    { 4, 12000, 10, 0, 0, 555 },
    { 10, 7000, 8, 6, 0, 465 },
    { 18, 5000, 7, 8, 1, 305 },
};

static int32_t channel(yapper *y, int32_t s, int32_t n, int closing)
{
    /* Each filter is two of the four stages: stage i is c[i >> 1]. */
    static const int16_t wide[2][5] = { { HP400 },                           /* high-pass 400 Hz, */
                                        { 709, 1418, 709, -21814, 8267 } };  /* low-pass 3.4 kHz */
    static const int16_t thin[2][5] = { { 15423, -30846, 15423, -30789, 14518 },   /* 600 Hz */
                                        { 505, 1009, 505, -23688, 9323 } };        /* 2.8 kHz */
    static const int16_t honk[5] = { 630, 0, -630, -30589, 15124 };            /* band-pass 1.7 kHz, Q 3 */
    const int16_t *k = radio_k[y->radio - 1];
    const int16_t (*c)[5] = y->radio > 1 ? thin : wide;
    int32_t (*rq)[4] = y->rq;
    int32_t x, i, h, m;

    x = s + (y->rsq > 0 || closing ? n >> 6 : n >> k[2]);  /* the carrier, a burst as it keys on and off */
    y->rsq -= y->rsq > 0;
    if (k[4] && (n & 0x1fff) == 0x1000)         /* a weak signal's crackle: a pop now and then */
        x += n > 0 ? 2500 : -2500;
    x = x * k[0] / 2;                           /* driven, and softly limited */
    x = (int32_t)((int64_t)x * k[1] / (k[1] + (x < 0 ? -x : x)));
    for (i = 0; i < 4; i++) {
        const int16_t *b = c[i >> 1];
        int32_t o = (int32_t)((b[0] * ((int64_t)x + rq[i][1]) + b[1] * (int64_t)rq[i][0]
                               - b[3] * (int64_t)rq[i][2] - b[4] * (int64_t)rq[i][3]) >> 14);
        rq[i][1] = rq[i][0];
        rq[i][0] = x;
        rq[i][3] = rq[i][2];
        rq[i][2] = o;
        x = o;
    }
    h = (int32_t)((honk[0] * ((int64_t)x - rq[4][1]) - honk[3] * (int64_t)rq[4][2] - honk[4] * (int64_t)rq[4][3]) >> 14);
    rq[4][1] = rq[4][0];
    rq[4][0] = x;
    rq[4][3] = rq[4][2];
    rq[4][2] = h;
    x += h * k[3] / 8;                          /* a small speaker's honk */
    x = x * k[5] >> 8;                          /* as loud as it went in */
    m = x < 0 ? -x : x;                         /* the peaks the band sharpened, held by */
    if (m > 3000) {                             /* a soft knee at 3000, 2000 more at most */
        m = 3000 + (int32_t)((int64_t)(m - 3000) * 2000 / (2000 + m - 3000));
        x = x < 0 ? -m : m;
    }
    return x;
}

/* ------------------------------------------------------------------ the phrase table (FORMAT.md) */

static uint32_t u32at(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* The longest record a voice can use: YAP_SEGS sounds of three bytes each,
   a 0xFE after each of the most words a text holds, and the 0xFF. Under
   the hash of no words, the timing record: an entry for each other phrase. */
#define RECORD_MAX (3 * YAP_SEGS + YAP_TEXT / 2 + 1)

int yap_phrases(yapper *y, const uint8_t *d, uint32_t size)
{
    uint32_t n, i, base;

    y->table = 0;
    y->table_size = 0;
    if (!d)
        return 0;
    if (size < 12 || u32at(d) != TAG || (n = u32at(d + 4)) > (size - 12) / 8)
        return -1;
    base = 12 + 8 * n;
    if (u32at(d + 8 + 4 * n) != 0 || u32at(d + 8 + 8 * n) != size - base)
        return -1;
    for (i = 1; i < n; i++)
        if (u32at(d + 8 + 4 * i) <= u32at(d + 4 + 4 * i))
            return -1;                          /* hashes, strictly ascending */
    for (i = 0; i < n; i++) {
        uint32_t at = u32at(d + 8 + 4 * n + 4 * i), end = u32at(d + 12 + 4 * n + 4 * i);
        if (end < at)
            return -1;                          /* offsets, never falling */
        if (end - at > (u32at(d + 8 + 4 * i) == 2166136261u ? 1 + 6 * (n - 1) : RECORD_MAX))
            return -1;                          /* records no voice could use */
    }
    y->table = d;
    y->table_size = size;
    return 0;
}

/* ------------------------------------------------------------------ saying */

/* Silence at once. The source's phase, jitter, shimmer, flutter and tremor
   carry on, as a voice goes on from one line to the next. */
static void silence(yapper *y)
{
    uint32_t i;

    y->busy = 0;
    y->nseg = y->at = y->left = y->total = 0;
    y->av = y->avs = y->ah = y->af = y->src = y->src2 = y->warm = 0;
    y->bar[0] = y->bar[1] = y->uprev = y->n1 = y->n2 = y->nx[0] = y->nx[1] = y->np = y->hp = y->hpx = 0;
    y->hushed = 0;
    y->lvl = 256;
    y->radio = y->rsq = y->rtail = 0;
    for (i = 0; i < 20; i++)
        y->rq[i >> 2][i & 3] = 0;
    for (i = 0; i < 24; i++)
        y->z[i >> 1][i & 1] = 0;
}

void yap_reset(yapper *y)
{
    uint32_t i;

    silence(y);
    y->table = 0;
    y->table_size = 0;
    y->len = 0;
    y->seed = 1;
    y->phase = y->jit = y->inc = y->trem = 0;
    y->steps = y->step = 0;
    y->f0 = 0;
    y->wob[0] = y->wob[1] = 0;
    y->shim = 256;
    for (i = 0; i < 36; i++)
        y->k[i / 3][i % 3] = 0;
}

int yap_say(yapper *y, const yap_voice *v, const char *text, uint32_t n)
{
    uint32_t i;
    int depth;

    if (!v || !text) {
        silence(y);
        return 0;
    }
    y->v = *v;
    if (y->v.pitch < 20) y->v.pitch = 20;
    if (y->v.pitch > 1000) y->v.pitch = 1000;
    if (y->v.b1 > 1000) y->v.b1 = 1000;
    if (y->v.radio > 3) y->v.radio = 3;
    if (!y->v.oq) y->v.oq = 1;

    for (i = 0; i < n && i < YAP_TEXT && text[i]; i++)
        y->page[i] = text[i];
    y->page[i] = 0;
    y->len = n = i;                             /* n: the bytes taken */
    /* What is in brackets is how it is said, not what: blanked where it
       stands, so every word keeps its place. */
    for (i = 0, depth = 0; y->page[i]; i++) {
        int open = y->page[i] == '(' || y->page[i] == '[', close = y->page[i] == ')' || y->page[i] == ']';
        depth += open;
        if (depth)
            y->page[i] = ' ';
        if (close && depth)
            depth--;
    }

    y->nseg = (uint32_t)mp_front(y->page, y->table, y->seg, YAP_SEGS);
    if (y->nseg + 1 >= YAP_SEGS)                /* the front ran out of room (giving back a last breath */
        y->len = y->seg[y->nseg - 1].pos;       /* before nothing): the text ends at the last word said */
    mp_prosody(y->seg, (int)y->nseg, &y->v);

    y->radio = y->v.radio;
    y->rsq = y->radio ? RADIO_ON : 0;
    y->rtail = y->radio ? RADIO_OFF : 0;
    y->busy = 1;
    y->lvl = 256;
    y->hushed = 0;
    y->steps = y->step = 0;
    y->seed = 1;                                /* the same text, the same sound */
    mp_synth_start(y);
    return (int)n;
}

void yap_hush(yapper *y)
{
    y->at = y->nseg;
    y->left = 0;
    y->hushed = 1;
}

uint32_t yap_reached(const yapper *y)
{
    return y->busy && y->at < y->nseg ? y->seg[y->at].pos : y->len;
}

int yap_mouth(const yapper *y)
{
    return y->busy && y->at < y->nseg && MP_VOWEL(y->seg[y->at].ph);
}

int yap_busy(const yapper *y)
{
    return y->busy;
}

/* ------------------------------------------------------------------ sound */

/* n samples into mix (at gain) or out. */
static void run(yapper *y, int32_t *mix, int16_t *out, uint32_t n, int32_t gain)
{
    uint32_t i;

    for (i = 0; i < n; i++) {
        int32_t s;
        if (y->busy && !y->step) {
            /* Every 1/60 s from the start of the text: once the words are
               said and the voice is quiet, stop. A hush fades out first. */
            if (y->steps && y->steps % TICK == 0 && y->at >= y->nseg && y->av + y->ah + y->af + y->avs < 8
                && (!y->radio || y->rtail <= 0))
                silence(y);
            else {
                mp_synth_control(y);
                if (y->lvl <= 0)
                    silence(y);
            }
        }
        if (!y->busy) {
            if (out)
                for (; i < n; i++)
                    out[i] = 0;
            return;
        }
        s = mp_synth_sample(y);
        s = (int32_t)((int64_t)s * y->v.volume * y->lvl >> 14);
        if (y->radio) {
            int closing = y->at >= y->nseg && y->rtail > 0;   /* the words are said: the squelch as it closes */
            y->rtail -= closing;
            s = channel(y, s, mp_noise(y), closing);
        }
        s = (int32_t)((int64_t)s * gain >> 8);
        if (++y->step == BLK) {
            y->step = 0;
            y->steps++;
        }
        if (mix)
            mix[i] += s;
        else
            out[i] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
    }
}

void yap_mix(yapper *y, int32_t *mix, uint32_t n, int32_t gain)
{
    run(y, mix, 0, n, gain);
}

void yap_render(yapper *y, int16_t *out, uint32_t n)
{
    run(y, 0, out, n, 256);
}
