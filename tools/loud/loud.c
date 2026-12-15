/* tools/loud/loud.c: a recorded sound measured (loud.h), and held to its
   class of the sound standard. Never ships. Builds with one line:
       cc -O2 -o loud tools/loud/loud.c -lm

   loud FILE.wav                      the numbers, one line (loud.h says each)
   loud FILE.wav CLASS [--loop] [--from SECS] [--standard FILE]
                                      the same, then PASS, or a FAIL line for
                                      each measure out of the class, by how
                                      much and which way to move it; exits 1
                                      on a FAIL. --loop: the sound went on to
                                      the recording's end, so a class measured
                                      by A takes its integrated loudness.
                                      FILE: standard.txt beside this source
                                      by default (the path it was built from)
   --from SECS                        the recording from SECS on: what came
                                      before (a game's title, before its
                                      play) is not measured

   The WAV is 16-bit PCM, mono or stereo, at any rate. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "loud.h"

/* standard.txt beside this source, where it was built from */
static const char *beside(void)
{
    static char p[4096];
    const char *f = __FILE__, *slash = strrchr(f, '/');
    snprintf(p, sizeof p, "%.*sstandard.txt", slash ? (int)(slash - f + 1) : 0, f);
    return p;
}

static int16_t *read_wav(const char *path, long *frames, int *channels, double *rate)
{
    FILE *f = fopen(path, "rb");
    uint8_t h[12], c[8];
    int16_t *s = 0;

    if (!f || fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        return 0;
    while (fread(c, 1, 8, f) == 8) {
        uint32_t n = c[4] | c[5] << 8 | (uint32_t)c[6] << 16 | (uint32_t)c[7] << 24;
        if (!memcmp(c, "fmt ", 4)) {
            uint8_t fm[16];
            if (n < 16 || fread(fm, 1, 16, f) != 16)
                return 0;
            *channels = fm[2] | fm[3] << 8;
            *rate = fm[4] | fm[5] << 8 | (uint32_t)fm[6] << 16 | (uint32_t)fm[7] << 24;
            if ((fm[0] | fm[1] << 8) != 1 || (fm[14] | fm[15] << 8) != 16 || *channels < 1 || *channels > 2)
                return fprintf(stderr, "loud: %s is not 16-bit PCM, mono or stereo\n", path), (int16_t *)0;
            fseek(f, (long)(n - 16 + (n & 1)), SEEK_CUR);
        } else if (!memcmp(c, "data", 4)) {
            s = malloc(n + 2);
            *frames = (long)fread(s, 1, n, f) / 2 / *channels;
            break;
        } else
            fseek(f, (long)(n + (n & 1)), SEEK_CUR);
    }
    fclose(f);
    return s;
}

/* The class's line of the standard: class NAME by target within top peak edge harsh hiss body */
static int class_of(const char *path, const char *name, char *by, double v[8], int set[8])
{
    FILE *f = fopen(path, "r");
    char line[512];

    if (!f)
        return fprintf(stderr, "loud: cannot read the standard, %s\n", path), 0;
    while (fgets(line, sizeof line, f)) {
        char *w[11];
        int n = 0;
        for (char *t = strtok(line, " \t\n"); t && n < 11 && *t != '#'; t = strtok(0, " \t\n"))
            w[n++] = t;
        if (n != 11 || strcmp(w[0], "class") || strcmp(w[1], name))
            continue;
        *by = w[2][0];
        for (int k = 0; k < 8; k++)
            set[k] = strcmp(w[3 + k], "-") != 0, v[k] = atof(w[3 + k]);
        fclose(f);
        return 1;
    }
    fclose(f);
    return fprintf(stderr, "loud: no class %s in %s\n", name, path), 0;
}

int main(int argc, char **argv)
{
    const char *path = 0, *cls = 0, *std = beside();
    int loop = 0, channels = 1, set[8], bad = 0;
    long frames = 0, skip;
    double rate = 0, v[8], from = 0;
    char by;
    int16_t *s;
    struct loud m;

    for (int a = 1; a < argc; a++)
        if (!strcmp(argv[a], "--loop"))
            loop = 1;
        else if (!strcmp(argv[a], "--standard") && a + 1 < argc)
            std = argv[++a];
        else if (!strcmp(argv[a], "--from") && a + 1 < argc)
            from = atof(argv[++a]);
        else if (!path)
            path = argv[a];
        else if (!cls)
            cls = argv[a];
        else
            path = 0, a = argc;
    if (!path)
        return fprintf(stderr, "usage: loud FILE.wav [CLASS [--loop] [--from SECS] [--standard FILE]]\n"), 2;
    if (!(s = read_wav(path, &frames, &channels, &rate)))
        return fprintf(stderr, "loud: cannot read %s\n", path), 2;
    skip = from > 0 ? (long)(from * rate) : 0;
    skip = skip < frames ? skip : frames;
    loud_measure(s + skip * channels, frames - skip, channels, rate, &m);
    loud_print(&m);
    if (!cls)
        return 0;
    if (!class_of(std, cls, &by, v, set))
        return 2;
    {
        int whole = by == 'I' || (by == 'A' && loop);
        double got = whole ? m.lufs : m.mmax, lo = v[0] - v[1], hi = v[0] + v[1];
        const char *what = whole ? "integrated" : "its loudest 400 ms";
        double val[6] = { m.mmax, m.peak, m.edge, m.harsh, m.hiss, m.body };
        static const char *const name[6] = { "top: its loudest 400 ms", "peak", "edge: its loudest 400 ms at 2 kHz and above",
                                              "harsh: its share at 2 kHz and above", "hiss: its share at 6 kHz and above",
                                              "body: its share below 200 Hz" };
        if (got < lo)
            printf("FAIL too quiet: %s %.1f LUFS: raise it %.1f dB to reach %g, %.1f for the target %g\n", what, got, lo - got, lo,
                   v[0] - got, v[0]), bad = 1;
        if (got > hi)
            printf("FAIL too loud: %s %.1f LUFS: lower it %.1f dB to reach %g, %.1f for the target %g\n", what, got, got - hi, hi,
                   got - v[0], v[0]), bad = 1;
        for (int k = 0; k < 6; k++)
            if (set[k + 2] && val[k] > v[k + 2])
                printf("FAIL %s %.1f: %.1f over the ceiling %g\n", name[k], val[k], val[k] - v[k + 2], v[k + 2]), bad = 1;
        if (!bad)
            printf("PASS %s: %s %.1f LUFS, %g within %g\n", cls, what, got, v[0], v[1]);
    }
    free(s);
    return bad;
}
