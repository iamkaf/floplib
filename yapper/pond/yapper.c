/* yapper.c: pond's API, its presets, and its synthesizer: segments to
   samples (internal.h says how the stages hand a text on).

   Each sound's spectrum is a unit learnt from CMU ARCTIC's recordings of
   slt (model.c): twelve points,
   six for each half of the sound, each point a mel-cepstrum (order 24,
   alpha 0.42), five bands' aperiodicity and the voicing. A sound between
   two others the training heard often enough has its own triphone unit;
   otherwise its first half comes from the diphone with the sound before it
   and its second from the diphone with the sound after, the jump where
   they meet spread over both halves. The points stretch to the sound's
   length.

   Every 2 ms the synthesizer reads the spectrum where it is, and in
   between it glides. A pulse train at the pitch and white noise are mixed
   in five bands by the aperiodicity, and go through an MLSA filter (Imai
   1983; SPTK's mlsadf, Pade order 7) in integers, at 16 kHz. A polyphase
   filter takes that to 44.1 kHz. The pitch runs straight between anchors a
   quarter and three quarters of the way through each vowel, but for a
   yes-or-no question's last, which rises to the end.

   The tract field warps the spectrum: the filter's all-pass constant
   moves from slt's 0.42, so a tract of 128 scales the formants by
   128 / 150, as a man's are to a woman's. */

#include "internal.h"
#include "model.h"

#define FS      16000
#define TICK    32              /* 16 kHz samples between control updates: 2 ms */
#define ORDER   24
#define PD      7               /* the Pade approximant's order */
#define PAU     40
#define TAG     0x31485059u     /* "YPH1" */
#define HUSH    75              /* 65536 over 20 ms */
#define TAIL    441             /* 44.1 kHz samples after the last sound: 10 ms */
#define HELD    (400 * 16u)     /* a table's pause longer than 400 ms holds silence in its middle */

/* ------------------------------------------------------------------ presets */

const yap_voice yap_woman = {
    .pitch = 171, .range = 135, .pace = 76, .tract = 150, .tilt = 128, .flutter = 8,
    .volume = 96, .style = YAP_WOMAN, .pause = 100,
};
const yap_voice yap_man = {
    .pitch = 112, .range = 120, .pace = 80, .tract = 128, .tilt = 120, .flutter = 10,
    .volume = 90, .pause = 100,
};
const yap_voice yap_child = {
    .pitch = 270, .range = 150, .pace = 72, .tract = 176, .tilt = 136, .flutter = 12,
    .volume = 83, .style = YAP_WOMAN, .pause = 100,
};
const yap_voice yap_elder = {
    .pitch = 150, .range = 90, .pace = 96, .tract = 140, .tilt = 112, .breath = 90,
    .flutter = 24, .tremor = 50, .volume = 78, .pause = 120,
};
const yap_voice yap_giant = {
    .pitch = 70, .range = 60, .pace = 104, .tract = 100, .tilt = 104, .breath = 30,
    .flutter = 6, .volume = 74, .pause = 130,
};
const yap_voice yap_robot = {
    .pitch = 110, .range = 0, .pace = 84, .tract = 136, .tilt = 128, .volume = 91,
};

/* ------------------------------------------------------------------ the radio (drop's)
   Over a channel (radio 1 to 3): the telephone band, 400 Hz to 3.4 kHz,
   four Butterworth stages; a transmitter's soft saturation; a faint
   carrier hiss while it is keyed; a burst of squelch as it keys on and
   off. 2 is narrower and harder driven, with a small speaker's honk; 3 is
   harder still, with the crackle of a weak signal. Each row: drive (/2),
   the limit, the carrier's shift, the honk (/8), crackle, make-up gain. */
#define RADIO_ON  (44100 * 70 / 1000)
#define RADIO_OFF (44100 * 110 / 1000)
#define HP400 15737, -31474, 15737, -31448, 15115   /* Q14 */
static const int16_t radio_k[3][6] = {
    { 4, 12000, 10, 0, 0, 555 },
    { 10, 7000, 8, 6, 0, 465 },
    { 18, 5000, 7, 8, 1, 305 },
};

static int32_t channel(yapper *y, int32_t s, int32_t n, int closing)
{
    static const int32_t wide[4][5] = { { HP400 }, { HP400 },
                                        { 709, 1418, 709, -21814, 8267 },
                                        { 709, 1418, 709, -21814, 8267 } };
    static const int32_t thin[4][5] = { { 15423, -30846, 15423, -30789, 14518 },
                                        { 15423, -30846, 15423, -30789, 14518 },
                                        { 505, 1009, 505, -23688, 9323 },
                                        { 505, 1009, 505, -23688, 9323 } };
    static const int32_t honk[5] = { 630, 0, -630, -30589, 15124 };
    const int16_t *k = radio_k[y->radio - 1];
    const int32_t (*c)[5] = y->radio > 1 ? thin : wide;
    int32_t (*rq)[4] = y->rq;
    int32_t x, i, h, m;

    x = s + (y->rsq > 0 || closing ? n >> 6 : n >> k[2]);
    y->rsq -= y->rsq > 0;
    if (k[4] && (n & 0x1fff) == 0x1000)
        x += n > 0 ? 2500 : -2500;
    x = x * k[0] / 2;
    x = (int32_t)((int64_t)x * k[1] / (k[1] + (x < 0 ? -x : x)));
    for (i = 0; i < 4; i++) {
        int32_t o = (int32_t)((c[i][0] * ((int64_t)x + rq[i][1]) + c[i][1] * (int64_t)rq[i][0]
                               - c[i][3] * (int64_t)rq[i][2] - c[i][4] * (int64_t)rq[i][3]) >> 14);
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
    x += h * k[3] / 8;
    x = x * k[5] >> 8;
    m = x < 0 ? -x : x;
    if (m > 3000) {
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

/* ------------------------------------------------------------------ units */

static int phone(const yapper *y, uint32_t i)
{
    return i < y->nseg && y->seg[i].ph < PAU ? y->seg[i].ph : PAU;
}

/* The first segment from i on that sounds (its ms isn't 0), or nseg. */
static uint32_t sounding(const yapper *y, uint32_t i)
{
    while (i < y->nseg && !y->seg[i].ms)
        i++;
    return i;
}

/* Entry e of speaker s's codebook, Q16. */
static void entry(const md_speaker *s, uint32_t e, int32_t *p)
{
    int d;
    e %= s->entries;
    for (d = 0; d < MD_DIM; d++) {
        int32_t q = (int32_t)md_byte(s, s->cb + e * MD_DIM + (uint32_t)d);
        p[d] = s->off[d] + (q - ((q & 128) << 1)) * s->scl[d];
    }
}

/* The twelve points of segment i (nseg: the silence after the end), in
   the voice's speaker's units. */
static void load(const yapper *y, uint32_t i, int32_t (*P)[MD_DIM])
{
    const md_speaker *s = &md_spk[y->who];
    int p = phone(y, i), l = PAU, r = phone(y, sounding(y, i + 1)), k, d;
    uint32_t j, a, b, key, u;

    for (j = i; j > 0;)
        if (y->seg[--j].ms) {
            l = phone(y, j);
            break;
        }
    a = s->tri_at[p];
    b = s->tri_at[p + 1];
    key = (uint32_t)(l * MD_NP + r);
    while (a < b) {                             /* its triphone */
        uint32_t m = a + (b - a) / 2, k2 = md_u16(s, s->trikey + 2 * m);
        if (k2 == key) {
            for (k = 0; k < MD_PTS; k++)
                entry(s, md_u16(s, s->triunit + 2 * (m * MD_PTS + (uint32_t)k)), P[k]);
            return;
        }
        if (k2 < key)
            a = m + 1;
        else
            b = m;
    }
    u = md_u16(s, s->dimap + 2 * (uint32_t)(l * MD_NP + p));     /* the diphone before: its second half */
    for (k = 0; k < 6; k++)
        entry(s, u != 0xffff ? md_u16(s, s->diunit + 2 * (u * MD_PTS + 6 + (uint32_t)k))
                          : md_u16(s, s->half + 2 * ((uint32_t)p * MD_PTS + (uint32_t)k)), P[k]);
    u = md_u16(s, s->dimap + 2 * (uint32_t)(p * MD_NP + r));     /* the diphone after: its first half */
    for (k = 0; k < 6; k++)
        entry(s, u != 0xffff ? md_u16(s, s->diunit + 2 * (u * MD_PTS + (uint32_t)k))
                          : md_u16(s, s->half + 2 * ((uint32_t)p * MD_PTS + 6 + (uint32_t)k)), P[6 + k]);
    for (d = 0; d < MD_DIM; d++) {              /* where they meet, spread the jump */
        int32_t h = (P[6][d] - P[5][d]) / 2;
        for (k = 0; k < 6; k++) {
            P[k][d] += h * (2 * k + 1) / 12;
            P[6 + k][d] -= h * (11 - 2 * k) / 12;
        }
    }
}

/* The point pos samples into a sound n long, Q16. */
static void point(int32_t (*P)[MD_DIM], uint32_t pos, uint32_t n, int32_t *c)
{
    int64_t u = (int64_t)pos * MD_PTS * 65536 / (n ? n : 1) - 32768;
    int32_t j, f, d;
    if (u < 0)
        u = 0;
    if (u > (MD_PTS - 1) * 65536)
        u = (MD_PTS - 1) * 65536;
    j = (int32_t)(u >> 16);
    f = (int32_t)(u & 65535);
    for (d = 0; d < MD_DIM; d++)
        c[d] = j < MD_PTS - 1 ? P[j][d] + (int32_t)((int64_t)(P[j + 1][d] - P[j][d]) * f >> 16) : P[j][d];
}

/* Where (pos samples into the sound at) the track is, Q16: straight from
   point to point, the last point of the sound before and the first of the
   next included, so that nothing jumps where two sounds meet. */
static void track(yapper *y, uint32_t pos, int32_t *c)
{
    uint32_t n = y->segn, a0 = n / 24, a1 = n - n / 24, n2, b0, d;
    const int32_t *from, *to;
    int64_t f, span;

    if (pos >= a0 && pos <= a1) {
        const mp_seg *g = &y->seg[y->at];
        if (g->ph == MP_PAU && g->flags & MP_TABLE && g->tp < 255 && n > HELD) {
            /* A table's long pause: the pause's points at their own pace,
               its first half from the start and its second half to the
               end, and silence held between, so that the sound before
               fades as quickly as in a pause of the voice's own. */
            uint32_t v = pos < HELD / 2 ? pos : pos > n - HELD / 2 ? pos - (n - HELD) : HELD / 2;
            point(y->pts[0], v, HELD, c);
            return;
        }
        point(y->pts[0], pos, n, c);
        return;
    }
    n2 = y->nx < y->nseg ? y->seg[y->nx].ms * 16u : 0;
    b0 = n + n2 / 24;
    if (pos < a0) {
        from = y->ed, to = y->pts[0][0];
        f = (int64_t)pos + y->edn, span = (int64_t)a0 + y->edn;
    } else if (!n2) {
        point(y->pts[0], pos, n, c);
        return;
    } else if (pos < b0) {
        from = y->pts[0][MD_PTS - 1], to = y->pts[1][0];
        f = pos - a1, span = b0 - a1;
    } else {
        point(y->pts[1], pos - n < n2 ? pos - n : n2, n2, c);
        return;
    }
    f = span ? f * 65536 / span : 65536;
    for (d = 0; d < MD_DIM; d++)
        c[d] = from[d] + (int32_t)((int64_t)(to[d] - from[d]) * f >> 16);
}

/* ------------------------------------------------------------------ saying */

/* Silence at once. */
static void silence(yapper *y)
{
    y->busy = 0;
    y->nseg = y->at = 0;
    y->hushed = 0;
}

void yap_reset(yapper *y)
{
    silence(y);
    y->table = 0;
    y->table_size = 0;
    y->len = 0;
}

/* The next pitch anchor: a quarter and three quarters into each vowel. A
   yes-or-no question's last vowel rises instead to the end of its phrase,
   through any sounds after it: a rise that stops early and holds sounds
   like two question marks. */
static int anchor(yapper *y, uint32_t *t, int32_t *f)
{
    while (y->an_seg < y->nseg) {
        const mp_seg *g = &y->seg[y->an_seg];
        uint32_t n = g->ms * 16u, j, e;
        if (n && MP_VOWEL(g->ph)) {
            if (!y->an_k) {
                y->an_k = 1;
                *t = y->an_t + n / 4;
                *f = g->f0[0];
                return 1;
            }
            y->an_k = 0;
            *t = y->an_t + 3 * n / 4;
            *f = g->f0[1];
            for (j = y->an_seg + 1, e = y->an_t + n; j < y->nseg && y->seg[j].ph < PAU && !MP_VOWEL(y->seg[j].ph); j++)
                e += y->seg[j].ms * 16u;
            if (j < y->nseg && y->seg[j].ph >= PAU && y->seg[j].punct == '?')
                *t = e;
            y->an_t += n;
            y->an_seg++;
            return 1;
        }
        y->an_t += n;
        y->an_seg++;
    }
    return 0;
}

static void start(yapper *y)
{
    uint32_t i;
    int32_t *z = &y->fa;

    for (i = 0; i < (uint32_t)(&y->rtail - &y->fa) + 1; i++)
        z[i] = 0;                               /* fa to rtail */
    for (i = 0; i < 25; i++)
        y->b[i] = y->db[i] = 0;
    for (i = 0; i < 31; i++)
        y->hv[i] = y->hn[i] = 0;
    for (i = 0; i < 32; i++)
        y->ex[i] = y->nz[i] = 0;
    for (i = 0; i < 16; i++)
        y->rin[i] = 0;
    for (i = 0; i < 20; i++)
        y->rq[i >> 2][i & 3] = 0;
    for (i = 0; i < 2 * (PD + 1); i++)
        y->d1[i] = 0;
    for (i = 0; i < 8; i++)
        y->hp[i >> 2][i & 3] = 0;
    for (i = 0; i < PD * (ORDER + 2) + PD + 1; i++)
        y->d2[i] = 0;
    y->tick = y->phase = y->inc = y->pamp = y->exat = y->rnum = y->rint = y->rhave = y->now = 0;
    y->seed = 1;
    y->tail = TAIL;
    y->lvl = 65536;
    y->busy = 1;
    i = (uint32_t)y->v.tract * 150 / md_spk[y->who].tract;     /* the voice's formants from the speaker's own */
    y->alpha = md_alpha[i > 255 ? 255 : i];
    y->aa = 32768 - (int32_t)((int64_t)y->alpha * y->alpha >> 15);
    y->radio = y->v.radio;
    y->rsq = y->radio ? RADIO_ON : 0;
    y->rtail = y->radio ? RADIO_OFF : 0;

    y->at = sounding(y, 0);
    y->left = y->segn = y->at < y->nseg ? y->seg[y->at].ms * 16u : 0;
    y->nx = sounding(y, y->at + 1);
    load(y, y->at, y->pts[0]);
    load(y, y->nx, y->pts[1]);
    for (i = 0; i < MD_DIM; i++)
        y->ed[i] = y->pts[0][0][i];
    y->edn = 0;

    y->an_seg = y->an_t = y->an_k = 0;
    if (!anchor(y, &y->fb_t, &y->fb)) {
        y->fb = y->v.pitch * 16;
        y->fb_t = 0xffffffffu;
    }
    y->fa = y->fb;
    y->fa_t = 0;
}

/* Each speaker's number in yap_voice: md_spk holds slt and then the
   optional speakers built in, in model.c's order. */
static const uint8_t ids[] = {
    1,                                          /* slt */
#ifdef YAP_BDL
    2,
#endif
#ifdef YAP_RMS
    3,
#endif
#ifdef YAP_CLB
    4,
#endif
#ifdef YAP_KSP
    5,
#endif
};

/* Who says it: the speaker the voice names, if it is built in. If not, of
   the speakers recorded, the women if the voice asks for a woman's
   formants and the men if not, the one whose own pitch is nearest the
   voice's, so the least warped; the first if there is none of them. */
static int speaker(const yap_voice *v)
{
    int s, who = 0;
    uint32_t d, best = 0xffffffffu;
    for (s = 0; s < (int)sizeof ids; s++)
        if (v->speaker == ids[s])
            return s;
    for (s = 0; s < md_ns; s++) {
        if (md_spk[s].woman != ((v->style & YAP_WOMAN) != 0))
            continue;
        d = v->pitch > md_spk[s].hz ? (uint32_t)v->pitch * 1024 / md_spk[s].hz : (uint32_t)md_spk[s].hz * 1024 / v->pitch;
        if (d < best) {
            best = d;
            who = s;
        }
    }
    return who;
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
    if (y->v.radio > 3) y->v.radio = 3;
    y->who = speaker(&y->v);
    for (i = 0; i < n && i < YAP_TEXT && text[i]; i++)
        y->page[i] = text[i];
    y->page[i] = 0;
    y->len = n = i;                             /* n: the bytes taken */
    for (i = 0, depth = 0; y->page[i]; i++) {   /* brackets: how, not what */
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
    start(y);
    return (int)n;
}

void yap_hush(yapper *y)
{
    y->hushed = 1;
}

uint32_t yap_reached(const yapper *y)
{
    return y->busy && !y->hushed && y->at < y->nseg ? y->seg[y->at].pos : y->len;
}

int yap_mouth(const yapper *y)
{
    return y->busy && !y->hushed && y->at < y->nseg && MP_VOWEL(y->seg[y->at].ph);
}

int yap_busy(const yapper *y)
{
    return y->busy;
}

/* ------------------------------------------------------------------ sound */

static int32_t noise(yapper *y)
{
    y->seed = y->seed * 1664525u + 1013904223u;
    return (int32_t)(y->seed >> 16) - (int32_t)(y->seed >> 15 & 0x10000);   /* the top half, signed */
}

static uint32_t isqrt(uint64_t x)
{
    uint64_t r = 0, bit = (uint64_t)1 << 62;
    while (bit > x)
        bit >>= 2;
    while (bit) {
        if (x >= r + bit) {
            x -= r + bit;
            r = (r >> 1) + bit;
        } else
            r >>= 1;
        bit >>= 2;
    }
    return (uint32_t)r;
}

/* sqrt(x), x and the result Q16, x from 0 to 65536. */
static int32_t sqrt16(int32_t x)
{
    return (int32_t)isqrt((uint64_t)(x < 0 ? 0 : x) << 16);
}

/* e^x, x Q16, as Q24; 0 when tiny, at most 2^6. */
static int32_t expq(int32_t x)
{
    static const uint32_t p2[17] = {        /* 2^(i/16), Q30 */
        1073741824, 1120802784, 1169927374, 1221204996, 1274730069, 1330601205, 1389021394, 1449898240,
        1513744265, 1580377171, 1649720138, 1721902226, 1797058634, 1875331147, 1957003438, 2042826011,
        2147483648u
    };
    int64_t e = (int64_t)x * 94548 >> 16;   /* log2, Q16 */
    int32_t ip = (int32_t)(e >> 16), fr = (int32_t)(e & 65535), s;
    uint32_t a, b, v;
    if (ip > 5)
        return 64 << 24;
    s = 6 - ip;
    if (s >= 31)
        return 0;
    a = p2[fr >> 12];
    b = p2[(fr >> 12) + 1];
    v = a + (uint32_t)((uint64_t)(b - a) * (uint32_t)(fr & 4095) >> 12);
    return (int32_t)(v >> s);
}

/* Every TICK samples: the spectrum and pitch where this tick ends, and
   the steps to them. */
static void control(yapper *y)
{
    int32_t c[MD_DIM], f0, bt[25], g, d, k, vo;
    uint32_t pos = y->segn - y->left + TICK, t = y->now + TICK;
    const yap_voice *v = &y->v;

    track(y, pos, c);
    /* the pitch, straight between its anchors */
    while (t >= y->fb_t && y->fb_t != 0xffffffffu) {
        y->fa = y->fb;
        y->fa_t = y->fb_t;
        if (!anchor(y, &y->fb_t, &y->fb)) {
            y->fb_t = 0xffffffffu;
            y->fb = y->fa;
        }
    }
    f0 = y->fb_t == 0xffffffffu || t <= y->fa_t ? y->fa
       : y->fa + (int32_t)((int64_t)(y->fb - y->fa) * (int32_t)(t - y->fa_t) / (int32_t)(y->fb_t - y->fa_t));
    /* flutter, two random walks; tremor, a 5.5 Hz triangle */
    y->wob[0] += (noise(y) - y->wob[0]) >> 4;
    y->wob[1] += (noise(y) - y->wob[1]) >> 7;
    f0 += (int32_t)((int64_t)f0 * ((y->wob[0] + 4 * y->wob[1]) * v->flutter >> 8) >> 16);
    y->trem += 65536 * 11 * TICK / (2 * FS);
    g = (y->trem & 65535) < 32768 ? (y->trem & 65535) - 16384 : 49152 - (y->trem & 65535);
    f0 += (int32_t)((int64_t)f0 * (g * v->tremor >> 8) >> 18);
    f0 = f0 < 30 * 16 ? 30 * 16 : f0 > 2000 * 16 ? 2000 * 16 : f0;
#ifdef POND_TRACE
    POND_TRACE(y, c, f0);                       /* pond/tools/trace.c */
#endif
    y->inc = (uint32_t)(((uint64_t)f0 << 28) / FS);
    y->pamp = isqrt(((uint64_t)FS * 16 << 28) / (uint32_t)f0);      /* sqrt(period), Q14 */
    /* pulses and noise, band by band. Where the unit is voiced, pulses
       alone below 4 kHz (slt's measured aperiodicity there only blurs the
       voice) and, above, pulses and noise in power by the aperiodicity;
       where it isn't, noise alone; between, a ramp on the voicing, so the
       buzz fades in and out instead of switching. */
    vo = (c[30] - 19661) * 2;                   /* 0.3 to 0.8 of voicing: 0 to 1, Q16 */
    vo = vo < 0 ? 0 : vo > 65536 ? 65536 : vo;
    vo = vo * (256 - v->breath) >> 8;
    for (k = 0; k < 31; k++)
        y->hv[k] = y->hn[k] = 0;
    for (d = 0; d < 5; d++) {
        int32_t a = d < 3 ? 0 : c[25 + d], s, q;
        a = a < 0 ? 0 : a > 65536 ? 65536 : a;
        s = (int32_t)((int64_t)sqrt16(65536 - a) * vo >> 16);  /* the pulses' share, in amplitude */
        q = sqrt16(65536 - (int32_t)((int64_t)s * s >> 16));    /* the noise's: the rest of the power */
        for (k = 0; k < 31; k++) {
            y->hv[k] += (int32_t)((int64_t)md_band[d][k] * s >> 16);
            y->hn[k] += (int32_t)((int64_t)md_band[d][k] * q >> 16);
        }
    }
    /* the filter: mel-cepstrum to MLSA coefficients at this alpha */
    c[1] += (v->tilt - 128) * 256;
    bt[ORDER] = c[ORDER];
    for (k = ORDER - 1; k >= 0; k--)
        bt[k] = c[k] - (int32_t)((int64_t)y->alpha * bt[k + 1] >> 15);
    for (k = 1; k <= ORDER; k++)
        y->db[k] = (bt[k] - y->b[k]) / TICK;
    g = (int32_t)((int64_t)expq(bt[0]) * v->volume * md_spk[y->who].gain >> 15);  /* the speaker's own level */
    if (y->at >= y->nseg)
        g = 0;
    else if (y->seg[y->at].ph < PAU && y->seg[y->at].amp != 128) {  /* a table's loudness (FORMAT.md) */
        int64_t l = (int64_t)g * y->seg[y->at].amp >> 7;
        g = (int32_t)(l > 0x7fffffff ? 0x7fffffff : l);
    }
    y->dgain = (g - y->gain) / TICK;
}

/* exp(F) as the Pade approximant of order 7, P(F) / P(-F), P(F) the sum of
   p_i F^i: here each p_i / p_(i-1), Q24, so that every term of the chain
   is p_i F^i x itself, never F^i x, which overflows where F is large. Its
   poles are 9.9 out; the spectra reach about 7. */
static const int64_t pade[PD + 1] = { 0, 8388608, 3871665, 2330169, 1525201, 1006633, 621378, 299593 };

static int64_t clip(int64_t x)
{
    return x > (1 << 30) ? (1 << 30) : x < -(1 << 30) ? -(1 << 30) : x;
}

/* exp(b1 phi1(z)), the first stage. */
static int64_t stage1(yapper *y, int64_t x)
{
    int64_t *d = y->d1, *pt = d + PD + 1, out = 0, v;
    int i;
    for (i = PD; i >= 1; i--) {
        d[i] = (y->aa * pt[i - 1] + y->alpha * d[i]) >> 15;
        v = pt[i] = clip((d[i] * y->b[1] >> 16) * pade[i] >> 24);
        x += (i & 1) ? v : -v;
        out += v;
    }
    pt[0] = x = clip(x);
    return clip(out + x);
}

/* The rest, b2 to b24 through the all-pass chain. */
static int64_t chain(yapper *y, int64_t x, int64_t *d)
{
    int64_t s = 0;
    int i;
    d[0] = x;
    d[1] = (y->aa * d[0] + y->alpha * d[1]) >> 15;
    for (i = 2; i <= ORDER; i++)
        d[i] += (y->alpha * (d[i + 1] - d[i - 1])) >> 15;
    for (i = 2; i <= ORDER; i++)
        s += d[i] * y->b[i];
    for (i = ORDER + 1; i > 1; i--)
        d[i] = clip(d[i - 1]);
    return s >> 16;
}

static int64_t stage2(yapper *y, int64_t x)
{
    int64_t *pt = y->d2 + PD * (ORDER + 2), out = 0, v;
    int i;
    for (i = PD; i >= 1; i--) {
        v = pt[i] = clip(chain(y, pt[i - 1], y->d2 + (i - 1) * (ORDER + 2)) * pade[i] >> 24);
        x += (i & 1) ? v : -v;
        out += v;
    }
    pt[0] = x = clip(x);
    return clip(out + x);
}

/* A fourth-order Butterworth high-pass at 50 Hz: two biquads, b0 b1 b2 a1
   a2 in Q28. The pulses have a mean, and the envelopes WORLD measured stay
   high below the voice, so without it a fifth of the power was below
   60 Hz and every onset thumped. */
static const int64_t hp50[2][5] = {
    { 261636389, -523272778, 261636389, -527204377, 258870564 },
    { 268435456, -536870912, 268435456, -532764505, 264431764 },
};

static int64_t highpass(yapper *y, int64_t x)
{
    int s;
    x *= 16;                                    /* Q4 */
    for (s = 0; s < 2; s++) {
        const int64_t *c = hp50[s];
        int64_t *h = y->hp[s];
        int64_t v = (c[0] * x + c[1] * h[0] + c[2] * h[1] - c[3] * h[2] - c[4] * h[3] + (1 << 27)) >> 28;
        h[1] = h[0];
        h[0] = x;
        h[3] = h[2];
        h[2] = x = v;
    }
    return x >> 4;
}

/* One sample at 16 kHz. */
static int32_t synth(yapper *y)
{
    int32_t n, k;
    int64_t x = 0;
    uint32_t at;

    if (!y->tick) {
        control(y);
        y->tick = TICK;
    }
    y->tick--;
    at = y->exat = (y->exat + 1) & 31;
    y->phase += y->inc;
    y->ex[at] = y->phase < y->inc ? (int32_t)y->pamp : 0;  /* a pulse as the phase wraps */
    n = (int32_t)((int64_t)noise(y) * 14189 >> 14);         /* unit variance, Q14 */
    if (y->at >= y->nseg)
        n = y->ex[at] = 0;
    y->nz[at] = n;
    for (k = 0; k < 31; k++)
        x += (int64_t)y->hv[k] * y->ex[(at - (uint32_t)k) & 31] + (int64_t)y->hn[k] * y->nz[(at - (uint32_t)k) & 31];
    x >>= 15;
    x = stage2(y, stage1(y, x));
    x = x * y->gain >> 23;
    for (k = 1; k <= ORDER; k++)
        y->b[k] += y->db[k];
    y->gain += y->dgain;
    y->now++;
    if (y->at < y->nseg && !--y->left) {        /* the next sound */
        y->at = y->nx;
        if (y->at < y->nseg) {
            for (k = 0; k < MD_DIM; k++)
                y->ed[k] = y->pts[0][MD_PTS - 1][k];
            y->edn = y->segn / 24;
            for (k = 0; k < MD_PTS * MD_DIM; k++)
                y->pts[0][k / MD_DIM][k % MD_DIM] = y->pts[1][k / MD_DIM][k % MD_DIM];
            y->left = y->segn = y->seg[y->at].ms * 16u;
            y->nx = sounding(y, y->at + 1);
            load(y, y->nx, y->pts[1]);
        }
    }
    x = highpass(y, x > 8000000 ? 8000000 : x < -8000000 ? -8000000 : x);
    return (int32_t)(x > 8000000 ? 8000000 : x < -8000000 ? -8000000 : x);
}

/* One sample at 44.1 kHz: 160 in for 441 out. */
static int32_t sample(yapper *y)
{
    const int16_t *h;
    int64_t s = 0;
    int k;
    while (y->rhave <= y->rint + 8)
        y->rin[y->rhave++ & 15] = synth(y);
    h = md_rs[y->rnum * 256 / 441];
    for (k = 0; k < 16; k++)
        s += (int64_t)h[k] * y->rin[(y->rint - 7 + (uint32_t)k) & 15];
    y->rnum += 160;
    if (y->rnum >= 441) {
        y->rnum -= 441;
        y->rint++;
    }
    return (int32_t)(s >> 14);
}

/* n samples into mix (at gain) or out. */
static void run(yapper *y, int32_t *mix, int16_t *out, uint32_t n, int32_t gain)
{
    uint32_t i;

    for (i = 0; i < n; i++) {
        int32_t s;
        if (y->busy && y->at >= y->nseg && !y->tail && (!y->radio || y->rtail <= 0))
            silence(y);
        if (y->busy && y->hushed && (y->lvl -= HUSH) <= 0)
            silence(y);
        if (!y->busy) {
            if (out)
                for (; i < n; i++)
                    out[i] = 0;
            return;
        }
        s = sample(y);
        if (y->at >= y->nseg && y->tail)
            y->tail--;
        if (y->radio) {
            int closing = y->at >= y->nseg && y->rtail > 0;
            y->rtail -= closing;
            s = channel(y, s, noise(y), closing) * 4;
        }
        s = (int32_t)((int64_t)s * y->lvl >> 16);
        s = (int32_t)((int64_t)s * gain >> 8);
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
