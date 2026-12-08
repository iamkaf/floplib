/* pack/pack.c: floplib's packer, in C. A game's data file from the
   sections its manifest lists, and the section CORE from a core's image.
   The Python beside it (pack, datafile.py, image, member.py, core.py) is the
   reference it is held to, byte for byte (tests/pack.py); a game needs no
   Python to use this.

       cc -O2 pack/pack.c pack/heddle.c -llzma -o flop-pack

   liblzma (xz's) compresses, as it does for Python's lzma, so the streams
   are the same bytes; Heddle's C packer (../heddle/pack.c, included here)
   splits the core's code.

       flop-pack [--manifest MANIFEST] [--into DIR | -o FILE] [--core DIR]
                 [--from FILE] [-v]

   The data file of the sections the manifest's GAME_SECTIONS lists, to
   DIR/GAME_DATA (build/ if not named) or FILE, run from the game's root,
   with FILE.parts and FILE.index beside it, as datafile.py says them, which
   says the file's format too. -v: what each section costs, and what they
   would as one stream.

   Each line of the sections file names a maker, a program run from the
   game's root, in the file's order: NAME beside the sections file, if it is
   a program (a script with its #! too, in any language); else NAME.c
   beside it, compiled with $CC (cc if not set) into makers/ beside the data
   file; else floplib's own, core (CORE: GAME_CORE, if the manifest names
   it, run as CMD DIR, then DIR/CORE, of --core DIR, build/core if not
   named). A maker writes its sections to its standard output, each a line
   and then its bytes:

       TAG SIZE [stored | KEY=VALUE ...]
       SIZE bytes

   TAG its four letters, SIZE in decimal; KEY=VALUE how its stream differs
   from datafile.py's stream() (preset, dict_size, lc, lp, pb, mode,
   nice_len, mf, depth, as liblzma and Python's lzma number them), or
   stored: kept whole, as CORE is. --from FILE: the sections from FILE, one
   maker's output (datafile.py's --made writes it), in place of the makers.

       flop-pack image CORE.ELF CORE.MAP OUT [--blind] [--entries N]

   pack/image's work: OUT/CORE, OUT/core.img and OUT/CORE.parts of a core
   linked by image.ld (pack/image says the image, the section and what it
   refuses). --blind: the checks' second image, not read back. */
#define main heddle_main
#define HEDDLE_LIBLZMA
#include "../heddle/pack.c"
#undef main
#include <ctype.h>
#include <stdarg.h>
#include <sys/stat.h>

#define SEED 0x1d30373cu        /* the format's version: datafile.py's, and base/data.c's */
#define MAX_SECTIONS 32
#define PAGE 0x1000u

static const char *who = "floplib pack";

static void stop(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "%s: ", who);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(1);
}

static void cant(const char *path)
{
    stop("%s: %s", path, strerror(errno));
}

/* path's bytes, into x. */
static void load(buf *x, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        cant(path);
    fclose(f);
    slurp(x, path);
}

static void save(const char *path, const void *p, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(p, 1, n, f) != n || fclose(f))
        cant(path);
}

static char *text(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    char *s = malloc((size_t)n + 1);
    if (!s)
        stop("out of memory");
    va_start(ap, fmt);
    vsnprintf(s, (size_t)n + 1, fmt, ap);
    va_end(ap);
    return s;
}

/* A number with commas, as Python's {:,}. */
static const char *commas(uint64_t v)
{
    static char ring[4][32];
    static int r;
    char t[24], *s = ring[r++ & 3];
    int n = snprintf(t, sizeof t, "%llu", (unsigned long long)v), j = 0;
    for (int i = 0; i < n; i++) {
        if (i && (n - i) % 3 == 0)
            s[j++] = ',';
        s[j++] = t[i];
    }
    s[j] = 0;
    return s;
}

static uint32_t fnv(const uint8_t *p, size_t n, uint32_t h)
{
    while (n--)
        h = (h ^ *p++) * 16777619u;
    return h;
}

/* ---- sha256, for FILE.index ---- */

static const uint32_t K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t ror(uint32_t x, int n) { return x >> n | x << (32 - n); }

static void block256(uint32_t *h, const uint8_t *p)
{
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++)
        w[i] = w[i - 16] + (ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7]
             + (ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(v, h, sizeof v);
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = v[7] + (ror(v[4], 6) ^ ror(v[4], 11) ^ ror(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6]))
                    + K256[i] + w[i];
        uint32_t t2 = (ror(v[0], 2) ^ ror(v[0], 13) ^ ror(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        memmove(v + 1, v, 7 * sizeof *v);
        v[4] += t1, v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++)
        h[i] += v[i];
}

/* The hex of sha256(p), its first chars characters. */
static void sha256(char *hex, const uint8_t *p, size_t n, int chars)
{
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    uint8_t last[128] = { 0 };
    size_t whole = n / 64 * 64, rest = n - whole, len = rest < 56 ? 64 : 128;
    for (size_t i = 0; i < whole; i += 64)
        block256(h, p + i);
    memcpy(last, p + whole, rest);
    last[rest] = 0x80;
    for (int i = 0; i < 8; i++)
        last[len - 1 - i] = (uint8_t)((uint64_t)n * 8 >> 8 * i);
    for (size_t i = 0; i < len; i += 64)
        block256(h, last + i);
    for (int i = 0; i < chars; i++)
        hex[i] = "0123456789abcdef"[h[i / 8] >> (28 - 4 * (i % 8)) & 15];
    hex[chars] = 0;
}

/* ---- LZMA ---- */

/* How a stream differs from the default: KEY=VALUE pairs, or stored. */
typedef struct {
    int stored, n;
    char key[9][12];
    uint32_t value[9];
} tune;

static const char *const KEYS[] = { "preset", "dict_size", "lc", "lp", "pb", "mode", "nice_len", "mf", "depth" };

static void squeeze(buf *out, const uint8_t *in, size_t n, lzma_options_lzma *opt)
{
    lzma_filter f[] = { { LZMA_FILTER_LZMA1, opt }, { LZMA_VLI_UNKNOWN, NULL } };
    size_t pos = 0, bound = lzma_stream_buffer_bound(n);
    out->n = 0;
    grow(out, bound);
    if (lzma_raw_buffer_encode(f, NULL, in, n, out->b, &pos, bound) != LZMA_OK)
        stop("liblzma failed");
    out->n = pos;
}

static void preset(lzma_options_lzma *o, uint32_t level)
{
    if (lzma_lzma_preset(o, level))
        stop("liblzma has no preset %u", level);
}

/* datafile.py's stream(): LZMA1 at its strongest, nice_len 32, then t's. */
static void stream(buf *out, const uint8_t *in, size_t n, const tune *t)
{
    lzma_options_lzma o;
    uint32_t level = 9 | LZMA_PRESET_EXTREME;
    for (int i = 0; t && i < t->n; i++)
        if (!strcmp(t->key[i], "preset"))
            level = t->value[i];
    preset(&o, level);
    o.lc = 3, o.lp = 0, o.pb = 2, o.nice_len = 32;
    for (int i = 0; t && i < t->n; i++) {
        const char *k = t->key[i];
        uint32_t v = t->value[i];
        if (!strcmp(k, "dict_size"))
            o.dict_size = v;
        else if (!strcmp(k, "lc"))
            o.lc = v;
        else if (!strcmp(k, "lp"))
            o.lp = v;
        else if (!strcmp(k, "pb"))
            o.pb = v;
        else if (!strcmp(k, "mode"))
            o.mode = (lzma_mode)v;
        else if (!strcmp(k, "nice_len"))
            o.nice_len = v;
        else if (!strcmp(k, "mf"))
            o.mf = (lzma_match_finder)v;
        else if (!strcmp(k, "depth"))
            o.depth = v;
    }
    squeeze(out, in, n, &o);
}

/* ---- files ---- */

static void made_dirs(const char *path)          /* each directory of path, as mkdir -p */
{
    char *p = text("%s", path);
    for (char *s = p + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            mkdir(p, 0777);
            *s = '/';
        }
    free(p);
}

static void write_file(const char *path, const void *p, size_t n)
{
    made_dirs(path);
    save(path, p, n);
}

static char *dir_of(const char *path)
{
    const char *s = strrchr(path, '/');
    return s ? text("%.*s", (int)(s - path), path) : text(".");
}

static char *joined(const char *dir, const char *name)    /* os.path.join's */
{
    size_t n = strlen(dir);
    return !n ? text("%s", name) : dir[n - 1] == '/' ? text("%s%s", dir, name) : text("%s/%s", dir, name);
}

static char *quoted(const char *s)                /* s, one word to sh */
{
    buf b = { 0 };
    put1(&b, '\'');
    for (; *s; s++)
        if (*s == '\'')
            put(&b, "'\\''", 4);
        else
            put1(&b, (unsigned char)*s);
    put(&b, "'", 2);
    return (char *)b.b;
}

static int is_file(const char *path, int run)
{
    struct stat st;
    return !stat(path, &st) && S_ISREG(st.st_mode) && (!run || !access(path, X_OK));
}

/* ---- the manifest ---- */

static char *defs[64][2];
static int ndefs;

/* Each line #define GAME_KEY "value" of the manifest, as datafile.py's
   manifest() reads it. */
static void manifest(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[4096];
    if (!f)
        cant(path);
    while (fgets(line, sizeof line, f)) {
        char *s = line, *k, *v;
        if (strncmp(s, "#define", 7) || !isspace((unsigned char)s[7]))
            continue;
        for (s += 7; isspace((unsigned char)*s); s++) {
        }
        if (strncmp(s, "GAME_", 5))
            continue;
        k = s += 5;
        while (*s >= 'A' && *s <= 'Z')
            s++;
        if (s == k || !isspace((unsigned char)*s))
            continue;
        *s++ = 0;
        while (isspace((unsigned char)*s))
            s++;
        if (*s++ != '"')
            continue;
        for (v = s; *s && *s != '"' && *s != '\\'; s++) {
        }
        if (*s != '"')
            continue;
        *s = 0;
        int i = 0;
        while (i < ndefs && strcmp(defs[i][0], k))
            i++;
        if (i == ndefs && ndefs++ == 64)
            stop("%s: too many GAME_ strings", path);
        defs[i][0] = text("%s", k), defs[i][1] = text("%s", v);
    }
    fclose(f);
}

static const char *def(const char *key)
{
    for (int i = 0; i < ndefs; i++)
        if (!strcmp(defs[i][0], key))
            return defs[i][1];
    return NULL;
}

/* ---- the sections ---- */

typedef struct {
    char tag[5];
    buf raw, packed;
    tune t;
} section;

static section secs[MAX_SECTIONS];
static int nsecs;
static buf under;                       /* the core's objects, for FILE.parts: "n label" lines */

/* The sections of one maker's output, f, which from names. */
static void take(FILE *f, const char *from)
{
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        char *w[16], *s = line;
        int n = 0;
        if (!strchr(line, '\n'))
            stop("%s: a section's line is too long or has no end", from);
        while (n < 16 && (w[n] = strtok(s, " \t\r\n")))
            s = NULL, n++;
        if (n < 2 || strlen(w[0]) != 4)
            stop("%s: a section's line is TAG SIZE [stored | KEY=VALUE ...], not: %s", from, line);
        char *end;
        unsigned long long size = strtoull(w[1], &end, 10);
        if (*end || !isdigit((unsigned char)*w[1]) || size > 0xFFFFFFFFu)
            stop("%s: section %s's size is not a number of bytes", from, w[0]);
        if (nsecs == MAX_SECTIONS)
            stop("more than %d sections", MAX_SECTIONS);
        section *x = &secs[nsecs++];
        memset(x, 0, sizeof *x);
        memcpy(x->tag, w[0], 5);
        for (int i = 2; i < n; i++) {
            char *eq = strchr(w[i], '=');
            int k = 0;
            if (!strcmp(w[i], "stored") && n == 3) {
                x->t.stored = 1;
                continue;
            }
            while (eq && k < 9 && (strncmp(w[i], KEYS[k], (size_t)(eq - w[i])) || KEYS[k][eq - w[i]]))
                k++;
            if (!eq || k == 9 || x->t.n == 9 || strspn(eq + 1, "0123456789") != strlen(eq + 1) || !eq[1])
                stop("%s: section %s: %s is not stored, nor one of preset, dict_size, lc, lp, pb, mode, "
                     "nice_len, mf, depth with its number", from, x->tag, w[i]);
            strcpy(x->t.key[x->t.n], KEYS[k]);
            x->t.value[x->t.n++] = (uint32_t)strtoul(eq + 1, NULL, 10);
        }
        grow(&x->raw, size + 1);
        if (fread(x->raw.b, 1, size, f) != size)
            stop("%s: section %s is shorter than its %llu bytes", from, x->tag, size);
        x->raw.n = size;
    }
}

static void run_maker(const char *cmd, const char *name)
{
    FILE *p = popen(cmd, "r");
    if (!p)
        stop("cannot run %s", cmd);
    take(p, name);
    if (pclose(p))
        stop("%s failed", name);
}

/* floplib's core: GAME_CORE run, then DIR/CORE, stored, and its parts. */
static void core(const char *dir)
{
    const char *cmd = def("CORE");
    if (cmd) {
        char *line = text("%s %s", quoted(cmd), quoted(dir));
        FILE *p = popen(line, "r");
        buf said = { 0 };
        char chunk[4096];
        size_t got;
        if (!p)
            stop("cannot run %s", cmd);
        while ((got = fread(chunk, 1, sizeof chunk, p)))
            put(&said, chunk, got);
        if (pclose(p))
            stop("%s failed:\n%.*s", cmd, (int)said.n, said.b ? (char *)said.b : "");
        free(said.b), free(line);
    }
    if (nsecs == MAX_SECTIONS)
        stop("more than %d sections", MAX_SECTIONS);
    section *x = &secs[nsecs++];
    memset(x, 0, sizeof *x);
    memcpy(x->tag, "CORE", 5);
    x->t.stored = 1;
    char *path = text("%s/CORE", dir), *parts = text("%s/CORE.parts", dir);
    load(&x->raw, path);
    FILE *f = fopen(parts, "r");
    char line[4096];
    if (!f)
        cant(parts);
    while (fgets(line, sizeof line, f)) {     /* "n label", but comments and blank lines */
        char *s = line, *e = line + strlen(line);
        if (line[0] == '#')
            continue;
        while (isspace((unsigned char)*s))
            s++;
        while (e > s && isspace((unsigned char)e[-1]))
            *--e = 0;
        if (!*s)
            continue;
        char *n = s;
        while (*s && !isspace((unsigned char)*s))
            s++;
        if (*s)
            *s++ = 0;
        while (isspace((unsigned char)*s))
            s++;
        char *l = text("  %s core %s\n", n, s);
        put(&under, l, strlen(l));
        free(l);
    }
    fclose(f);
    free(path), free(parts);
}

/* The makers the sections file names, each run in order. */
static void makers(const char *list, const char *out, const char *core_dir)
{
    FILE *f = fopen(list, "r");
    char line[4096], *beside = dir_of(list);
    if (!f)
        cant(list);
    while (fgets(line, sizeof line, f)) {
        char name[256];
        if (line[0] == '#' || sscanf(line, "%255s", name) != 1)
            continue;
        char *prog = joined(beside, name), *src = text("%s.c", prog);
        if (is_file(prog, 1))
            run_maker(quoted(prog), name);
        else if (is_file(src, 0)) {
            char *dir = dir_of(out), *bin = text("%s/makers/%s", dir, name);
            const char *cc = getenv("CC");
            char *line_ = text("%s -O2 -o %s %s", cc && *cc ? cc : "cc", quoted(bin), quoted(src));
            made_dirs(bin);
            if (system(line_))
                stop("%s does not compile", src);
            run_maker(quoted(bin), name);
            free(dir), free(bin), free(line_);
        } else if (!strcmp(name, "core"))
            core(core_dir);
        else
            stop("%s names %s, which is neither beside it, as a program or as %s.c, nor floplib's", list, name, name);
        free(prog), free(src);
    }
    fclose(f);
    free(beside);
}

/* ---- the file ---- */

static void pack_file(const char *out, int weigh)
{
    buf head = { 0 }, body = { 0 }, data = { 0 };
    for (int i = 0; i < nsecs; i++)
        if (secs[i].t.stored)
            put(&secs[i].packed, secs[i].raw.b, secs[i].raw.n);
        else
            stream(&secs[i].packed, secs[i].raw.b, secs[i].raw.n, &secs[i].t);
    put4(&head, (uint32_t)nsecs);
    for (int i = 0; i < nsecs; i++) {
        put(&head, secs[i].tag, 4);
        put4(&head, (uint32_t)secs[i].raw.n);
        put4(&head, (uint32_t)secs[i].packed.n);
    }
    put(&body, head.b, head.n);
    for (int i = 0; i < nsecs; i++)
        put(&body, secs[i].packed.b, secs[i].packed.n);
    put4(&data, fnv(body.b, body.n, SEED));
    put(&data, body.b, body.n);
    write_file(out, data.b, data.n);

    buf parts = { 0 };
    char *l = text("# %s, written by floplib's pack\n%zu format checksum and directory\n", out, 4 + head.n);
    put(&parts, l, strlen(l));
    free(l);
    for (int i = 0; i < nsecs; i++) {
        int core_ = under.n && !strcmp(secs[i].tag, "CORE");
        l = text("%zu %s %s\n", secs[i].packed.n, core_ ? "packed" : "data", secs[i].tag);
        put(&parts, l, strlen(l));
        free(l);
        if (core_)
            put(&parts, under.b, under.n);
    }
    char *path = text("%s.parts", out);
    save(path, parts.b, parts.n);
    free(path);

    char hex[65], tags[MAX_SECTIONS][5], hexes[MAX_SECTIONS][25];
    int ntags = 0;
    for (int i = 0; i < nsecs; i++) {    /* a dict by tag: a tag again keeps its place, takes the last hash */
        int j = 0;
        while (j < ntags && strcmp(tags[j], secs[i].tag))
            j++;
        memcpy(tags[j], secs[i].tag, 5);
        sha256(hexes[j], secs[i].raw.b, secs[i].raw.n, 24);
        ntags += j == ntags;
    }
    sha256(hex, data.b, data.n, 64);
    buf index = { 0 };
    l = text("{\"sha256\":\"%s\",\"sections\":{", hex);
    put(&index, l, strlen(l));
    free(l);
    for (int j = 0; j < ntags; j++) {
        l = text("%s\"%s\":\"%s\"", j ? "," : "", tags[j], hexes[j]);
        put(&index, l, strlen(l));
        free(l);
    }
    put(&index, "}}", 2);
    path = text("%s.index", out);
    save(path, index.b, index.n);
    free(path);

    size_t raw = 0;
    for (int i = 0; i < nsecs; i++)
        raw += secs[i].raw.n;
    printf("%s: %zu bytes, %zu unpacked\n", out, data.n, raw);
    if (weigh) {
        buf all = { 0 }, one = { 0 };
        size_t packed = 0;
        for (int i = 0; i < nsecs; i++) {
            printf("  %s %7zu raw %7zu packed\n", secs[i].tag, secs[i].raw.n, secs[i].packed.n);
            put(&all, secs[i].raw.b, secs[i].raw.n);
            packed += secs[i].packed.n;
        }
        stream(&one, all.b, all.n, NULL);
        printf("  (as one stream, the sections would pack to %zu bytes, against %zu)\n", one.n, packed);
        free(all.b), free(one.b);
    }
    free(head.b), free(body.b), free(data.b), free(parts.b), free(index.b);
}

/* ======== image: the section CORE of a core's image ======== */

typedef struct {
    const char *name;
    uint32_t type;
    uint64_t flags, addr, off, size, link;
    int last;                           /* no later section has its name */
} elf_section;

typedef struct {
    const char *name;
    uint64_t value;
    size_t order;
} symbol;

static const uint8_t *elf;
static size_t elf_n;

static uint64_t at_elf(uint64_t off, int bytes)
{
    uint64_t v = 0;
    if (off > elf_n || (uint64_t)bytes > elf_n - off)
        stop("the ELF file is cut short");
    for (int i = bytes - 1; i >= 0; i--)
        v = v << 8 | elf[off + i];
    return v;
}

static const char *cstr(uint64_t off)
{
    if (off >= elf_n || !memchr(elf + off, 0, elf_n - off))
        stop("the ELF file is cut short");
    return (const char *)elf + off;
}

static int by_name(const void *a, const void *b)
{
    const symbol *x = a, *y = b;
    int c = strcmp(x->name, y->name);
    return c ? c : x->order < y->order ? -1 : 1;
}

static int by_value(const void *a, const void *b)
{
    const symbol *x = a, *y = b;
    return x->value != y->value ? (x->value < y->value ? -1 : 1) : strcmp(x->name, y->name);
}

static int by_place(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

static int64_t signed_le(const uint8_t *p, size_t n)     /* int.from_bytes(p[:n], "little", signed=True) */
{
    uint64_t v = 0;
    if (!n)
        return 0;
    for (size_t i = n; i--;)
        v = v << 8 | p[i];
    if (n < 8 && p[n - 1] & 0x80)
        v |= ~(uint64_t)0 << 8 * n;
    return (int64_t)v;
}

/* The LZMA of a core's image: heddle.py's CORE_LZMA, with lc/lp/pb. */
static void core_lzma(buf *out, const uint8_t *in, size_t n, unsigned lc, unsigned lp, unsigned pb)
{
    lzma_options_lzma o;
    preset(&o, 9 | LZMA_PRESET_EXTREME);
    o.dict_size = 1u << 21, o.mf = LZMA_MF_BT3, o.depth = 256, o.nice_len = 64;
    o.lc = lc, o.lp = lp, o.pb = pb;
    squeeze(out, in, n, &o);
}

/* heddle.py's member() of fields, an image of n bytes, and dict, the
   opcodes' dictionary (fields_of()'s), with CORE_LZMA: ../heddle/pack.c's
   grouped() and member(), but for the setting. */
static void core_member(buf *out, const uint8_t *f, size_t fn, size_t n, const buf *dict)
{
    buf solid = { 0 }, payload = { 0 }, block = { 0 }, other = { 0 }, xored = { 0 };
    const char *magic = "HDS2";
    int xor = 0, whole = 1;

    if (n > 0xFFFFFF00u || fn > LIMIT)
        stop("an image is at most 0xffffff00 bytes");
    core_lzma(&solid, f, fn, 3, 0, 2);
    if (fn >= 1024) {
        size_t head = 4 * (NS + 2), offset[NS + 2], start = 0;
        offset[0] = head;
        for (int i = 0; i < NS; i++)
            offset[i + 1] = offset[i] + load4(f + 8 + 4 * i);
        offset[NS + 1] = fn;
        for (int g = 0; g < 4 && whole; g++) {
            unsigned stop_ = GROUPS[g][0], lc = GROUPS[g][1], lp = GROUPS[g][2], pb = GROUPS[g][3];
            size_t end = offset[stop_];
            unsigned props = (pb * 5 + lp) * 9 + lc;
            if (start < end) {
                core_lzma(&block, f + start, end - start, lc, lp, pb);
                size_t jcc = offset[JCC_AT];
                if (start <= jcc && jcc < end && offset[JCC_AT + 1] > jcc) {
                    xored.n = 0;
                    put(&xored, f + start, end - start);
                    uint32_t prev = 0;
                    for (size_t p = jcc - start; p < offset[JCC_AT + 1] - start; p += 4) {
                        uint32_t v = load4(xored.b + p);
                        store4(xored.b + p, v ^ prev);
                        prev = v;
                    }
                    core_lzma(&other, xored.b, xored.n, lc, lp, pb);
                    if (other.n < block.n) {
                        buf t = block;
                        block = other, other = t, xor = 1;
                    }
                }
                if (stop_ == OP + 1 && dict->n && dict->n <= n) {
                    core_lzma(&other, dict->b, dict->n, lc, lp, pb);
                    if (4 + other.n < block.n) {
                        block.n = 0;
                        put4(&block, (uint32_t)dict->n);
                        put(&block, other.b, other.n);
                        props = 253;
                    }
                }
                if (block.n > LIMIT)
                    whole = 0;
                put1(&payload, props);
                put4(&payload, (uint32_t)block.n);
                put4(&payload, (uint32_t)(end - start));
                put(&payload, block.b, block.n);
            }
            start = end;
        }
    }
    if (fn < 1024 || !whole || payload.n >= solid.n) {
        buf t = payload;
        payload = solid, solid = t;
        magic = "HDS2";
    } else
        magic = xor ? "HDX2" : "HDB2";
    if (payload.n > LIMIT - 16)
        stop("a member is at most 4 GiB - 1 bytes, the C reader's limit");
    out->n = 0;
    put(out, magic, 4);
    put4(out, (uint32_t)n);
    put4(out, (uint32_t)fn);
    put4(out, crc32(crc32(0, out->b, 12), payload.b, payload.n));
    put(out, payload.b, payload.n);
    free(solid.b), free(payload.b), free(block.b), free(other.b), free(xored.b);
}

/* What the image is made of, object by object, from the link's map: the
   regex of pack/image's parts(), ^ \.\S+\s+0x(hex)\s+0x(hex) (\S+\.o)$,
   its whitespace across a wrapped line too. */
static void map_parts(buf *out, const char *mapfile, uint64_t end)
{
    buf m = { 0 };
    char *names[4096];
    uint64_t sizes[4096];
    int nnames = 0;
    load(&m, mapfile);
    put1(&m, 0);
    const char *t = (const char *)m.b;
    size_t len = m.n - 1, p = 0;
    while (p < len) {
        size_t q = p, next;
        const char *e = memchr(t + p, '\n', len - p);
        next = e ? (size_t)(e - t) + 1 : len;
        if (t[q] != ' ' || t[q + 1] != '.' || !t[q + 2] || isspace((unsigned char)t[q + 2])) {
            p = next;
            continue;
        }
        q += 2;
        while (q < len && !isspace((unsigned char)t[q]))
            q++;
        uint64_t v[2];
        int ok = 1;
        for (int i = 0; i < 2 && ok; i++) {
            size_t s = q;
            while (q < len && isspace((unsigned char)t[q]))
                q++;
            if (q == s || strncmp(t + q, "0x", 2)) {
                ok = 0;
                break;
            }
            q += 2, s = q, v[i] = 0;
            while (q < len && (isdigit((unsigned char)t[q]) || (t[q] >= 'a' && t[q] <= 'f')))
                v[i] = v[i] << 4 | (uint64_t)(isdigit((unsigned char)t[q]) ? t[q] - '0' : t[q] - 'a' + 10), q++;
            if (q == s)
                ok = 0;
        }
        if (!ok || t[q] != ' ') {
            p = next;
            continue;
        }
        size_t o = ++q;
        while (q < len && !isspace((unsigned char)t[q]))
            q++;
        if (q - o < 3 || strncmp(t + q - 2, ".o", 2) || (q < len && t[q] != '\n')) {
            p = next;
            continue;
        }
        p = q < len ? q + 1 : len;
        if (v[0] >= end)
            continue;
        size_t b = q - 2;                          /* the object's name, without its directory or .o */
        size_t a = b;
        while (a > o && t[a - 1] != '/')
            a--;
        char *name = text("%.*s.c", (int)(b - a), t + a);
        int i = 0;
        while (i < nnames && strcmp(names[i], name))
            i++;
        if (i == nnames) {
            if (nnames == 4096)
                stop("more than 4096 objects in %s", mapfile);
            names[nnames] = name, sizes[nnames++] = 0;
        } else
            free(name);
        sizes[i] += v[1];
    }
    for (int i = 0; i < nnames; i++) {
        char *l = text("%llu %s\n", (unsigned long long)sizes[i], names[i]);
        put(out, l, strlen(l));
        free(l), free(names[i]);
    }
    free(m.b);
}

static int image(int argc, char **argv)
{
    const char *path[3];
    int paths = 0, blind = 0;
    unsigned least = 12;
    for (int i = 0; i < argc; i++)
        if (!strcmp(argv[i], "--blind"))
            blind = 1;
        else if (!strcmp(argv[i], "--entries") && i + 1 < argc && isdigit((unsigned char)argv[i + 1][0])
                 && strspn(argv[i + 1], "0123456789") == strlen(argv[i + 1]))
            least = (unsigned)strtoul(argv[++i], NULL, 10);
        else if (paths < 3)
            path[paths++] = argv[i];
        else
            paths = 4;
    if (paths != 3)
        stop("usage: flop-pack image CORE.ELF CORE.MAP OUT [--blind] [--entries N]");
    const char *out = path[2];
    buf img = { 0 };
    load(&img, path[0]);
    elf = img.b, elf_n = img.n;
    if (elf_n < 64 || memcmp(elf, "\x7f" "ELF\x02", 5) || at_elf(18, 2) != 62)
        stop("not an x86-64 ELF file");

    uint64_t shoff = at_elf(40, 8), shnum = at_elf(60, 2), shstrndx = at_elf(62, 2);
    if (shstrndx >= shnum)
        stop("not an x86-64 ELF file");
    elf_section *sec = calloc(shnum + 1, sizeof *sec);
    symbol *syms = NULL;
    size_t nsyms = 0;
    uint64_t names = at_elf(shoff + 64 * shstrndx + 24, 8);
    for (uint64_t i = 0; i < shnum; i++) {
        uint64_t h = shoff + 64 * i;
        sec[i] = (elf_section){ cstr(names + at_elf(h, 4)), (uint32_t)at_elf(h + 4, 4), at_elf(h + 8, 8),
                                at_elf(h + 16, 8), at_elf(h + 24, 8), at_elf(h + 32, 8), at_elf(h + 40, 4), 1 };
    }
    for (uint64_t i = 0; i < shnum; i++)
        for (uint64_t j = i + 1; j < shnum; j++)
            if (!strcmp(sec[i].name, sec[j].name))
                sec[i].last = 0;
    for (uint64_t i = 0; i < shnum; i++) {
        if (sec[i].type != 2)       /* the symbols */
            continue;
        if (sec[i].link >= shnum)
            stop("not an x86-64 ELF file");
        uint64_t strs = sec[sec[i].link].off;
        for (uint64_t o = sec[i].off; o < sec[i].off + sec[i].size; o += 24) {
            uint64_t n = at_elf(o, 4), value = at_elf(o + 8, 8);
            if (!n)
                continue;
            if (!(nsyms & (nsyms + 1)) && !(syms = realloc(syms, (2 * nsyms + 2) * sizeof *syms)))
                stop("out of memory");
            syms[nsyms] = (symbol){ cstr(strs + n), value, nsyms };
            nsyms++;
        }
    }
    /* A dict by name: the last of each name. */
    qsort(syms, nsyms, sizeof *syms, by_name);
    size_t kept = 0;
    for (size_t i = 0; i < nsyms; i++)
        if (i + 1 == nsyms || strcmp(syms[i].name, syms[i + 1].name))
            syms[kept++] = syms[i];
    nsyms = kept;
    uint64_t v[4];
    static const char *const need[4] = { "__code", "__text_end", "__end", "__bss_end" };
    for (int k = 0; k < 4; k++) {
        size_t i = 0;
        while (i < nsyms && strcmp(syms[i].name, need[k]))
            i++;
        if (i == nsyms)
            stop("no symbol %s", need[k]);
        v[k] = syms[i].value;
    }
    uint64_t lo = v[0], text_end = v[1], end = v[2], total = v[3];
    elf_section *head = NULL;
    for (uint64_t i = 0; i < shnum; i++)
        if (sec[i].last && !strcmp(sec[i].name, ".head"))
            head = &sec[i];
    if (!head || head->addr != 0 || lo % PAGE || total % PAGE || !(lo <= text_end && text_end <= end && end <= total))
        stop("the sections are not where image.ld puts them");

    uint8_t *mem = calloc(end + 1, 1);
    if (!mem)
        stop("out of memory");
    for (uint64_t i = 0; i < shnum; i++) {
        elf_section *s = &sec[i];
        if (!s->last || !(s->flags & 2) || s->type != 1 || s->addr >= end)
            continue;
        if (s->addr + s->size > end)
            stop("%s runs past the image's end", s->name);
        at_elf(s->off, 0), at_elf(s->off + s->size, 0);
        memcpy(mem + s->addr, elf + s->off, s->size);
    }
    uint64_t *rels = NULL;
    size_t nrels = 0;
    for (uint64_t i = 0; i < shnum; i++) {
        elf_section *s = &sec[i];
        if (!s->last || s->type != 4)       /* RELA */
            continue;
        for (uint64_t o = s->off; o < s->off + s->size; o += 24) {
            uint64_t place = at_elf(o, 8), info = at_elf(o + 8, 8), addend = at_elf(o + 16, 8);
            if ((info & 0xFFFFFFFF) != 8)   /* R_X86_64_RELATIVE */
                stop("a relocation of type %llu at %#llx: only the image's address added "
                     "(R_X86_64_RELATIVE) is loaded", (unsigned long long)(info & 0xFFFFFFFF), (unsigned long long)place);
            if (end < 8 || place > end - 8 || (lo < place + 8 && place < text_end))
                stop("a relocation at %#llx, in the code or outside the image", (unsigned long long)place);
            for (int b = 0; b < 8; b++)
                mem[place + b] = (uint8_t)(addend >> 8 * b);
            if (!(nrels & (nrels + 1)) && !(rels = realloc(rels, (2 * nrels + 2) * sizeof *rels)))
                stop("out of memory");
            rels[nrels++] = place;
        }
    }
    qsort(rels, nrels, sizeof *rels, by_place);
    char *p_img = text("%s/core.img", out), *p_core = text("%s/CORE", out), *p_parts = text("%s/CORE.parts", out);
    save(p_img, mem, end);

    /* The member, read back by Heddle's own reader unless blind. */
    tables();
    buf fo = { 0 }, packed = { 0 }, dict = { 0 };
    fields_of(&fo, mem, end, lo, text_end);
    uint32_t fn = load4(fo.b);
    put(&dict, fo.b + 4 + fn, fo.n - 4 - fn);
    core_member(&packed, fo.b + 4, fn, end, &dict);
    uint32_t scratch = load4(packed.b + 8);
    if (!blind) {
        uint8_t *back = malloc(end + 1), *room = calloc((size_t)scratch + 1, 1);
        if (!back || !room)
            stop("out of memory");
        if (heddle_decode(packed.b, (uint32_t)packed.n, back, (uint32_t)end, room, scratch) || memcmp(back, mem, end))
            stop("split: native decoder does not make the program again");
        for (uint32_t i = 0; i < scratch; i++)
            if (room[i])
                stop("split: native decoder does not make the program again (byte %u of the scratch area is left %u)",
                     i, room[i]);
        free(back), free(room);
    }

    /* Every instruction that moves the stack pointer down by 4,032 bytes or
       more, or by a register (pack/image's frames()), walked as Heddle's
       split walks it. */
    if (!blind) {
        symbol *fns = malloc((nsyms + 1) * sizeof *fns);
        size_t nfns = 0, nbig = 0;
        buf said = { 0 };
        for (size_t i = 0; i < nsyms; i++)
            if (lo <= syms[i].value && syms[i].value < text_end)
                fns[nfns++] = syms[i];
        qsort(fns, nfns, sizeof *fns, by_value);
        for (int s = 0; s < NS; s++)
            st[s].n = 0;
        code = mem, size = (size_t)text_end, o = (size_t)lo;   /* walk()'s: the code, read as zeros past its end */
        while (o < text_end) {
            size_t at_ = o, n_;
            unsigned field = 0;
            walk(&field);
            for (int s = 0; s < NS; s++)
                st[s].n = 0;
            n_ = (o < end ? o : end) - at_;
            const uint8_t *i = mem + at_;
            if (n_ < 3 || (i[0] & 0xF8) != 0x48)
                continue;
            unsigned rex = i[0], op = i[1], m = i[2], r = rex & 4, b = rex & 1;
            int64_t imm = n_ >= 7 ? signed_le(i + 3, 4) : 0;
            size_t lea_n = n_ > 4 ? (n_ - 4 < 4 ? n_ - 4 : 4) : 0;
            if ((op == 0x81 && !b && m == 0xEC && imm >= 4032)
                || (op == 0x81 && !b && m == 0xC4 && imm <= -4032)
                || (op == 0x29 && !b && (m & 0xC7) == 0xC4)
                || (op == 0x2B && !r && (m & 0xF8) == 0xE0)
                || (op == 0x8D && !r && !b && n_ >= 4 && i[2] == 0xA4 && i[3] == 0x24
                    && signed_le(i + 4, lea_n) <= -4032)) {
                const char *fn_ = "?";
                for (size_t k = 0; k < nfns && fns[k].value <= at_; k++)
                    fn_ = fns[k].name;
                if (nbig++ < 5) {
                    char *l = text("%s%s (", nbig > 1 ? "; " : "", fn_);
                    put(&said, l, strlen(l));
                    free(l);
                    for (size_t k = 0; k < n_; k++) {
                        l = text("%s%02x", k ? " " : "", i[k]);
                        put(&said, l, strlen(l));
                        free(l);
                    }
                    put1(&said, ')');
                }
            }
        }
        if (nbig)
            stop("a stack frame of 4 KB or more, or of a size not known, which Windows' stack "
                 "cannot take without probes: %.*s", (int)said.n, (char *)said.b);
        free(fns), free(said.b);
    }
    uint64_t entries = head->size / 8;
    if (entries < least)
        stop("the table has %llu entry points, not %u", (unsigned long long)entries, least);
    buf deltas = { 0 }, relocations = { 0 }, section = { 0 };
    for (size_t i = 0; i < nrels; i++)
        put4(&deltas, (uint32_t)(rels[i] - (i ? rels[i - 1] : 0)));
    lzma_options_lzma o6;
    preset(&o6, 6);
    squeeze(&relocations, deltas.b, deltas.n, &o6);
    put4(&section, (uint32_t)total);
    put4(&section, (uint32_t)lo);
    put4(&section, (uint32_t)text_end);
    put4(&section, (uint32_t)entries);
    put4(&section, (uint32_t)nrels);
    put4(&section, (uint32_t)relocations.n);
    put(&section, relocations.b, relocations.n);
    put(&section, packed.b, packed.n);
    uint64_t room = (end + PAGE - 1) / PAGE * PAGE;
    if (total - room < (scratch > deltas.n ? scratch : deltas.n))
        stop("the bss cannot hold the decoder scratch or the relocation table");
    save(p_core, section.b, section.n);
    buf parts = { 0 };
    char *l = text("# the core's image, %s bytes, %zu relocations, written by floplib's pack/image\n", commas(end), nrels);
    put(&parts, l, strlen(l));
    map_parts(&parts, path[1], end);
    save(p_parts, parts.b, parts.n);
    printf("%s/CORE: %s bytes; the image %s, its bss %s, %zu relocations\n", out, commas(section.n), commas(end),
           commas(total - room), nrels);
    return 0;
}

/* ======== the command ======== */

int main(int argc, char **argv)
{
    const char *man = "manifest.h", *into = "build", *out = NULL, *core_dir = "build/core", *from = NULL;
    int weigh = 0;
    if (argc > 1 && !strcmp(argv[1], "image")) {
        who = "floplib pack/image";
        return image(argc - 2, argv + 2);
    }
    for (int i = 1; i < argc; i++) {
        const char **to = !strcmp(argv[i], "--manifest") ? &man : !strcmp(argv[i], "--into") ? &into
                        : !strcmp(argv[i], "-o") ? &out : !strcmp(argv[i], "--core") ? &core_dir
                        : !strcmp(argv[i], "--from") ? &from : NULL;
        if (!strcmp(argv[i], "-v"))
            weigh = 1;
        else if (to && i + 1 < argc)
            *to = argv[++i];
        else
            stop("usage: flop-pack [--manifest MANIFEST] [--into DIR | -o FILE] [--core DIR] [--from FILE] [-v]\n"
                 "       flop-pack image CORE.ELF CORE.MAP OUT [--blind] [--entries N]");
    }
    if (!out || !from)                  /* -o and --from need no manifest */
        manifest(man);
    const char *data = def("DATA"), *list = def("SECTIONS");
    if ((!out && !data) || (!from && !list))
        stop("%s names no GAME_DATA or no GAME_SECTIONS", man);
    char *file = out ? text("%s", out) : joined(into, data);
    if (from) {
        FILE *f = fopen(from, "rb");
        if (!f)
            cant(from);
        take(f, from);
        fclose(f);
    } else {
        char *root = dir_of(man), *sections = joined(root, list);
        makers(sections, file, core_dir);
        free(root), free(sections);
    }
    pack_file(file, weigh);
    return 0;
}
