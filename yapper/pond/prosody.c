/* Kept in step with puddle/prosody.c by hand; tests/drift.py checks it.
   Differences: pond keeps a phrase table's sounds, lengths and pitches,
   where puddle blends them with its own rules, and gives every sound a
   loudness of 128, as pond's units carry their own. */
/* prosody.c: each segment's length, pitch and loudness (internal.h).

   A phrase table's sounds, lengths and pitches are kept, scaled by the
   voice's pace and range as drop scales them: at a pace of 76 the sounds
   are as long as the table says, and at a range of 135 the tune is as
   wide. pond's units say a sound as short as the table's, and so follow a
   take closely (PERFORM.md).

   Text read from letters gets the same scale, from rules fit to flite's slt
   voice (puddle/notes/prosody.md, puddle/tools/prosody_fit.py):

   - A sound's length is its own times a factor for each of five things
     about it: for a vowel, its stress, whether its syllable ends the
     phrase and how, the sound after it, the sound before it, and its
     word's syllables; for a consonant, its syllable's stress, where it
     stands in the syllable and the phrase, where in its word, and the
     sounds either side. As Klatt's 1979 rules do, with the factors fit.
   - A vowel's pitch, at its start and at its end, is a sum: the phrase's
     place in its sentence, the syllable's place from the phrase's start
     (declination) and from its end by what ends it (the boundary tone),
     the sounds either side, the vowel itself, and an accent on each
     content word's stressed syllable, each lower than the last
     (downstep). slt has no accents and no rises, so those are set by
     hand: a rise at a yes-or-no question's end and a smaller one at a
     comma's. A consonant's pitch runs straight in time from the vowel
     before to the vowel after.
   - Every sound's loudness is 128, as pond's units carry their own; a
     timing record's loudness scales it. The pauses and the breaths are
     the placeholder's, for letters and tables alike.

   Every pass over a phrase is linear in its segments. */

#include "internal.h"

/* 2^(i/48), Q15: a quarter semitone a step. */
static const uint16_t qst[48] = {
    32768, 33243, 33725, 34214, 34711, 35214, 35725, 36243, 36768, 37302, 37843, 38392,
    38949, 39514, 40087, 40668, 41258, 41856, 42463, 43079, 43704, 44338, 44981, 45633,
    46341, 47013, 47695, 48387, 49089, 49801, 50523, 51256, 51999, 52753, 53518, 54294,
    55082, 55881, 56691, 57513, 58347, 59193, 60052, 60923, 61806, 62703, 63612, 64534
};

/* x * 2^(q/48), for x >= 0 */
static int32_t up(int32_t x, int32_t q)
{
    while (q < 0) q += 48, x >>= 1;
    while (q >= 48) q -= 48, x <<= 1;
    return (int32_t)((int64_t)x * qst[q] >> 15);
}

/* x * 2^(q/96), an eighth of a semitone a step */
static int32_t up8(int32_t x, int32_t q)
{
    x = up(x, q >> 1);
    return q & 1 ? (int32_t)((int64_t)x * 33005 >> 15) : x;
}

static uint16_t clamp16(int32_t x) { return (uint16_t)(x < 0 ? 0 : x > 65535 ? 65535 : x); }

/* ------------------------------------------------------------------ the fit */

/* Sound classes: what a sound's neighbours are, for its length and pitch. */
enum { K_NONE, K_VOWEL, K_VLSTOP, K_VDSTOP, K_AFFR, K_VLFRIC, K_S, K_VDFRIC, K_NASAL, K_LIQ, K_GLIDE, NK };

static int cls(int ph)
{
    return ph >= 40 ? K_NONE : ph < 16 ? K_VOWEL : ph < 19 ? K_VDSTOP : ph < 22 ? K_VLSTOP :
           ph == 26 ? K_S : ph < 31 ? (ph & 1 ? K_VDFRIC : K_VLFRIC) : ph < 33 ? K_AFFR :
           ph < 36 ? K_NASAL : ph < 38 ? K_LIQ : K_GLIDE;
}

/* Where each group of factors starts in dfac: a vowel's five, then a
   consonant's five. */
enum {
    V_STRESS = 0,                   /* unstressed, primary, secondary, a function word's */
    V_FINAL  = V_STRESS + 4,        /* its syllable: not the phrase's last; the last, + the phrase's kind - 1 */
    V_NEXT   = V_FINAL + 4,         /* the next sound's class, + NK in the word, + 2 NK in the last syllable */
    V_PREV   = V_NEXT + 4 * NK,     /* the sound before's class */
    V_WORD   = V_PREV + NK,         /* its word's syllables (1, 2, 3+) x 2, + 1 in its last */
    C_STRESS = V_WORD + 6,          /* its syllable unstressed, stressed; a function word; no vowel */
    C_POS    = C_STRESS + 4,        /* onset, coda; + 2 in the phrase's last syllable; 4 the phrase's last sound */
    C_WORD   = C_POS + 5,           /* + 1 first in its word, + 2 last */
    C_PREV   = C_WORD + 4,          /* the sound before's class, + NK in the word */
    C_NEXT   = C_PREV + 2 * NK,     /* the next sound's class, + NK in the word */
    ND       = C_NEXT + 2 * NK
};

/* Where each group of pitch terms starts in ftab, in eighths of a
   semitone, for a vowel's start and, NF on, for its end. */
enum {
    F_PHRASE = 0,                   /* the phrase's place in its sentence: first, second, later */
    F_POS    = F_PHRASE + 3,        /* the syllable's place in the phrase: 0 to 7 and on */
    F_END    = F_POS + 8,           /* syllables to the phrase's end (0, 1, 2, more) x 4, + its kind */
    F_SIDE   = F_END + 16,          /* the class of the sound before (start) or after (end) */
    F_VOWEL  = F_SIDE + NK,         /* the vowel */
    F_ACCENT = F_VOWEL + 16,        /* an accent, the first to the fourth and on; 4 just after one; */
                                    /* the last, + 4 + its phrase's kind (0 as 1) */
    NF       = F_ACCENT + 8
};

/* BEGIN TABLES: written by puddle/tools/prosody_fit.py */
static const uint8_t base[40] = {
    115, 69, 142, 97, 105, 128, 134, 125, 68, 116, 83, 52, 127, 169, 177, 176, 63, 61, 86, 107,
    69, 105, 121, 73, 107, 60, 126, 107, 159, 114, 72, 151, 124, 90, 76, 120, 126, 101, 87, 112
};
static const uint8_t dfac[ND] = {
    116, 128, 128, 113, 128, 174, 178, 164, 128, 145, 98, 112, 101, 105, 121, 98, 122, 105, 112, 128,
    144, 132, 128, 126, 129, 139, 118, 128, 89, 93, 165, 128, 196, 128, 128, 128, 165, 191, 128, 128,
    128, 128, 128, 151, 155, 148, 132, 151, 160, 145, 136, 128, 128, 116, 128, 132, 126, 121, 122, 124,
    135, 99, 95, 128, 128, 123, 132, 121, 128, 124, 128, 120, 144, 128, 118, 139, 160, 105, 112, 128,
    122, 129, 106, 125, 105, 101, 105, 113, 104, 108, 103, 114, 128, 128, 128, 90, 94, 104, 101, 116,
    105, 101, 116, 110, 225, 120, 110, 123, 116, 109, 100, 130, 118, 130, 118, 128, 128, 120, 120, 128,
    130, 121, 137, 115, 143, 123
};
static const int8_t ftab[2 * NF] = {
    5, -3, -4, 5, 3, 1, 0, -1, -2, -3, -4, -5, -2, 0, -2, -2, 1, -1, 0, 0,
    1, 0, 1, 3, 2, 3, 3, -5, -2, 0, 0, 2, 3, 4, 0, 0, -1, -1, 3, 0,
    -1, -1, -1, -1, -1, 0, 3, 2, -2, 1, -1, -1, 0, 0, 6, 5, 4, 3, 8, 16,
    -4, 12, 1, -7, -7, 3, 1, 0, -1, -2, -3, -3, -4, -7, -3, 35, 10, -2, 0, 6,
    0, 0, 1, 0, 1, 3, 2, 3, 2, 0, 1, -3, -1, -2, -3, -4, -1, 1, 4, 3,
    1, 2, -1, -2, -2, -3, -2, 2, 1, 3, -2, 2, -2, -1, -1, 0, 18, 14, 11, 9,
    2, 4, -2, 2
};
/* END TABLES */

#ifdef PROSODY_TRACE
void prosody_trace(int seg, int what, int index);   /* the tools': what 0 a length factor, 1 a start term, 2 an end term */
#define TRACE(j, w, k) prosody_trace(j, w, k)
#else
#define TRACE(j, w, k) ((void)0)
#endif

/* Kept together as a syllable's start: a stop or a voiceless fricative and
   a liquid or glide, or s and a voiceless stop or a nasal. */
static int onset2(int a, int b)
{
    int ka = cls(a), kb = cls(b);
    return ((kb == K_LIQ || kb == K_GLIDE) && ka >= K_VLSTOP && ka <= K_S && ka != K_AFFR) ||
           (ka == K_S && (kb == K_VLSTOP || kb == K_NASAL));
}

/* A phrase's kind, by what ends it: 0 a wh-question, 1 a statement, 2 a
   yes-or-no question, 3 a comma or semicolon. */
static int kind_of(int punct)
{
    return punct == ',' || punct == ';' ? 3 : punct == '?' ? 2 : punct != 'w';
}

/* The lengths of the sounds of a phrase, p0 to p1, in ms
   at slt's pace. */
static void lengths(mp_seg *s, int p0, int p1, int end)
{
    int a, b, j, last = -1, fin = kind_of(end);

    fin += !fin;
    for (j = p0; j < p1; j++)
        if (MP_VOWEL(s[j].ph))
            last = j;
    for (a = p0; a < p1; a = b) {               /* a word, a to b */
        /* The compiler leaves function words entirely unstressed. */
        int weak = s[a].flags & MP_TABLE;
        int nv = 0, fv = -1, lv = -1, pv = -1, nx = a;
        for (b = a + 1; b < p1 && !(s[b].flags & MP_WORD); b++)
            ;
        for (j = a; j < b; j++)
            if (MP_VOWEL(s[j].ph)) {
                if (s[j].stress)
                    weak = 0;
                nv++;
                lv = j;
                if (fv < 0)
                    fv = j;
            }
        for (j = a; j < b; j++) {
            mp_seg *g = &s[j];
            int ph = g->ph, f[5], k, sv;
            int pk = j > p0 ? cls(s[j - 1].ph) : K_NONE, nk = j + 1 < p1 ? cls(s[j + 1].ph) : K_NONE;
            int in_p = j > a, in_n = j + 1 < b;
            int32_t d;
            int func = weak || (g->flags & MP_FUNC);
            if (ph >= 40) {                     /* a pause or breath inside a phrase: a short gap */
                g->ms = 40;
                continue;
            }
            if (MP_VOWEL(ph)) {
                pv = j;
                f[0] = V_STRESS + (func ? 3 : g->stress > 2 ? 0 : g->stress);
                f[1] = V_FINAL + (j == last ? fin : 0);
                f[2] = V_NEXT + nk + NK * in_n + 2 * NK * (j == last);
                f[3] = V_PREV + pk;
                f[4] = V_WORD + 2 * (nv > 2 ? 2 : nv - 1) + (j == lv);
            } else {
                int coda;
                if (nx <= j)
                    for (nx = j + 1; nx < b && !MP_VOWEL(s[nx].ph); nx++)
                        ;
                if (fv < 0 || j < fv)
                    coda = 0, sv = fv;
                else if (j > lv)
                    coda = 1, sv = lv;
                else {
                    coda = !(j == nx - 1 || (j == nx - 2 && onset2(ph, s[j + 1].ph)));
                    sv = coda ? pv : nx;
                }
                f[0] = C_STRESS + (func ? 2 : sv < 0 ? 3 : s[sv].stress != 0);
                f[1] = C_POS + (j == p1 - 1 ? 4 : coda + 2 * (sv >= 0 && sv == last));
                f[2] = C_WORD + (j == a) + 2 * (j == b - 1);
                f[3] = C_PREV + pk + NK * in_p;
                f[4] = C_NEXT + nk + NK * in_n;
            }
            d = (int32_t)base[ph] << 8;
            for (k = 0; k < 5; k++) {
                d = d * dfac[f[k]] >> 7;
                TRACE(j, 0, f[k]);
            }
            if (g->flags & MP_EMPH && MP_VOWEL(ph) && g->stress == 1)
                d = d * 5 >> 2;
            g->ms = (uint16_t)((d + 128) >> 8);
        }
    }
}

/* Every sound's pitch in Hz x 16, phrase p0 to p1, from its anchors: the
   sounds whose f0 holds 32768 plus eighths of a semitone from the voice's
   pitch, start and end. Every other sound, f0 0, runs straight in time
   from the anchor before to the anchor after. */
static void glide(mp_seg *s, int p0, int p1, int32_t fz)
{
    int32_t t = 0, ta = 0, tb = 0, qa = 0, qb = 0;
    int j, nb = p0 - 1, have_a = 0;

    for (j = p0; j < p1; j++) {
        mp_seg *g = &s[j];
        int32_t q0, q1, t1 = t + g->ms;
        if (nb < j) {                           /* the next anchor from here, and when it starts */
            tb = t;
            for (nb = j; nb < p1 && !s[nb].f0[0]; nb++)
                tb += s[nb].ms;
            if (nb < p1)
                qb = (int32_t)s[nb].f0[0] - 32768;
        }
        if (g->f0[0]) {
            q0 = (int32_t)g->f0[0] - 32768;
            q1 = (int32_t)g->f0[1] - 32768;
            qa = q1;
            ta = t1;
            have_a = 1;
        } else if (!have_a)
            q0 = q1 = nb < p1 ? qb : 0;
        else if (nb >= p1)
            q0 = q1 = qa;
        else {
            q0 = qa + (int32_t)((int64_t)(qb - qa) * (t - ta) / (tb > ta ? tb - ta : 1));
            q1 = qa + (int32_t)((int64_t)(qb - qa) * (t1 - ta) / (tb > ta ? tb - ta : 1));
        }
        g->f0[0] = clamp16(up8(fz, q0));
        g->f0[1] = clamp16(up8(fz, q1));
        t = t1;
    }
}

/* An anchor's f0 for glide: q eighths of a semitone, at most 4 octaves. */
static uint16_t anchor(int32_t q)
{
    return (uint16_t)((q < -384 ? -384 : q > 384 ? 384 : q) + 32768);
}

/* The pitch of a phrase, p0 to p1, its lengths set: each
   vowel's start and end, then glide. phrase: its place in the sentence. */
static void tune(mp_seg *s, int p0, int p1, int end, int phrase, const yap_voice *v)
{
    int j, syl = 0, nsyl = 0, acc = 0, nacc = 0, after = 0, fin = kind_of(end);

    for (j = p0; j < p1; j++)
        if (MP_VOWEL(s[j].ph)) {
            nsyl++;
            nacc += s[j].stress == 1 && !(s[j].flags & MP_FUNC);
        }
    for (j = p0; j < p1; j++) {                 /* each vowel's start and end: the anchors */
        mp_seg *g = &s[j];
        int k, left = nsyl - 1 - syl, accent;
        g->f0[0] = 0;
        if (!MP_VOWEL(g->ph))
            continue;
        accent = g->stress == 1 && !(g->flags & MP_FUNC);
        for (k = 0; k < 2; k++) {
            int side = k ? (j + 1 < p1 ? cls(s[j + 1].ph) : K_NONE) : (j > p0 ? cls(s[j - 1].ph) : K_NONE);
            int t6[6], m, o = k * NF;
            int32_t q = 0;
            t6[0] = F_PHRASE + (phrase > 2 ? 2 : phrase);
            t6[1] = F_POS + (syl > 7 ? 7 : syl);
            t6[2] = F_END + 4 * (left > 3 ? 3 : left) + fin;
            t6[3] = F_SIDE + side;
            t6[4] = F_VOWEL + g->ph;
            t6[5] = !accent ? (after ? F_ACCENT + 4 : -1) :
                    acc == nacc - 1 ? F_ACCENT + 4 + (fin ? fin : 1) : F_ACCENT + (acc > 3 ? 3 : acc);
            for (m = 0; m < 6; m++)
                if (t6[m] >= 0) {
                    q += ftab[o + t6[m]];
                    TRACE(j, 1 + k, t6[m]);
                }
            if (accent && g->flags & MP_EMPH)
                q += ftab[o + t6[5]] / 2;
            if ((g->flags & MP_TABLE) && g->tp)      /* quarter semitones to eighths */
                q = (3 * q + 2 * (g->tp - 128)) / 4;
            g->f0[k] = anchor(q * v->range / 135);
        }
        acc += accent;
        after = accent;
        syl++;
    }
    glide(s, p0, p1, v->pitch * 16);
}

/* ------------------------------------------------------------------ the phrase */

/* The pause after a phrase, scaled by the voice's pause, a percent. */
static int pause(int punct, int last, int k)
{
    if (last)
        return 300;
    if (!k)
        return punct == ',' || punct == ';' ? 140 : 300;
    return (punct == ',' ? 260 : punct == ';' ? 380 : punct == 'e' ? 700 : 480) * k / 100;
}

/* The table's pause after a phrase, at s[i] (FORMAT.md's timing
   record), in ms at the voice's pace, or -1 for pond's own, as at the
   text's end. */
static int told(const mp_seg *s, int i, int n, const yap_voice *v)
{
    return s[i].flags & MP_TABLE && s[i].tp < 255 && i < n - 1 ? s[i].tp * 10 * v->pace / 76 : -1;
}

void mp_prosody(mp_seg *s, int n, const yap_voice *v)
{
    int32_t fz = v->pitch * 16;
    int i = 0, since = 0, phrase = 0;

    while (i < n) {
        int p0 = i, end, table, loud, j;
        uint16_t carry = 0;
        if (s[i].ph == MP_BREATH) {             /* before the first word, or after 1.5 s of speech */
            int keep = i == 0 || (v->pause && since >= 1500 && told(s, i - 1, n, v) < 0);
            s[i].ms = (uint16_t)(keep ? (i ? 170 * v->pause / 100 : 170) : 0);
            s[i].amp = (uint8_t)(i ? 45 : 120);
            s[i].f0[0] = s[i].f0[1] = (uint16_t)fz;
            if (keep)
                since = 0;
            i++;
            continue;
        }
        while (i < n && s[i].ph != MP_PAU)      /* one phrase: p0 to i */
            i++;
        end = i < n ? s[i].punct : '.';
        table = i > p0 && s[p0].flags & MP_TABLE;
        loud = i < n && s[i].flags & MP_TABLE ? s[i].amp : 128;   /* the table's, 128 + half dB */
        if (!table) {                           /* a table's sounds, lengths and pitches are kept, below */
            if (p0 > 0 && s[p0 - 1].ph == MP_BREATH && s[p0].ph == 11 && s[p0].flags & MP_WORD
                && (p0 + 1 >= i || s[p0 + 1].flags & MP_WORD))
                s[p0].ph = 2;                   /* "A" to begin with: "ay" */
            /* "every", "memory": er before an unstressed vowel is an r. */
            for (j = p0; j + 1 < i; j++)
                if (s[j].ph == 12 && !s[j].stress && MP_VOWEL(s[j + 1].ph) && !s[j + 1].stress
                    && !(s[j + 1].flags & MP_WORD))
                    s[j].ph = 37;
            lengths(s, p0, i, end);
            for (j = p0; j < i; j++) {
                int32_t ms = s[j].ms;
                /* A one-vowel word, especially "a", needs time to be heard. */
                if (s[j].flags & MP_WORD && MP_VOWEL(s[j].ph) && (j + 1 >= i || s[j + 1].flags & MP_WORD)
                    && ms < 70)
                    ms = 70;
                ms = ms * v->pace / 76;
                s[j].ms = (uint16_t)(ms > 0 ? ms : 1);
            }
            tune(s, p0, i, end, phrase, v);
        }
        for (j = p0; j < i; j++) {
            mp_seg *g = &s[j];
            int32_t amp = 128;  /* the units give each sound its loudness; a table's scales it */
            if (table) {
                int32_t ms = g->ms * v->pace / 76;
                g->ms = (uint16_t)(ms > 0 ? ms : 1);
                if (g->tp)
                    carry = clamp16(up(fz, (g->tp - 128) * v->range / 135));
                else if (!carry) {              /* the first pitch in the phrase */
                    int m;
                    for (m = j; m < i && !s[m].tp; m++)
                        ;
                    carry = m < i ? clamp16(up(fz, (s[m].tp - 128) * v->range / 135)) : (uint16_t)fz;
                }
                g->f0[0] = g->f0[1] = carry;
            }
            if (loud != 128)
                amp = up(amp << 8, 4 * (loud - 128)) >> 8;     /* 4 steps of 2^(1/48): half a dB */
            g->amp = (uint8_t)(amp < 1 ? 1 : amp > 255 ? 255 : amp);
            since += g->ms;
        }
        if (i < n) {
            int t = told(s, i, n, v);
            s[i].ms = (uint16_t)(t >= 0 ? t : pause(s[i].punct, i == n - 1, v->pause));
            s[i].amp = 0;
            s[i].f0[0] = s[i].f0[1] = j > p0 ? s[j - 1].f0[1] : (uint16_t)fz;
            phrase = kind_of(s[i].punct) == 3 ? phrase + 1 : 0;
            i++;
        }
    }
}
