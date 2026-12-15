/* dev/dev.c: the dev tools of a game that has none of its own: every
   session a dev build plays is kept (keep.c), without anyone asking, and
   Tab, or L3 and R3 on a pad, marks a moment of it with words for whoever reads them next
   (mark.c). Link it, keep.c and mark.c into a shell built with FLOP_DEV:
   linux/build --dev does.

   A session goes to $FLOP_SESSIONS/<seconds since 1970>-<pid>/, else
   $XDG_DATA_HOME/GAME_ID/sessions/..., else ~/.local/share/GAME_ID/sessions/...
   (keep.c and mark.c say what it holds). The shell calls flop_dev_before
   with the picture the last tick left, before the next: so a tick, its
   input and its picture and state are kept as the next begins, and the
   last one as the program ends, its picture shown. Its sound is not
   given to the dev tools, and is kept as 0, not known
   (check/replay/replay compares what is).

   What mark.c draws over the picture (flop_dev_after) is taken off again
   before the picture is hashed or kept: the session holds the game's
   picture alone. While a mark takes its words the game is held, and those
   frames are no ticks of the session.

   A timed game's shell (GAME_TIME) calls flop_dev_time before each
   flop_dev_before, with what the tick's flop_time will be: kept with the
   tick, if it runs (keep.c), so a replay judges each press as it was
   judged.

   A sized game (floplib.h's GAME_MAX_W) draws at the window's size: its
   shell calls flop_dev_before_sized and flop_dev_after_sized, which give
   the tools the picture shrunk to FLOP_W by FLOP_H (each pixel the
   nearest), and draw what they drew on it back over the picture, each of
   its pixels as the block it stands for. Its picture's hash is kept as
   0, not known: the window's size is no part of the session, so replay
   compares its state alone. */

#include <stdint.h>
#include "../floplib.h"
#include "fnv.h"

#ifndef GAME_ID
#define GAME_ID "floplib"
#endif

void flop_keep_begin(const char *dir);
void flop_keep_tick(const struct flop_input *in, uint32_t picture, uint32_t sound, uint32_t state);
void flop_keep_time(const struct flop_time *t);
void flop_keep_end(void);
int  flop_mark_before(struct flop_input *in, const uint32_t *pixels);
void flop_mark_after(uint32_t *pixels);

static struct flop_input before_in;
static int pending;                       /* before_in's tick has run and is not kept yet */
static uint32_t clean[FLOP_W * FLOP_H];   /* the picture as the game drew it, under what mark.c drew */
static int drawn;
#if FLOP_TIMED
static struct flop_time next_time, before_time;   /* the tick to come's; before_in's tick's */

void flop_dev_time(const struct flop_time *t)
{
    next_time = *t;
}
#endif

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
    const char *top = flop_dev_env("FLOP_SESSIONS"), *data = flop_dev_env("XDG_DATA_HOME"),
               *home = flop_dev_env("HOME");

    if (top && *top)
        p = put(p, end, top);
    else {
        p = put(p, end, data && *data == '/' ? data : home ? home : ".");
        p = put(p, end, data && *data == '/' ? "/" GAME_ID "/sessions" : "/.local/share/" GAME_ID "/sessions");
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

int flop_dev_before(struct flop_input *in, uint32_t *pixels, uint32_t ns, uint32_t fps)
{
    (void)ns, (void)fps;
    if (drawn) {
        __builtin_memcpy(pixels, clean, sizeof clean);
        drawn = 0;
    }
    if (pending) {
#if FLOP_TIMED
        flop_keep_time(&before_time);
#endif
        flop_keep_tick(&before_in, FLOP_SIZED ? 0 : flop_fnv_picture(pixels), 0, flop_hash());
        pending = 0;
    }
    if (flop_mark_before(in, pixels))
        return 1;                         /* held: no tick */
    before_in = *in;
#if FLOP_TIMED
    before_time = next_time;
#endif
    pending = 1;
    return 0;
}

void flop_dev_after(uint32_t *pixels)
{
    __builtin_memcpy(clean, pixels, sizeof clean);
    drawn = 1;
    flop_mark_after(pixels);
}

void flop_dev_end(void)
{
    if (pending && drawn) {               /* the last tick, whose picture was shown */
#if FLOP_TIMED
        flop_keep_time(&before_time);
#endif
        flop_keep_tick(&before_in, FLOP_SIZED ? 0 : flop_fnv_picture(clean), 0, flop_hash());
    }
    flop_keep_end();
}

#if FLOP_SIZED
static uint32_t small[FLOP_W * FLOP_H], shown[FLOP_W * FLOP_H];

static void shrink(const uint32_t *px, uint32_t w, uint32_t h)
{
    for (uint32_t y = 0; y < FLOP_H; y++)
        for (uint32_t x = 0; x < FLOP_W; x++)
            small[y * FLOP_W + x] = px[(y * h + h / 2) / FLOP_H * w + (x * w + w / 2) / FLOP_W];
}

int flop_dev_before_sized(struct flop_input *in, uint32_t *pixels, uint32_t w, uint32_t h, uint32_t ns, uint32_t fps)
{
    shrink(pixels, w, h);
    return flop_dev_before(in, small, ns, fps);
}

void flop_dev_after_sized(uint32_t *pixels, uint32_t w, uint32_t h)
{
    shrink(pixels, w, h);
    __builtin_memcpy(shown, small, sizeof small);
    flop_dev_after(small);
    for (uint32_t y = 0; y < FLOP_H; y++)
        for (uint32_t x = 0; x < FLOP_W; x++)
            if (small[y * FLOP_W + x] != shown[y * FLOP_W + x])
                for (uint32_t j = y * h / FLOP_H; j < (y + 1) * h / FLOP_H; j++)
                    for (uint32_t i = x * w / FLOP_W; i < (x + 1) * w / FLOP_W; i++)
                        pixels[j * w + i] = small[y * FLOP_W + x];
}
#endif
