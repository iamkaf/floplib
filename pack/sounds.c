/* pack/sounds.c: SNDS, a game's recordings for sound/sfx.c, from WAVs a
   text names: sounds.py's maker in C, byte for byte (tests/makers.py),
   which a game needs no Python for. sounds.py says the text and why each
   codec; sound/sfx.c's header comment, the bytes. One line builds it:

       cc -O2 floplib/pack/sounds.c -o sounds

       sounds [--sounds TEXT] [--manifest MANIFEST]   TEXT content/sounds/sounds.txt if not named

   A game whose text is elsewhere can build it with -DSOUNDS_TEXT="..."
   (the example does, in example/sounds.c). */
#define _CRT_SECURE_NO_WARNINGS        /* MSVC: fopen is fine */
#include "maker.h"

#ifndef SOUNDS_TEXT
#define SOUNDS_TEXT "content/sounds/sounds.txt"
#endif
#define SOUNDS 1024
#define FRAMES (1L << 24)

static const char *const classes[] = { "near", "far", "ui", "bed", "wind", "music", "voice", "gun", "foley" };
static const char *const keys[] = { "vol", "pri", "near", "vary", "room", "loop" };
static const long most[] = { 65535, 255, 65535, 100, 255, 1 }, fallback[] = { 4096, 128, 0, 0, 0, 0 };
static const int steps[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
    27086, 29794, 32767,
};
static const int moves[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

typedef struct {
    char *name;
    uint32_t rate, frames;
    int adpcm, cls;
    long o[6];
    mk_buf data;
} sound;

static sound sounds[SOUNDS + 1];
static int nsounds;

static uint32_t le(const uint8_t *p, int n)
{
    uint32_t v = 0;
    for (int i = n - 1; i >= 0; i--)
        v = v << 8 | p[i];
    return v;
}

/* sounds.py's wav(): the WAV at path, its rate, and its samples, mono, in *x */
static uint32_t wav(const char *path, int16_t **x, uint32_t *rate)
{
    FILE *f = fopen(path, "rb");
    mk_buf t = { 0 };
    char chunk[65536];
    size_t got, at = 12, fmt = 0, nfmt = 0, pcm = 0, npcm = 0;
    int has_fmt = 0, has_pcm = 0;
    if (!f)
        mk_die("cannot read %s", path);
    while ((got = fread(chunk, 1, sizeof chunk, f)) > 0)
        mk_put(&t, chunk, got);
    fclose(f);
    if (t.n < 12 || memcmp(t.b, "RIFF", 4) || memcmp(t.b + 8, "WAVE", 4))
        mk_die("%s is not a WAV", path);
    while (at + 8 <= t.n) {
        size_t size = le(t.b + at + 4, 4);
        if (size > t.n - at - 8)
            mk_die("%s: a chunk runs past its end", path);
        if (!memcmp(t.b + at, "fmt ", 4) && !has_fmt)
            has_fmt = 1, fmt = at + 8, nfmt = size;
        else if (!memcmp(t.b + at, "data", 4) && !has_pcm)
            has_pcm = 1, pcm = at + 8, npcm = size;
        at += 8 + size + (size & 1);
    }
    if (!has_fmt || !has_pcm || nfmt < 16)
        mk_die("%s: no format or no samples", path);
    const uint8_t *fm = t.b + fmt;
    uint32_t tag = le(fm, 2), ch = le(fm + 2, 2), bits = le(fm + 14, 2);
    *rate = le(fm + 4, 4);
    if (tag == 0xfffe)
        tag = nfmt >= 26 && fm[24] == 1 && fm[25] == 0 ? 1 : 0;
    if (tag != 1 || (ch != 1 && ch != 2) || bits != 16)
        mk_die("%s: not 16-bit samples, mono or stereo", path);
    if (*rate < 4000 || *rate > 96000)
        mk_die("%s: a rate of %u, not 4,000 to 96,000 Hz", path, (unsigned)*rate);
    size_t frames = npcm / (2 * ch);
    if (frames < 1 || frames > (size_t)FRAMES)
        mk_die("%s: %zu frames, not 1 to %ld", path, frames, FRAMES);
    *x = mk_grow(0, frames * sizeof **x);
    for (size_t i = 0; i < frames; i++) {
        const uint8_t *p = t.b + pcm + 2 * ch * i;
        int32_t l = (int16_t)le(p, 2);
        (*x)[i] = (int16_t)(ch == 1 ? l : (l + (int16_t)le(p + 2, 2)) >> 1);
    }
    free(t.b);
    return (uint32_t)frames;
}

static void mulaw(mk_buf *out, const int16_t *x, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        int32_t v = x[i], sign = v < 0 ? 0x80 : 0, e = 0;
        v = (v < 0 ? -v : v) > 32635 ? 32635 : v < 0 ? -v : v;
        v += 0x84;
        while (e < 7 && v >> (e + 8))
            e++;
        mk_le(out, ~(uint32_t)(sign | e << 4 | (v >> (e + 3) & 0x0f)) & 0xff, 1);
    }
}

/* sounds.py's ima(): v as a nibble from *pred and *index, which become the decoder's next */
static int ima(int32_t v, int32_t *pred, int *index)
{
    int32_t step = steps[*index], diff = v - *pred, vp;
    int nib = 0;
    if (diff < 0)
        nib = 8, diff = -diff;
    vp = step >> 3;
    if (diff >= step)
        nib |= 4, diff -= step, vp += step;
    step >>= 1;
    if (diff >= step)
        nib |= 2, diff -= step, vp += step;
    step >>= 1;
    if (diff >= step)
        nib |= 1, vp += step;
    *pred = nib & 8 ? *pred - vp : *pred + vp;
    *pred = *pred < -32768 ? -32768 : *pred > 32767 ? 32767 : *pred;
    *index += moves[nib & 7];
    *index = *index < 0 ? 0 : *index > 88 ? 88 : *index;
    return nib;
}

static void adpcm(mk_buf *out, const int16_t *x, uint32_t n)
{
    int best = 0, index, have = 0, low = -1;
    long long least = 0;
    int32_t pred;
    for (int start = 0; start < 89; start++) {   /* the step index that follows its first 256 samples best */
        long long err = 0;
        pred = x[0], index = start;
        for (uint32_t i = 1; i < n && i <= 256; i++) {
            ima(x[i], &pred, &index);
            err += (long long)(x[i] - pred) * (x[i] - pred);
        }
        if (!have || err < least)
            have = 1, least = err, best = start;
    }
    mk_le(out, (uint16_t)x[0], 2);
    mk_le(out, (unsigned)best, 1);
    mk_le(out, 0, 1);
    pred = x[0], index = best;
    for (uint32_t i = 1; i < n; i++) {
        int nib = ima(x[i], &pred, &index);
        if (low < 0)
            low = nib;
        else
            mk_le(out, (unsigned)(low | nib << 4), 1), low = -1;
    }
    if (low >= 0)
        mk_le(out, (unsigned)low, 1);
}

static void read_text(const char *path)
{
    char **lines, *slash = 0;
    int count;
    lines = mk_lines(path, &count);
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\')
            slash = (char *)p;
    for (int l = 0; l < count; l++) {
        char *w[64], *hash = strchr(lines[l], '#');
        int n;
        if (hash)
            *hash = 0;
        n = mk_split(lines[l], w, 64, -1);
        if (!n)
            continue;
        if (n == 64)
            mk_die("%s:%d: too many words", path, l + 1);
        if (n < 3 || (strcmp(w[2], "mulaw") && strcmp(w[2], "adpcm")))
            mk_die("%s:%d: NAME FILE mulaw|adpcm key=value ...", path, l + 1);
        for (int i = 0; i < nsounds; i++)
            if (!strcmp(sounds[i].name, w[0]))
                mk_die("%s:%d: %s twice", path, l + 1, w[0]);
        if (nsounds > SOUNDS)
            mk_die("%s: at most %d sounds", path, SOUNDS);
        sound *s = &sounds[nsounds++];
        int seen[7] = { 0 };
        s->name = w[0];
        s->adpcm = !strcmp(w[2], "adpcm");
        for (int k = 0; k < 6; k++)
            s->o[k] = fallback[k];
        for (int i = 3; i < n; i++) {
            char *eq = strchr(w[i], '='), *v;
            int k = -1;
            if (eq) {
                *eq = 0, v = eq + 1;
                if (!strcmp(w[i], "class"))
                    k = 6;
                for (int j = 0; j < 6; j++)
                    if (!strcmp(w[i], keys[j]))
                        k = j;
            }
            if (k < 0 || seen[k]++)
                mk_die("%s:%d: %s is not one of class= vol= pri= near= vary= room= loop=, each once", path, l + 1, w[i]);
            if (k == 6) {
                s->cls = -1;
                for (int c = 0; c < 9; c++)
                    if (!strcmp(v, classes[c]))
                        s->cls = c;
                if (s->cls < 0)
                    mk_die("%s:%d: class is one of near, far, ui, bed, wind, music, voice, gun, foley", path, l + 1);
            } else {
                long long x;
                if (!mk_int(v, &x) || x < 0 || x > most[k])
                    mk_die("%s:%d: %s is 0 to %ld", path, l + 1, keys[k], most[k]);
                s->o[k] = (long)x;
            }
        }
        /* os.path.join(os.path.dirname(path), FILE) */
        char *file = w[1];
        if (slash && file[0] != '/' && file[0] != '\\' && !(file[0] && file[1] == ':')) {
            size_t d = (size_t)(slash - path) + 1;
            file = mk_grow(0, d + strlen(w[1]) + 1);
            memcpy(file, path, d);
            strcpy(file + d, w[1]);
        }
        int16_t *x;
        s->frames = wav(file, &x, &s->rate);
        if (s->adpcm)
            adpcm(&s->data, x, s->frames);
        else
            mulaw(&s->data, x, s->frames);
        free(x);
    }
    if (nsounds > SOUNDS)
        mk_die("%s: at most %d sounds", path, SOUNDS);
}

int main(int argc, char **argv)
{
    const char *text = SOUNDS_TEXT;
    mk_who = "sounds";
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--sounds") && i + 1 < argc)
            text = argv[++i];
        else if (!strcmp(argv[i], "--manifest") && i + 1 < argc)
            i++;                       /* the packer gives every maker the manifest; the rate is each sound's own */
        else
            mk_die("usage: sounds [--sounds TEXT] [--manifest MANIFEST]");
    if (!*text)
        return 0;
    read_text(text);
    mk_buf out = { 0 }, names = { 0 };
    for (int i = 0; i < nsounds; i++)
        mk_str(&names, sounds[i].name);
    size_t at = 2 + 24 * (size_t)nsounds + names.n;
    mk_le(&out, (unsigned)nsounds, 2);
    for (int i = 0; i < nsounds; i++) {
        sound *s = &sounds[i];
        mk_le(&out, at, 4);
        mk_le(&out, s->frames, 4);
        mk_le(&out, s->rate, 4);
        mk_le(&out, (uint64_t)s->o[0], 2);    /* vol */
        mk_le(&out, (uint64_t)s->o[2], 2);    /* near */
        mk_le(&out, (unsigned)s->adpcm, 1);
        mk_le(&out, (uint64_t)s->o[5], 1);    /* loop */
        mk_le(&out, (unsigned)s->cls, 1);
        mk_le(&out, (uint64_t)s->o[1], 1);    /* pri */
        mk_le(&out, (uint64_t)s->o[3], 1);    /* vary */
        mk_le(&out, (uint64_t)s->o[4], 1);    /* room */
        mk_le(&out, 0, 2);
        at += s->data.n;
    }
    mk_put(&out, names.b, names.n);
    for (int i = 0; i < nsounds; i++)
        mk_put(&out, sounds[i].data.b, sounds[i].data.n);
    mk_section("SNDS", &out);
    return 0;
}
