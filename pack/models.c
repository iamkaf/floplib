/* pack/models.c: MODL, every model a game draws, as render/model.h's blob:
   each .glb in a folder (content/models/ if not named), by its file name
   without .glb, made into floplib's model format (FORMAT.md) by floplib's
   importer, tools/glb/glb.c, which it builds beside the models it makes.
   The models' textures are kept once, in one file they share (glb -t),
   which comes first, named "atlas"; the models follow by name, in byte
   order. Positions are kept to 1/4096 m (glb -p 12), which a person's
   fingers or a cat's ears want. Run from the game's root, as its packer
   runs a maker; it needs a POSIX shell and a C compiler ($CC, else cc),
   as a game's build does.

       cc -O2 floplib/pack/models.c -o models

       models [--models DIR] [--into DIR]   DIR content/models; the models made into build/models

   A game lists it in its sections as a C file of its own that includes
   this one (game/pack/models.c: #include "../floplib/pack/models.c"), so
   the packer compiles it from there and it finds the importer beside it. */
#define _CRT_SECURE_NO_WARNINGS        /* MSVC: fopen is fine */
#include "maker.h"
#include <dirent.h>

#define MODELS 256                     /* render/model.h's MD_MODELS is 64 at first; a game raises it */

static int byname(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void load(mk_buf *to, const char *path)
{
    FILE *f = fopen(path, "rb");
    char chunk[65536];
    size_t got;
    if (!f)
        mk_die("cannot read %s", path);
    while ((got = fread(chunk, 1, sizeof chunk, f)) > 0)
        mk_put(to, chunk, got);
    fclose(f);
}

/* s, quoted for the shell */
static const char *quote(const char *s)
{
    static char out[8][1024];
    static int k;
    char *o = out[k++ & 7];          /* eight at once: as many as one command takes */
    size_t n = 0;
    o[n++] = '\'';
    for (; *s && n < sizeof out[0] - 6; s++)
        if (*s == '\'')
            memcpy(o + n, "'\\''", 4), n += 4;
        else
            o[n++] = *s;
    o[n++] = '\'', o[n] = 0;
    return o;
}

static void run(const char *cmd, const char *what)
{
    if (system(cmd))
        mk_die("%s", what);
}

int main(int argc, char **argv)
{
    const char *dir = "content/models", *into = "build/models", *cc = getenv("CC");
    char *names[MODELS], cmd[4096], glb[1024], src[1024];
    int n = 0;
    mk_who = "models";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--models") && i + 1 < argc)
            dir = argv[++i];
        else if (!strcmp(argv[i], "--into") && i + 1 < argc)
            into = argv[++i];
        else
            mk_die("usage: models [--models DIR] [--into DIR]");
    }
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d)
        mk_die("no %s", dir);
    while ((e = readdir(d))) {
        size_t len = strlen(e->d_name);
        if (len > 4 && !strcmp(e->d_name + len - 4, ".glb")) {
            if (n == MODELS || len - 4 >= 48)
                mk_die("more than %d models, or a name of 48 bytes or more", MODELS);
            names[n] = mk_grow(0, len - 3);
            memcpy(names[n], e->d_name, len - 4);
            names[n++][len - 4] = 0;
        }
    }
    closedir(d);
    qsort(names, (size_t)n, sizeof *names, byname);
    if (!n)
        mk_die("no .glb in %s", dir);

    /* the importer, beside this file (floplib's tools/glb/glb.c), built once and again when it changes */
    size_t at = strlen(__FILE__);
    while (at && __FILE__[at - 1] != '/' && __FILE__[at - 1] != '\\')
        at--;
    snprintf(src, sizeof src, "%.*s../tools/glb/glb.c", (int)at, __FILE__);
    snprintf(glb, sizeof glb, "%s/glb", into);
    snprintf(cmd, sizeof cmd, "mkdir -p %s && { [ %s -nt %s ] || %s -O2 -o %s %s -lm; }", quote(into), quote(glb), quote(src),
             cc && *cc ? cc : "cc", quote(glb), quote(src));
    run(cmd, "cannot build floplib's importer");
    snprintf(cmd, sizeof cmd, "%s/atlas.flm", into);
    remove(cmd);
    for (int i = 0; i < n; i++) {
        char in[1024], out[1024], atlas[1024];
        snprintf(in, sizeof in, "%s/%s.glb", dir, names[i]);
        snprintf(out, sizeof out, "%s/%s.flm", into, names[i]);
        snprintf(atlas, sizeof atlas, "%s/atlas.flm", into);
        snprintf(cmd, sizeof cmd, "%s -q -p 12 -t %s %s %s", quote(glb), quote(atlas), quote(in), quote(out));
        if (system(cmd))
            mk_die("%s did not import", in);
    }

    /* render/model.h's blob: u32 the files, each's u32 size and NUL-ended name, then their bytes */
    mk_buf head = { 0 }, body = { 0 };
    mk_le(&head, (uint64_t)n + 1, 4);
    for (int i = -1; i < n; i++) {
        const char *name = i < 0 ? "atlas" : names[i];
        size_t before = body.n;
        snprintf(cmd, sizeof cmd, "%s/%s.flm", into, name);
        load(&body, cmd);
        mk_le(&head, body.n - before, 4);
        mk_str(&head, name);
    }
    mk_put(&head, body.b, body.n);
    mk_section("MODL", &head);
    return 0;
}
