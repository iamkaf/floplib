/* dev/keep.c: a session kept as it is played, by its inputs, so it can be
   played again, headless, on any tree (check/harness/harness.c -p) and
   compared tick by tick (check/replay/replay).

   Freestanding, as a core is: it writes through the dev build's shell
   (floplib.h's flop_dev_write), and a harness gives it the same (harness
   -k DIR). A game's dev tools call it, or dev.c does for a game with
   none:

       flop_keep_begin(dir)   a new session in dir (made as needed)
       flop_keep_time(t)      a timed game's (GAME_TIME), before its
                              tick's flop_keep_tick: what flop_time was given
       flop_keep_tick(in, picture, sound, state)
                              each tick: the input it was given, and the
                              hashes after it (fnv.h's; 0 for one not known)
       flop_keep_end()        as the program ends
       flop_keep_dir()        the session's directory, or 0 when none is kept
       flop_keep_ticks()      the ticks kept so far

   dir/session.txt, text:

       flop-session 1
       game GAME_ID
       <tick> <the input, struct flop_input as 456 hex digits, byte by byte>
       ...                    (a line only where the input differs from the
                               tick before's: it holds until the next line)
       t <tick> <struct flop_time's first 8 + 8 n bytes, as hex>
                              (a timed game's: a line where the tick has
                               stamps or a heard or known not the last
                               line's; a tick without one was given the last
                               line's heard and known, and no stamps)
       end <ticks>            (once the session has ended whole)

   A shell that begins a game otherwise than a dev build's does, which
   reads no save, says how before the first tick, and a harness begins it so:

       save <file>            the save given to flop_keep, beside session.txt
       screen <most>          what flop_screen was told
       size <tick> <w> <h>    the picture's size from that tick on (a sized
                              game's, GAME_MAX_W; also among the ticks)
       bands <tick> <0 or 1>  whether its ticks from that one on were drawn
                              (also among the ticks): a page behind its clock
                              leaves out all but the last's, and what a
                              picture keeps from the one before shows it

   dir/hashes.bin: each tick's picture, sound and state, 12 bytes,
   little-endian. A session lost to a crash keeps what was written up to
   its last whole second. */

#include <stdint.h>
#include "../floplib.h"

#ifndef GAME_ID
#define GAME_ID "floplib"
#endif

#define KEEP_EVERY 60          /* ticks between writes */

static char where[512];
static unsigned char text[KEEP_EVERY * (2 * sizeof(struct flop_input) + 2 * sizeof(struct flop_time) + 32) + 64];
static unsigned char hashes[KEEP_EVERY * 12];
static uint32_t ntext, nhashes, ticks, keeping;
static struct flop_input last;
static struct flop_time time;  /* the tick's, from flop_keep_time */
static int32_t heard;           /* the last t line's */
static uint8_t known, timed;

static uint32_t len(const char *s)
{
    uint32_t n = 0;
    while (s[n])
        n++;
    return n;
}

static void put(const char *s)
{
    uint32_t n = len(s);
    for (uint32_t i = 0; i < n && ntext < sizeof text; i++)
        text[ntext++] = (unsigned char)s[i];
}

static void put_number(uint32_t v)
{
    char d[12];
    int n = 0;
    do
        d[n++] = (char)('0' + v % 10);
    while ((v /= 10));
    while (n)
        text[ntext++] = (unsigned char)d[--n];
}

static const char *path(const char *name)
{
    static char p[600];
    uint32_t n = 0, i;
    for (i = 0; where[i] && n < sizeof p - 2; i++)
        p[n++] = where[i];
    p[n++] = '/';
    for (i = 0; name[i] && n < sizeof p - 1; i++)
        p[n++] = name[i];
    p[n] = 0;
    return p;
}

static void flush(void)
{
    if (ntext)
        flop_dev_write(path("session.txt"), text, ntext, 1);
    if (nhashes)
        flop_dev_write(path("hashes.bin"), hashes, nhashes, 1);
    ntext = nhashes = 0;
}

void flop_keep_begin(const char *dir)
{
    uint32_t i;
    for (i = 0; dir[i] && i < sizeof where - 1; i++)
        where[i] = dir[i];
    where[i] = 0;
    ticks = ntext = nhashes = 0;
    for (i = 0; i < sizeof last; i++)
        ((unsigned char *)&last)[i] = 0xff;      /* so tick 0 always has its line */
    /* Kept only where it can be written: else flop_keep_dir says none. */
    keeping = !flop_dev_write(path("session.txt"), "", 0, 0) && !flop_dev_write(path("hashes.bin"), "", 0, 0);
    heard = known = timed = 0;
    put("flop-session 1\ngame " GAME_ID "\n");
}

void flop_keep_time(const struct flop_time *t)
{
    time = *t;
    timed = 1;
}

void flop_keep_tick(const struct flop_input *in, uint32_t picture, uint32_t sound, uint32_t state)
{
    static const char hex[] = "0123456789abcdef";
    const unsigned char *a = (const unsigned char *)in, *b = (const unsigned char *)&last;
    uint32_t i, same = 1, h[3] = { picture, sound, state };

    if (!keeping)
        return;
    for (i = 0; i < sizeof *in; i++)
        same &= a[i] == b[i];
    if (timed && (time.n || time.lost || time.heard != heard || time.known != known || !ticks)) {
        const unsigned char *t = (const unsigned char *)&time;
        uint32_t n = 8 + 8 * (time.n < FLOP_STAMPS ? time.n : FLOP_STAMPS);
        put("t ");
        put_number(ticks);
        put(" ");
        for (i = 0; i < n; i++) {
            text[ntext++] = (unsigned char)hex[t[i] >> 4];
            text[ntext++] = (unsigned char)hex[t[i] & 15];
        }
        put("\n");
        heard = time.heard, known = time.known;
    }
    timed = 0;
    if (!same) {
        put_number(ticks);
        put(" ");
        for (i = 0; i < sizeof *in; i++) {
            text[ntext++] = (unsigned char)hex[a[i] >> 4];
            text[ntext++] = (unsigned char)hex[a[i] & 15];
        }
        put("\n");
        last = *in;
    }
    for (i = 0; i < 12; i++)
        hashes[nhashes++] = (unsigned char)(h[i / 4] >> (8 * (i % 4)));
    if (++ticks % KEEP_EVERY == 0)
        flush();
}

const char *flop_keep_dir(void)
{
    return keeping ? where : 0;
}

uint32_t flop_keep_ticks(void)
{
    return ticks;
}

void flop_keep_end(void)
{
    if (!keeping)
        return;
    put("end ");
    put_number(ticks);
    put("\n");
    flush();
    keeping = 0;
}
