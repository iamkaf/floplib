/* fx.c: effects files (format particle-effects, version 1: fire, smoke,
   sparks and trails as a table, in effects/SET.fx.json) into the packed
   rows a game's core plays them from. FORMAT.md ("Effects") has every
   field, its range and what is written for it.

     cc -O2 -o fx tools/fx/fx.c
     fx [-q] [-e EFFECT]... [-n NAMES.h] IN.fx.json [MORE.fx.json]... OUT

   Each file is checked whole, what no effect uses too, and refused with
   the first thing wrong in it and its line:

     fx: effects/hits.fx.json:12: kind smoke life: 0 is not a whole number 1 .. 3600

   What the format refuses it refuses, and a name given twice in one
   object, which JSON leaves open. Then the effects of every file, in
   order, go in OUT, with the kinds of particle they reach: kinds are each
   file's own, so two files may both have a "smoke"; an effect's name is in
   one file only. At most 255 kinds, 255 effects, and 255 emitters in one.

   -e EFFECT  only this effect (and any other -e names)
   -n FILE    a C header of the effects' numbers: #define EFFECT_TORCH 0 ...
   -q         nothing but errors

   The same files give the same bytes from any compiler on any system:
   integers only. tests/fx.py is the reference, held byte for byte. It
   needs nothing but C's library. */
#ifdef _MSC_VER
#define _CRT_SECURE_NO_WARNINGS        /* MSVC: fopen is fine */
#define NORETURN __declspec(noreturn)
#else
#define NORETURN _Noreturn
#endif
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOST 255                       /* a kind, an effect or an emitter is numbered in a byte */

static const char *path;               /* the file being read */

NORETURN static void die(int line, const char *fmt, ...)
{
    va_list ap;

    fputs("fx: ", stderr);
    if (path)
        fputs(path, stderr);
    if (path && line)
        fprintf(stderr, ":%d", line);
    if (path)
        fputs(": ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

static void *grow(void *p, size_t size)
{
    if (!(p = realloc(p, size ? size : 1)))
        path = 0, die(0, "out of memory");
    return p;
}

struct buf { uint8_t *b; size_t n, cap; };

static void put(struct buf *to, const void *p, size_t n)
{
    if (to->n + n > to->cap)
        to->b = grow(to->b, to->cap = (to->n + n) * 2);
    if (n)
        memcpy(to->b + to->n, p, n);
    to->n += n;
}

static void byte(struct buf *to, unsigned v) { uint8_t b = (uint8_t)v; put(to, &b, 1); }

static void num(struct buf *to, uint32_t v)        /* seven bits a byte, the least first */
{
    for (; v > 127; v >>= 7)
        byte(to, (v & 127) | 128);
    byte(to, v);
}

static void snum(struct buf *to, int32_t v)        /* 0, -1, 1, -2 ... */
{
    num(to, v >= 0 ? (uint32_t)v << 1 : ((uint32_t)-v << 1) - 1);
}

/* ---------------------------------------------------------------- the JSON */

enum { NONE, WHOLE, OTHER, STRING, LIST, OBJECT };  /* OTHER: a number not whole, true, false, null */

struct value {
    int is, line;
    int32_t v;                         /* WHOLE: past a million either way, that */
    const char *text;                  /* a STRING's, its escapes undone; a WHOLE's and an OTHER's as written */
    int n;                             /* a LIST's and an OBJECT's */
    struct value *of;
    const char **key;                  /* an OBJECT's names, and the line of each */
    int *at;
};

static const uint8_t *now, *end;
static int line;

static void space(void)
{
    for (; now < end && (*now == ' ' || *now == '\t' || *now == '\r' || *now == '\n'); now++)
        line += *now == '\n';
}

static int next(void) { return now < end ? *now : -1; }

static void take(char c)
{
    if (next() != c)
        die(line, "not JSON: a %c is missing", c);
    now++;
}

static char *kept(const void *p, size_t n)
{
    char *s = grow(0, n + 1);

    memcpy(s, p, n);
    s[n] = 0;
    return s;
}

static unsigned hex4(void)
{
    unsigned v = 0;

    for (int i = 0; i < 4; i++, now++) {
        int c = next();
        if (c >= '0' && c <= '9') v = v * 16 + (unsigned)c - '0';
        else if (c >= 'a' && c <= 'f') v = v * 16 + (unsigned)c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v = v * 16 + (unsigned)c - 'A' + 10;
        else die(line, "not JSON: \\u without its four digits");
    }
    return v;
}

/* A string, its escapes undone. All that the format takes is ASCII: what
   else an escape names becomes '?', which no name, color or word holds. */
static char *string(void)
{
    struct buf s = { 0, 0, 0 };

    take('"');
    for (;;) {
        int c = next();
        if (c < 32)
            die(line, "not JSON: a string does not end on its line");
        now++;
        if (c == '"')
            break;
        if (c == '\\') {
            static const char from[] = "\"\\/bfnrt", to[] = "\"\\/\b\f\n\r\t";
            const char *e;
            c = next(), now++;
            if (c == 'u') {
                unsigned v = hex4();
                c = v && v < 128 ? (int)v : '?';
            } else if (c > 0 && (e = strchr(from, c)))
                c = to[e - from];
            else
                die(line, "not JSON: a \\ before nothing it can be");
        }
        byte(&s, (unsigned)c);
    }
    byte(&s, 0);
    return (char *)s.b;
}

static void digits(void)
{
    if (next() < '0' || next() > '9')
        die(line, "not JSON: a digit is missing");
    while (next() >= '0' && next() <= '9')
        now++;
}

static struct value value(int deep)
{
    static const char *const word[] = { "true", "false", "null", "NaN", "Infinity", "-Infinity" };
    struct value v;
    const uint8_t *from;

    memset(&v, 0, sizeof v);
    if (deep > 16)
        die(line, "nested deeper than any effects file");
    space();
    v.line = line;
    if (next() == '"') {
        v.is = STRING, v.text = string();
        return v;
    }
    if (next() == '[' || next() == '{') {
        int close = *now++ == '[' ? ']' : '}';
        v.is = close == ']' ? LIST : OBJECT;
        space();
        if (next() == close) {
            now++;
            return v;
        }
        for (;; now++) {
            if (!(v.n & (v.n - 1))) {  /* room for as many again */
                size_t room = v.n ? (size_t)v.n * 2 : 1;
                v.of = grow(v.of, room * sizeof *v.of);
                if (v.is == OBJECT)
                    v.key = grow((void *)v.key, room * sizeof *v.key), v.at = grow(v.at, room * sizeof *v.at);
            }
            if (v.is == OBJECT) {
                space();
                v.at[v.n] = line, v.key[v.n] = string();
                for (int i = 0; i < v.n; i++)
                    if (!strcmp(v.key[i], v.key[v.n]))
                        die(line, "\"%.80s\" is there twice", v.key[i]);
                space(), take(':');
            }
            {
                struct value in = value(deep + 1);
                v.of[v.n++] = in;
            }
            space();
            if (next() != ',')
                break;
        }
        take((char)close);
        return v;
    }
    for (int i = 0; i < 6; i++) {      /* the last three are not JSON, and no field takes them either */
        size_t n = strlen(word[i]);
        if ((size_t)(end - now) >= n && !memcmp(now, word[i], n)) {
            now += n;
            v.is = OTHER, v.text = word[i];
            return v;
        }
    }
    from = now;
    if (next() != '-' && (next() < '0' || next() > '9'))
        die(line, "not JSON: no value here");
    v.is = WHOLE;
    now += *now == '-';
    if (next() == '0')
        now++;
    else
        digits();
    for (const uint8_t *d = from + (*from == '-'); d < now; d++)
        v.v = v.v < 1000000 ? v.v * 10 + *d - '0' : v.v;
    if (*from == '-')
        v.v = -v.v;
    if (next() == '.')
        now++, digits(), v.is = OTHER;
    if (next() == 'e' || next() == 'E') {
        now++;
        now += next() == '+' || next() == '-';
        digits(), v.is = OTHER;
    }
    v.text = kept(from, (size_t)(now - from));
    return v;
}

/* s is UTF-8, or the line it is not on */
static int utf8(const uint8_t *s, size_t n)
{
    int at = 1;

    for (size_t i = 0; i < n;) {
        int c = s[i++], more = c < 0x80 ? 0 : c >= 0xc2 && c < 0xe0 ? 1 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xf0 && c < 0xf5 ? 3 : -1;
        at += c == '\n';
        if (more < 0 || (size_t)more > n - i)
            return at;
        if (more && (s[i] < (c == 0xe0 ? 0xa0 : c == 0xf0 ? 0x90 : 0x80) || s[i] > (c == 0xed ? 0x9f : c == 0xf4 ? 0x8f : 0xbf)))
            return at;
        for (; more; more--)
            if ((s[i++] & 0xc0) != 0x80)
                return at;
    }
    return 0;
}

static struct value file(void)
{
    FILE *f = fopen(path, "rb");
    struct buf b = { 0, 0, 0 };
    uint8_t part[16384];
    struct value v;
    size_t got;

    if (!f)
        die(0, "cannot read it");
    while ((got = fread(part, 1, sizeof part, f)) > 0)
        put(&b, part, got);
    fclose(f);
    if ((line = utf8(b.b, b.n)))
        die(line, "not UTF-8");
    now = b.b, end = now + b.n, line = 1;
    v = value(0);
    space();
    if (now < end)
        die(line, "not JSON: something after its end");
    return v;
}

/* ---------------------------------------------------------------- what the format says */

static const char *const shapes[] = { "ball", "glow", "streak", "shard", "ribbon", 0 };
static const char *const grows[] = { "linear", "early", "late", 0 };
static const char *const spaces[] = { "world", "local", 0 };
static const char *const motions[] = { "world", "own", 0 };
enum { RIBBON = 4 };

static char what[200];                 /* the row being read, as an error names it */

static const struct value *get(const struct value *o, const char *key)
{
    for (int i = 0; i < o->n; i++)
        if (!strcmp(o->key[i], key))
            return o->of + i;
    return 0;
}

/* word is one of `words`, a space between each */
static int among(const char *words, const char *word)
{
    size_t n = strlen(word);

    for (; *words; words += strcspn(words, " "), words += *words == ' ')
        if (strcspn(words, " ") == n && !memcmp(words, word, n))
            return 1;
    return 0;
}

/* o is an object with no field but `fields`, and every one of `needs` */
static void known(const struct value *o, const char *fields, const char *needs)
{
    char f[16];

    if (o->is != OBJECT)
        die(o->line, "%s: not an object", what);
    for (int i = 0; i < o->n; i++)
        if (!among(fields, o->key[i]))
            die(o->at[i], "%s: no field \"%.80s\"", what, o->key[i]);
    for (; *needs; needs += strlen(f), needs += *needs == ' ') {
        size_t n = strcspn(needs, " ");
        memcpy(f, needs, n), f[n] = 0;
        if (!get(o, f))
            die(o->line, "%s: no %s", what, f);
    }
}

static int32_t whole(const struct value *v, const char *f, int32_t lo, int32_t hi)
{
    if (v->is != WHOLE || v->v < lo || v->v > hi)
        die(v->line, "%s %s: %.40s is not a whole number %d .. %d", what, f, v->text ? v->text : "that", (int)lo, (int)hi);
    return v->v;
}

/* o's field f, or `none` where it is not there */
static int32_t number(const struct value *o, const char *f, int32_t lo, int32_t hi, int32_t none)
{
    const struct value *v = get(o, f);

    return v ? whole(v, f, lo, hi) : none;
}

/* o's field f, n numbers, if it is there */
static int numbers(const struct value *o, const char *f, int n, int32_t lo, int32_t hi, int rising, int32_t *to)
{
    const struct value *v = get(o, f);

    if (!v)
        return 0;
    if (v->is != LIST || v->n != n)
        die(v->line, "%s %s: not %d numbers", what, f, n);
    for (int i = 0; i < n; i++)
        to[i] = whole(v->of + i, f, lo, hi);
    if (rising && to[0] > to[1])
        die(v->line, "%s %s: %d is over %d", what, f, (int)to[0], (int)to[1]);
    return 1;
}

static int one_of(const struct value *o, const char *f, const char *const *these, int none)
{
    const struct value *v = get(o, f);

    if (!v)
        return none;
    for (int i = 0; v->is == STRING && these[i]; i++)
        if (!strcmp(v->text, these[i]))
            return i;
    die(v->line, "%s %s: no \"%.80s\"", what, f, v->text ? v->text : "that");
}

/* the number of the kind o's field f names */
static int the_kind(const struct value *o, const char *f, const struct value *kinds)
{
    const struct value *v = get(o, f);

    for (int i = 0; v->is == STRING && i < kinds->n; i++)
        if (!strcmp(v->text, kinds->key[i]))
            return i;
    die(v->line, "%s %s: no kind \"%.80s\"", what, f, v->text ? v->text : "that");
}

static void named(const struct value *o, const char *f)
{
    if (o->is != OBJECT)
        die(o->line, "%s: not an object", f);
    for (int i = 0; i < o->n; i++) {
        const char *s = o->key[i];
        size_t n = strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789_");
        if (*s < 'a' || *s > 'z' || s[n] || n > 64)
            die(o->at[i], "%s: \"%.80s\" is no name: a small letter, then up to 63 more, digits or _", f, s);
    }
}

struct kind {
    int line, to[2];                   /* the kinds it becomes and leaves, or -1 */
    int state, at;                     /* ring()'s; its number in OUT, or -1 */
    int shape, grow, colors, tint, own;
    uint8_t rgb[4][3];
    int32_t life[2], radius[2], rise, vary, fade, drag, wind, stretch, every;
};

static void read_kind(struct kind *k, const struct value *v, const struct value *kinds)
{
    const struct value *c, *l;

    known(v, "shape colors life radius grow vary fade rise drag wind stretch motion becomes leaves", "shape colors life radius");
    memset(k, 0, sizeof *k);
    k->line = v->line, k->to[0] = k->to[1] = k->at = -1;
    k->shape = one_of(v, "shape", shapes, 0);
    c = get(v, "colors");
    if (c->is != LIST || c->n < 2 || c->n > 4)
        die(c->line, "%s colors: not 2 to 4 of them", what);
    k->colors = c->n;
    for (int i = 0; i < c->n; i++) {
        const char *s = c->of[i].is == STRING ? c->of[i].text : "";
        if (!strcmp(s, "tint")) {
            k->tint |= 1 << i;
            continue;
        }
        if (strlen(s) != 6 || strspn(s, "0123456789abcdefABCDEF") != 6)
            die(c->of[i].line, "%s colors: no color \"%.80s\": six digits, as FF8800, or tint", what, s);
        for (int j = 0; j < 3; j++) {
            char two[3] = { s[2 * j], s[2 * j + 1], 0 };
            k->rgb[i][j] = (uint8_t)strtoul(two, 0, 16);
        }
    }
    numbers(v, "life", 2, 1, 3600, 1, k->life);
    numbers(v, "radius", 2, 0, 10000, 0, k->radius);
    k->grow = one_of(v, "grow", grows, 0);
    k->vary = number(v, "vary", 0, 500, 0);
    k->fade = number(v, "fade", 0, 1000, 0);
    k->rise = number(v, "rise", -30000, 30000, 0);
    k->drag = number(v, "drag", 0, 1000, 0);
    k->wind = number(v, "wind", 0, 1000, 0);
    k->stretch = number(v, "stretch", 1, 30, 3);
    k->own = one_of(v, "motion", motions, 0);
    if (get(v, "becomes"))
        k->to[0] = the_kind(v, "becomes", kinds);
    if ((l = get(v, "leaves"))) {
        size_t n = strlen(what);
        strcat(what, " leaves");
        known(l, "kind every", "kind every");
        k->to[1] = the_kind(l, "kind", kinds);
        k->every = number(l, "every", 1, 600, 1);
        what[n] = 0;
    }
}

/* Every kind from k on, to its end: one met again on the way to it gives birth to itself. */
static void ring(struct kind *k, int i, const struct value *kinds)
{
    if (k[i].state == 1)
        die(k[i].line, "kind %s: gives birth to itself", kinds->key[i]);
    if (k[i].state)
        return;
    k[i].state = 1;
    for (int j = 0; j < 2; j++)
        if (k[i].to[j] >= 0)
            ring(k, k[i].to[j], kinds);
    k[i].state = 2;
}

static void reach(struct kind *k, int i)
{
    if (i < 0 || k[i].at >= 0)
        return;
    k[i].at = 0;
    reach(k, k[i].to[0]), reach(k, k[i].to[1]);
}

struct emitter {
    int kind, local;
    int32_t at, span, every, count, offset[3], area[3], dir[3], spread, speed[2], inherit;
};

static void read_emitter(struct emitter *a, const struct value *v, int32_t loop, const struct kind *k, const struct value *kinds)
{
    known(v, "kind at for every count offset area dir spread speed inherit space", "kind");
    memset(a, 0, sizeof *a);
    a->kind = the_kind(v, "kind", kinds);
    a->at = number(v, "at", 0, 3600, 0);
    a->span = number(v, "for", 0, 3600, 0);
    a->every = number(v, "every", 1, 600, 1);
    a->count = number(v, "count", 1, 200, 1);
    numbers(v, "offset", 3, -10000, 10000, 0, a->offset);
    numbers(v, "area", 3, 0, 10000, 0, a->area);
    a->dir[1] = 1000;
    numbers(v, "dir", 3, -1000, 1000, 0, a->dir);
    if (!a->dir[0] && !a->dir[1] && !a->dir[2])
        die(get(v, "dir")->line, "%s dir: no way at all", what);
    a->spread = number(v, "spread", 0, 180, 0);
    numbers(v, "speed", 2, 0, 50000, 1, a->speed);
    a->inherit = number(v, "inherit", 0, 1000, 0);
    a->local = one_of(v, "space", spaces, 0);
    if (k[a->kind].shape == RIBBON && a->count != 1)
        die(get(v, "count")->line, "%s count: a ribbon's is 1", what);
    if (loop && a->at >= loop)
        die(get(v, "at")->line, "%s at: %d is not before the loop's end, %d", what, (int)a->at, (int)loop);
    if (loop && a->at + a->span > loop)
        die(get(v, "for")->line, "%s for: %d and %d is past the loop's end, %d", what, (int)a->at, (int)a->span, (int)loop);
}

/* ---------------------------------------------------------------- the rows */

static struct buf kind_rows, effect_rows, header;
static char **names;                   /* every effect's, of every file */
static int nnames, nkinds, neffects, nemitters, crowd;
static const char **only;              /* -e's */
static int nonly, *found;

static void write_kind(const struct kind *k, const struct kind *all)
{
    struct buf *o = &kind_rows;

    byte(o, (unsigned)(k->shape | (k->colors - 1) << 3 | k->grow << 5));
    num(o, (uint32_t)((k->vary != 0) | (k->fade != 0) << 1 | (k->rise != 0) << 2 | (k->drag != 0) << 3 | (k->wind != 0) << 4
                      | (k->stretch != 3) << 5 | (k->to[0] >= 0) << 6 | (k->to[1] >= 0) << 7 | (k->tint != 0) << 8 | k->own << 9));
    for (int i = 0; i < k->colors; i++)
        put(o, k->rgb[i], 3);
    num(o, (uint32_t)k->life[0]), num(o, (uint32_t)(k->life[1] - k->life[0]));
    num(o, (uint32_t)k->radius[0]), num(o, (uint32_t)k->radius[1]);
    if (k->vary) num(o, (uint32_t)k->vary);
    if (k->fade) num(o, (uint32_t)k->fade);
    if (k->rise) snum(o, k->rise);
    if (k->drag) num(o, (uint32_t)k->drag);
    if (k->wind) num(o, (uint32_t)k->wind);
    if (k->stretch != 3) num(o, (uint32_t)k->stretch);
    if (k->to[0] >= 0) byte(o, (unsigned)all[k->to[0]].at);
    if (k->to[1] >= 0) byte(o, (unsigned)all[k->to[1]].at), num(o, (uint32_t)k->every);
    if (k->tint) byte(o, (unsigned)k->tint);
}

static void write_emitter(const struct emitter *a, const struct kind *all)
{
    struct buf *o = &effect_rows;
    int offset = a->offset[0] || a->offset[1] || a->offset[2], area = a->area[0] || a->area[1] || a->area[2];
    int dir = a->dir[0] || a->dir[1] != 1000 || a->dir[2], i;

    byte(o, (unsigned)all[a->kind].at);
    num(o, (uint32_t)((a->at != 0) | (a->span != 0) << 1 | (a->every != 1) << 2 | (a->count != 1) << 3 | offset << 4 | area << 5
                      | dir << 6 | (a->spread != 0) << 7 | (a->speed[1] != 0) << 8 | (a->inherit != 0) << 9 | a->local << 10));
    if (a->at) num(o, (uint32_t)a->at);
    if (a->span) num(o, (uint32_t)a->span);
    if (a->every != 1) num(o, (uint32_t)a->every);
    if (a->count != 1) num(o, (uint32_t)a->count);
    for (i = 0; offset && i < 3; i++) snum(o, a->offset[i]);
    for (i = 0; area && i < 3; i++) snum(o, a->area[i]);
    for (i = 0; dir && i < 3; i++) snum(o, a->dir[i]);
    if (a->spread) num(o, (uint32_t)a->spread);
    if (a->speed[1]) num(o, (uint32_t)a->speed[0]), num(o, (uint32_t)a->speed[1]);
    if (a->inherit) num(o, (uint32_t)a->inherit);
}

static int picked(const char *name)
{
    int is = !nonly;

    for (int i = 0; i < nonly; i++)
        if (!strcmp(only[i], name))
            is = found[i] = 1;
    return is;
}

static void read_file(void)
{
    struct value t = file();
    const struct value *kinds, *effects, *v;
    struct { struct emitter *a; int n; int32_t loop, seed; } *e;
    struct kind *k;
    int i, j;

    strcpy(what, "the file");
    known(&t, "format version kinds effects", "format version kinds effects");
    v = get(&t, "format");
    if (v->is != STRING || strcmp(v->text, "particle-effects"))
        die(v->line, "format: not particle-effects");
    v = get(&t, "version");
    if (v->is != WHOLE || v->v != 1)
        die(v->line, "version: %.40s, and this reads 1", v->text ? v->text : "no number");
    kinds = get(&t, "kinds"), effects = get(&t, "effects");
    named(kinds, "kinds"), named(effects, "effects");
    k = grow(0, (size_t)kinds->n * sizeof *k);
    for (i = 0; i < kinds->n; i++) {
        sprintf(what, "kind %s", kinds->key[i]);
        read_kind(k + i, kinds->of + i, kinds);
    }
    for (i = 0; i < kinds->n; i++) {
        if (k[i].to[0] >= 0 && k[k[i].to[0]].shape == RIBBON)
            die(get(kinds->of + i, "becomes")->line, "kind %s becomes: a ribbon, which is one knot and joins nothing", kinds->key[i]);
        ring(k, i, kinds);
    }
    e = grow(0, (size_t)effects->n * sizeof *e);
    for (i = 0; i < effects->n; i++) {
        const struct value *o = effects->of + i, *emit;
        for (j = 0; j < nnames; j++)
            if (!strcmp(names[j], effects->key[i]))
                die(effects->at[i], "effect %s: it is in two files", names[j]);
        sprintf(what, "effect %s", effects->key[i]);
        known(o, "emit loop seed", "emit");
        e[i].loop = number(o, "loop", 0, 3600, 0), e[i].seed = number(o, "seed", 0, 65535, 1);
        emit = get(o, "emit");
        if (emit->is != LIST || !emit->n)
            die(emit->line, "%s emit: no emitters", what);
        if (emit->n > MOST)
            die(emit->line, "%s emit: %d emitters, and at most %d", what, emit->n, MOST);
        e[i].n = emit->n, e[i].a = grow(0, (size_t)emit->n * sizeof *e[i].a);
        for (j = 0; j < emit->n; j++) {
            sprintf(what, "effect %s emitter %d", effects->key[i], j);
            read_emitter(e[i].a + j, emit->of + j, e[i].loop, k, kinds);
        }
    }
    names = grow(names, (size_t)(nnames + effects->n) * sizeof *names);
    for (i = 0; i < effects->n; i++) {
        names[nnames++] = kept(effects->key[i], strlen(effects->key[i]));
        if (!picked(names[nnames - 1]))
            e[i].n = 0;
        for (j = 0; j < e[i].n; j++)
            reach(k, e[i].a[j].kind);
    }
    for (i = 0; i < kinds->n; i++)
        if (k[i].at >= 0)
            k[i].at = nkinds++;
    if (nkinds > MOST)
        die(0, "%d kinds with this file's, and at most %d", nkinds, MOST);
    for (i = 0; i < kinds->n; i++)
        if (k[i].at >= 0)
            write_kind(k + i, k);
    for (i = 0; i < effects->n; i++) {
        char def[120];
        if (!e[i].n)
            continue;
        sprintf(def, "#define EFFECT_%s %d\n", effects->key[i], neffects++);
        for (char *c = def + 15; *c && *c != ' '; c++)
            *c = (char)(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
        put(&header, def, strlen(def));
        num(&effect_rows, (uint32_t)e[i].loop), num(&effect_rows, (uint32_t)e[i].seed), byte(&effect_rows, (unsigned)e[i].n);
        for (j = 0; j < e[i].n; j++)
            write_emitter(e[i].a + j, k);
        nemitters += e[i].n, crowd = e[i].n > crowd ? e[i].n : crowd;
    }
    if (neffects > MOST)
        die(0, "%d effects with this file's, and at most %d", neffects, MOST);
}

static void save(const char *to, const struct buf *b)
{
    FILE *f = fopen(to, "wb");
    int ok = f && fwrite(b->b, 1, b->n, f) == b->n;

    if (!f || fclose(f) || !ok)
        path = to, die(0, "cannot write it");
}

int main(int argc, char **argv)
{
    const char *head = 0, *out;
    struct buf rows = { 0, 0, 0 };
    int quiet = 0, i;

    only = grow(0, (size_t)argc * sizeof *only), found = grow(0, (size_t)argc * sizeof *found);
    for (i = 1; i < argc && argv[i][0] == '-'; i++)
        if (!strcmp(argv[i], "-q"))
            quiet = 1;
        else if (!strcmp(argv[i], "-e") && i + 1 < argc)
            found[nonly] = 0, only[nonly++] = argv[++i];
        else if (!strcmp(argv[i], "-n") && i + 1 < argc)
            head = argv[++i];
        else
            break;
    if (argc - i < 2 || argv[i][0] == '-') {
        fputs("usage: fx [-q] [-e EFFECT]... [-n NAMES.h] IN.fx.json [MORE.fx.json]... OUT\n", stderr);
        return 2;
    }
    out = argv[argc - 1];
    for (; i < argc - 1; i++)
        path = argv[i], read_file();
    path = 0;
    for (i = 0; i < nonly; i++)
        if (!found[i])
            die(0, "-e %s: no such effect", only[i]);
    byte(&rows, (unsigned)nkinds), byte(&rows, (unsigned)neffects);
    put(&rows, kind_rows.b, kind_rows.n), put(&rows, effect_rows.b, effect_rows.n);
    save(out, &rows);
    if (head)
        save(head, &header);
    if (!quiet)
        fprintf(stderr, "fx: %s: %d bytes; %d effects of %d kinds; %d emitters, at most %d in one\n", out, (int)rows.n, neffects,
                nkinds, nemitters, crowd);
    return 0;
}
