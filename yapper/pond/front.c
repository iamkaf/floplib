/* Kept in step with puddle/front.c by hand; tests/drift.py checks it.
   Differences: none but pond's name. */
/* front.c: text to segments (internal.h).

   Splits the text into phrases at punctuation, as FORMAT.md does, and says
   a phrase from the phrase table when the table holds it. Otherwise it
   reads the phrase's words:

   - numbers become words: cardinals, ordinals (1st), years (1984),
     decimals, times (10:30), money ($5) and decades (1990s);
   - so do units after a number, with a space or without, in the plural
     but after 1: 2.5 km, 1 kg, 30 mph, 5 min, 2 GB, 60 Hz, and degrees
     (UTF-8's degree sign, maybe with C or F after it); x before one
     digit or a number ending in 0 as times (x2, x10, but x86 spelt), as is
     UTF-8's multiplication sign before any; 2x as two times; and two
     numbers with a slash, 80/100 as 80 out of 100 and 3/4 as three
     quarters, unless the first is larger (24/7) or there are two slashes
     (a date, 12/25/2026). A unit's letters after no number are read as
     they were;
   - so do a few abbreviations (Mr., Dr., St.) and symbols (& % + = @);
   - a word in capitals is spelt out if it looks like an acronym (FBI), and
     said with emphasis if it looks like a shouted word (STOP);
   - each word's sounds and stress come from a lexicon of the frequent
     words that the letter rules get wrong, or else from the letter rules:
     a small network that reads each letter in the light of four letters
     on either side and the sounds it has just given (lexicon.h, made by
     puddle/tools/front_build.py from the CMU Pronouncing Dictionary);
   - a syllable starts at the longest run of consonants before its vowel
     that can start an English word. */

#include "internal.h"
#include "lexicon.h"

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int letter(int c) { c = lower(c); return c >= 'a' && c <= 'z'; }
static int digit(int c) { return c >= '0' && c <= '9'; }
static int upper(int c) { return c >= 'A' && c <= 'Z'; }
static int stop(int c) { return c == '.' || c == ',' || c == ';' || c == ':' || c == '!' || c == '?'; }

enum { IY, IH, EY, EH, AE, AA, AO, OW, UH, UW, AH, AX, ER, AY, AW, OY,
       B, D, G, P, T, K, F, V, TH, DH, S, Z, SH, ZH, HH, CH, JH, M, N, NG, L, R, W, Y };

#define WMAX 32                 /* letters read as one word: a longer run is read in pieces */
#define SMAX (2 * WMAX)         /* a word's sounds, at most */

typedef struct front {
    mp_seg *s;
    int     n, max;
    uint16_t pos;
    const char *page;
    const uint8_t *table;
} front;

/* A new segment, or 0 once there is no room. */
static mp_seg *push(front *f, int ph, int stress, int flags)
{
    mp_seg *g;
    if (f->n >= f->max)
        return 0;
    g = &f->s[f->n++];
    g->ph = (uint8_t)ph;
    g->stress = (uint8_t)stress;
    g->flags = (uint8_t)flags;
    g->punct = g->tp = g->amp = 0;
    g->pos = f->pos;
    g->ms = g->f0[0] = g->f0[1] = 0;
    return g;
}

/* ------------------------------------------------------------------ the phrase table (FORMAT.md) */

static uint32_t u32at(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* A record's sounds, walked: how many words, or -1 unless they are well
   made and fill exactly len bytes. */
static int cwords(const uint8_t *p, uint32_t len)
{
    uint32_t i = 0;
    int words = 0;
    while (i < len && p[i] != 0xff) {
        if (p[i] == 0xfe) {
            words++;
            i++;
        } else if ((p[i] & 63) < 40)
            i += p[i] >> 6 ? 3 : 2;
        else
            return -1;
    }
    return i + 1 == len ? words : -1;
}

/* The table's record for the hash h, its length in *len, or 0. */
static const uint8_t *record(const uint8_t *d, uint32_t h, uint32_t *len)
{
    uint32_t n = u32at(d + 4), a = 0, b, at;
    for (b = n; a < b;) {                       /* the hashes, ascending */
        uint32_t m = a + (b - a) / 2, k = u32at(d + 8 + 4 * m);
        if (k == h) {
            a = m;
            break;
        }
        if (k < h)
            a = m + 1;
        else
            b = m;
    }
    if (a >= n || u32at(d + 8 + 4 * a) != h)
        return 0;
    at = u32at(d + 8 + 4 * n + 4 * a);
    *len = u32at(d + 12 + 4 * n + 4 * a) - at;
    return d + 12 + 8 * n + at;
}

/* The phrase from t to its punctuation, from the table, or 0; its hash in
   *hash. Its words hashed as compile.py hashes them: lower case, no
   apostrophes, a space between, FNV-1a. */
static const uint8_t *said(const uint8_t *d, const char *t, uint32_t *hash)
{
    uint32_t h = 2166136261u, len = 0;
    int words = 0;

    if (!d)
        return 0;
    while (*t && !stop(*t)) {
        if (!letter(*t)) {
            t++;
            continue;
        }
        if (words++)
            h = (h ^ ' ') * 16777619u;
        for (; letter(*t) || (*t == '\'' && letter(t[1])); t++)
            if (*t != '\'')
                h = (h ^ (uint32_t)lower(*t)) * 16777619u;
    }
    *hash = h;
    if (!words || !(d = record(d, h, &len)))
        return 0;
    return len && cwords(d, len) == words ? d : 0;
}

/* The timing record's entry for the phrase hashed h, or 0: the pause after
   the phrase, in 10 ms steps (255: pond's own), and its loudness, 128 +
   half dB. The record is the one under the hash of no words: 0xFF, then
   six bytes an entry, by hash, ascending. */
static const uint8_t *timing(const uint8_t *d, uint32_t h)
{
    uint32_t len = 0, a = 0, b;
    if (!(d = record(d, 2166136261u, &len)) || len < 7 || (len - 1) % 6 || *d != 0xff)
        return 0;
    for (d++, b = (len - 1) / 6; a < b;) {
        uint32_t m = a + (b - a) / 2, k = u32at(d + 6 * m);
        if (k == h)
            return d + 6 * m + 4;
        if (k < h)
            a = m + 1;
        else
            b = m;
    }
    return 0;
}

/* One word of a table's phrase from p. Returns past it. */
static const uint8_t *cword(front *f, const uint8_t *p)
{
    int first = 1, k = 0;
    for (; *p != 0xfe && *p != 0xff; p += k ? 3 : 2, first = 0) {
        k = p[0] >> 6;
        mp_seg *g = push(f, p[0] & 63, k == 2 ? 1 : k == 3 ? 2 : 0, MP_TABLE | (first ? MP_WORD : 0));
        if (g) {
            g->ms = (uint16_t)(p[1] * 5);
            g->tp = k ? p[2] : 0;
        }
    }
    return p + (*p == 0xfe);
}

/* ------------------------------------------------------------------ the lexicon */

/* The lexicon (lexicon.h) holds the words the network below reads wrong,
   found by a 24-bit hash of the word. It doesn't hold their sounds, only
   how to correct the network: at which letters to override the sounds it
   chooses, and the word's stresses if the network gets those wrong.

   It is a bit stream of entries sorted by hash, in groups of LEX_GROUP;
   lex_index gives each group's first hash and where its bits start. In a
   group, each entry after the first starts with the gap from the hash
   before, Rice-coded. Then come ops, each a gap of letters, counted from
   the end of the word, before a letter whose chunk of sounds follows; the
   op LEX_OPFUNC marks a function word, and LEX_OPEND ends them. Unless it
   is a function word, a bit then says whether the vowels' stresses follow,
   up to LEX_STEND. Ops, chunks and stresses are Huffman-coded. */

typedef struct bits {
    const uint8_t *p;
    uint32_t at;
} bits;

static uint32_t bit(bits *b)
{
    uint32_t v = b->p[b->at >> 3] >> (7 - (b->at & 7)) & 1;
    b->at++;
    return v;
}

/* One symbol of canonical Huffman code t. */
static int sym(bits *b, int t)
{
    int len, code = 0, first = 0, at = lex_symat[t];
    for (len = 1; len <= 16; len++) {
        code |= (int)bit(b);
        if (code - first < lex_count[t][len])
            return lex_sym[at + code - first];
        at += lex_count[t][len];
        first = (first + lex_count[t][len]) << 1;
        code <<= 1;
    }
    return 0;
}

static uint32_t at24(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16; }

/* What the network needs to read a word right. */
typedef struct fix {
    uint8_t chunk[WMAX];        /* each letter's chunk, or 255 for the network's own */
    uint8_t stress[WMAX];       /* the vowels' stresses, in order */
    int     nstress;            /* how many, or -1: the network's */
    int     func;               /* a function word */
} fix;

/* The word of n letters with hash key, from the lexicon, into x. Returns 0
   if it isn't there. */
static int lex(uint32_t key, int n, fix *x)
{
    int a = 0, b = LEX_GROUPS, e, i, c;
    uint32_t k;
    bits r;
    while (b - a > 1) {                         /* the last group starting at or below key */
        int m = (a + b) / 2;
        if (at24(lex_index + 6 * m) <= key)
            a = m;
        else
            b = m;
    }
    k = at24(lex_index + 6 * a);
    r.p = lex_bits;
    r.at = at24(lex_index + 6 * a + 3);
    for (e = 0; e < LEX_GROUP && a * LEX_GROUP + e < LEX_N; e++) {
        int me, at = n;
        if (e) {
            uint32_t q = 0, j;
            while (bit(&r))
                q++;
            for (j = 0; j < LEX_RICE; j++)
                q = q << 1 | bit(&r);
            k += q;
        }
        if (k > key)
            return 0;
        me = k == key;
        for (i = 0; i < WMAX; i++)
            x->chunk[i] = 255;
        x->func = 0;
        x->nstress = -1;
        while ((c = sym(&r, 0)) != LEX_OPEND) {
            if (c == LEX_OPFUNC) {
                x->func = 1;
                continue;
            }
            at -= c + 1;
            c = sym(&r, 1);
            if (at >= 0)
                x->chunk[at] = (uint8_t)c;
        }
        if (!x->func && bit(&r))
            for (x->nstress = 0; (c = sym(&r, 2)) != LEX_STEND;)
                if (x->nstress < WMAX)
                    x->stress[x->nstress++] = (uint8_t)c;
        if (me)
            return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ letters to sounds */

static int vowel_letter(int l) { return l == 1 || l == 5 || l == 9 || l == 15 || l == 21 || l == 25; }

/* The sounds of n letters (1 to 26), as the network reads them, corrected
   by x if it isn't 0. Each sound is a sound | stress << 6. */
static int lts(const uint8_t *l, int n, const fix *x, uint8_t *out)
{
    uint8_t cls[WMAX], sec[WMAX], vg[WMAX];
    int32_t score[WMAX];
    int prev[LTS_P + 1];
    int i, j, k, g = 0, best = -1, m = 0, v = 0;

    for (i = 0; i < n; i++) {                   /* each letter's vowel group */
        if (vowel_letter(l[i]) && !(i && vowel_letter(l[i - 1])))
            g++;
        vg[i] = (uint8_t)g;
    }
    for (k = 0; k <= LTS_P; k++)
        prev[k] = LTS_C;
    for (i = n - 1; i >= 0; i--) {              /* from the end of the word */
        int8_t in[LTS_IN];
        int32_t h[LTS_H], o[LTS_C + 3];
        int at = 0, a, z;
        for (k = -LTS_W; k <= LTS_W; k++) {     /* the letters around it */
            int c = i + k >= 0 && i + k < n ? l[i + k] : 0;
            for (j = 0; j < LTS_E; j++)
                in[at++] = lts_emb[c * LTS_E + j];
        }
        a = vg[i] < 4 ? vg[i] : 4;              /* vowel groups so far, and to come */
        z = g - vg[i] + vowel_letter(l[i]);
        z = z < 4 ? z : 4;
        for (j = 0; j < LTS_E; j++)
            in[at++] = lts_emb[(27 + a) * LTS_E + j];
        for (j = 0; j < LTS_E; j++)
            in[at++] = lts_emb[(32 + z) * LTS_E + j];
        for (k = 0; k < LTS_P; k++)             /* the chunks it gave the letters after it */
            for (j = 0; j < LTS_EP; j++)
                in[at++] = lts_pemb[prev[k] * LTS_EP + j];
        for (j = 0; j < LTS_H; j++)
            h[j] = lts_b1[j] * (1 << LTS_BSHIFT);
        for (k = 0; k < LTS_IN; k++) {
            const int8_t *w = lts_w1 + k * LTS_H;
            if (in[k])
                for (j = 0; j < LTS_H; j++)
                    h[j] += in[k] * w[j];
        }
        for (j = 0; j < LTS_H; j++) {
            int32_t u = h[j] > 0 ? h[j] >> LTS_SHIFT : 0;
            h[j] = u > 255 ? 255 : u;
        }
        for (k = 0; k < LTS_C + 3; k++)
            o[k] = lts_bo[k] * (1 << LTS_BSHIFT2);
        for (j = 0; j < LTS_H; j++) {
            const int8_t *w = lts_wo + j * (LTS_C + 3);
            if (h[j])
                for (k = 0; k < LTS_C + 3; k++)
                    o[k] += h[j] * w[k];
        }
        for (k = 1, a = 0; k < LTS_C; k++)
            if (o[k] > o[a])
                a = k;
        if (x && x->chunk[i] < LTS_C)
            a = x->chunk[i];
        cls[i] = (uint8_t)a;
        z = o[LTS_C] > o[LTS_C + 2] ? o[LTS_C] : o[LTS_C + 2];
        score[i] = o[LTS_C + 1] - z;
        sec[i] = o[LTS_C + 2] > o[LTS_C] && o[LTS_C + 2] >= o[LTS_C + 1];
        for (k = LTS_P; k > 0; k--)
            prev[k] = prev[k - 1];
        prev[0] = a;
    }
    for (i = 0; i < n; i++)                     /* the primary stress where it scores highest */
        if (lts_vowel[cls[i]] && (best < 0 || score[i] > score[best]))
            best = i;
    for (i = 0; i < n; i++)
        for (k = 0; k < 2; k++) {
            int ph = lts_chunk[cls[i]][k], st = 0;
            if (ph >= 40)
                continue;
            if (MP_VOWEL(ph)) {
                st = i == best ? 1 : sec[i] ? 2 : 0;
                if (x && x->nstress >= 0)
                    st = v < x->nstress ? x->stress[v] : 0;
                if (x && x->func)
                    st = 0;                     /* a function word: weak */
                v++;
            }
            if (ph == AX && st)                 /* CMUdict's AH0 is ax, so */
                ph = AH;
            else if (ph == AH && !st)
                ph = AX;
            out[m++] = (uint8_t)(ph | st << 6);
        }
    return m;
}

/* ------------------------------------------------------------------ words */

/* The sounds of a word of letters and apostrophes, n at most WMAX, into s.
   Returns how many; *func: a function word. */
static int pron(const char *w, int n, uint8_t *s, int *func)
{
    uint8_t l[WMAX];
    uint32_t h = LEX_SEED;
    int i, m = 0;
    fix x;
    for (i = 0; i < n; i++) {
        int c = lower((unsigned char)w[i]);
        h = (h ^ (uint32_t)c) * 16777619u;
        if (c != '\'')
            l[m++] = (uint8_t)(c - 'a' + 1);
    }
    if (lex(h >> 8, m, &x)) {
        *func = x.func;
        return lts(l, m, &x, s);
    }
    if (n >= 5 && lower(w[n - 3]) == 'n' && w[n - 2] == '\'' && lower(w[n - 1]) == 't' &&
        (lower(w[n - 4]) == 'd' || lower(w[n - 4]) == 't')) {
        m = pron(w, n - 3, s, func);            /* didn't: did, then ax n t */
        for (i = 0; i < m && !(MP_VOWEL(s[i] & 63) && *func); i++)
            ;
        if (i < m)                              /* a function word's vowel, stressed */
            s[i] = (uint8_t)(((s[i] & 63) == AX ? AH : s[i] & 63) | 1 << 6);
        s[m++] = AX;
        s[m++] = N;
        s[m++] = T;
        *func = 0;
        return m;
    }
    *func = 0;
    return lts(l, m, 0, s);
}

/* Can these consonants start a syllable? */
static int onset2(int a, int b)
{
    if (b == L)
        return a == P || a == B || a == K || a == G || a == F || a == S;
    if (b == R)
        return a == P || a == B || a == K || a == G || a == F || a == T || a == D || a == TH || a == SH;
    if (b == W)
        return a == T || a == D || a == K || a == G || a == S || a == TH;
    if (b == Y)
        return a == P || a == B || a == K || a == G || a == F || a == V || a == M || a == HH;
    return a == S && (b == P || b == T || b == K || b == M || b == N || b == F);
}

static int onset(const uint8_t *c, int k)
{
    if (k == 1)
        return (c[0] & 63) != NG;
    if (k == 2)
        return onset2(c[0] & 63, c[1] & 63);
    if (k == 3)
        return (c[0] & 63) == S && onset2(c[1] & 63, c[2] & 63) &&
               ((c[1] & 63) == P || (c[1] & 63) == T || (c[1] & 63) == K);
    return k == 0;
}

/* A word's sounds as segments: each syllable's first sound marked. */
static void emit(front *f, const uint8_t *s, int n, int flags)
{
    uint8_t mark[SMAX];
    int i, j, last = -1;
    for (i = 0; i < n; i++)
        mark[i] = i == 0;
    for (i = 0; i < n; i++) {
        if (!MP_VOWEL(s[i] & 63))
            continue;
        if (last >= 0) {
            for (j = last + 1; j < i && !onset(s + j, i - j); j++)
                ;
            mark[j] = 1;
        }
        last = i;
    }
    for (i = 0; i < n; i++)
        push(f, s[i] & 63, flags & MP_FUNC ? 0 : s[i] >> 6,
             flags | (i ? 0 : MP_WORD) | (mark[i] ? MP_SYL : 0));
}

/* Say a word of letters and apostrophes. */
static void say(front *f, const char *w, int n, int flags)
{
    uint8_t s[SMAX];
    int func, k;
    if (f->n >= f->max)
        return;                                 /* no room: no work */
    while (n > WMAX) {                          /* a run too long to be a word: in pieces */
        k = pron(w, WMAX, s, &func);
        emit(f, s, k, flags);
        w += WMAX;
        n -= WMAX;
    }
    k = pron(w, n, s, &func);
    emit(f, s, k, flags | (func ? MP_FUNC : 0));
}

static int len0(const char *s)
{
    int n = 0;
    while (s[n] && s[n] != ' ')
        n++;
    return n;
}

/* The i-th word of a list with a space after each. */
static const char *nth(const char *l, int i)
{
    while (i-- > 0)
        l += len0(l) + 1;
    return l;
}

/* Where the text reached once a token ending at e starts: past what
   follows it up to a space or a letter. */
static void reach(front *f, const char *e)
{
    while (*e && !letter(*e) && !digit(*e) && *e != ' ' && *e != '\n')
        e++;
    f->pos = (uint16_t)(e - f->page);
}

/* Say the words of w up to a space, with a hyphen between them
   (et-cetera), and the first in the plural if plural: feet, but hertz. */
static void phrase(front *f, const char *at, const char *w, int plural)
{
    char b[WMAX];
    int k, n;
    if (at)
        reach(f, at);
    for (;; w += k + 1, plural = 0) {
        for (k = 0; w[k] != ' ' && w[k] != '-'; k++)
            b[k] = w[k];
        n = k;
        if (plural && b[n - 2] == 'o')
            b[n - 2] = b[n - 3] = 'e';
        else if (plural && b[n - 1] != 'z')
            b[n++] = 's';
        say(f, b, n, 0);
        if (w[k] == ' ')
            return;
    }
}

static void sayw(front *f, const char *w) { phrase(f, 0, w, 0); }

/* Letters said by name, each its own word. */
static const uint8_t names[] = {
#define S1(p) (uint8_t)(p | 64)
    S1(EY), 255, B, S1(IY), 255, S, S1(IY), 255, D, S1(IY), 255, S1(IY), 255, S1(EH), F, 255,
    JH, S1(IY), 255, S1(EY), CH, 255, S1(AY), 255, JH, S1(EY), 255, K, S1(EY), 255, S1(EH), L, 255,
    S1(EH), M, 255, S1(EH), N, 255, S1(OW), 255, P, S1(IY), 255, K, Y, S1(UW), 255, S1(AA), R, 255,
    S1(EH), S, 255, T, S1(IY), 255, Y, S1(UW), 255, V, S1(IY), 255,
    D, S1(AH), B, AX, L, Y, UW, 255, S1(EH), K, S, 255, W, S1(AY), 255, Z, S1(IY), 255
#undef S1
};

static void spell(front *f, const char *w, int n, int flags)
{
    int i;
    for (i = 0; i < n; i++) {
        const uint8_t *p = names;
        int c = lower((unsigned char)w[i]) - 'a', k = 0;
        if (c < 0 || c >= 26)
            continue;
        while (c)
            c -= *p++ == 255;
        while (p[k] != 255)
            k++;
        emit(f, p, k, flags);
    }
}

/* ------------------------------------------------------------------ numbers */

static const char numbers[] =
    "zero one two three four five six seven eight nine ten eleven twelve thirteen fourteen "
    "fifteen sixteen seventeen eighteen nineteen twenty thirty forty fifty sixty seventy "
    "eighty ninety hundred thousand million billion trillion oh ";
enum { HUNDRED = 28, OH = 33 };

/* The words of v, 0 to 999, onto ids. */
static int group(uint8_t *ids, int n, int v)
{
    if (v >= 100) {
        ids[n++] = (uint8_t)(v / 100);
        ids[n++] = HUNDRED;
        v %= 100;
    }
    if (v >= 20) {
        ids[n++] = (uint8_t)(18 + v / 10);
        v %= 10;
    }
    if (v)
        ids[n++] = (uint8_t)v;
    return n;
}

/* Say number words; the last as an ordinal (1) or a plural (2). */
static void words(front *f, const uint8_t *ids, int n, int last)
{
    char b[24];
    int i, k;
    for (i = 0; i < n; i++) {
        const char *w = nth(numbers, ids[i]);
        k = len0(w);
        if (i < n - 1 || !last) {
            say(f, w, k, 0);
            continue;
        }
        for (i = 0; i < k; i++)
            b[i] = w[i];
        if (last == 1) {                        /* one -> first, twenty -> twentieth */
            static const char odd[] = "first second third fifth eighth ninth twelfth ";
            static const uint8_t which[] = { 1, 2, 3, 5, 8, 9, 12 };
            for (i = 0; i < 7; i++)
                if (ids[n - 1] == which[i]) {
                    sayw(f, nth(odd, i));
                    return;
                }
            if (b[k - 1] == 'y') {
                b[k - 1] = 'i';
                b[k++] = 'e';
            }
            b[k++] = 't';
            b[k++] = 'h';
        } else {                                /* nineties, sixes, hundreds */
            if (b[k - 1] == 'y')
                b[k - 1] = 'i';
            if (b[k - 1] == 'i' || b[k - 1] == 'x')
                b[k++] = 'e';
            b[k++] = 's';
        }
        say(f, b, k, 0);
        return;
    }
}

/* Say the digits d[0..n) as a number: a cardinal up to the trillions, a
   year, or digit by digit. last as for words(). */
static void number(front *f, const char *d, int n, int year, int last)
{
    uint8_t ids[48];
    int i, k = 0, v = 0;
    if (n > 15 || (n > 1 && d[0] == '0')) {     /* digit by digit */
        for (i = 0; i < n && k < 48; i++)
            ids[k++] = (uint8_t)(d[i] - '0');
        words(f, ids, k, last);
        return;
    }
    for (i = 0; i < n; i++)
        v = i < 4 ? v * 10 + d[i] - '0' : v;
    if (year && n == 4 && ((v >= 1100 && v < 2000) || v >= 2010)) {
        k = group(ids, 0, v / 100);
        if (v % 100 == 0)
            ids[k++] = HUNDRED;
        else {
            if (v % 100 < 10)
                ids[k++] = OH;
            k = group(ids, k, v % 100);
        }
        words(f, ids, k, last);
        return;
    }
    for (i = 0; i < n;) {                       /* groups of three, from the most significant */
        int g = (n - i - 1) / 3, w = (n - i - 1) % 3 + 1;
        for (v = 0; w--; i++)
            v = v * 10 + d[i] - '0';
        if (v) {
            k = group(ids, k, v);
            if (g)
                ids[k++] = (uint8_t)(HUNDRED + g);
        }
    }
    if (!k)
        ids[k++] = 0;
    words(f, ids, k, last);
}

/* May the stop at t be read through, as part of a number or an
   abbreviation? Not if the table holds the phrase after it. */
static int through(front *f, const char *t)
{
    uint32_t h;
    return !said(f->table, t + 1, &h);
}

/* Units after a number, each followed by what it says, with a hyphen
   between its words. A unit is read only as written here, maybe with an s
   after it (lbs, mins), so one that starts another comes after it (km/h,
   then km; ms, then m). Some words are spelt as the letter rules read them
   right (giggabyte). */
static const char units[] =
    "km/h kilometer-per-hour m/s meter-per-second mph mile-per-hour km kilometer cm centimeeter "
    "mm millimeeter mi mile ms millissecond min minute m meter ft foot kg kilogram g gram lb pound "
    "oz ounce hr hour h hour sec second s second KB kilobyte MB megabyte GB giggabyte TB terabyte "
    "kHz killohertz MHz megahertz GHz giggahertz Hz hertz "
    "\xc2\xb0" "C degree-selseeus \xc2\xb0" "F degree-fahrenheit \xc2\xb0 degree ";

/* What the unit at u says, if it ends at a space or a mark but not in an
   initialism (4 h.p.), or 0. *end: past it. */
static const char *unit(const char *u, const char **end)
{
    const char *l = units;
    while (*l) {
        int k = len0(l), i;
        for (i = 0; i < k && u[i] == l[i]; i++)
            ;
        l += k + 1;
        if (i == k && !digit(u[i += u[i] == 's']) && !letter(u[i + (u[i] == '.')])) {
            *end = u + i;
            return l;
        }
        l += len0(l) + 1;
    }
    return 0;
}

/* Say the two digits at d as a number, without a 0 before (05 as five), or
   nothing if both are 0. Returns whether it said one. */
static int two(front *f, const char *d)
{
    if (d[0] == '0' && d[1] == '0')
        return 0;
    number(f, d + (*d == '0'), 2 - (*d == '0'), 0, 0);
    return 1;
}

/* A number at t: digits, maybe after - or $, with commas between the
   thousands, a decimal point or a colon before minutes, or st, nd, rd, th
   or s after; or two of them with a slash between; and a unit after.
   Returns past it all. */
static const char *numeral(front *f, const char *t)
{
    const char *d = t + (*t == '-'), *x, *e, *y = 0, *z, *u = 0, *end = 0;
    char buf[48];
    int n = 0, money, last = 0, cents, a, b, i, v = 0, w = 0, one, frac;
    money = *d == '$';
    d += money;
    for (x = d; digit(*x) || (*x == ',' && digit(x[1]) && digit(x[2]) && digit(x[3]) && !digit(x[4]) && through(f, x)); x++)
        if (*x != ',' && n < 48)
            buf[n++] = *x;
    e = x;                                      /* x: what follows the whole number; e: past it all */
    a = lower(e[0]);
    b = a ? lower(e[1]) : 0;
    if (((*e == ':' && n <= 2 && digit(e[1]) && digit(e[2]) && !digit(e[3])) || (*e == '.' && digit(e[1]))) &&
        through(f, e))
        for (e++; digit(*e); e++)
            ;
    else if (((a == 's' && b == 't') || (a == 'n' && b == 'd') || (a == 'r' && b == 'd') || (a == 't' && b == 'h')) &&
             !letter(e[2]))
        last = 1, e += 2;                       /* 21st */
    else if (a == 's' && !letter(b))
        last = 2, e++;                          /* 1990s */
    reach(f, e);
    cents = money && *x == '.' && e - x == 3;
    one = n == 1 && *buf == '1' && e == x;
    if (*x == '/' && e == x && !money && n < 7 && !(d > f->page && d[-1] == '/')) {
        for (y = x + 1; digit(*y) && y - x < 8; y++)
            w = w * 10 + *y - '0';
        for (i = 0; i < n; i++)
            v = v * 10 + buf[i] - '0';
        if (y == x + 1 || digit(*y) || *y == '/' || v > w)
            y = 0;                              /* 80/100, but 24/7 and 12/25/2026 as before */
    }
    z = y ? y : e;
    frac = y && v && v < w && w <= 4;           /* a half, two thirds, three quarters */
    if (!money && !last && *x != ':')
        u = unit(z + (*z == ' '), &end);
    if (*t == '-')
        sayw(f, "minus ");
    if (!frac || v > 1)
        number(f, buf, n, !y && !u && x - d == 4 && x == e - (last == 2) && last != 1, last);
    if (*x == ':' && e > x) {                   /* 10:30, 10:05, 10:00 */
        if (x[1] == '0')
            sayw(f, x[2] == '0' ? "o'clock " : "oh ");
        two(f, x + 1);
    } else if (*x == '.' && e > x && !cents) {   /* 3.14 */
        sayw(f, "point ");
        while (++x < e)
            number(f, x, 1, 0, 0);
    }
    if (money) {                                /* $5, $1.50 */
        phrase(f, 0, "dollar ", n != 1 || *buf != '1');
        if (cents && two(f, x + 1))
            phrase(f, 0, "cent ", x[1] != '0' || x[2] != '1');
    }
    if (y) {
        phrase(f, y, frac ? nth("a-half halves a-third thirds a-quarter quarters ", 2 * w - 4 + (v > 1)) : "out-of ", 0);
        if (!frac)
            number(f, x + 1, (int)(y - x - 1), 0, 0);
        one = frac || w == 1;
    }
    if (u)
        phrase(f, z = end, u, !one);
    return z;
}

/* ------------------------------------------------------------------ words as written */

/* Abbreviations, each followed by what it says. A title comes before a
   name, so its full stop never ends a sentence. */
static const char titles[] =
    "mr mister mrs missus ms miz dr doctor st saint mt mount lt lieutenant vs versus "
    "prof professor capt captain sgt sergeant col colonel gen general gov governor rev reverend ";
static const char others[] =
    "jr junior sr senior etc et-cetera inc incorporated ltd limited co company "
    "no number ave avenue approx approximately dept department ";

/* The abbreviation w[0..n) in list l, or 0. */
static const char *abbrev(const char *l, const char *w, int n)
{
    while (*l) {
        int k = len0(l), i;
        for (i = 0; i < n && i < k && lower((unsigned char)w[i]) == l[i]; i++)
            ;
        l += k + 1;
        if (i == n && k == n)
            return l;
        l += len0(l) + 1;
    }
    return 0;
}

/* Common short words, said in capitals rather than spelt. */
static int short_word(const char *w, int n)
{
    uint32_t v = 0;
    int a = 0, b = (int)(sizeof lex_short / sizeof lex_short[0]), i;
    for (i = 0; i < n; i++)
        v = v * 27 + (uint32_t)(lower((unsigned char)w[i]) - 'a' + 1);
    while (a < b) {
        int m = (a + b) / 2;
        if (lex_short[m] == v)
            return 1;
        if (lex_short[m] < v)
            a = m + 1;
        else
            b = m;
    }
    return 0;
}

/* Does a word in capitals look like an acronym, to be spelt? */
static int acronym(const char *w, int n, int shouting)
{
    static const char starts[] = "bl br ch cl cr dr fl fr gl gr kn ph pl pr qu sc sh sk sl sm sn sp st sw "
                                 "th tr tw wh wr scr spl spr str thr chr sch shr squ ";
    int i, v = -1;
    for (i = 0; i < n && v < 0; i++)
        if (vowel_letter(lower((unsigned char)w[i]) - 'a' + 1) && !(i == 0 && (w[i] | 32) == 'y'))
            v = i;
    if (v < 0)
        return 1;                               /* no vowel: TV, BBC */
    if (shouting)
        return 0;
    if (n <= 3)
        return !short_word(w, n);
    if (v > 1) {                                /* what starts it must start a word */
        const char *l = starts;
        while (*l) {
            int k = len0(l), j;
            for (j = 0; j < k && lower((unsigned char)w[j]) == l[j]; j++)
                ;
            if (j == k && k == v)
                return 0;
            l += k + 1;
        }
        return 1;
    }
    return 0;
}

/* A word at t: letters, with apostrophes (' or a curly one) inside.
   Returns past it, and past a full stop that belongs to it. shouting: the
   phrase is in capitals. */
static const char *word(front *f, const char *t, int shouting)
{
    char w[YAP_TEXT];
    const char *x, *after, *b = t;
    int n = 0, caps = 1, title, named, k, p = t > f->page ? t[-1] : 0;
    while (b > f->page && b[-1] == ' ')
        b--;
    while (b > f->page && letter(b[-1]))
        b--;
    named = upper(*b) && b < t;                 /* after a word with a capital: Elm St. */
    for (;;) {
        int c = (unsigned char)*t;
        if (letter(c)) {
            w[n++] = (char)c;
            caps &= !(c >= 'a' && c <= 'z');
            t++;
        } else if (c == '\'' && letter(t[1]))
            w[n++] = '\'', t++;
        else if (c == 0xe2 && (unsigned char)t[1] == 0x80 && (unsigned char)t[2] == 0x99 && letter(t[3]))
            w[n++] = '\'', t += 3;
        else
            break;
    }
    for (k = 0; digit(t[k]); k++)
        ;
    if (n == 1 && *w == 'x' && (digit(p) ? !k : k == 1 || (k && t[k - 1] == '0'))) {
        phrase(f, t, "times ", 0);              /* 2x, x2, x10, but x86 and x64 spelt */
        return t;
    }
    for (after = t + (*t == '.'); *after == ' '; after++)
        ;
    x = abbrev(titles, w, n);                   /* Mr, Mrs and the like, with a full stop or not */
    title = x != 0;
    if (x && *t != '.' && n > 2 && (w[2] | 32) != 's')
        x = 0;                                  /* but Capt, Gen and Rev only with one */
    if (!x && *t == '.' && !(n == 2 && (*w | 32) == 'n' && !digit(*after)))
        x = abbrev(others, w, n);               /* etc., Jr., No. 5 */
    if (x) {
        if (*t == '.' && (title || (*after && !upper(*after))) && through(f, t))
            t++;                                /* its full stop doesn't end the phrase */
        if (n == 2 && (w[1] | 32) == 't' && (*w | 32) == 's' && (named || !upper(*after)))
            x = "street ";                      /* Elm St., but St. Paul */
        if (n == 2 && (w[1] | 32) == 'r' && (*w | 32) == 'd' && named && !upper(*after))
            x = "drive ";                       /* Oak Dr., but Dr. Who */
        phrase(f, t, x, 0);
        return t;
    }
    if (n == 1 && *t == '.' && ((upper(*w) && upper(*after)) || (letter(t[1]) && t[2] == '.')) && through(f, t)) {
        while (letter(t[1]) && t[2] == '.' && !letter(t[3]) && n < 32 && through(f, t + 2))
            w[n++] = t[1], t += 2;              /* U.S., a.m., e.g. */
        for (after = t + 1; *after == ' '; after++)
            ;
        if (n == 1 || (*after && !upper(*after)))
            t++;                                /* an initial, J. K. Rowling, or mid-sentence */
        reach(f, t);
        spell(f, w, n, 0);
        return t;
    }
    reach(f, t);
    if (n == 1 && (*w | 32) != 'a' && (*w | 32) != 'i')
        spell(f, w, 1, 0);                      /* a letter: plan B */
    else if (caps && n > 1 && acronym(w, n, shouting))
        spell(f, w, n, 0);
    else
        say(f, w, n, caps && n > 1 ? MP_EMPH : 0);
    return t;
}

/* The phrase from t read as text, up to the stop that ends it.

   Not static, so that a compiler doesn't fold it into mp_front, its only
   caller. There f is mp_front's own, and GCC 16 keeps its fields in
   registers, storing and reloading them around every call that takes f:
   1,208 bytes more at -Os (notes/front.md). */
const char *mp_text(front *f, const char *t);
const char *mp_text(front *f, const char *t)
{
    const char *u;
    int caps = 0, low = 0, p0 = f->n, i;
    for (u = t; *u && !stop(*u);) {             /* shouted: mostly words in capitals */
        int n = 0, up = 1;
        if (!letter(*u)) {
            u++;
            continue;
        }
        for (; letter(u[n]); n++)
            up &= upper(u[n]);
        caps += n > 1 && up;
        low += !up;
        u += n;
    }
    while (*t && !stop(*t)) {
        int c = (unsigned char)*t;
        if (c == 0xc3 && (unsigned char)t[1] == 0x97) {
            t += 2;                             /* UTF-8's multiplication sign */
            phrase(f, t, "times ", 0);
        } else if (letter(c))
            t = word(f, t, caps > 1 && caps > low);
        else if (digit(c) || (c == '$' && digit(t[1])) ||
                 (c == '-' && (digit(t[1]) || (t[1] == '$' && digit(t[2]))) &&
                  (t == f->page || !(letter(t[-1]) || digit(t[-1])))))
            t = numeral(f, t);
        else {                                  /* & % + = @ */
            for (i = 0; i < 5 && "&%+=@"[i] != c; i++)
                ;
            if (i < 5)
                phrase(f, t + 1, nth("and percent plus equals at ", i), 0);
            t++;
        }
    }
    for (i = p0; i + 2 < f->n; i++)             /* "the" before a vowel */
        if (f->s[i].ph == DH && (f->s[i].flags & (MP_WORD | MP_FUNC)) == (MP_WORD | MP_FUNC) &&
            f->s[i + 1].ph == AX && f->s[i + 2].flags & MP_WORD && MP_VOWEL(f->s[i + 2].ph))
            f->s[i + 1].ph = IY;
    return t;
}

/* ------------------------------------------------------------------ phrases */

/* What ends the phrase at t: see internal.h. start is its sentence's start. */
static int ending(const char *t, const char *start)
{
    int c = *t, dots = 0;
    const char *u = t;
    while (*u && !letter(*u))
        dots += *u++ == '.';
    if (dots >= 3)
        return 'e';
    if (c == '?') {
        while (*start && !letter(*start))
            start++;
        return lower(start[0]) == 'w' && lower(start[1]) == 'h' ? 'w' :
               lower(start[0]) == 'h' && lower(start[1]) == 'o' && lower(start[2]) == 'w' ? 'w' : '?';
    }
    return c == '!' ? '!' : c == ',' ? ',' : c == ';' || c == ':' ? ';' : '.';
}

int mp_front(const char *page, const uint8_t *table, mp_seg *s, int max)
{
    front f;
    const char *t = page, *sentence = page;

    f.s = s;
    f.n = 0;
    f.max = max;
    f.pos = 0;
    f.page = page;
    f.table = table;
    push(&f, MP_BREATH, 0, 0);
    while (*t) {
        int p0 = f.n;
        uint32_t h = 0;
        const uint8_t *rp = said(table, t, &h), *tm = rp ? timing(table, h) : 0;
        uint16_t article = 0;
        if (t != page && sentence == t && f.n > 1)
            push(&f, MP_BREATH, 0, 0);          /* prosody keeps it or not */
        if (!rp)
            t = mp_text(&f, t);
        while (*t && !stop(*t)) {               /* the phrase from the table */
            const char *w = t, *e;
            int len, start = f.n;
            if (!letter(*t)) {
                t++;
                continue;
            }
            for (len = 0; letter(w[len]) || (w[len] == '\'' && letter(w[len + 1])); len++)
                ;
            t = w + len;
            for (e = t; *e && !letter(*e) && *e != ' ' && *e != '\n'; e++)
                ;                               /* the word shows with what follows it */
            f.pos = (uint16_t)(e - page);
            /* flite says "a" differently alone and in a phrase. Alignment
               can leave its record empty and put its schwa on the previous
               word, or on the next one at the start of a phrase. */
            if (*rp == 0xfe && len == 1 && lower(*w) == 'a') {
                if (start > p0 && s[start - 1].ph == AX && !(s[start - 1].flags & MP_WORD)) {
                    s[start - 1].flags |= MP_WORD;
                    s[start - 1].pos = f.pos;
                    s[start - 1].stress = 0;
                } else
                    article = f.pos;
                rp++;
                continue;
            }
            rp = cword(&f, rp);
            if (article && f.n > start + 1 && s[start].ph == AX) {
                uint8_t stress = s[start].stress;
                s[start].pos = article;
                s[start].stress = 0;
                s[start + 1].flags |= MP_WORD;
                for (int j = start + 1; stress && j < f.n; j++)
                    if (MP_VOWEL(s[j].ph)) {
                        s[j].stress = stress;
                        break;
                    }
            }
            article = 0;
        }
        if (f.n > p0 && !(f.n == p0 + 1 && s[p0].ph == MP_BREATH)) {
            mp_seg *g = push(&f, MP_PAU, 0, tm ? MP_TABLE : 0);
            if (g) {
                g->punct = (uint8_t)ending(t, sentence);
                if (tm) {                       /* the table's pause and loudness */
                    g->tp = tm[0];
                    g->amp = tm[1];
                }
            }
        } else if (f.n == p0 + 1)
            f.n--;                              /* a breath before nothing */
        if (*t == '.' || *t == '!' || *t == '?')
            sentence = t + 1;
        while (stop(*t))
            t++;
    }
    return f.n;
}
