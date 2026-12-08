/* pack/words.c: WORD, who speaks and what they say, for ../sound/talk.c,
   from the cast and their lines, as words.py makes it, byte for byte: a
   maker, as pack.c says one. words.py says how the cast and the lines are
   written and what the section holds. Yapper's phrase compiler
   (../yapper/compile.c and pitch.c, included here) makes the table of the
   lines in this program, and runs flite and espeak-ng as it does in
   Yapper's own command; the voices' presets are Yapper's (../yapper/
   yapper.c, a unit of its own, since it and the compiler each have
   statics of the same names).

       cc -O2 pack/words.c yapper/yapper.c -o words -lm
       cl /O2 pack\words.c yapper\yapper.c /Fe:words.exe

       words [--cast CAST] [--lines LINES] [--manifest MANIFEST]

   Run from the game's root: CAST is content/words/cast.txt and LINES
   content/words/lines.txt if not named; an empty CAST makes no section,
   as words.py's pack() makes none of no cast. MANIFEST is taken, as every
   maker of floplib's takes it, and not read. Writes WORD to its standard
   output; what the compiler says goes to standard error. */
#include "../yapper/compile.c"
#include "../yapper/pitch.c"
#include "../yapper/yapper.h"
#include <stddef.h>
#include "maker.h"
#ifdef _WIN32
#define dup _dup
#define dup2 _dup2
#define close _close
#define fileno _fileno
#define NOWHERE "NUL"
#else
#define NOWHERE "/dev/null"
#endif

static const struct { const char *name; const yap_voice *v; } PRESETS[] = {      /* as Yapper's voices lists them */
    { "man", &yap_man },     { "woman", &yap_woman }, { "child", &yap_child },
    { "elder", &yap_elder }, { "giant", &yap_giant }, { "robot", &yap_robot },
};

/* A voice's fields in words.py's FIELDS order, and each one's bytes. */
#define FIELD(f) { #f, offsetof(yap_voice, f), sizeof(((yap_voice *)0)->f) }
static const struct { const char *name; size_t at, size; } FIELDS[] = {
    FIELD(pitch), FIELD(range), FIELD(pace), FIELD(tract), FIELD(oq), FIELD(tilt), FIELD(breath), FIELD(flutter),
    FIELD(tremor), FIELD(volume), FIELD(b1), FIELD(soft), FIELD(style), FIELD(pause), FIELD(radio),
};
#define NFIELDS (sizeof FIELDS / sizeof FIELDS[0])

typedef struct { char *who, *name, *role; uint8_t rgb[3]; long long v[NFIELDS]; } speaker;
typedef struct { char *id, *text; int who, flags; } line;

static int hex(int c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static speaker *read_cast(const char *path, int *count)
{
    int n;
    char **text = mk_lines(path, &n);
    speaker *cast = NULL;
    *count = 0;
    for (int l = 0; l < n; l++) {
        char *s = text[l], *part[4], *w[64];
        int np = 0;
        if (strchr(s, '#'))
            *strchr(s, '#') = 0;
        s = mk_strip(s);
        if (!*s)
            continue;
        for (char *p = s;; p = strchr(p, '|') + 1) {      /* line.split("|"), four parts */
            if (np == 4)
                mk_die("%s:%d: a speaker is VOICE | NAME | WHAT THEY ARE | RRGGBB", path, l + 1);
            part[np++] = p;
            if (!strchr(p, '|'))
                break;
        }
        if (np != 4)
            mk_die("%s:%d: a speaker is VOICE | NAME | WHAT THEY ARE | RRGGBB", path, l + 1);
        for (int i = 0; i < 3; i++)
            *strchr(part[i], '|') = 0;
        for (int i = 0; i < 4; i++)
            part[i] = mk_strip(part[i]);
        int nw = mk_split(part[0], w, 64, -1), p = 0;
        if (nw < 2)
            mk_die("%s:%d: a voice is WHO PRESET FIELD=VALUE ...", path, l + 1);
        while (p < 6 && strcmp(PRESETS[p].name, w[1]))
            p++;
        if (p == 6)
            mk_die("%s:%d: no preset %s", path, l + 1, w[1]);
        cast = mk_grow(cast, sizeof *cast * ((size_t)*count + 1));
        speaker *c = &cast[(*count)++];
        for (size_t f = 0; f < NFIELDS; f++) {
            const unsigned char *at = (const unsigned char *)PRESETS[p].v + FIELDS[f].at;
            uint16_t wide;
            memcpy(&wide, at, sizeof wide);
            c->v[f] = FIELDS[f].size == 1 ? at[0] : wide;
        }
        for (int i = 2; i < nw; i++) {
            char *eq = strchr(w[i], '=');
            size_t f = 0;
            if (!eq || strchr(eq + 1, '='))
                mk_die("%s:%d: %s is not FIELD=VALUE", path, l + 1, w[i]);
            *eq = 0;
            while (f < NFIELDS && strcmp(FIELDS[f].name, w[i]))
                f++;
            if (f == NFIELDS)
                mk_die("%s:%d: no field %s", path, l + 1, w[i]);
            if (!mk_int(eq + 1, &c->v[f]))
                mk_die("%s:%d: %s is not a whole number", path, l + 1, eq + 1);
            if (c->v[f] < 0 || c->v[f] >= 1ll << 8 * FIELDS[f].size)
                mk_die("%s:%d: %s is out of its field's range", path, l + 1, eq + 1);
        }
        const char *h = part[3];          /* bytes.fromhex(): pairs, ASCII white space between them */
        int got = 0;
        for (;;) {
            while (*h == ' ' || (*h >= 9 && *h <= 13))
                h++;
            if (!*h)
                break;
            if (got == 3 || hex(h[0]) < 0 || hex(h[1]) < 0)
                mk_die("%s:%d: a colour is RRGGBB", path, l + 1);
            c->rgb[got++] = (uint8_t)(hex(h[0]) << 4 | hex(h[1]));
            h += 2;
        }
        if (got != 3)
            mk_die("%s:%d: a colour is RRGGBB", path, l + 1);
        c->who = w[0], c->name = part[1], c->role = part[2];
    }
    return cast;
}

static line *said_lines(const char *path, const speaker *cast, int ncast, int *count)
{
    int n;
    char **text = mk_lines(path, &n);
    line *lines = NULL;
    *count = 0;
    for (int l = 0; l < n; l++) {
        char *w[3], *s = text[l];
        int k, who = 0;
        while ((k = mk_space(s)))
            s += k;
        if (!*s || *s == '#')
            continue;
        int nw = mk_split(s, w, 3, 2);
        while (nw == 3 && who < ncast && strcmp(cast[who].who, w[1]))
            who++;
        if (nw < 3 || who == ncast) {
            fprintf(stderr, "%s: %s:%d: ID WHO ? TEXT, WHO one of ", mk_who, path, l + 1);
            for (int i = 0; i < ncast; i++)
                fprintf(stderr, "%s%s", i ? ", " : "", cast[i].who);
            fputc('\n', stderr);
            exit(1);
        }
        char *said = mk_strip(w[2]);
        int flags = 0;
        if (*said == '?')
            said = mk_strip(said + 1), flags = 1;
        for (int i = 0; i < *count; i++)
            if (!strcmp(lines[i].id, w[0]))
                mk_die("%s:%d: %s twice", path, l + 1, w[0]);
        lines = mk_grow(lines, sizeof *lines * ((size_t)*count + 1));
        lines[(*count)++] = (line){ w[0], said, who, flags };
    }
    return lines;
}

/* ---- the phrase table, by Yapper's compiler, in a directory of its own ---- */

static char dir[4096], src[4200], yph[4200];

static void tidy(void)
{
    if (!dir[0])
        return;
    remove(src);
    remove(yph);
    rmdir(dir);
    dir[0] = 0;
}

static void table(mk_buf *out, const line *lines, int n)
{
#ifdef _WIN32
    char *name = _tempnam(0, "words-");
    if (!name || _mkdir(name))
        mk_die("cannot make a temporary directory");
    snprintf(dir, sizeof dir, "%s", name);
    free(name);
#else
    const char *tmp = getenv("TMPDIR");
    snprintf(dir, sizeof dir, "%s/words-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    if (!mkdtemp(dir))
        mk_die("cannot make a temporary directory");
#endif
    atexit(tidy);
    snprintf(src, sizeof src, "%s" SEP "lines.txt", dir);
    snprintf(yph, sizeof yph, "%s" SEP "lines.yph", dir);
    FILE *f = fopen(src, "wb");
    if (!f)
        mk_die("cannot write %s", src);
    for (int i = 0; i < n; i++)                         /* "\n".join(texts) + "\n" */
        fprintf(f, "%s%s", i ? "\n" : "", lines[i].text);
    if (fputc('\n', f) == EOF || fclose(f))
        mk_die("cannot write %s", src);
    /* The compiler says what it made on standard output, which is this
       maker's section: it says it to nothing, as words.py hears none of it.
       What goes wrong it says on standard error. */
    char *argv[] = { src, "-o", yph, NULL };
    FILE *none = fopen(NOWHERE, "w");
    int keep = -1;
    fflush(stdout);
    if (!none || (keep = dup(fileno(stdout))) < 0 || dup2(fileno(none), fileno(stdout)) < 0)
        mk_die("cannot set standard output aside");
    int r = compile_command(3, argv);
    fflush(stdout);
    if (dup2(keep, fileno(stdout)) < 0)
        mk_die("cannot set standard output back");
    close(keep);
    fclose(none);
    if (r)
        mk_die("Yapper's compiler failed");
    if (!(f = fopen(yph, "rb")))
        mk_die("cannot read %s", yph);
    mk_buf t = { 0 };
    char chunk[65536];
    size_t got;
    while ((got = fread(chunk, 1, sizeof chunk, f)) > 0)
        mk_put(&t, chunk, got);
    fclose(f);
    tidy();
    mk_le(out, t.n, 4);
    mk_put(out, t.b, t.n);
    free(t.b);
}

int main(int argc, char **argv)
{
    const char *cast_path = "content/words/cast.txt", *lines_path = "content/words/lines.txt";
    mk_who = "words";
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--cast") && i + 1 < argc)
            cast_path = argv[++i];
        else if (!strcmp(argv[i], "--lines") && i + 1 < argc)
            lines_path = argv[++i];
        else if (!strcmp(argv[i], "--manifest") && i + 1 < argc)
            i++;
        else
            mk_die("usage: words [--cast CAST] [--lines LINES] [--manifest MANIFEST]");
    if (!*cast_path)
        return 0;
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);               /* before standard output is set aside and back */
#endif
    int ncast, nlines;
    speaker *cast = read_cast(cast_path, &ncast);
    line *lines = said_lines(lines_path, cast, ncast, &nlines);
    if (ncast > 255 || nlines > 65535)
        mk_die("at most 255 speakers and 65535 lines");
    mk_buf out = { 0 };
    mk_le(&out, (unsigned)ncast, 1);
    for (int i = 0; i < ncast; i++) {
        mk_str(&out, cast[i].who);
        mk_str(&out, cast[i].name);
        mk_str(&out, cast[i].role);
        mk_put(&out, cast[i].rgb, 3);
        for (size_t f = 0; f < NFIELDS; f++)
            mk_le(&out, (uint64_t)cast[i].v[f], (int)FIELDS[f].size);
    }
    mk_le(&out, (unsigned)nlines, 2);
    for (int i = 0; i < nlines; i++) {
        mk_str(&out, lines[i].id);
        mk_le(&out, (unsigned)lines[i].who, 1);
        mk_le(&out, (unsigned)lines[i].flags, 1);
        mk_str(&out, lines[i].text);
    }
    table(&out, lines, nlines);
    mk_section("WORD", &out);
    return 0;
}
