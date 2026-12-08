/* check/replay/dev.c: the dev tools of a game that has none of its own: it
   keeps every session a dev build plays (check/replay/keep.c), without
   anyone asking. Link it, and keep.c, into a shell built with FLOP_DEV.

   A session goes to $FLOP_SESSIONS/<seconds since 1970>-<pid>/, else
   ~/.local/share/GAME_ID/sessions/... (keep.c says what it holds). The
   shell calls flop_dev_before with the picture the last tick left, before
   the next: so a tick, its input and its picture and state are kept as
   the next begins, and the session ends with the last tick whose picture
   was seen. Its sound is not given to the dev tools, and is kept as 0, not
   known (check/replay/replay compares what is). */

#include <stdint.h>
#include "../../floplib.h"
#include "../harness/fnv.h"

#ifndef GAME_ID
#define GAME_ID "floplib"
#endif

void flop_keep_begin(const char *dir);
void flop_keep_tick(const struct flop_input *in, uint32_t picture, uint32_t sound, uint32_t state);
void flop_keep_end(void);

static struct flop_input before_in;
static uint32_t ticked;

static char *put(char *p, char *end, const char *s)
{
    while (*s && p < end)
        *p++ = *s++;
    return p;
}

static char *put_number(char *p, char *end, uint64_t v)
{
    char d[24];
    int n = 0;
    do
        d[n++] = (char)('0' + v % 10);
    while ((v /= 10));
    while (n && p < end)
        *p++ = d[--n];
    return p;
}

void flop_dev_begin(void)
{
    static char dir[1024];
    char *p = dir, *end = dir + sizeof dir - 1;
    const char *top = flop_dev_env("FLOP_SESSIONS"), *home = flop_dev_env("HOME");

    if (top && *top)
        p = put(p, end, top);
    else {
        p = put(p, end, home ? home : ".");
        p = put(p, end, "/.local/share/" GAME_ID "/sessions");
    }
    p = put(p, end, "/");
    p = put_number(p, end, flop_dev_wall());
    p = put(p, end, "-");
    p = put_number(p, end, flop_dev_pid());
    *p = 0;
    flop_keep_begin(dir);
}

int flop_dev_ahead(void)
{
    return 0;
}

void flop_dev_before(const struct flop_input *in, uint32_t *pixels, uint32_t ns, uint32_t fps)
{
    (void)ns, (void)fps;
    if (ticked++)
        flop_keep_tick(&before_in, flop_fnv_picture(pixels), 0, flop_hash());
    before_in = *in;
}

void flop_dev_end(void)
{
    flop_keep_end();
}
