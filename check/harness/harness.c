/* check/harness/harness.c: the third shell, with no window, no sound device
   and no pad: a core on floplib.h run headless, ticked by scripted input,
   its pictures, sound and state hashed. A harness never ships, so it uses
   the C library freely. Build it with the game's manifest and its core's
   objects compiled for the machine (check/harness/build does):

       cc -std=c11 -O2 -include manifest.h harness.c CORE-OBJECTS -o harness

       harness [-d data] [-n ticks] [-s script | -p session] [-f t,t,...] [-o dir]
               [-w file.wav] [-q] [-b reps] [-k dir]

   -d data     the data file given to flop_load (none: the core is given
               nothing, and draws its error picture); "# data refused" is
               printed when flop_load refuses it
   -n ticks    how many ticks to run (60; with -p, the session's own)
   -s script   the input, a change a line (below); none: no input
   -p session  the input of a kept session (dev/keep.c's
               session.txt), each tick as it was played, and a timed
               game's flop_time with it (GAME_TIME); begun as it was, with
               its save and screen where it names them, and a sized game's
               picture drawn at the size it was
   -f list     ticks whose picture to write, as <dir>/frame-NNNNN.png
   -o dir      where they go (.)
   -w file     the whole run's sound as a 16-bit WAV, as a player hears
               it: at the game's gain, GAME_GAIN (base/gain.h); the sound's
               hash is the core's own
   -q          no line a tick; and a tick whose picture nothing keeps (-f,
               -k) is an unseen one (floplib.h), which the core may leave
               undrawn
   -b reps     a bench instead: the run reps times from flop_init, and a
               line a tick, "<tick> <instructions> <nanoseconds>", each the
               least over the runs; instructions are user space's, from
               perf_event_open, "-" where there is no counter
   -k dir      keep this run as a session in dir (dev/keep.c, when
               it is linked in), as a dev build keeps what a player plays

   The script: one change a line, '#' a comment, in tick order.

       <tick> <held> [<dx> <dy>]

   From <tick> on, until a later line, the core gets <held> on every tick
   and dx, dy of the mouse's motion. <held> is '-' for nothing, or names
   joined by ',': a key by its name (a to z, 0 to 9, space, enter,
   escape, tab, backspace, up, down, left, right, lshift, rshift, lctrl,
   rctrl, lalt, ralt, f1 to f12), a mouse button (lmb, rmb, mmb, mback,
   mforward), a button of pad 0 (pad, which only puts a pad in slot 0;
   pad.ds, which puts a DualSense there; pad.a, pad.b, pad.x,
   pad.y, pad.lb, pad.rb, pad.start, pad.back, pad.up, pad.down,
   pad.left, pad.right), a stick or a trigger of pad 0 at a value
   (pad.lx=V, pad.ly=V, pad.rx=V, pad.ry=V, pad.lt=V, pad.rt=V), or what
   is typed on that tick alone (type=TEXT). In TEXT, \n is Enter (10) and
   \b Backspace (8), as the shells type them; \xHH any byte, such as a
   space (\x20) or a comma (\x2c); \\ a backslash.

   A line a tick, after the tick ran:

       <tick> <picture> <sound> <state>

   each an 8-digit hex FNV-1a (kit.h): the picture over its pixels, 4
   little-endian bytes each; the sound over its samples, 2 each; the state
   flop_hash gives. Each is the same on every machine and from every
   compiler the core is held to. "# quit <tick>" when the core asked to.

   A timed game (GAME_TIME) is given flop_time before each tick: a
   session's, as it was kept; else, as a shell with no sound gives it,
   heard 0 and each change of the input since the last tick stamped at 0
   (a key, a mouse button, a pad's button), as a script has no times. */

#define _DEFAULT_SOURCE
#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../../floplib.h"
#include "kit.h"
#include "../../base/gain.h"

static uint32_t pixels[FLOP_MAX_W * FLOP_MAX_H];
static uint32_t width = FLOP_W, height = FLOP_H;       /* the picture's: a sized game's session may change it */
static int16_t audio[FLOP_SAMPLES * FLOP_CHANNELS];

struct line { uint32_t tick; struct flop_input in; int typed_once; };
struct tline { uint32_t tick; struct flop_time t; };   /* a session's flop_time, its "t" lines */
static struct tline *tlines;
static size_t ntlines;
static struct size { uint32_t tick, w, h; } *sizes;    /* a sized game's, its "size" lines, and its "bands" ones, h 0 */
static size_t nsizes, size_now;
static int undrawn;                                    /* this tick's bands were left out */
static unsigned char *kept_save;                       /* what the session began with: the save, the screen */
static size_t kept_save_size;
static uint32_t kept_screen;

static void die(const char *what, const char *arg)
{
    fprintf(stderr, "harness: %s%s%s\n", what, arg ? ": " : "", arg ? arg : "");
    exit(2);
}

/* ---- the input */

static const struct { const char *name; uint8_t hid; } KEYS[] = {
    {"space", FLOP_KEY_SPACE}, {"enter", FLOP_KEY_ENTER}, {"escape", FLOP_KEY_ESCAPE}, {"tab", FLOP_KEY_TAB},
    {"backspace", FLOP_KEY_BACKSPACE}, {"up", FLOP_KEY_UP}, {"down", FLOP_KEY_DOWN}, {"left", FLOP_KEY_LEFT},
    {"right", FLOP_KEY_RIGHT}, {"lshift", FLOP_KEY_LSHIFT}, {"rshift", FLOP_KEY_RSHIFT},
    {"lctrl", FLOP_KEY_LCTRL}, {"rctrl", FLOP_KEY_RCTRL}, {"lalt", FLOP_KEY_LALT}, {"ralt", FLOP_KEY_RALT},
};

static const struct { const char *name; uint8_t bit; } MOUSE[] = {
    {"lmb", FLOP_MOUSE_LEFT}, {"rmb", FLOP_MOUSE_RIGHT}, {"mmb", FLOP_MOUSE_MIDDLE},
    {"mback", FLOP_MOUSE_BACK}, {"mforward", FLOP_MOUSE_FORWARD},
};

static const struct { const char *name; uint16_t bit; } PAD[] = {
    {"a", FLOP_PAD_A}, {"b", FLOP_PAD_B}, {"x", FLOP_PAD_X}, {"y", FLOP_PAD_Y}, {"lb", FLOP_PAD_LB},
    {"rb", FLOP_PAD_RB}, {"start", FLOP_PAD_START}, {"back", FLOP_PAD_BACK}, {"up", FLOP_PAD_UP},
    {"down", FLOP_PAD_DOWN}, {"left", FLOP_PAD_LEFT}, {"right", FLOP_PAD_RIGHT}, {"ls", FLOP_PAD_LS},
    {"rs", FLOP_PAD_RS},
};

static void key(struct flop_input *in, unsigned k)
{
    in->keys[k >> 3 & 31] |= (uint8_t)(1u << (k & 7));
}

/* One name of a script's <held>, onto in: 0, or -1 for a name it does not know. */
static int held(struct flop_input *in, const char *w, int *once)
{
    size_t i;
    if (strlen(w) == 1 && w[0] >= 'a' && w[0] <= 'z')
        return key(in, FLOP_KEY_A + (unsigned)(w[0] - 'a')), 0;
    if (strlen(w) == 1 && w[0] >= '1' && w[0] <= '9')
        return key(in, FLOP_KEY_1 + (unsigned)(w[0] - '1')), 0;
    if (!strcmp(w, "0"))
        return key(in, FLOP_KEY_0), 0;
    if (w[0] == 'f' && w[1] >= '1' && w[1] <= '9' && atoi(w + 1) >= 1 && atoi(w + 1) <= 12)
        return key(in, FLOP_KEY_F(atoi(w + 1))), 0;
    for (i = 0; i < sizeof KEYS / sizeof *KEYS; i++)
        if (!strcmp(w, KEYS[i].name))
            return key(in, KEYS[i].hid), 0;
    for (i = 0; i < sizeof MOUSE / sizeof *MOUSE; i++)
        if (!strcmp(w, MOUSE[i].name))
            return in->mouse |= MOUSE[i].bit, 0;
    if (!strncmp(w, "type=", 5)) {
        size_t n = 0;
        for (w += 5; *w; w++) {
            unsigned c = (uint8_t)*w, x;
            if (c == '\\') {
                w++;
                if (*w == 'n') c = 10;
                else if (*w == 'b') c = 8;
                else if (*w == '\\') c = '\\';
                else if (*w == 'x' && isxdigit((uint8_t)w[1]) && isxdigit((uint8_t)w[2]) && sscanf(w + 1, "%2x", &x) == 1)
                    c = x, w += 2;
                else
                    return -1;
            }
            if (n == FLOP_TYPED)
                return -1;
            in->typed[n++] = (char)c;
        }
        in->ntyped = (uint8_t)n;
        *once = 1;
        return 0;
    }
    if (!strncmp(w, "pad", 3)) {
        struct flop_pad *p = &in->pad[0];
        in->pads |= 1;
        p->kind = p->kind ? p->kind : FLOP_KIND_GENERIC;
        if (!w[3])
            return 0;
        if (w[3] != '.')
            return -1;
        w += 4;
        if (!strcmp(w, "ds"))
            return p->kind = FLOP_KIND_DUALSENSE, 0;
        for (i = 0; i < sizeof PAD / sizeof *PAD; i++)
            if (!strcmp(w, PAD[i].name))
                return p->buttons |= PAD[i].bit, 0;
        if (w[0] && w[1] && w[2] == '=') {
            long v = strtol(w + 3, 0, 10);
            if (!strncmp(w, "lx", 2)) p->lx = (int16_t)v;
            else if (!strncmp(w, "ly", 2)) p->ly = (int16_t)v;
            else if (!strncmp(w, "rx", 2)) p->rx = (int16_t)v;
            else if (!strncmp(w, "ry", 2)) p->ry = (int16_t)v;
            else if (!strncmp(w, "lt", 2)) p->lt = (uint8_t)v;
            else if (!strncmp(w, "rt", 2)) p->rt = (uint8_t)v;
            else return -1;
            return 0;
        }
    }
    return -1;
}

static struct line *read_script(const char *path, size_t *count)
{
    FILE *f = fopen(path, "r");
    struct line *lines = 0;
    size_t n = 0, cap = 0;
    char buf[1024];

    if (!f)
        die("cannot read the script", path);
    while (fgets(buf, sizeof buf, f)) {
        char *hash = strchr(buf, '#'), heldw[512], *w, *save;
        long tick, dx = 0, dy = 0;
        int k;
        struct line l;
        if (hash)
            *hash = 0;
        k = sscanf(buf, "%ld %511s %ld %ld", &tick, heldw, &dx, &dy);
        if (k <= 0)
            continue;
        if (k < 2 || tick < 0 || (n && (uint32_t)tick < lines[n - 1].tick))
            die("a script line is not <tick> <held> [<dx> <dy>] in tick order", buf);
        memset(&l, 0, sizeof l);
        l.tick = (uint32_t)tick;
        l.in.dx = (int32_t)dx;
        l.in.dy = (int32_t)dy;
        if (strcmp(heldw, "-"))
            for (w = strtok_r(heldw, ",", &save); w; w = strtok_r(0, ",", &save))
                if (held(&l.in, w, &l.typed_once))
                    die("a name the script's input does not know", w);
        if (n == cap && !(lines = realloc(lines, (cap = cap * 2 + 16) * sizeof *lines)))
            die("out of memory", 0);
        lines[n++] = l;
    }
    fclose(f);
    *count = n;
    return lines;
}

/* The save a session began with, a file beside it. */
static void read_save(const char *session, const char *name)
{
    char path[4096];
    const char *slash = strrchr(session, '/');
    snprintf(path, sizeof path, "%.*s%s", slash ? (int)(slash - session + 1) : 0, session, name);
    if (!(kept_save = flop_slurp(path, &kept_save_size)))
        die("cannot read the session's save", path);
}

/* A kept session's frames (dev/keep.c's format): a line each
   "<tick> <456 hex digits>" of the input from that tick on. Unlike a
   script's type=, typed text holds too: identical ticks share a line. */
static struct line *read_session(const char *path, size_t *count, uint32_t *ticks)
{
    FILE *f = fopen(path, "r");
    struct line *lines = 0;
    size_t n = 0, cap = 0;
    char buf[1024];

    if (!f)
        die("cannot read the session", path);
    *ticks = 0;
    if (!fgets(buf, sizeof buf, f) || strncmp(buf, "flop-session 1", 14))
        die("not a session of floplib's", path);
    while (fgets(buf, sizeof buf, f)) {
        unsigned long tick;
        char hex[1000];          /* the longer of an input's hex and a time's */
        _Static_assert(2 * sizeof(struct flop_input) < 990 && 2 * sizeof(struct flop_time) < 990, "a line's hex fits");
        struct line l;
        unsigned long w, h;
        char name[256];
        if (sscanf(buf, "end %lu", &tick) == 1) {
            *ticks = (uint32_t)tick;
            continue;
        }
        if (sscanf(buf, "save %255s", name) == 1) {
            read_save(path, name);
            continue;
        }
        if (sscanf(buf, "screen %lu", &w) == 1) {
            kept_screen = (uint32_t)w;
            continue;
        }
        int sized = sscanf(buf, "size %lu %lu %lu", &tick, &w, &h) == 3;
        if (sized || sscanf(buf, "bands %lu %lu", &tick, &w) == 2) {
            if (sized && (w < 16 || h < 16 || w > FLOP_MAX_W || h > FLOP_MAX_H || (!FLOP_SIZED && (w != FLOP_W || h != FLOP_H))))
                die("a picture's size the game does not draw at", path);
            if (!(nsizes & (nsizes + 1)) && !(sizes = realloc(sizes, (2 * nsizes + 1) * sizeof *sizes)))
                die("out of memory", 0);
            sizes[nsizes++] = (struct size){ (uint32_t)tick, (uint32_t)w, sized ? (uint32_t)h : 0 };
            continue;
        }
        if (sscanf(buf, "t %lu %990s", &tick, hex) == 2) {   /* a timed game's flop_time */
            struct tline tl;
            size_t nb = strlen(hex) / 2;
            memset(&tl, 0, sizeof tl);
            tl.tick = (uint32_t)tick;
            if (strlen(hex) % 2 || nb < 8 || nb > sizeof tl.t)
                die("a damaged time in the session", path);
            for (size_t i = 0; i < nb; i++) {
                unsigned b;
                if (sscanf(hex + 2 * i, "%2x", &b) != 1)
                    die("a damaged time in the session", path);
                ((unsigned char *)&tl.t)[i] = (unsigned char)b;
            }
            if (nb != 8 + 8 * (size_t)(tl.t.n < FLOP_STAMPS ? tl.t.n : FLOP_STAMPS))
                die("a damaged time in the session", path);
            if (!(ntlines & (ntlines + 1)) && !(tlines = realloc(tlines, (2 * ntlines + 1) * sizeof *tlines)))
                die("out of memory", 0);
            tlines[ntlines++] = tl;
            continue;
        }
        if (sscanf(buf, "%lu %990s", &tick, hex) != 2 || strlen(hex) != 2 * sizeof(struct flop_input))
            continue;          /* a header line: game, from, made */
        memset(&l, 0, sizeof l);
        l.tick = (uint32_t)tick;
        for (size_t i = 0; i < sizeof l.in; i++) {
            unsigned b;
            if (sscanf(hex + 2 * i, "%2x", &b) != 1)
                die("a damaged frame in the session", path);
            ((unsigned char *)&l.in)[i] = (unsigned char)b;
        }
        if (n == cap && !(lines = realloc(lines, (cap = cap * 2 + 16) * sizeof *lines)))
            die("out of memory", 0);
        lines[n++] = l;
    }
    fclose(f);
    *count = n;
    return lines;
}

/* The input of tick t, from lines in tick order; *at walks along them. */
static struct flop_input input_at(const struct line *lines, size_t nlines, size_t *at, uint32_t t)
{
    struct flop_input in;
    while (*at + 1 < nlines && lines[*at + 1].tick <= t)
        (*at)++;
    if (!nlines || lines[*at].tick > t) {
        memset(&in, 0, sizeof in);
        return in;
    }
    in = lines[*at].in;
    if (lines[*at].typed_once && lines[*at].tick != t) {
        in.ntyped = 0;
        memset(in.typed, 0, sizeof in.typed);
    }
    return in;
}

#if FLOP_TIMED
/* Tick t's flop_time: the session's, kept; else each change from last
   (the tick before's input) to in, stamped at 0. *at walks along the
   session's lines. */
static void stamp(struct flop_time *tm, unsigned kind, unsigned code, unsigned down)
{
    if (tm->n < FLOP_STAMPS)
        tm->s[tm->n++] = (struct flop_stamp){ (uint8_t)kind, (uint8_t)down, (uint16_t)code, 0 };
    else if (tm->lost < 255)
        tm->lost++;
}

static struct flop_time time_at(size_t *at, uint32_t t, const struct flop_input *last, const struct flop_input *in)
{
    struct flop_time tm;
    memset(&tm, 0, sizeof tm);
    if (ntlines) {
        while (*at + 1 < ntlines && tlines[*at + 1].tick <= t)
            (*at)++;
        if (tlines[*at].tick == t)
            return tlines[*at].t;
        if (tlines[*at].tick < t)
            tm.heard = tlines[*at].t.heard, tm.known = tlines[*at].t.known;
        return tm;
    }
    for (unsigned k = 0; k < 256; k++)
        if ((last->keys[k >> 3] ^ in->keys[k >> 3]) >> (k & 7) & 1)
            stamp(&tm, FLOP_STAMP_KEY, k, in->keys[k >> 3] >> (k & 7) & 1);
    for (size_t i = 0; i < sizeof MOUSE / sizeof *MOUSE; i++) {
        unsigned b = MOUSE[i].bit;
        if ((last->mouse ^ in->mouse) & b)
            stamp(&tm, FLOP_STAMP_MOUSE, b, !!(in->mouse & b));
    }
    for (unsigned p = 0; p < FLOP_PADS; p++) {
        unsigned was = last->pads >> p & 1 ? last->pad[p].buttons : 0, now = in->pads >> p & 1 ? in->pad[p].buttons : 0;
        for (unsigned b = 1; b < 0x10000; b <<= 1)
            if ((was ^ now) & b)
                stamp(&tm, FLOP_STAMP_PAD + p, b, !!(now & b));
    }
    return tm;
}
#endif

/* ---- what a dev build's shell gives the game's dev tools (floplib.h's
   end), so a session keeper linked in keeps here as it keeps there */

static const unsigned char *data_bytes;
static uint32_t data_size;
static const char *data_path;

const char *flop_dev_env(const char *name) { return getenv(name); }

const char *flop_dev_exe(void)
{
    static char dir[4096];
    ssize_t n = readlink("/proc/self/exe", dir, sizeof dir - 2);
    if (n <= 0)
        return "./";
    dir[n] = 0;
    char *slash = strrchr(dir, '/');
    if (slash)
        slash[1] = 0;
    return dir;
}

uint32_t flop_dev_read(const char *path, void *p, uint32_t cap)
{
    FILE *f = fopen(path, "rb");
    size_t n;
    if (!f)
        return 0;
    n = fread(p, 1, cap, f);
    fclose(f);
    return (uint32_t)n;
}

static void make_dirs(char *path)
{
    for (char *s = path + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            mkdir(path, 0777);
            *s = '/';
        }
}

int flop_dev_write(const char *path, const void *p, uint32_t n, int append)
{
    char dirs[4096];
    FILE *f;
    snprintf(dirs, sizeof dirs, "%s", path);
    make_dirs(dirs);
    if (!(f = fopen(path, append ? "ab" : "wb")))
        return -1;
    if (n && fwrite(p, 1, n, f) != n) {
        fclose(f);
        return -1;
    }
    return fclose(f) ? -1 : 0;
}

uint64_t flop_dev_wall(void) { return (uint64_t)time(0); }
uint32_t flop_dev_pid(void) { return (uint32_t)getpid(); }
const void *flop_dev_data(uint32_t *size) { *size = data_size; return data_bytes; }

void flop_dev_reload(void)
{
    size_t n;
    unsigned char *p;
    if (data_path && (p = flop_slurp(data_path, &n))) {
        free((void *)data_bytes);
        data_bytes = p, data_size = (uint32_t)n;
        flop_load(p, (uint32_t)n);
    }
}

/* A session keeper, when one is linked in (dev/keep.c): weak, so
   a harness without one runs as it is. */
void flop_keep_begin(const char *dir) __attribute__((weak));
void flop_keep_tick(const struct flop_input *in, uint32_t picture, uint32_t sound, uint32_t state)
    __attribute__((weak));
void flop_keep_end(void) __attribute__((weak));
void flop_keep_time(const struct flop_time *t) __attribute__((weak));

/* ---- a run */

/* A core may define neither: a check's small one. */
int flop_keep(const void *file, uint32_t size) __attribute__((weak));
void flop_screen(uint32_t most) __attribute__((weak));

/* The game from its start, or as the session given began: its save kept,
   its screen told. */
static void begin(void)
{
    if (kept_save && flop_keep)
        flop_keep(kept_save, (uint32_t)kept_save_size);
    if (kept_screen && flop_screen)
        flop_screen(kept_screen);
    size_now = 0, undrawn = 0, width = FLOP_W, height = FLOP_H;
    flop_init();
}

static uint32_t picture_hash(void)
{
    uint32_t h = FLOP_FNV;
    for (uint32_t i = 0; i < width * height; i++)
        h = flop_fnv(h, pixels[i], 4);
    return h;
}

/* A tick and its picture. A sized game draws at its least size, GAME_W by
   GAME_H, or at its session's, its bands one after another on this thread,
   so its pictures hash as any game's do: the bands of one tick draw the
   same pixels in any order, on any thread. */
static int tick(const struct flop_input *in, const struct flop_time *tm, uint32_t t)
{
    for (; size_now < nsizes && sizes[size_now].tick <= t; size_now++)
        if (sizes[size_now].h)
            width = sizes[size_now].w, height = sizes[size_now].h;
        else
            undrawn = !sizes[size_now].w;
#if FLOP_TIMED
    flop_time(tm);
#else
    (void)tm;
#endif
#if FLOP_SIZED
    flop_size(width, height);
    int quit = flop_tick(in, pixels, audio);
    for (uint32_t s = 0; s < FLOP_STAGES && !undrawn && !in->unseen; s++)
        for (uint32_t b = 0; b < FLOP_BANDS(height); b++)
            flop_band(pixels, b, s);
    return quit;
#else
    return flop_tick(in, pixels, audio);
#endif
}
static uint32_t sound_hash(void) { return flop_fnv_sound(audio); }

static void load(const char *path)
{
    size_t n;
    unsigned char *p;
    if (!path) {
        if (flop_load("", 0))
            puts("# data refused");
        return;
    }
    if (!(p = flop_slurp(path, &n)))
        die("cannot read the data file", path);
    data_bytes = p, data_size = (uint32_t)n, data_path = path;
    if (flop_load(p, (uint32_t)n))
        puts("# data refused");
}

static int listed(const char *list, uint32_t t)
{
    const char *s = list;
    while (s && *s) {
        if (strtoul(s, 0, 10) == t)
            return 1;
        s = strchr(s, ',');
        s = s ? s + 1 : 0;
    }
    return 0;
}

static void bench(const struct line *lines, size_t nlines, long ticks, long reps)
{
    uint64_t *ins = malloc((size_t)ticks * sizeof *ins), *ns = malloc((size_t)ticks * sizeof *ns);
    int fd = flop_counter_open();
    if (!ins || !ns)
        die("out of memory", 0);
    for (long t = 0; t < ticks; t++)
        ins[t] = ns[t] = ~(uint64_t)0;
    for (long r = 0; r < reps; r++) {
        size_t at = 0, tat = 0;
        struct flop_input last;
        struct flop_time tm;
        memset(&last, 0, sizeof last);
        memset(&tm, 0, sizeof tm);
        (void)tat;
        begin();
        for (long t = 0; t < ticks; t++) {
            struct flop_input in = input_at(lines, nlines, &at, (uint32_t)t);
#if FLOP_TIMED
            tm = time_at(&tat, (uint32_t)t, &last, &in);
#endif
            last = in;
            uint64_t i0 = flop_instructions(fd), n0 = flop_nanos();
            tick(&in, &tm, (uint32_t)t);
            uint64_t n1 = flop_nanos(), i1 = flop_instructions(fd);
            if (i1 - i0 < ins[t]) ins[t] = i1 - i0;
            if (n1 - n0 < ns[t]) ns[t] = n1 - n0;
        }
    }
    for (long t = 0; t < ticks; t++)
        if (fd >= 0)
            printf("%ld %llu %llu\n", t, (unsigned long long)ins[t], (unsigned long long)ns[t]);
        else
            printf("%ld - %llu\n", t, (unsigned long long)ns[t]);
}

int main(int argc, char **argv)
{
    const char *data = 0, *script = 0, *session = 0, *frames = 0, *dir = ".", *wav = 0, *keep = 0;
    long ticks = -1, reps = 0;
    int quiet = 0, opt;
    struct line *lines = 0;
    size_t nlines = 0, at = 0, tat = 0;
    struct flop_input last;
    struct flop_time tm;
    uint32_t kept_ticks = 0;
    FILE *w = 0;

    while ((opt = getopt(argc, argv, "d:n:s:p:f:o:w:qb:k:")) != -1)
        switch (opt) {
        case 'd': data = optarg; break;
        case 'n': ticks = atol(optarg); break;
        case 's': script = optarg; break;
        case 'p': session = optarg; break;
        case 'f': frames = optarg; break;
        case 'o': dir = optarg; break;
        case 'w': wav = optarg; break;
        case 'q': quiet = 1; break;
        case 'b': reps = atol(optarg); break;
        case 'k': keep = optarg; break;
        default:
            fprintf(stderr, "usage: harness [-d data] [-n ticks] [-s script | -p session] [-f t,t,...] [-o dir] "
                            "[-w file.wav] [-q] [-b reps] [-k dir]\n");
            return 2;
        }
    if (script && session)
        die("a script or a session, not both", 0);
    if (script)
        lines = read_script(script, &nlines);
    if (session)
        lines = read_session(session, &nlines, &kept_ticks);
    if (ticks < 0)
        ticks = session && kept_ticks ? (long)kept_ticks : 60;
    load(data);
    if (reps > 0) {
        bench(lines, nlines, ticks, reps);
        return 0;
    }
    if (keep && !flop_keep_begin)
        die("-k needs a session keeper linked in (dev/keep.c)", 0);
    if (wav) {
        if (!(w = fopen(wav, "wb")))
            die("cannot write", wav);
        flop_wav_header(w, (uint32_t)(ticks * FLOP_SAMPLES), FLOP_RATE, FLOP_CHANNELS);
    }
    begin();
    if (keep)
        flop_keep_begin(keep);
    memset(&last, 0, sizeof last);
    memset(&tm, 0, sizeof tm);
    (void)tat;
    for (long t = 0; t < ticks; t++) {
        struct flop_input in = input_at(lines, nlines, &at, (uint32_t)t);
#if FLOP_TIMED
        tm = time_at(&tat, (uint32_t)t, &last, &in);
#endif
        last = in;
        int drawn = !quiet || keep || (frames && listed(frames, (uint32_t)t));
        in.unseen = !drawn;
        int quit = tick(&in, &tm, (uint32_t)t);
        uint32_t ph = drawn ? picture_hash() : 0, sh = sound_hash(), st = flop_hash();
        if (keep && flop_keep_time && FLOP_TIMED)
            flop_keep_time(&tm);
        if (keep)
            flop_keep_tick(&in, ph, sh, st);
        if (!quiet)
            printf("%ld %08x %08x %08x\n", t, ph, sh, st);
        if (frames && listed(frames, (uint32_t)t)) {
            char path[4096];
            snprintf(path, sizeof path, "%s/frame-%05ld.png", dir, t);
            if (flop_png(path, pixels, (int)width, (int)height))
                die("cannot write", path);
        }
        if (w) {                  /* as a player hears it: at the game's gain */
            int16_t heard[sizeof audio / sizeof *audio];
            memcpy(heard, audio, sizeof heard);
            flop_gain(heard);
            for (size_t i = 0; i < sizeof heard / sizeof *heard; i++) {
                fputc(heard[i] & 0xff, w);
                fputc(heard[i] >> 8 & 0xff, w);
            }
        }
        if (quit) {
            printf("# quit %ld\n", t);
            break;
        }
    }
    if (keep)
        flop_keep_end();
    if (w && fclose(w))
        die("cannot write", wav);
    return 0;
}
