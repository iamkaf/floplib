/* compile.h: what perform.c takes from the phrase compiler, compile.c, to
   make one line's records from a recording of it. Neither ships with the
   runtime. */
#ifndef YAPPER_COMPILE_H
#define YAPPER_COMPILE_H

#include <stddef.h>
#include <stdint.h>

/* One phrase of a line, compiled: its hash and record (FORMAT.md), and
   which of the line's words it holds. */
typedef struct {
    uint32_t hash;
    int first, words;
    unsigned char *rec;
    size_t size;
} compiled;

typedef struct cline cline;

/* A line, with each of its words said alone by flite and stressed by
   espeak-ng, as `yapper compile` does it; 0 if the line has no words.
   It stops the program if flite or espeak-ng is missing. */
cline *cline_open(const char *line);
/* How many words the line has. */
int cline_words(const cline *c);
/* Where word i of the line is in it: its first byte, and in *len its
   length. */
const char *cline_word(const cline *c, int i, int *len);
/* flite saying the line in a voice into wav: what it prints with -psdur,
   "sound:end" a sound. The caller frees it. */
char *cline_flite(cline *c, const char *voice, const char *wav);
/* The line's phrases, from what was said (in flite's -psdur form) and a
   recording of it, as `yapper compile` makes them from flite's. owner, if
   not 0, gets each said sound's word, or -1 for a pause. Returns how many
   phrases; the caller frees them with compiled_free. */
int cline_compile(cline *c, const char *said, const char *wav, int *owner, compiled **out);
void compiled_free(compiled *p, int n);
void cline_close(cline *c);
/* A path for a file named name in the compiler's temporary directory. */
void cline_temp(char *out, size_t size, const char *name);

/* pitch.c */
double *pitch_track(const char *wav, int nlab, const double *ends, const char *const *phones, int *frames);
void pitch_range(int low, int high);

#endif
