/* pack/sounds.c: SNDS, a game's recordings for sound/sfx.c, from WAVs a
   text names: sounds.py's maker in C, byte for byte (tests/makers.py),
   which a game needs no Python for. sounds.py says the text and why each
   codec; sound/sfx.c's header comment, the bytes. Opus is coded by
   pack/opus.h, and picked by pack/pick.h, which this includes. One line builds it:

       cc -O2 floplib/pack/sounds.c -o sounds

       sounds [--sounds TEXT] [--manifest MANIFEST]   TEXT content/sounds/sounds.txt if not named

   A game whose text is elsewhere can build it with -DSOUNDS_TEXT="..."
   (the example does, in example/sounds.c). */
#define _CRT_SECURE_NO_WARNINGS        /* MSVC: fopen is fine */
#include "pick.h"

#ifndef SOUNDS_TEXT
#define SOUNDS_TEXT "content/sounds/sounds.txt"
#endif
#define SOUNDS 1024
#define FRAMES (1L << 24)

static const char *const classes[] = { "near", "far", "ui", "bed", "wind", "music", "voice", "gun", "foley", "score" };
static const char *const keys[] = { "vol", "pri", "near", "vary", "room", "loop", "kbps", "piece" };
static const char *const picks[] = { "kbps", "mulaw", "adpcm" };
static const long least[] = { 0, 0, 0, 0, 0, 0, 6, 0 }, most[] = { 65535, 255, 65535, 100, 255, 1, 255, 65535 },
                  fallback[] = { 4096, 128, 0, 0, 0, 0, 32, 0 };
#define KEYS 8
#define LAYERS 16                      /* a piece's layers, at most */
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
    uint32_t rate, frames, loop;       /* loop: the frame it loops from */
    int codec, cls, layers;            /* codec 0 mu-law, 1 IMA ADPCM, 2 Opus, 3 Tine; layers: of a piece, that follow it */
    long o[KEYS];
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

/* the step index that follows x's first 256 samples best */
static int adpcm_start(const int16_t *x, uint32_t n)
{
    int best = 0, index, have = 0;
    long long least = 0;
    int32_t pred;
    for (int start = 0; start < 89; start++) {
        long long err = 0;
        pred = x[0], index = start;
        for (uint32_t i = 1; i < n && i <= 256; i++) {
            ima(x[i], &pred, &index);
            err += (long long)(x[i] - pred) * (x[i] - pred);
        }
        if (!have || err < least)
            have = 1, least = err, best = start;
    }
    return best;
}

static void adpcm(mk_buf *out, const int16_t *x, uint32_t n)
{
    int best = adpcm_start(x, n), index, low = -1;
    int32_t pred;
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

/* sounds.py's heard(): x as a game plays it back in mu-law (pick 1) or ADPCM (2), sound/sfx.c's frame() */
static int16_t *heard(int pick, const int16_t *x, uint32_t n)
{
    int16_t *y = mk_grow(0, sizeof *y * n);
    if (pick == 1) {
        mk_buf u = { 0 };
        mulaw(&u, x, n);
        for (uint32_t i = 0; i < n; i++) {
            uint32_t b = u.b[i] ^ 0xffu;
            int32_t t = (int32_t)(((b & 0x0f) << 3) + 0x84) << ((b & 0x70) >> 4);
            y[i] = (int16_t)(b & 0x80 ? 0x84 - t : t - 0x84);
        }
        free(u.b);
    } else {
        int32_t pred = x[0];
        int index = adpcm_start(x, n);
        y[0] = x[0];
        for (uint32_t i = 1; i < n; i++)
            ima(x[i], &pred, &index), y[i] = (int16_t)pred;
    }
    return y;
}

/* os.path.join(os.path.dirname(path), file) */
static char *beside(const char *path, char *file)
{
    char *slash = 0, *out;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\')
            slash = (char *)p;
    if (!slash || file[0] == '/' || file[0] == '\\' || (file[0] && file[1] == ':'))
        return file;
    size_t d = (size_t)(slash - path) + 1;
    out = mk_grow(0, d + strlen(file) + 1);
    memcpy(out, path, d);
    strcpy(out + d, file);
    return out;
}

static sound *add(const char *path, int l, char *name)
{
    for (int i = 0; i < nsounds; i++)
        if (!strcmp(sounds[i].name, name))
            mk_die("%s:%d: %s twice", path, l + 1, name);
    if (nsounds >= SOUNDS)
        mk_die("%s: at most %d sounds", path, SOUNDS);
    sounds[nsounds].name = name;
    return &sounds[nsounds++];
}

/* sounds.py's sheet(): a loop sheet's layers, as rows of file, start, loop
   in, loop out and length; the master, a mix for reference, left out when
   the sheet has layers beside it */
typedef struct { char *file; long long v[4]; } row;
static int sheet(const char *path, row *rows)
{
    char **lines, *master = 0;
    int count, n = 0, head = 0;
    long long rate = -1;
    lines = mk_lines(path, &count);
    for (int l = 0; l < count; l++) {
        char *w[8], *hash = strchr(lines[l], '#'), *eq;
        int k;
        if (hash)
            *hash = 0;
        k = mk_split(lines[l], w, 8, -1);
        if (!k)
            continue;
        if (k == 1 && (eq = strchr(w[0], '='))) {
            *eq = 0;
            if (!strcmp(w[0], "master"))
                master = eq + 1;
            else if (!strcmp(w[0], "sample_rate")) {
                if (!mk_int(eq + 1, &rate))
                    mk_die("%s:%d: sample_rate is a number", path, l + 1);
            } else if (!strcmp(w[0], "loop_out_exclusive")) {
                if (strcmp(eq + 1, "true"))
                    mk_die("%s:%d: loop outs must be exclusive", path, l + 1);
            } else
                mk_die("%s:%d: %s= is not master=, sample_rate= or loop_out_exclusive=", path, l + 1, w[0]);
            continue;
        }
        if (k == 5 && !head && !strcmp(w[0], "file")) {
            head = 1;
            continue;
        }
        if (k != 5 || !head || n >= LAYERS + 1)
            mk_die("%s:%d: a row is FILE START LOOP_IN LOOP_OUT LENGTH, after their heading, %d at most", path, l + 1, LAYERS + 1);
        rows[n].file = w[0];
        for (int i = 0; i < 4; i++)
            if (!mk_int(w[i + 1], &rows[n].v[i]) || rows[n].v[i] < -1 || rows[n].v[i] > FRAMES)
                mk_die("%s:%d: %s is not a frame", path, l + 1, w[i + 1]);
        n++;
    }
    if (!master || rate != OPUS_RATE || !n)
        mk_die("%s: a sheet names its master, a sample_rate of 48000 and its rows", path);
    if (n > 1) {                       /* the master, a mix of the rest, is not played */
        int m = 0;
        for (int i = 0; i < n; i++)
            if (strcmp(rows[i].file, master))
                rows[m++] = rows[i];
        n = m;
    }
    if (n < 1 || n > LAYERS)
        mk_die("%s: 1 to %d layers", path, LAYERS);
    return n;
}

/* sounds.py's tine(): the Tine bank at path, as a u32 of its length and
   its bytes, in *out; its piece's length from the first plane's values:
   version 1, templates, pieces, patches, edges, then each piece's length */
static uint32_t tine(const char *path, long piece, const char *text, int l, mk_buf *out)
{
    FILE *f = fopen(path, "rb");
    mk_buf t = { 0 };
    char chunk[65536];
    size_t got, w, count, have;
    long long v[5], frames;
    if (!f)
        mk_die("cannot read %s", path);
    while ((got = fread(chunk, 1, sizeof chunk, f)) > 0)
        mk_put(&t, chunk, got);
    fclose(f);
    if (t.n < 10 || memcmp(t.b, "TINE\x1a", 5) || (t.b[5] != 1 && t.b[5] != 2 && t.b[5] != 4 && t.b[5] != 8))
        mk_die("%s is not a Tine bank", path);
    w = t.b[5], count = le(t.b + 6, 4), have = (t.n - 10) / w;
    for (size_t i = 0; i < 5 && i < count && i < have; i++) {
        uint64_t x = 0;
        for (size_t b = 0; b < w; b++)
            x |= (uint64_t)t.b[10 + w * i + b] << 8 * b;
        v[i] = w < 8 && x >> (8 * w - 1) & 1 ? (long long)(x | ~0ull << 8 * w) : (long long)x;
    }
    if (count < 5 || have < 5 || v[0] != 1)
        mk_die("%s is not a Tine bank of version 1", path);
    if (piece >= v[2] || 5 + (size_t)piece >= count || 10 + w * (6 + (size_t)piece) > t.n)
        mk_die("%s:%d: %s has no piece %ld", text, l + 1, path, piece);
    {
        uint64_t x = 0;
        for (size_t b = 0; b < w; b++)
            x |= (uint64_t)t.b[10 + w * (5 + (size_t)piece) + b] << 8 * b;
        frames = w < 8 && x >> (8 * w - 1) & 1 ? (long long)(x | ~0ull << 8 * w) : (long long)x;
    }
    if (frames < 1 || frames > FRAMES)
        mk_die("%s: piece %ld is %lld frames, not 1 to %ld", path, piece, frames, FRAMES);
    if (t.n > 0xffffffffu - 4)
        mk_die("%s: too long", path);
    mk_le(out, t.n, 4);
    mk_put(out, t.b, t.n);
    free(t.b);
    return (uint32_t)frames;
}

/* a layer's name: its file's, without folders or .wav */
static char *stem(const char *file)
{
    const char *b = file;
    for (const char *p = file; *p; p++)
        if (*p == '/' || *p == '\\')
            b = p + 1;
    size_t n = strlen(b);
    if (n > 4 && !strcmp(b + n - 4, ".wav"))
        n -= 4;
    char *s = mk_grow(0, n + 1);
    memcpy(s, b, n);
    s[n] = 0;
    return s;
}

static void read_text(const char *path)
{
    char **lines;
    int count;
    lines = mk_lines(path, &count);
    for (int l = 0; l < count; l++) {
        char *w[64], *hash = strchr(lines[l], '#'), *kbps = 0;
        int n, codec, pick = -1;
        long o[KEYS];
        int cls = 0, seen[KEYS + 2] = { 0 };
        if (hash)
            *hash = 0;
        n = mk_split(lines[l], w, 64, -1);
        if (!n)
            continue;
        if (n == 64)
            mk_die("%s:%d: too many words", path, l + 1);
        if (n < 3 || (strcmp(w[2], "mulaw") && strcmp(w[2], "adpcm") && strcmp(w[2], "opus") && strcmp(w[2], "tine")))
            mk_die("%s:%d: NAME FILE mulaw|adpcm|opus|tine key=value ...", path, l + 1);
        codec = !strcmp(w[2], "adpcm") ? 1 : !strcmp(w[2], "opus") ? 2 : !strcmp(w[2], "tine") ? 3 : 0;
        for (int k = 0; k < KEYS; k++)
            o[k] = fallback[k];
        for (int i = 3; i < n; i++) {
            char *eq = strchr(w[i], '='), *v;
            int k = -1;
            if (eq) {
                *eq = 0, v = eq + 1;
                if (!strcmp(w[i], "class"))
                    k = KEYS;
                if (!strcmp(w[i], "pick"))
                    k = KEYS + 1;
                for (int j = 0; j < KEYS; j++)
                    if (!strcmp(w[i], keys[j]))
                        k = j;
            }
            if (k < 0 || seen[k]++)
                mk_die("%s:%d: %s is not one of class= vol= pri= near= vary= room= loop= kbps= pick= piece=, each once", path, l + 1, w[i]);
            if (k == KEYS + 1) {
                for (int p = 0; p < 3; p++)
                    if (!strcmp(v, picks[p]))
                        pick = p;
                if (pick < 0)
                    mk_die("%s:%d: pick is kbps, mulaw or adpcm", path, l + 1);
            } else if (k == KEYS) {
                cls = -1;
                for (int c = 0; c < (int)(sizeof classes / sizeof classes[0]); c++)
                    if (!strcmp(v, classes[c]))
                        cls = c;
                if (cls < 0)
                    mk_die("%s:%d: class is one of near, far, ui, bed, wind, music, voice, gun, foley, score", path, l + 1);
            } else if (k == 6)
                kbps = v;              /* read below: one, or one a layer */
            else {
                long long x;
                if (!mk_int(v, &x) || x < least[k] || x > most[k])
                    mk_die("%s:%d: %s is %ld to %ld", path, l + 1, keys[k], least[k], most[k]);
                o[k] = (long)x;
            }
        }
        if (kbps && codec != 2)
            mk_die("%s:%d: kbps= is Opus's", path, l + 1);
        if (pick >= 0 && codec != 2)
            mk_die("%s:%d: pick= is Opus's", path, l + 1);
        if (seen[7] && codec != 3)
            mk_die("%s:%d: piece= is Tine's", path, l + 1);
        if (codec == 3) {
            sound *s = add(path, l, w[0]);
            memcpy(s->o, o, sizeof o);
            s->cls = cls, s->codec = 3, s->layers = 0, s->rate = 48000, s->loop = 0;
            s->frames = tine(beside(path, w[1]), o[7], path, l, &s->data);
            continue;
        }
        size_t len = strlen(w[1]);
        int is_sheet = len > 4 && !strcmp(w[1] + len - 4, ".txt");
        if (pick >= 0 && (is_sheet || (pick && kbps)))
            mk_die("%s:%d: pick= is not a sheet's, and pick=mulaw or adpcm takes no kbps=", path, l + 1);
        row rows[LAYERS + 1];
        int layers = 1;
        if (is_sheet) {
            if (codec != 2 || seen[5])
                mk_die("%s:%d: a sheet is Opus, and loops as it says (no loop=)", path, l + 1);
            layers = sheet(beside(path, w[1]), rows);
        }
        long rates[LAYERS];
        int nrates = 0;
        for (char *at = kbps; at; nrates++) {   /* kbps: one for every layer, or one a layer, split by / */
            char *slash = strchr(at, '/');
            long long x;
            if (slash)
                *slash = 0;
            if (nrates >= layers || !mk_int(at, &x) || x < 6 || x > 255)
                mk_die("%s:%d: kbps is 6 to 255, or one a layer split by /", path, l + 1);
            rates[nrates] = (long)x;
            at = slash ? slash + 1 : 0;
        }
        if (nrates > 1 && nrates != layers)
            mk_die("%s:%d: kbps is 6 to 255, or one a layer split by /", path, l + 1);
        for (int k = nrates; k < layers; k++)
            rates[k] = nrates ? rates[0] : fallback[6];
        for (int k = 0; k < layers; k++) {
            sound *s = add(path, l, k ? stem(rows[k].file) : w[0]);
            int16_t *x;
            uint32_t frames, rate, start = 0, loop = 0;
            int loops;
            memcpy(s->o, o, sizeof o);
            s->cls = cls, s->codec = codec, s->layers = k ? 0 : layers - 1;
            frames = wav(beside(is_sheet ? beside(path, w[1]) : path, is_sheet ? rows[k].file : w[1]), &x, &rate);
            loops = (int)o[5];
            if (is_sheet) {
                long long st = rows[k].v[0], in = rows[k].v[1], out = rows[k].v[2], length = rows[k].v[3];
                loops = in >= 0;
                if (rate != OPUS_RATE || (loops ? !(st <= in && in < out && out <= frames)
                                                : !(in == -1 && out == -1 && st < length && length <= frames)))
                    mk_die("%s: %s: its start, loop and length are not within its %u frames at 48000 Hz",
                           w[1], rows[k].file, (unsigned)frames);
                start = (uint32_t)st, frames = (uint32_t)(loops ? out : length) - start;
                loop = loops ? (uint32_t)(in - st) : 0;
            }
            s->o[5] = loops;
            if (codec == 2 && pick >= 0) {
                int16_t *like = pick ? heard(pick, x + start, frames) : 0;
                s->frames = pick_stream(&s->data, x + start, frames, rate, loops, loop, (int)rates[k], like);
                if (!s->frames)
                    mk_die("%s:%d: no Opus to %d kbps keeps %s as accurate as %s does", path, l + 1,
                           pk_rates[PK_RATES - 1], w[0], picks[pick]);
                s->rate = OPUS_RATE, s->loop = opus_at48(loop, rate);
                free(like);
            } else if (codec == 2) {
                s->frames = opus_stream(&s->data, x + start, frames, rate, loops, loop, (int)rates[k]);
                s->rate = OPUS_RATE, s->loop = opus_at48(loop, rate);
            } else {
                s->frames = frames, s->rate = rate, s->loop = 0;
                if (codec)
                    adpcm(&s->data, x, frames);
                else
                    mulaw(&s->data, x, frames);
            }
            free(x);
        }
    }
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
    size_t at = 2 + 28 * (size_t)nsounds + names.n;
    static size_t off[SOUNDS + 1];
    static int kept[SOUNDS + 1];
    mk_le(&out, (unsigned)nsounds, 2);
    for (int i = 0; i < nsounds; i++) {
        sound *s = &sounds[i];
        int j = 0;
        if (s->codec == 3)             /* a bank's pieces share its one copy */
            for (; j < i; j++)
                if (sounds[j].codec == 3 && kept[j] && sounds[j].data.n == s->data.n
                    && !memcmp(sounds[j].data.b, s->data.b, s->data.n))
                    break;
        if (s->codec == 3 && j < i)
            off[i] = off[j];
        else
            off[i] = at, kept[i] = 1, at += s->data.n;
        mk_le(&out, off[i], 4);
        mk_le(&out, s->frames, 4);
        mk_le(&out, s->rate, 4);
        mk_le(&out, (uint64_t)s->o[0], 2);    /* vol */
        mk_le(&out, (uint64_t)s->o[2], 2);    /* near */
        mk_le(&out, (unsigned)s->codec, 1);
        mk_le(&out, (uint64_t)s->o[5] | (unsigned)s->layers << 4, 1);   /* it loops; the layers that follow */
        mk_le(&out, (unsigned)s->cls, 1);
        mk_le(&out, (uint64_t)s->o[1], 1);    /* pri */
        mk_le(&out, (uint64_t)s->o[3], 1);    /* vary */
        mk_le(&out, (uint64_t)s->o[4], 1);    /* room */
        mk_le(&out, s->codec == 3 ? (uint64_t)s->o[7] : 0, 2);   /* Tine's piece */
        mk_le(&out, s->loop, 4);
    }
    mk_put(&out, names.b, names.n);
    for (int i = 0; i < nsounds; i++)
        if (kept[i])
            mk_put(&out, sounds[i].data.b, sounds[i].data.n);
    mk_section("SNDS", &out);
    return 0;
}
