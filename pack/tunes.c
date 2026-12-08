/* pack/tunes.c: TUNE, a game's music for ../sound/synth.c, from the text
   the game writes, as tunes.py makes it, byte for byte: a maker, as
   pack.c says one. tunes.py says how the text is written; the section,
   little-endian, is ../sound/synth.c's header comment. Every time, rate
   and pitch is worked out here for the game's GAME_RATE (its manifest), in
   IEEE doubles and in Python's order, with C's exp and pow, which Python's
   are; a number rounds half to even, as round() does.

       cc -O2 pack/tunes.c -o tunes -lm
       cl /O2 pack\tunes.c /Fe:tunes.exe

       tunes [--tunes TEXT] [--manifest MANIFEST]

   Run from the game's root: TEXT is content/music/tunes.txt and MANIFEST
   manifest.h if not named; an empty TEXT makes no section, as tunes.py's
   pack() makes none of no text. Writes TUNE to its standard output. */
#define _CRT_SECURE_NO_WARNINGS        /* MSVC: fopen and strcpy are fine */
#include <math.h>
#include "maker.h"

#define CHANNELS 8
#define PIECES 16
#define INSTRUMENTS 16
#define ECHO 32768
#define PI 3.141592653589793           /* math.pi */

static const char *const WAVES[] = { "sine", "triangle", "square", "saw", "noise" };

/* ---- a line's KEY=VALUE words, as tunes.py's words(): a dict, the last
   value of a key kept at its first place ---- */

typedef struct { char *key[64], *value[64]; int n; } kv;

static void words(kv *w, char **rest, int n, const char *where)
{
    w->n = 0;
    for (int i = 0; i < n; i++) {
        char *eq = strchr(rest[i], '=');
        int k = 0;
        if (!eq)
            mk_die("%s: %s is not KEY=VALUE", where, rest[i]);
        *eq = 0;
        while (k < w->n && strcmp(w->key[k], rest[i]))
            k++;
        if (k == w->n) {
            if (w->n == 64)
                mk_die("%s: too many KEY=VALUE", where);
            w->key[w->n++] = rest[i];
        }
        w->value[k] = eq + 1;
    }
}

static const char *get(const kv *w, const char *key)
{
    for (int k = 0; k < w->n; k++)
        if (!strcmp(w->key[k], key))
            return w->value[k];
    return NULL;
}

static void known(const kv *w, const char *const *keys, const char *where)
{
    for (int k = 0; k < w->n; k++) {
        int i = 0;
        while (keys[i] && strcmp(keys[i], w->key[k]))
            i++;
        if (!keys[i])
            mk_die("%s: no %s", where, w->key[k]);
    }
}

static const char *at_;                 /* the line a number is read on, for what is said of it */

static double num(const char *s)        /* float(s) */
{
    double v;
    if (!mk_float(s, &v))
        mk_die("%s: %s is not a number", at_, s);
    return v;
}

static double num_or(const kv *w, const char *key, double dflt)   /* float(w.get(key, dflt)) */
{
    const char *s = get(w, key);
    return s ? num(s) : dflt;
}

static long long whole(const char *s)   /* int(s) */
{
    long long v;
    if (!mk_int(s, &v))
        mk_die("%s: %s is not a whole number", at_, s);
    return v;
}

/* int(round(v)), which Python refuses for nan and inf. */
static double rounded(double v)
{
    if (!isfinite(v))
        mk_die("%s: a number is not finite", at_);
    return nearbyint(v);                /* halves to even, in the default rounding */
}

/* tunes.py's q(): v in fixed point of so many bits, from 0 to top. */
static uint32_t q(double v, int bits, double top)
{
    double r = rounded(v * (double)(1ull << bits));
    return (uint32_t)(r < 0 ? 0 : r > top ? top : r);
}

static unsigned corner(const char *hz, int rate)   /* a one-pole low-pass at hz, or none */
{
    return hz ? q(1 - exp(-2 * PI * num(hz) / rate), 16, 65535) : 65535;
}

static uint32_t fall(double ms, int rate)          /* a multiplier a sample, Q30, that falls 60 dB in ms */
{
    return ms <= 0 ? 0 : q(pow(10, -3 / (ms * rate / 1000)), 30, (1 << 30) - 1);
}

/* ---- the text ---- */

static mk_buf insts;                    /* each instrument's 48 bytes */
static char **names;
static int ninsts;

typedef struct { int inst, pan, layer; unsigned gain; uint8_t *steps; size_t n, cap; } channel;
typedef struct { char *name; mk_buf head; channel *chans; int nchans; } piece;

static piece *pieces;
static int npieces;

static void instrument(kv *w, int rate, const char *where)
{
    static const char *const keys[] = { "wave", "gain", "attack", "decay", "sustain", "release", "ratio", "index",
                                        "detune", "lo", "hi", "vibrato", "vrate", NULL };
    known(w, keys, where);
    const char *wave = get(w, "wave");
    int kind = 0;
    if (!wave)
        wave = "sine";
    while (kind < 5 && strcmp(WAVES[kind], wave))
        kind++;
    if (kind == 5)
        mk_die("%s: wave is one of sine, triangle, square, saw, noise", where);
    double attack = num_or(w, "attack", 5), sustain = num_or(w, "sustain", 1);
    const char *lo = get(w, "lo") ? get(w, "lo") : get(w, "hi"), *hi = get(w, "hi") ? get(w, "hi") : lo;
    double index = num_or(w, "index", 0);
    if (index != 0 && !get(w, "ratio"))
        mk_die("%s: index wants a ratio", where);
    if (index / (2 * PI) >= 1)
        mk_die("%s: index is under 2 pi", where);
    double vib = num_or(w, "vibrato", 0), decay = num_or(w, "decay", 0);
    double rise = attack * rate / 1000, gain = num_or(w, "gain", 1);
    if (!(rise > 1))                    /* max(1, ...), nan too */
        rise = 1;
    double step = rounded((1 << 24) / rise);
    mk_le(&insts, (unsigned)kind, 1);
    mk_le(&insts, 0, 1);
    mk_le(&insts, q(gain, 12, 65535), 2);
    mk_le(&insts, (uint32_t)(step < 1 ? 1 : step > 1 << 24 ? 1 << 24 : step), 4);
    mk_le(&insts, decay > 0 ? fall(decay, rate) : 0, 4);
    mk_le(&insts, decay > 0 ? q(sustain, 24, 1 << 24) : 1 << 24, 4);
    mk_le(&insts, fall(num_or(w, "release", 200), rate), 4);
    mk_le(&insts, q(num_or(w, "ratio", 0), 16, 0xffffffff), 4);
    mk_le(&insts, q(index / (2 * PI), 32, 0xffffffff), 4);
    mk_le(&insts, get(w, "detune") ? q(pow(2, num(get(w, "detune")) / 1200), 16, 0xffffffff) : 0, 4);
    mk_le(&insts, corner(lo, rate), 2);
    mk_le(&insts, corner(hi, rate), 2);
    mk_le(&insts, vib != 0 ? q(pow(2, vib / 1200) - 1, 16, 65535) : 0, 2);
    mk_le(&insts, 0, 2);
    mk_le(&insts, vib != 0 ? q(num_or(w, "vrate", 5) / rate, 32, 0xffffffff) : 0, 4);
    mk_le(&insts, 0, 4);
}

/* tunes.py's note(): a step's byte, its MIDI note and 2. */
static int note(const char *t, const char *where)
{
    static const int NOTES[7] = { 9, 11, 0, 2, 4, 5, 7 };     /* a to g */
    const char *s = t;
    int n, sharp = 0, neg;
    if (*s < 'a' || *s > 'g')
        goto bad;
    n = NOTES[*s++ - 'a'];
    if (*s == '#' || *s == 'b')         /* the regex's [#b]?: a 'b' here is never the octave */
        sharp = *s++ == '#' ? 1 : -1;
    neg = *s == '-';
    s += neg;
    if (*s < '0' || *s > '9' || s[1])
        goto bad;
    n += 12 * ((neg ? -1 : 1) * (*s - '0') + 1) + sharp;
    if (n < 0 || n > 127)
        mk_die("%s: %s is out of MIDI's range", where, t);
    return n + 2;
bad:
    mk_die("%s: %s is not a note, '-' or '.'", where, t);
}

static void read_text(const char *path, int rate)
{
    char **lines, **w = NULL, where[4200];
    int count;
    channel *chan = NULL;
    lines = mk_lines(path, &count);
    for (int l = 0; l < count; l++) {
        char *s = lines[l], *cut = NULL;
        snprintf(where, sizeof where, "%s:%d", path, l + 1);
        at_ = where;
        for (char *p = s, *before = NULL; *p; before = p, p += mk_char(p))  /* a comment; f#4 is a note */
            if (*p == '#' && (!before || mk_space(before))) {
                cut = before ? before : p;
                break;
            }
        if (cut)
            *cut = 0;
        int room = (int)strlen(s) / 2 + 2;   /* as many words as a line can have */
        w = mk_grow(w, sizeof *w * (size_t)room);
        int n = mk_split(s, w, room, -1);
        if (!n)
            continue;
        if (!strcmp(w[0], "instrument")) {
            int seen = 0;
            for (int i = 0; n > 1 && i < ninsts; i++)
                seen |= !strcmp(names[i], w[1]);
            if (n < 2 || seen)
                mk_die("%s: instrument NAME, a name not used before", where);
            names = mk_grow(names, sizeof *names * ((size_t)ninsts + 1));
            names[ninsts++] = w[1];
            kv k;
            words(&k, w + 2, n - 2, where);
            instrument(&k, rate, where);
        } else if (!strcmp(w[0], "piece")) {
            static const char *const keys[] = { "bpm", "steps", "echo", "feedback", "wet", "damp", NULL };
            kv k;
            if (n < 2)
                mk_die("%s: piece NAME", where);
            words(&k, w + 2, n - 2, where);
            known(&k, keys, where);
            const char *echo = get(&k, "echo") ? get(&k, "echo") : "300,450";
            char *copy = mk_grow(0, strlen(echo) + 1), *p = copy;
            double ms[2], delay[2];
            int np = 0;
            strcpy(copy, echo);
            for (;;) {                  /* each of echo.split(","), a number */
                char *comma = strchr(p, ',');
                if (comma)
                    *comma = 0;
                double v = num(p);
                if (np < 2)
                    ms[np] = v;
                np++;
                if (!comma)
                    break;
                p = comma + 1;
            }
            free(copy);
            if (np != 2)
                mk_die("%s: echo is two delays of 1 to %d ms", where, ECHO * 1000 / rate);
            for (int i = 0; i < 2; i++)
                delay[i] = rounded(ms[i] * rate / 1000);
            if (!(delay[0] > 0 && delay[0] < ECHO) || !(delay[1] > 0 && delay[1] < ECHO))
                mk_die("%s: echo is two delays of 1 to %d ms", where, ECHO * 1000 / rate);
            double step = rounded((double)rate * 60 / (num_or(&k, "bpm", 90) * num_or(&k, "steps", 4)));
            if (step < 0 || step > 0xffffffff)
                mk_die("%s: a step is out of range", where);
            pieces = mk_grow(pieces, sizeof *pieces * ((size_t)npieces + 1));
            piece *pc = &pieces[npieces++];
            memset(pc, 0, sizeof *pc);
            pc->name = w[1];
            mk_le(&pc->head, (uint32_t)step, 4);
            mk_le(&pc->head, (unsigned)delay[0], 2);
            mk_le(&pc->head, (unsigned)delay[1], 2);
            mk_le(&pc->head, q(num_or(&k, "feedback", 0.3), 16, 65535), 2);
            mk_le(&pc->head, q(num_or(&k, "wet", 0.25), 16, 65535), 2);
            mk_le(&pc->head, corner(get(&k, "damp") ? get(&k, "damp") : "3000", rate), 2);
            chan = NULL;
        } else if (!strcmp(w[0], "channel")) {
            static const char *const keys[] = { "gain", "pan", "layer", NULL };
            int inst = -1;
            for (int i = 0; n > 1 && i < ninsts && inst < 0; i++)
                if (!strcmp(names[i], w[1]))
                    inst = i;
            if (!npieces || n < 2 || inst < 0)
                mk_die("%s: channel INSTRUMENT, after a piece, of an instrument above", where);
            kv k;
            words(&k, w + 2, n - 2, where);
            known(&k, keys, where);
            long long layer = get(&k, "layer") ? whole(get(&k, "layer")) : 0;
            if (layer < 0 || layer > 7)
                mk_die("%s: layer is 0 to 7", where);
            piece *pc = &pieces[npieces - 1];
            double pan = rounded(num_or(&k, "pan", 0) * 127);
            pc->chans = mk_grow(pc->chans, sizeof *pc->chans * ((size_t)pc->nchans + 1));
            chan = &pc->chans[pc->nchans++];
            memset(chan, 0, sizeof *chan);
            chan->inst = inst;
            chan->pan = (int)(pan < -127 ? -127 : pan > 127 ? 127 : pan);
            chan->gain = q(num_or(&k, "gain", 1), 12, 65535);
            chan->layer = (int)layer;
        } else {
            long long times = 1;
            uint8_t *steps = NULL;
            size_t ns = 0;
            if (!chan)
                mk_die("%s: steps before a channel", where);
            if (w[n - 1][0] == 'x' && w[n - 1][1]) {
                const char *d = w[n - 1] + 1;
                while (*d >= '0' && *d <= '9')
                    d++;
                if (!*d) {
                    times = whole(w[n - 1] + 1);
                    n--;
                }
            }
            for (int i = 0; i < n; i++)
                if (strcmp(w[i], "|")) {
                    steps = mk_grow(steps, ns + 1);
                    steps[ns++] = !strcmp(w[i], "-") ? 0 : !strcmp(w[i], ".") ? 1 : (uint8_t)note(w[i], where);
                }
            for (long long t = 0; t < times && ns; t++) {
                if (chan->n + ns > 1u << 24)            /* far past the 65535 steps a channel may have */
                    mk_die("%s: a channel has 1 to 65535 steps", where);
                if (chan->n + ns > chan->cap)
                    chan->steps = mk_grow(chan->steps, chan->cap = (chan->n + ns) * 2);
                memcpy(chan->steps + chan->n, steps, ns);
                chan->n += ns;
            }
            free(steps);
        }
    }
    if (ninsts > INSTRUMENTS || npieces > PIECES)
        mk_die("%s: at most %d instruments and %d pieces", path, INSTRUMENTS, PIECES);
}

/* tunes.py's rate_of(): the first line #define GAME_RATE N of the manifest. */
static int rate_of(const char *manifest)
{
    char **lines;
    int count;
    lines = mk_lines(manifest, &count);
    for (int l = 0; l < count; l++) {
        char *s = lines[l];
        int k;
        while ((k = mk_space(s)))
            s += k;
        if (strncmp(s, "#define", 7) || !mk_space(s += 7))
            continue;
        while ((k = mk_space(s)))
            s += k;
        if (strncmp(s, "GAME_RATE", 9) || !mk_space(s += 9))
            continue;
        while ((k = mk_space(s)))
            s += k;
        long long v = 0;
        int digits = 0;
        while (*s >= '0' && *s <= '9' && v < 1000000000)
            v = v * 10 + (*s++ - '0'), digits++;
        if (!digits)
            continue;
        if (!v || v >= 1000000000)
            mk_die("%s: GAME_RATE is out of range", manifest);
        return (int)v;
    }
    mk_die("%s has no GAME_RATE", manifest);
}

int main(int argc, char **argv)
{
    const char *text = "content/music/tunes.txt", *manifest = "manifest.h";
    mk_who = "tunes";
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--tunes") && i + 1 < argc)
            text = argv[++i];
        else if (!strcmp(argv[i], "--manifest") && i + 1 < argc)
            manifest = argv[++i];
        else
            mk_die("usage: tunes [--tunes TEXT] [--manifest MANIFEST]");
    if (!*text)
        return 0;
    int rate = rate_of(manifest);
    read_text(text, rate);
    mk_buf out = { 0 };
    mk_le(&out, (uint32_t)rate, 4);
    for (int n = 120; n < 132; n++)                 /* the top octave's steps a sample, Q32 */
        mk_le(&out, q(440 * pow(2, (double)(n - 69) / 12) / rate, 32, 0xffffffff), 4);
    mk_le(&out, (unsigned)ninsts, 1);
    mk_put(&out, insts.b, insts.n);
    mk_le(&out, (unsigned)npieces, 1);
    for (int p = 0; p < npieces; p++) {
        piece *pc = &pieces[p];
        if (!pc->nchans || pc->nchans > CHANNELS)
            mk_die("%s: piece %s has 1 to %d channels", text, pc->name, CHANNELS);
        mk_str(&out, pc->name);
        mk_put(&out, pc->head.b, pc->head.n);
        mk_le(&out, (unsigned)pc->nchans, 1);
        for (int c = 0; c < pc->nchans; c++) {
            channel *ch = &pc->chans[c];
            if (!ch->n || ch->n > 65535)
                mk_die("%s: a channel of %s has 1 to 65535 steps", text, pc->name);
            mk_le(&out, (unsigned)ch->inst, 1);
            mk_le(&out, (uint8_t)(int8_t)ch->pan, 1);
            mk_le(&out, ch->gain, 2);
            mk_le(&out, (unsigned)ch->layer, 1);
            mk_le(&out, 0, 1);
            mk_le(&out, ch->n, 2);
            mk_put(&out, ch->steps, ch->n);
        }
    }
    mk_section("TUNE", &out);
    return 0;
}
