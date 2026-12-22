/* main.c: the Linux shell. A static x86-64 executable with no C library:
   raw system calls, the X11 protocol by hand for the window and the input,
   and the PulseAudio native protocol by hand for the sound, and for a
   DualSense's haptics over USB (hap.c).

   The window: the core's picture goes up as one PutImage into a pixmap of
   its size; RENDER scales it to the window, so a frame costs 900 KB on the
   socket whatever the window size. A request that long needs BIG-REQUESTS.
   The picture fills the window as far as its shape lets it: at a whole
   scale, by a nearest-neighbour transform; between two, first to the whole
   scale above by nearest neighbour, into a pixmap of that size, then down
   to the window's by a bilinear one, so that every picture pixel stays a
   sharp square and only the seams between them are blended, less than a
   window pixel wide. The margins
   around it are filled black whenever the window changes size or shows
   again: under Xwayland its own background is not painted for us.

   The screen: the window opens on the monitor the pointer is on
   (XINERAMA), fullscreen as the window manager does it (_NET_WM_STATE),
   or as a window of the size the core asks for (floplib.h's flop_want),
   centred; Alt+Enter and F11 switch (../base/screen.h). Around the picture is the window's
   own black.

   The mouse: where the core turns the view by it, the pointer is grabbed,
   confined to the window, and hidden with XFixes; motion is read as the
   change in pointer position, and the pointer is warped back to the
   window's centre after it moves. Under Xwayland a hidden cursor plus a
   confining grab makes the server lock the Wayland pointer and feed
   relative motion. Fullscreen it is grabbed at once; in a window, after
   a click in it, or when the core's pointer gives way to the view with
   the pointer over the window. Where the core wants its own pointer, the
   grab goes and the window's cursor is the core's arrow (flop_pointer), at
   the picture's scale, as a RENDER cursor: the server and the compositor
   move it with the mouse, as fast as the desktop's, and the core, told
   (FLOP_MOUSE_SHOWN), draws none; where the pointer is still goes to the core.
   Where the core turns the view, or a pad is in hand (../base/pointer.h),
   the cursor is a blank one. Losing focus, or being unmapped, ungrabs, and the
   game waits: no tick and no sound until it is in front again.

   The end: the window closed (WM_DELETE_WINDOW), the X server gone, or
   the program asked to end (SIGTERM, SIGHUP, SIGINT: a logout, a
   shutdown, Ctrl+C) quits as the game's menu does, saving if at rest.

   The keyboard: each key by its place (X's keycode, which is evdev's
   number and 8), as floplib.h's HID usage (../base/keys.h); what it types
   by the layout's keysyms, as Windows-1252.

   The sound: one playback stream, s16le at FLOP_RATE, FLOP_CHANNELS of them,
   written once a tick. The tick clock is the system clock, nudged by how far the stream's
   fill is from its target so that the sound card's clock cannot drift the
   buffer into gaps or delay. With no sound server, the game runs silent.
   Sound never waits: a server that has not answered within two seconds is
   given up, a tick that does not fit the socket is dropped, and a backlog
   after the output stalled is flushed. */

/* The game's manifest.h comes first, by the build's -include: its names,
   its data's and its save's, and its picture's and sound's sizes. */
#include "../floplib.h"
#include "../base/keys.h"
#include "../base/gain.h"
#include "../base/pointer.h"
#include "../base/screen.h"
#if FLOP_TIMED
#include "../base/clock.h"
#endif

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long u64;
typedef long i64;

/* ---- system calls ---- */

/* Up to three arguments, which is all but sendto and recvfrom need: in
   clock_nanosleep with TIMER_ABSTIME the fourth is never read. */
static i64 sc(i64 n, i64 a, i64 b, i64 c)
{
    __asm__ volatile("syscall" : "+a"(n) : "D"(a), "S"(b), "d"(c) : "rcx", "r11", "memory");
    return n;
}

/* sendto and recvfrom: flags, and no address. */
static i64 io(i64 n, i64 fd, const void *p, i64 len, i64 flags)
{
    register i64 r10 __asm__("r10") = flags, r8 __asm__("r8") = 0;
    __asm__ volatile("syscall" : "+a"(n) : "D"(fd), "S"(p), "d"(len), "r"(r10), "r"(r8)
                     : "rcx", "r11", "memory");
    return n;
}

#define SYS_read 0
#define SYS_open 2
#define SYS_close 3
#define SYS_lseek 8
#define SYS_mmap 9
#define SYS_poll 7
#define SYS_readlink 89
#define SYS_uname 63
#define SYS_socket 41
#define SYS_connect 42
#define SYS_sendto 44
#define SYS_recvfrom 45
#define SYS_exit 231
#define SYS_clock_gettime 228
#define SYS_clock_nanosleep 230

#define DONTWAIT 0x40
#define NOSIGNAL 0x4000

/* GCC's -Oz inlines the small helpers marked this into run(), which costs
   bytes; measured. */
#define NOINLINE __attribute__((noinline))

#if FLOP_TIMED
static void pad_stamp(int pad, unsigned bit, int down, i64 t);   /* the song clock's, below */
static u64 now(void);
#endif
#include "pad.c"                  /* the gamepads, by evdev */

static int savefailed;
static void warn_save(void);
static void keep(int quitting);   /* the save, below */
#ifdef FLOP_DEV
static int started;               /* flop_dev_begin has been called */
NOINLINE static void quit(int code)
{
    keep(1);
    pad_lost();                   /* a DualSense still, which closing its node would not do */
    if (savefailed) warn_save(), code = 1;
    if (started) started = 0, flop_dev_end();   /* what the tools keep, written out */
    sc(SYS_exit, code, 0, 0);
    for (;;) {}
}
#else
NOINLINE static void quit(int code) { keep(1); pad_lost(); if (savefailed) warn_save(), code = 1; sc(SYS_exit, code, 0, 0); for (;;) {} }
#endif

/* Asked to end from outside: SIGTERM, as a logout or a shutdown sends to
   every program of the session before it kills what is left, SIGHUP, as
   the terminal or the session goes, and SIGINT, Ctrl+C in a terminal. The
   game quits at its next tick as from its menu, saving if at rest, where
   before it died with nothing saved. */
static volatile int asked;
static void ask_end(int s) { (void)s; asked = 1; }
void flop_restore(void);           /* the kernel returns from ask_end through it: rt_sigreturn */
__asm__(".pushsection .text.flop_restore,\"ax\"\nflop_restore:\nmov $15, %eax\nsyscall\n.popsection");

static void die(void)
{
    static const char m[] = GAME_ID ": no usable X server\n";
    sc(1, 2, (i64)m, sizeof m - 1);
    quit(1);
}

static char **env;

static char *env_get(const char *k)
{
    for (char **e = env; *e; e++) {
        char *v = *e;
        const char *p = k;
        while (*p && *p == *v) p++, v++;
        if (!*p && *v == '=') return v + 1;
    }
    return 0;
}

static char *cat(char *d, const char *s)
{
    while ((*d = *s++)) d++;
    return d;
}

/* Return the terminating nul, or null if the two parts do not fit. */
static char *path_join(char *out, int cap, const char *a, const char *b)
{
    int n = 0;
    while (*a && n < cap) out[n++] = *a++;
    while (*b && n < cap) out[n++] = *b++;
    if (n == cap) { *out = 0; return 0; }
    out[n] = 0;
    return out + n;
}

/* The one path buffer, inside the address that dial connects to. */
static struct { u16 family; char path[108]; } sa;

/* sa.path = a then b, or 0 when that does not fit. */
static char *join(const char *a, const char *b)
{
    char *d = sa.path, *e = d + sizeof sa.path;
    while (*a) {
        *d++ = *a++;
        if (d == e) return 0;
    }
    while ((*d = *b++))
        if (++d == e) return 0;
    return sa.path;
}

/* Connect a stream socket to sa.path, given join's result; -1 on failure.
   A path that begins '@' is an abstract name: the '@' a zero, its length
   without one at the end. flags may add NONBLOCK, under which a Unix
   socket's connect fails at once rather than wait for room in the
   server's queue. */
#define NONBLOCK 0x800
NOINLINE static int dial(const char *joined, int flags)
{
    int fd = sc(SYS_socket, 1, 1 | 0x80000 /* CLOEXEC */ | flags, 0), n = 1;
    sa.family = 1;                /* AF_UNIX */
    if (joined) {
        while (joined[n]) n++;
        if (*joined == '@') sa.path[0] = 0;
        else n++;
    }
    if (!joined || sc(SYS_connect, fd, (i64)&sa, 2 + n) < 0) {
        if (fd >= 0) sc(SYS_close, fd, 0, 0);
        return -1;
    }
    return fd;
}

/* Read a whole small file into buf; returns the byte count, or <= 0. A null
   path fails to open. */
NOINLINE static int slurp(const char *path, void *buf, int cap)
{
    int fd = sc(SYS_open, (i64)path, 0, 0), n = 0, r;
    if (fd < 0) return 0;
    while (n < cap && (r = sc(SYS_read, fd, (i64)buf + n, cap - n)) > 0) n += r;
    sc(SYS_close, fd, 0, 0);
    return n;
}

/* n bytes of zeros, read and write, private, anonymous; 0 if none. */
static i64 anon(i64 n)
{
    register i64 r10 __asm__("r10") = 0x22, r8 __asm__("r8") = -1, r9 __asm__("r9") = 0;
    i64 p = SYS_mmap;
    __asm__ volatile("syscall" : "+a"(p) : "D"(0), "S"(n), "d"(3), "r"(r10), "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return (u64)p > (u64)-4096 ? 0 : p;
}

#ifdef FLOP_IMAGE
/* The core's image (../base/image.c, in the core's place): its memory,
   its code made read and execute only, and the end when the data file has
   no core to give. */
void *flop_core_alloc(u32 n) { return (void *)anon(n); }
int flop_core_protect(void *p, u32 n) { return (int)sc(10 /* mprotect */, (i64)p, n, 5 /* read, execute */); }
__attribute__((noreturn)) void flop_nocore(void)
{
    static const char m[] = GAME_ID ": " GAME_DATA ", beside " GAME_LINUX ", is missing or damaged,"
                            " or the system will not run the game's code from it\n";
    sc(1, 2, (i64)m, sizeof m - 1);
    sc(SYS_exit, 1, 0, 0);
    for (;;) {}
}
#endif

NOINLINE static int put(int fd, const void *p, int n)
{
    while (n > 0) {
        i64 r = io(SYS_sendto, fd, p, n, NOSIGNAL);
        if (r <= 0) return -1;
        p = (const u8 *)p + r;
        n -= r;
    }
    return 0;
}

NOINLINE static u64 now(void)
{
    i64 t[2];
    sc(SYS_clock_gettime, 1, (i64)t, 0);
    return t[0] * 1000000000ul + t[1];
}

static u32 be(u32 x) { return __builtin_bswap32(x); }

/* ---- the song clock (../base/clock.h), for a timed game (GAME_TIME) ---- */

#if FLOP_TIMED
static struct flop_clock ck;
static u64 made;                  /* the core's frames made: the next tick's first */
static int core_sound;            /* au.s holds a tick the core made, not yet sent */
static const struct flop_time *ft;   /* the next tick's, from gather */
static void pad_stamp(int pad, unsigned bit, int down, i64 t)
{
    fc_stamp(&ck, FLOP_STAMP_PAD + pad, (int)bit, down, t);
}
#define STAMP(kind, code, down, t) fc_stamp(&ck, kind, code, down, t)
#else
#define STAMP(kind, code, down, t) ((void)0)
#endif

/* A big-endian word at any address: protocol bytes are not aligned. */
static u32 ld(const u8 *p)
{
    u32 x;
    __builtin_memcpy(&x, p, 4);
    return be(x);
}

#if FLOP_SIZED
/* ---- the bands: a sized game's picture drawn on every thread (floplib.h) ---- */

/* Threads of this process (clone, sharing everything), as many as the
   CPUs it may run on, to 32, the main one among them. Each band of a
   stage is taken from one counter, the ticket, whose top half is the
   stage's number: a thread takes bands of the stage it was woken to and
   no other, however late it is, and takes a ticket only while it is that
   stage's, so a late one never spends a band of the next. The ticket is set before the workers are
   woken, so a thread woken to a stage finds its tickets; the main thread
   waits, on a futex, for the stage's last band to be done. */
#define THREADS 32
static u32 *band_px;
static u32 nbands, band_stage, workers;
static u32 ticket;                /* the stage's number << 16 | the next band */
static u32 wake, finished;        /* stages begun, for the workers to wait on; bands done this stage */

static void futex(u32 *a, i64 op, u32 v)   /* FUTEX_WAIT_PRIVATE 128, FUTEX_WAKE_PRIVATE 129 */
{
    register i64 r10 __asm__("r10") = 0;
    i64 n = 202;
    __asm__ volatile("syscall" : "+a"(n) : "D"(a), "S"(op), "d"(v), "r"(r10) : "rcx", "r11", "memory");
}

static u64 last_done;             /* when the last stage's last band was done */
static u32 stage_w;               /* the stage begun: wake's count */

static void bands_take(u32 stage)
{
    u32 t = __atomic_load_n(&ticket, __ATOMIC_ACQUIRE);
    for (;;) {                    /* a ticket taken only while it is this stage's: a late thread spends none of the next's */
        u32 b = t & 0xffff;
        if (t >> 16 != (stage & 0xffff) || b >= nbands) return;
        if (!__atomic_compare_exchange_n(&ticket, &t, t + 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue;
        t++;
        flop_band(band_px, b, band_stage);
        if (__atomic_add_fetch(&finished, 1, __ATOMIC_ACQ_REL) == nbands) {
            if (band_stage == FLOP_STAGES - 1) last_done = now();
            futex(&finished, 129, 1);
        }
    }
}

static void worker(void)
{
    for (u32 seen = 0;;) {
        u32 w;
        while ((w = __atomic_load_n(&wake, __ATOMIC_ACQUIRE)) == seen) futex(&wake, 128, seen);
        seen = w;
        bands_take(w);
    }
}

/* A thread on its own stack, running worker; it never returns. */
static void spawn(u8 *top)
{
    register i64 r10 __asm__("r10") = 0, r8 __asm__("r8") = 0;
    i64 n = 56;                   /* clone: VM, FS, FILES, SIGHAND, THREAD, SYSVSEM */
    __asm__ volatile("syscall\n\ttest %%rax, %%rax\n\tjnz 1f\n\tcall *%[fn]\n1:"
                     : "+a"(n) : "D"(0x50f00), "S"(top), "d"(0), "r"(r10), "r"(r8), [fn] "r"(worker)
                     : "rcx", "r11", "memory");
}

static void bands_start(void)
{
    u8 mask[128];
    i64 n = sc(204, 0, sizeof mask, (i64)mask);   /* sched_getaffinity */
    u32 cpus = 0;
    for (i64 i = 0; i < n * 8; i++) cpus += mask[i >> 3] >> (i & 7) & 1;
    cpus = cpus < 1 ? 1 : cpus > THREADS ? THREADS : cpus;
    for (u32 i = 1; i < cpus; i++) {
        u8 *stack = (u8 *)anon(1 << 20);
        if (!stack) break;
        spawn(stack + (1 << 20));
        workers++;
    }
}

/* A stage begun on the workers; and ended, this thread taking what bands
   are left and waiting for the rest. */
static void stage_begin(u32 *px, u32 st)
{
    u32 w = __atomic_load_n(&wake, __ATOMIC_RELAXED) + 1;
    band_px = px;
    band_stage = st;
    stage_w = w;
    __atomic_store_n(&finished, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&ticket, (w & 0xffff) << 16, __ATOMIC_RELEASE);
    __atomic_store_n(&wake, w, __ATOMIC_RELEASE);
    if (workers) futex(&wake, 129, workers);
}

static void stage_end(void)
{
    u32 f;
    bands_take(stage_w);
    while ((f = __atomic_load_n(&finished, __ATOMIC_ACQUIRE)) < nbands) futex(&finished, 128, f);
}

/* The first n stages of the picture the last tick kept. */
static void stages(u32 *px, u32 h, u32 n)
{
    nbands = FLOP_BANDS(h);
    for (u32 st = 0; st < n; st++) {
        stage_begin(px, st);
        stage_end();
    }
}

#ifndef FLOP_DEV
static u64 last_at, last_took;     /* when the last stage began, and how long it took */

/* Its last stage: begun, so that this thread may tick the next meanwhile
   (floplib.h), and ended; or both at once. */
static void last_begin(u32 *px)
{
    last_at = now();
    stage_begin(px, FLOP_STAGES - 1);
}

static void last_end(void)
{
    stage_end();
    last_took = last_done - last_at;
}

static void stages_last(u32 *px)
{
    last_begin(px);
    last_end();
}
#endif
#endif

/* ---- X11 ---- */

static int xfd;
static u16 window_seq, frame_seq;
static u16 seq;                   /* sequence number of the last request sent */
static u8 rb[1 << 16];            /* replies during setup, events after */
static u32 root, visual, wid, pix, gc, pic, wpic, render, xfixes, blank, state, full, closer;
static u32 depth, fmt;            /* the root's depth, and RENDER's format for it */
static u32 argb;                  /* RENDER's 32-bit format with alpha, for the arrow; 0 if none */

/* ImageText8 uses the window GC to show the last failure even after a quit
   request. If the display has already gone away, stderr still carries it. */
static void warn_save(void)
{
    static const char msg[] = GAME_NAME " could not save your progress.";
    struct { u32 op, window, context, xy; char text[sizeof msg - 1]; } q =
        { 76 | (sizeof msg - 1) << 8 | (sizeof q / 4) << 16, wid, gc, 8 | 24 << 16, { 0 } };
    __builtin_memcpy(q.text, msg, sizeof q.text);
    sc(1, 2, (i64)msg, sizeof msg - 1);
    u32 contrast[] = { 56 | 4 << 16, gc, 8 /* GCBackground */, 0xffffff };
    if (gc && !put(xfd, contrast, sizeof contrast) && !put(xfd, &q, sizeof q)) {
        i64 ts[2] = { 4, 0 };
        sc(SYS_clock_nanosleep, 1, 0, (i64)ts);
    }
}

/* Read n bytes from the X server into rb at p; a reply too long for rb is
   refused. */
static void get(u8 *p, u64 n)
{
    if (n > (u64)(rb + sizeof rb - p)) die();
    while (n > 0) {
        i64 r = sc(SYS_read, xfd, (i64)p, n);
        if (r <= 0) die();
        p += r;
        n -= r;
    }
}

static void xsend(const void *p, int n)
{
    seq++;
    if (put(xfd, p, n)) quit(0);
}

/* Wait for the reply to the last request; events before it are dropped. */
static u8 *xreply(void)
{
    do get(rb, 32); while (rb[0] > 1);
    if (!rb[0]) die();
    get(rb + 32, *(u32 *)(rb + 4) * 4ul);
    return rb;
}

/* A request that names something, and its reply: QueryExtension (98) or
   InternAtom (16). Names up to 27 bytes. */
static u8 *named(int op, const char *name, int len)
{
    u32 q[9] = { op | (2 + (len + 3) / 4) << 16, len };
    cat((char *)(q + 2), name);
    xsend(q, 8 + (len + 3) / 4 * 4);
    return xreply();
}

static u32 xext(const char *name, int len)
{
    if (!named(98, name, len)[8]) die();
    return rb[9];
}

static u32 atom(const char *name, int len)
{
    return *(u32 *)(named(16, name, len) + 8);
}

/* The frame: PutImage header, in BIG-REQUESTS form, the pixels, then one
   RENDER Composite at a whole scale, or two between them (resize). */
static struct {
    u32 put[7];
    u32 px[FLOP_MAX_W * FLOP_MAX_H];
    u32 comp[18];
} fr;

/* Picture state, set by the window size. */
static u32 scale, cx, cy;         /* scale: the whole one, 1 to 8, the picture is drawn at first */
static u32 pw, ph, winw, winh;    /* the picture's size in the window, and the window's */
#if !FLOP_SIZED
static u32 two;                   /* 1 between whole scales: the second, bilinear, Composite */
static u32 mids;                  /* the whole scale the pixmap between them is made for; 0, none */
static int ox, oy;                /* negative when the window is smaller */
#endif
static int mx, my;                /* the monitor the window opened on */
static int rpx, rpy;              /* the pointer on it at the start */
static u32 mw, mh;
static int redraw;                /* the window needs the picture again */
#if !FLOP_SIZED
static int edge;                  /* and its margins black again */
static u32 margins[13];           /* RENDER FillRectangles: the four margins, black */
#endif

#if FLOP_SIZED
/* A sized game (floplib.h): the picture is the window's own size, up to
   FLOP_MAX_W by FLOP_MAX_H; past that, the largest of the window's shape
   within them, scaled up to fill it. fit() is the size the core draws the
   next picture at; pw by ph, the size of the one in the pixmap, which a
   resize leaves as it is until the next picture is drawn (layout): the
   window shows it scaled to its new size meanwhile, never a pixmap not
   yet drawn, and never a margin. */
static u32 maxreq;                /* BIG-REQUESTS' longest request, in words */
static void fit(u32 *w, u32 *h)
{
    u32 a = winw ? winw : FLOP_W, b = winh ? winh : FLOP_H;
    if (a <= FLOP_MAX_W && b <= FLOP_MAX_H) *w = a, *h = b;
    else if ((u64)a * FLOP_MAX_H > (u64)b * FLOP_MAX_W) *w = FLOP_MAX_W, *h = (u32)((u64)b * FLOP_MAX_W / a);
    else *h = FLOP_MAX_H, *w = (u32)((u64)a * FLOP_MAX_H / b);
    *w = *w < 16 ? 16 : *w, *h = *h < 16 ? 16 : *h;
}

/* The Composite of the pixmap's picture onto the window, scaled to it
   where the two differ (SetPictureTransform; its filter is bilinear). */
static void compose(void)
{
    u32 t[11] = { render | 28 << 8 | 11 << 16, pic, (u32)(((u64)pw << 16) / winw), 0, 0,
                  0, (u32)(((u64)ph << 16) / winh), 0, 0, 0, 65536 };
    xsend(t, sizeof t);
    u32 c[9] = { render | 8 << 8 | 9 << 16, 1, pic, 0, wpic, 0, 0, 0, winw | winh << 16 };   /* PictOpSrc */
    __builtin_memcpy(fr.comp, c, sizeof c);
    scale = (ph + FLOP_H / 2) / FLOP_H;   /* the arrow's, about the picture's own to the game's */
    scale = scale < 1 ? 1 : scale > 8 ? 8 : scale;
}

static void resize(u32 w, u32 h)
{
    if (w == winw && h == winh) return;
    winw = w ? w : 1, winh = h ? h : 1;
    cx = winw / 2;
    cy = winh / 2;
    compose();
    redraw = 1;
}

/* The pixmap made again at the size the core is to draw at, if that has
   changed, before the tick: the core told (flop_size). */
static void layout(void)
{
    u32 w, h;
    fit(&w, &h);
    if (w == pw && h == ph) return;
    pw = w, ph = h;
    u32 f1[2] = { render | 7 << 8 | 2 << 16, pic }, f2[2] = { 54 | 2 << 16, pix };
    xsend(f1, sizeof f1);         /* FreePicture, FreePixmap */
    xsend(f2, sizeof f2);
    u32 cp[4] = { 53 | depth << 8 | 4 << 16, pix, root, w | h << 16 };
    xsend(cp, sizeof cp);         /* CreatePixmap */
    u32 c1[5] = { render | 4 << 8 | 5 << 16, pic, pix, fmt, 0 };
    xsend(c1, sizeof c1);         /* CreatePicture */
    u32 sf[5] = { render | 30 << 8 | 5 << 16, pic, 8, 0, 0 };
    __builtin_memcpy(sf + 3, "bilinear", 8);
    xsend(sf, sizeof sf);         /* SetPictureFilter */
    compose();
    flop_size(w, h);
}

static void again(void)
{
    xsend(fr.comp, 36);
}
#else
/* The picture as large as the window holds with its shape kept (never
   below its own size: a smaller window shows it cropped, at 1x), the
   requests that draw it there, and the margins round it. */
static void resize(u32 w, u32 h)
{
    if (w == winw && h == winh) return;   /* moved, not resized */
    winw = w, winh = h;
    if ((u64)w * FLOP_H <= (u64)h * FLOP_W) pw = w, ph = w * FLOP_H / FLOP_W;
    else ph = h, pw = h * FLOP_W / FLOP_H;
    if (pw < FLOP_W || ph < FLOP_H) pw = FLOP_W, ph = FLOP_H;
    u32 s = (pw + FLOP_W - 1) / FLOP_W;
    if (s > 8) s = 8;             /* the nearest-neighbour transform stays exact to 8x */
    scale = s;
    two = pw != FLOP_W * s || ph != FLOP_H * s;
    ox = ((int)w - (int)pw) / 2;
    oy = ((int)h - (int)ph) / 2;
    cx = w / 2;
    cy = h / 2;
    u32 k = (65536 + s / 2) / s, mid = blank + 14, midpic = blank + 15;
    u32 t[11] = { render | 28 << 8 | 11 << 16, pic, k, 0, 0, 0, k, 0, 0, 0, 65536 };
    xsend(t, sizeof t);           /* SetPictureTransform: the picture to the whole scale */
    if (two && s != mids) {       /* the pixmap between, at the whole scale: made again */
        if (mids) {
            u32 f1[2] = { render | 7 << 8 | 2 << 16, midpic }, f2[2] = { 54 | 2 << 16, mid };
            xsend(f1, sizeof f1); /* FreePicture, FreePixmap */
            xsend(f2, sizeof f2);
        }
        mids = s;
        u32 cp[4] = { 53 | depth << 8 | 4 << 16, mid, root, FLOP_W * s | FLOP_H * s << 16 };
        xsend(cp, sizeof cp);     /* CreatePixmap */
        u32 c1[6] = { render | 4 << 8 | 6 << 16, midpic, mid, fmt, 1, 3 };
        xsend(c1, sizeof c1);     /* CreatePicture, its edge repeated (CPRepeat, RepeatPad) */
        u32 sf[5] = { render | 30 << 8 | 5 << 16, midpic, 8, 0, 0 };
        __builtin_memcpy(sf + 3, "bilinear", 8);
        xsend(sf, sizeof sf);     /* SetPictureFilter */
    }
    if (two) {                    /* and from it to the window's size: SetPictureTransform */
        u32 b[11] = { render | 28 << 8 | 11 << 16, midpic, (u32)(((u64)FLOP_W * s << 16) / pw), 0, 0,
                      0, (u32)(((u64)FLOP_H * s << 16) / ph), 0, 0, 0, 65536 };
        xsend(b, sizeof b);
    }
    /* Composite, PictOpOver of an opaque picture: to the window, or to the
       pixmap between and then from it to the window. */
    u32 at = (u16)ox | (u32)oy << 16;
    u32 c[18] = { render | 8 << 8 | 9 << 16, 3, pic, 0, two ? midpic : wpic, 0, 0, two ? 0 : at,
                  FLOP_W * s | FLOP_H * s << 16,
                  render | 8 << 8 | 9 << 16, 3, midpic, 0, wpic, 0, 0, at, pw | ph << 16 };
    __builtin_memcpy(fr.comp, c, sizeof c);
    /* The margins, PictOpSrc, opaque black: above, below, left and right. */
    int r = ox + (int)pw, b = oy + (int)ph;
    u32 m[13] = { render | 26 << 8 | 13 << 16, 1, wpic, 0, 0xffffu << 16,
                  0, w | (u32)(oy > 0 ? oy : 0) << 16,
                  (u32)(b > 0 ? b : 0) << 16, w | (u32)(b < (int)h ? (int)h - b : 0) << 16,
                  (u32)(oy > 0 ? oy : 0) << 16, (u32)(ox > 0 ? ox : 0) | ph << 16,
                  (u32)(r > 0 ? r : 0) | (u32)(oy > 0 ? oy : 0) << 16,
                  (u32)(r < (int)w ? (int)w - r : 0) | ph << 16 };
    __builtin_memcpy(margins, m, sizeof m);
    redraw = edge = 1;
}

/* The window drawn again from the picture already up: the margins if
   they need it, then the Composites. */
static void again(void)
{
    if (edge) edge = 0, xsend(margins, sizeof margins);
    seq += two;
    xsend(fr.comp, two ? 72 : 36);
}
#endif

/* The core's arrow as the window's cursor (flop_pointer), at the picture's
   scale: a pixmap of depth 32, its picture, a RENDER cursor made from it,
   and the pixmap freed. Made again, under the other of its two ids, when
   the arrow or the scale changes; 0 where RENDER has no format for it. */
static u32 arrow, arrowkey;
static struct {
    u32 put[6];
    u32 px[FLOP_POINTER_W * 8 * FLOP_POINTER_H * 8];
} ar;

static u32 pointer(void)
{
    static u32 shape[FLOP_POINTER_W * FLOP_POINTER_H];
    u32 key = flop_pointer(shape) * 9 + scale, w = FLOP_POINTER_W * scale, h = FLOP_POINTER_H * scale;
    if (!argb || key == arrowkey) return arrow;
    u32 old = arrow, pm = blank + 5, g = blank + 6, p = blank + 7;
    arrow = arrow == blank + 3 ? blank + 4 : blank + 3;
    arrowkey = key;
    for (u32 y = 0; y < h; y++)
        for (u32 x = 0; x < w; x++) ar.px[y * w + x] = shape[y / scale * FLOP_POINTER_W + x / scale];
    u32 cp[4] = { 53 | 32 << 8 | 4 << 16, pm, root, w | h << 16 };   /* CreatePixmap */
    xsend(cp, sizeof cp);
    u32 cg[4] = { 55 | 4 << 16, g, pm, 0 };                          /* CreateGC */
    xsend(cg, sizeof cg);
    ar.put[0] = 72 | 2 << 8 | (6 + w * h) << 16;                     /* PutImage, ZPixmap */
    ar.put[1] = pm;
    ar.put[2] = g;
    ar.put[3] = w | h << 16;
    ar.put[4] = 0;
    ar.put[5] = 32 << 8;
    xsend(&ar, (6 + w * h) * 4);
    u32 c1[5] = { render | 4 << 8 | 5 << 16, p, pm, argb, 0 };      /* CreatePicture */
    xsend(c1, sizeof c1);
    u32 cc[4] = { render | 27 << 8 | 4 << 16, arrow, p, 0 };        /* CreateCursor, its point at 0, 0 */
    xsend(cc, sizeof cc);
    u32 f1[2] = { render | 7 << 8 | 2 << 16, p };                    /* FreePicture, FreeGC, FreePixmap */
    xsend(f1, sizeof f1);
    u32 f2[2] = { 60 | 2 << 16, g };
    xsend(f2, sizeof f2);
    u32 f3[2] = { 54 | 2 << 16, pm };
    xsend(f3, sizeof f3);
    if (old) {
        u32 f4[2] = { 95 | 2 << 16, old };                           /* FreeCursor */
        xsend(f4, sizeof f4);
    }
    return arrow;
}

/* Fullscreen, or a window of the size w asks for (flop_want), centred on
   the monitor: the window manager's _NET_WM_STATE, by a client message. */
static void screen(u32 w)
{
    u32 s = w >> 8 & 255, q[11] = { 25 | 11 << 16, root, 0x180000, 33 | 32 << 8, wid, state,
                                    ~w & 1, full, 0, 1, 0 };
    xsend(q, sizeof q);
    if (w & 1) {
        u32 c[7] = { 12 | 7 << 16, wid, 15, mx + ((int)mw - FLOP_W * (int)s) / 2,
                     my + ((int)mh - FLOP_H * (int)s) / 2, FLOP_W * s, FLOP_H * s };
        xsend(c, sizeof c);
    }
}

/* A property of the window, in 32-bit units. */
static void prop(u32 p, u32 type, u32 n, const void *d)
{
    u32 q[6] = { 18 | (6 + n) << 16, wid, p, type, 32, n };
    xsend(q, sizeof q);
    if (put(xfd, d, n * 4)) quit(0);
}


/* ---- input ---- */

/* Each key by its place, as floplib.h's HID usage (../base/keys.h): X's
   keycode is evdev's number and 8. */
static u32 hid(int code) { return code >= 8 && code < 136 ? flop_hid[code - 8] : 0; }

static u8 held[32];               /* bit k: the key of usage k is down */
static u8 tapped[32];             /* the same bits, pressed since the last tick: a tap
                                     inside one drain still reaches the core */
static u32 buttons, btapped;      /* FLOP_MOUSE_LEFT, _RIGHT and _MIDDLE: down; pressed since the last tick */
static int grabbed;
static int front = 1, mapped = 1; /* focused, and not minimized: the game runs */
static int inside, arm;           /* the pointer is over the window; a click asks for the grab */
static int ax, ay, seen;          /* where the pointer is in the picture, ungrabbed, once seen */
static int wheel;                 /* the wheel's notches not yet told, above 0 away from the player:
                                     buttons 4 and 5 */
static u32 want;                  /* flop_want after the last tick, with the keys' switch on it */
static struct screen sk;          /* Alt+Enter and F11 (../base/screen.h) */
static u32 most;                  /* the largest window that fits, in the picture's sizes */
static u16 warpseq;
static int warping;
static int lx, ly;                /* last pointer position seen, grabbed; */
static int wx, wy;                /* and not, in the window's pixels */
static struct flop_input in;
static u16 keysym[256][2];        /* each keycode's, plain and with Shift: the layout's */

#ifdef FLOP_DEV
/* What the dev build's tools ask of a shell (floplib.h). */
static void data(void);
static const u8 *devdata;
static int devndata;
static char devpath[4096 + 256], exedir[4096 + 1];

const char *flop_dev_env(const char *name) { return env_get(name); }
uint32_t flop_dev_pid(void) { return (u32)sc(39 /* getpid */, 0, 0, 0); }
const void *flop_dev_data(uint32_t *size) { *size = devndata; return devdata; }
void flop_dev_reload(void) { data(); }

uint64_t flop_dev_wall(void)
{
    i64 t[2];
    sc(SYS_clock_gettime, 0, (i64)t, 0);
    return t[0];
}

/* The directory, with its '/', that /proc/self/exe is in; "" with none. */
const char *flop_dev_exe(void)
{
    i64 k = sc(SYS_readlink, (i64)"/proc/self/exe", (i64)exedir, 4096);
    char *e = exedir + (k > 0 && k < 4096 ? k : 0);
    while (e > exedir && e[-1] != '/') e--;
    *e = 0;
    return exedir;
}

uint32_t flop_dev_read(const char *path, void *p, uint32_t cap)
{
    return (u32)slurp(path, p, (int)(cap > 0x7fffffff ? 0x7fffffff : cap));
}

/* n bytes to path, making the directories on the way. */
int flop_dev_write(const char *path, const void *p, uint32_t n, int append)
{
    i64 k;
    if (!path_join(devpath, sizeof devpath, path, "")) return -1;
    for (char *c = devpath + 1; *c; c++)
        if (*c == '/') {
            *c = 0;
            sc(83, (i64)devpath, 0755, 0);  /* mkdir; it may be there already */
            *c = '/';
        }
    int fd = sc(SYS_open, (i64)devpath, 1 | 0x40 | 0x80000 | (append ? 0x400 : 0x200), 0644);
    if (fd < 0) return -1;
    while (n > 0 && (k = sc(1, fd, (i64)p, n)) > 0) p = (const u8 *)p + k, n -= k;
    sc(SYS_close, fd, 0, 0);
    return n ? -1 : 0;
}
#endif

static void ungrab(void)
{
    static const u32 q[] = { 27 | 2 << 16, 0 };
    if (!grabbed) return;
    xsend(q, 8);
    u32 s[2] = { xfixes | 30 << 8 | 2 << 16, wid };
    xsend(s, 8);
    grabbed = 0;
    wx = (int)cx, wy = (int)cy;   /* let go where it was warped to */
}

static void warp(void)
{
    u32 q[6] = { 41 | 6 << 16, 0, wid, 0, 0, cx | cy << 16 };
    xsend(q, sizeof q);
    warpseq = seq;
    warping = 1;
}

static void grab(void)
{
    u32 q[6] = { 26 | 6 << 16, wid, 0x4c | 1 << 16 | 1 << 24, wid, 0, 0 };
    xsend(q, sizeof q);
    u32 h[2] = { xfixes | 29 << 8 | 2 << 16, wid };
    xsend(h, 8);
    grabbed = 1;
    arm = 0;
    warp();
}

/* A key press as typed (floplib.h's typed): the state is the event's
   modifiers, Shift 1, Lock 2 and Alt (Mod1) 8, with which nothing is
   typed. Latin-1 keysyms are their own characters, which Windows-1252
   shares. */
static void type(int code, int state)
{
    u32 s = keysym[code & 255][state & 1];
    if (state & 8) return;
    if ((state & 2) && ((s >= 'a' && s <= 'z') || (s >= 0xe0 && s <= 0xfe && s != 0xf7))) s -= 32;
    s = (s >= ' ' && s <= '~') || (s >= 0xa0 && s <= 0xff) ? s : s == 0xff08 ? 8
        : s == 0xff0d || s == 0xff8d ? 10 : s == 0xff1b ? 27 : 0;
    if (s && in.ntyped < sizeof in.typed) in.typed[in.ntyped++] = (char)s;
}

static int xhave;

/* Where an event says the pointer is, in the picture's pixels, held to
   it: kept as it was then, so that the window moving or changing size
   under a still pointer is not taken for the mouse moving. */
static void seen_xy(int x, int y)
{
    wx = x, wy = y;
#if FLOP_SIZED                    /* in the picture the core draws next */
    u32 w, h;
    fit(&w, &h);
    ax = (int)((i64)x * (int)w / (int)winw), ay = (int)((i64)y * (int)h / (int)winh);
    ax = ax < 0 ? 0 : ax >= (int)w ? (int)w - 1 : ax;
    ay = ay < 0 ? 0 : ay >= (int)h ? (int)h - 1 : ay;
#else
    ax = (x - ox) * FLOP_W / (int)pw, ay = (y - oy) * FLOP_H / (int)ph;
    ax = x < ox ? 0 : ax >= FLOP_W ? FLOP_W - 1 : ax;  /* on the border: its nearest pixel */
    ay = y < oy ? 0 : ay >= FLOP_H ? FLOP_H - 1 : ay;
#endif
    seen = 1;
}

static void seen_at(const u8 *e)
{
    seen_xy(*(short *)(e + 24), *(short *)(e + 26));
}

/* When an input event happened, by its own time: the X server's
   milliseconds, which on Linux are CLOCK_MONOTONIC's (Xorg, Xwayland and
   Xvfb alike), so the shell's clock to within one; taken as the middle of
   the two before them, as the server reads the coarse clock, which is up
   to a millisecond behind (measured: Xvfb's put a press 0.9 ms early by
   the half). A server whose clock is not (another machine's) gives the
   time it is read. */
#if FLOP_TIMED
static i64 xtime(const u8 *e)
{
    u64 t = now();
    int d = (int)((u32)(t / 1000000) - *(const u32 *)(e + 4));
    return d >= 0 && d < 2000 ? (i64)(t - (u64)d * 1000000 - t % 1000000) + 1000000 : (i64)t;
}
#endif

static void events(void)
{
    i64 r = io(SYS_recvfrom, xfd, rb + xhave, sizeof rb - xhave, DONTWAIT);
    if (r == 0) quit(0);          /* the server closed us: the window is gone */
    if (r > 0) xhave += r;
    u8 *e = rb, *end = rb + (xhave & ~31);
    for (; e < end; e += 32) {
        int t = e[0] & 127;
        if (window_seq && t != 11 && (short)(*(u16 *)(e + 2) - frame_seq) >= 4)
            window_seq = 0;
        u32 k = hid(e[1]), bit = 1u << (k & 7), m = e[1] == 1 ? FLOP_MOUSE_LEFT : e[1] == 3 ? FLOP_MOUSE_RIGHT
                                                    : e[1] == 2 ? FLOP_MOUSE_MIDDLE : e[1] == 8 ? FLOP_MOUSE_BACK
                                                    : e[1] == 9 ? FLOP_MOUSE_FORWARD : 0;   /* X's 8 and 9: the side buttons */
        switch (t) {
        case 0:
            if (window_seq && (*(u16 *)(e + 2) == window_seq ||
                (u16)(*(u16 *)(e + 2) - frame_seq) < 4)) die();
            break;
        case 1:                   /* the GrabPointer reply */
            if (e[1]) grabbed = 1, ungrab();
            break;
        case 3:                   /* KeyRelease: never autorepeat's, with XKB's flag */
            if (screen_key(&sk, k, 0, held)) break;
            if (k) held[k >> 3] &= ~bit, STAMP(FLOP_STAMP_KEY, (int)k, 0, xtime(e));
            break;
        case 2:                   /* KeyPress, autorepeat's too */
            if (screen_key(&sk, k, 1, held)) break;
            type(e[1], *(u16 *)(e + 28));
            if (k && !(held[k >> 3] & bit)) STAMP(FLOP_STAMP_KEY, (int)k, 1, xtime(e));
            if (k) held[k >> 3] |= bit, tapped[k >> 3] |= bit;
            break;
        case 4:
            seen_at(e);
            wheel += (e[1] == 4) - (e[1] == 5);
            if (grabbed || want & FLOP_WANT_POINTER) {
                buttons |= m, btapped |= m;
                if (m) STAMP(FLOP_STAMP_MOUSE, (int)m, 1, xtime(e));
            }
            else if (e[1] == 1)
                arm = 1;
            break;
        case 5:
            if (buttons & m) STAMP(FLOP_STAMP_MOUSE, (int)m, 0, xtime(e));
            buttons &= ~m;
            break;
        case 6:
            if (grabbed) {
                int x = *(short *)(e + 24), y = *(short *)(e + 26);
                if (warping && (short)(*(u16 *)(e + 2) - warpseq) >= 0)
                    lx = cx, ly = cy, warping = 0;
                in.dx += x - lx;
                in.dy += y - ly;
                lx = x;
                ly = y;
                if (!warping && (x != (int)cx || y != (int)cy))
                    warp();
            } else
                seen_at(e);
            break;
        case 7:                   /* EnterNotify and LeaveNotify, not a grab's */
        case 8:
            if (!e[30]) {
                inside = t == 7;
                seen_at(e);
                if (!inside) ax = -1; /* off the window: the core draws no pointer */
            }
            break;
        case 9:                   /* FocusIn and FocusOut, not the pointer's */
        case 10:
            if (e[1] > 4) break;
            front = t == 9;
            __builtin_memset(held, 0, sizeof held);
            __builtin_memset(tapped, 0, sizeof tapped);
            buttons = btapped = 0;
            arm = wheel = 0;
            pad_lost();
            ungrab();
            break;
        case 12:                  /* Expose */
#if FLOP_SIZED
            redraw = 1;
#else
            redraw = edge = 1;
#endif
            break;
        case 33:                  /* ClientMessage: the window closed (WM_DELETE_WINDOW), so the game quits
                                     as from its menu, saving; a window manager that cannot ask kills us */
            if (*(u32 *)(e + 12) == closer) quit(0);
            break;
        case 18:                  /* UnmapNotify, MapNotify: minimized and back */
        case 19:
            mapped = t == 19;
            break;
        case 22:                  /* ConfigureNotify */
            resize(*(u16 *)(e + 20), *(u16 *)(e + 22));
            /* Fullscreen before the pointer has moved: where it was at
               the start, on the monitor, so the game's is drawn there. */
            if (!seen && *(u16 *)(e + 20) == mw && *(u16 *)(e + 22) == mh) seen_xy(rpx, rpy);
            break;
        }
    }
    xhave -= end - rb;
    for (int i = 0; i < xhave; i++) rb[i] = end[i];
}

/* ---- sound ---- */

#define TICK_BYTES (FLOP_SAMPLES * FLOP_CHANNELS * 2)
#define TARGET (3 * TICK_BYTES)   /* the fill the clock steers towards: 50 ms */

static int pfd = -1;
static u32 chan = ~0u;
static int fill;                  /* bytes in the server's buffer, last we heard */
#if FLOP_TIMED
static u64 sent;                  /* frames written to the stream, its silence too */
static u64 queried[4];            /* when each latency query still unanswered went, in order */
static int nqueried;
#endif
static u8 pb[4096];
static u8 flush[44];              /* FLUSH_PLAYBACK_STREAM: the latency query, edited */
static int phave;

/* One write a tick: the samples, then a GET_PLAYBACK_LATENCY, whose reply
   holds the stream's write and read indexes. */
static struct {
    u32 hdr[5];
    int16_t s[FLOP_SAMPLES * FLOP_CHANNELS];
    u8 q[44];
} au;

static const u8 pa_latency[44] = {
    0, 0, 0, 24, 255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    'L', 0, 0, 0, 14,             /* GET_PLAYBACK_LATENCY */
    'L', 0, 0, 0, 4,              /* tag 4 */
    'L', 0, 0, 0, 0,              /* the channel, set once known */
    'T', 0, 0, 0, 0, 0, 0, 0, 0,  /* a timeval the server only echoes */
};

static const u8 pa_auth[] = {
    0, 0, 1, 20, 255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    'L', 0, 0, 0, 8,              /* AUTH */
    'L', 0, 0, 0, 1,              /* tag 1 */
    'L', 0, 0, 0, 8,              /* protocol version 8: the fewest fields */
    'x', 0, 0, 1, 0,              /* the 256-byte cookie follows */
};

/* SET_CLIENT_NAME, which PipeWire needs before a stream, then the stream,
   each named for the game: its name, a string, is 't' and its bytes to
   their nul. */
#define BE4(x) (u8)((x) >> 24), (u8)((x) >> 16 & 255), (u8)((x) >> 8 & 255), (u8)((x) & 255)
#if FLOP_CHANNELS == 1
#define PA_MAP 'm', 1, 0                              /* channel map: mono */
#define PA_VOL 'v', 1, 0, 1, 0, 0                     /* full volume */
#else
#define PA_MAP 'm', 2, 1, 2                           /* channel map: left, right */
#define PA_VOL 'v', 2, 0, 1, 0, 0, 0, 1, 0, 0         /* full volume, both */
#endif
#define PA_REST (43 + 5 * FLOP_CHANNELS)
static const struct {
    u8 h1[20], c1[11]; char n1[sizeof GAME_NAME];
    u8 h2[20], c2[11]; char n2[sizeof GAME_NAME];
    u8 rest[PA_REST];
} pa_create = {
    { BE4(11 + sizeof GAME_NAME), 255, 255, 255, 255 },
    { 'L', 0, 0, 0, 9,            /* SET_CLIENT_NAME */
      'L', 0, 0, 0, 3,            /* tag 3 */
      't' }, GAME_NAME,
    { BE4(11 + sizeof GAME_NAME + PA_REST), 255, 255, 255, 255 },
    { 'L', 0, 0, 0, 3,            /* CREATE_PLAYBACK_STREAM */
      'L', 0, 0, 0, 2,            /* tag 2 */
      't' }, GAME_NAME,
    { 'a', 3, FLOP_CHANNELS, BE4(FLOP_RATE),          /* s16le */
      PA_MAP,
      'L', 255, 255, 255, 255,    /* any sink */
      'N',                        /* the default sink */
      'L', 255, 255, 255, 255,    /* maxlength: the server's */
      '0',                        /* not corked */
      /* PipeWire's quantum is tlength - 2 * minreq: here one tick. */
      'L', BE4(TARGET),           /* tlength */
      'L', BE4(TARGET),           /* prebuf */
      'L', BE4(TICK_BYTES),       /* minreq */
      'L', 0, 0, 0, 0,            /* sync id */
      PA_VOL },
};

_Static_assert(sizeof pa_create == 2 * (31 + sizeof GAME_NAME) + PA_REST, "the create packet's length");

static void disconnect_sound(void)
{
    if (pfd >= 0) sc(SYS_close, pfd, 0, 0);
    pfd = -1;
    chan = ~0u;
    phave = fill = 0;
#if FLOP_TIMED
    sent = 0, nqueried = 0;       /* a new stream: its frames from 0, and no line yet */
    ck.have = 0, ck.nseg = 0, ck.raw = ck.step = 0;
#endif
}

/* Read what the sound server sent; parse whole packets. */
static void pump(void)
{
    i64 r = io(SYS_recvfrom, pfd, pb + phave, sizeof pb - phave, DONTWAIT);
    if (r == 0 || (r < 0 && r != -11)) {
        disconnect_sound();
        return;
    }
    if (r > 0) phave += r;
    /* A packet: a 20-byte header whose first word is the length n, then n
       bytes of tagged fields; the command at 1, the tag at 6. Nothing is
       read before the bytes are known to be there. */
    u8 *p = pb;
    for (;;) {
        if (p + 20 > pb + phave) break;
        u32 n = ld(p);
        if (n > sizeof pb - 20) { disconnect_sound(); return; }   /* never sent to us */
        if (p + 20 + n > pb + phave) break;
        u8 *m = p + 20;
        if (n >= 10) {                         /* a command and a tag */
            u32 cmd = ld(m + 1), tag = ld(m + 6);
            if (cmd == 0) {                    /* ERROR */
                disconnect_sound();
                return;
            } else if (cmd == 2 && n >= 65 && tag == 4) {   /* the latency: write - read index */
                fill = ld(m + 52) - ld(m + 61);
#if FLOP_TIMED
                /* and what is heard: the read index less the sink's
                   latency, as the query found them, about when it went */
                u64 sink = (u64)ld(m + 11) << 32 | ld(m + 15), rd = (u64)ld(m + 57) << 32 | ld(m + 61);
                u64 at = nqueried ? queried[0] : now();
                if (nqueried) for (int i = 1; i < nqueried--; i++) queried[i - 1] = queried[i];
                double heard = fc_step(&ck, (double)(rd / (2 * FLOP_CHANNELS))) - (double)sink * FLOP_RATE / 1e6;
                if (m[28] == '1' && heard > 0) fc_see(&ck, (i64)at, heard, FLOP_KNOWN_DEVICE);   /* playing */
#endif
            }
            else if (cmd == 2 && n >= 15 && tag == 2)  /* the stream: its channel */
                chan = ld(m + 11);
        }
        p += 20 + n;
    }
    phave -= p - pb;
    for (int i = 0; i < phave; i++) pb[i] = p[i];
}

/* Send to the sound server without ever waiting: a packet that does not fit
   is dropped whole, and any other failure closes the stream for a fresh start. */
static int psend(const void *p, int n)
{
    i64 r = io(SYS_sendto, pfd, p, n, NOSIGNAL | DONTWAIT);
    if (r != n && r != -11) disconnect_sound();
    return r == n;
}

/* A tick's sound to the stream (au.s, the core's or silence), with the
   latency query or not. A timed game's clock is told where the core's
   frames land, and when each query went. */
static void psound(int query)
{
#if FLOP_TIMED
    if (core_sound) fc_made(&ck, (double)sent, (double)(made - FLOP_SAMPLES) - (double)sent);
    core_sound = 0;
    if (!psend(&au, 20 + sizeof au.s + (query ? sizeof au.q : 0))) return;
    sent += FLOP_SAMPLES;
    if (query && nqueried < 4) queried[nqueried++] = now();
#else
    psend(&au, 20 + sizeof au.s + (query ? sizeof au.q : 0));
#endif
}

static void sound(void)
{
    char *x = env_get("XDG_RUNTIME_DIR"), *h = env_get("HOME");
    static u8 cookie[256];
    if (!x) return;
    pfd = dial(join(x, "/pulse/native"), NONBLOCK);
    if (pfd < 0) return;
    if (h) slurp(join(h, "/.config/pulse/cookie"), cookie, sizeof cookie);
    psend(pa_auth, sizeof pa_auth);
    psend(cookie, sizeof cookie);
    psend(&pa_create, sizeof pa_create);
}
static void stream_ready(void)
{
    __builtin_memset(au.s, 0, sizeof au.s);
    au.hdr[0] = be(sizeof au.s);
    au.hdr[1] = be(chan);
    u32 c = be(chan);
    for (int i = 0; i < 44; i++) au.q[i] = flush[i] = i - 31u < 4 ? ((u8 *)&c)[i - 31] : pa_latency[i];
    flush[3] = 15;                /* the length: no timeval */
    flush[24] = 42;               /* FLUSH_PLAYBACK_STREAM */
    flush[29] = 5;                /* tag 5 */
    /* PipeWire starts at once, whatever prebuf says: lead with two ticks of
       silence, so the first quantum finds the target fill. */
    psound(0);
    psound(0);
}

#include "hap.c"                  /* a DualSense's haptics over USB, by the sound server */

/* ---- the data file ---- */

int flop_card(const u8 *f, u32 n, u32 size, u32 *px);   /* ../base/card.c */

static char savepath[2][4096 + 64];   /* the save beside the game, and in the player's own folder */
_Static_assert(sizeof "/.local/share/" GAME_ID "/" GAME_SAVE <= 64 && 19 + sizeof GAME_SAVE <= 64,
               "manifest.h's GAME_ID and GAME_SAVE must fit savepath");
static u8 saveslot[FLOP_SLOT];
static int savewhere, begun;      /* the first place tried; the game has begun */
static i64 writer;                /* the process writing the save, or 0 */

/* The data file, read in pieces, so the window can show the card
   (flop_card, ../base/card.c) from the file's first section while the rest
   comes off the disk: a full floppy takes about a minute. The size is
   asked first, and the bytes then read in order (a floppy is read
   straight through). GAME_ENV "_READ_RATE", bytes a second, reads no
   faster than that, as a floppy would: for checks and clips, which have
   none (a floppy drive reads about 25,600). */
#define PIECE 4096
static struct { i64 fd, n, size, p; u64 t0, rate; int open; } rd;
static int loaded;                /* the first data file is read and given to the core */

/* One piece more: 1, or 0 when the file is all read or will read no more. */
static int more(void)
{
    i64 r = rd.p && rd.n < rd.size ? sc(SYS_read, rd.fd, rd.p + rd.n, rd.size - rd.n < PIECE ? rd.size - rd.n : PIECE) : 0;
    if (r == -4) return 1;        /* EINTR: again */
    if (r <= 0) return 0;
    rd.n += r;
    if (rd.rate) {
        u64 due = rd.t0 + (u64)rd.n * 1000000000ul / rd.rate;
        i64 ts[2] = { due / 1000000000, due % 1000000000 };
        while (sc(SYS_clock_nanosleep, 1, 1, (i64)ts) == -4) {}
    }
    return 1;
}

/* The picture as it stands, now: PutImage and the Composites in one write. */
#if FLOP_SIZED
/* The picture as it stands, now: PutImage in as many strips of rows as
   BIG-REQUESTS needs (8 MB a frame at 1920 x 1080), then the Composite. */
static void show(void)
{
    u32 rows = (maxreq - 7) / pw;
    for (u32 y = 0; y < ph; y += rows) {
        u32 n = ph - y < rows ? ph - y : rows;
        u32 q[7] = { 72 | 2 << 8, 7 + pw * n, pix, gc, pw | n << 16, y << 16, depth << 8 };
        xsend(q, sizeof q);
        if (put(xfd, fr.px + y * pw, pw * n * 4)) quit(0);
    }
    xsend(fr.comp, 36);
    redraw = 0;
}
#else
static void show(void)
{
    if (edge) edge = 0, xsend(margins, sizeof margins);
    seq += 1 + two;
    xsend(&fr, sizeof fr - (two ? 0 : 36));
    redraw = 0;
}
#endif

/* The data file, from the directory this executable is in: the kernel's own
   absolute path for it, with symlinks resolved, so the path it was started
   by does not matter, and nothing is parsed (spaces are ordinary bytes).
   With no /proc, or a path too long for it, the path it was started by
   instead, as the kernel passed it at start-up (AT_EXECFN): absolute, or
   relative to the directory we started in, which nothing changes. That is
   at most PATH_MAX less its nul, and the 19 bytes of "/dev/fd/N/" that
   execveat can put in front. With neither, nothing is read. Opened, and
   read until the card is (or until it is known there is none), before
   the window: the window opens on the card. */
static char datapath[4096 + 19 + 16];
_Static_assert(sizeof GAME_DATA <= 16, "manifest.h's GAME_DATA must fit datapath");
static i64 pathn;
static void data_open(void)
{
    i64 n = sc(SYS_readlink, (i64)"/proc/self/exe", (i64)datapath, 4096);
    if (n <= 0 || n >= 4096) {
        i64 *a = (i64 *)env;
        while (*a++) {}           /* past the environment to the aux vector */
        while (*a && *a != 31) a += 2;        /* AT_EXECFN, or AT_NULL's 0 */
        n = a[1] ? cat(datapath, (char *)a[1]) - datapath : 0;
    }
    char *e = datapath + n, *r = env_get(GAME_ENV "_READ_RATE");
    while (e > datapath && e[-1] != '/') e--;
    cat(e, GAME_DATA);
    pathn = n;
    rd.n = rd.size = rd.p = rd.rate = 0;
    rd.fd = n ? sc(SYS_open, (i64)datapath, 0, 0) : -1;
    if (rd.fd >= 0) {
        i64 end = sc(SYS_lseek, rd.fd, 0, 2 /* SEEK_END */);
        if (end > 0 && end < 0x80000000 && sc(SYS_lseek, rd.fd, 0, 0) == 0 && (rd.p = anon(end)))
            rd.size = end;
    }
    while (r && *r >= '0' && *r <= '9') rd.rate = rd.rate * 10 + *r++ - '0';
    rd.t0 = now();
    rd.open = 1;
    if (!loaded)
        while (!flop_card((const u8 *)rd.p, rd.n, rd.size, fr.px) && more()) {}
}

/* The rest of the file (all of it, if data_open has not begun it), the
   card drawn at most once a tick as it comes, and the window answering;
   then given to the core. A file missing, unreadable or damaged leaves
   the core's error picture. */
static void data(void)
{
    int size;
    const u8 *file;
    u64 last = 0;
    if (!rd.open) data_open();    /* F10's read again, with the window up */
    while (more())
        if (!loaded && now() - last >= 1000000000 / FLOP_HZ) {
            last = now();
            if (flop_card((const u8 *)rd.p, rd.n, rd.size, fr.px) > 0) events(), show();
        }
    if (rd.fd >= 0) sc(SYS_close, rd.fd, 0, 0);
    rd.open = 0;
    if (rd.n != rd.size && rd.p) {
        sc(11 /* munmap */, rd.p, rd.size, 0);
        rd.p = rd.n = 0;
    }
    file = (const u8 *)rd.p;
    size = rd.n;
#ifdef FLOP_DEV
    if (devdata) sc(11 /* munmap */, (i64)devdata, devndata, 0);
    devdata = file;
    devndata = size;
#endif
    if (!loaded && flop_card(file, size, size, fr.px) > 0) show();   /* the card whole */
    loaded = 1;
    __builtin_memset(tapped, 0, sizeof tapped);   /* what was pressed while it read is not the game's */
    btapped = 0;
    in.ntyped = 0;
    flop_load(file, size);
    /* The save: beside the game, then in the player's own folder. The dev
       build neither reads nor writes one: a session it keeps replays from
       its input alone. */
#ifndef FLOP_DEV
    if (pathn) cat(cat(savepath[0], datapath) - (sizeof GAME_DATA - 1), GAME_SAVE);
    char *x = env_get("XDG_DATA_HOME"), *h = env_get("HOME");
    if (x && *x == '/') path_join(savepath[1], sizeof savepath[1], x, "/" GAME_ID "/" GAME_SAVE);
    else if (h && *h == '/') path_join(savepath[1], sizeof savepath[1], h, "/.local/share/" GAME_ID "/" GAME_SAVE);
    static u8 sf[2 * FLOP_SLOT + 1];
    int kept[2] = { 0, 0 };       /* flop_keep's: 1 the copy continued, -1 one refused */
    for (int k = 0; k < 2; k++)
        if (*savepath[k]) {
            int fd = sc(SYS_open, (i64)savepath[k], 0, 0);
            if (fd < 0) continue;
            int got = 0;
            for (int at = 0; at <= FLOP_SLOT; at += FLOP_SLOT) {
                int pos = at, end = at + FLOP_SLOT + (at != 0);
                while (pos < end) {
                    int r = io(17 /* pread64 */, fd, sf + pos, end - pos, pos);
                    if (r == -4) continue;
                    if (r <= 0) break;
                    got = pos += r;
                }
                if (!at && pos < FLOP_SLOT) __builtin_memset(sf, 0, FLOP_SLOT);
            }
            sc(SYS_close, fd, 0, 0);
            kept[k] = flop_keep(sf, got);
        }
    /* The folder's continued beside another version's save: written in the
       folder, never over the other unasked (New game asks). */
    if (kept[0] < 0 && kept[1] > 0) savewhere = 1;
    /* SIG_IGN survives exec and makes Linux discard a child's exit status. */
    static const i64 default_action[4];
    io(13 /* rt_sigaction */, 17 /* SIGCHLD */, default_action, 0, 8);
    begun = 1;
#endif
}

/* ---- the save ---- */

/* The save (floplib.h's flop_save): written by a child process, so that a
   floppy's slow write and the vfat driver's pause on close (the "flush"
   mount option udisks uses) never hold up a tick. The child writes the
   one slot and ends, its status where the save went: 0 beside the game,
   1 in the player's own folder (the disk refused it: write-protected,
   full), 2 nowhere. While one writes, the game does not ask for the next
   save, which the core keeps till it is asked: so two never write the
   file at once, and nothing waits but quitting, which writes the last
   itself. Once the disk has refused, the folder is tried first. */
#include "save-status.h"

static int dirty;                 /* bit w: a save went to place w this session */

static void saved(int st)
{
    int w = save_result(st);
    savefailed = w < 0;
    flop_saved(w);
    if (w == 1) savewhere = 1;
    if (w >= 0) dirty |= 1 << w;
}

/* Slot k of the file at path, the whole file made first if it is not
   there or not a save's size: 0, or -1. */
static int put_slot(char *path, const u8 *p, int k)
{
    int fd = sc(SYS_open, (i64)path, 1 /* O_WRONLY */, 0), both = 0, ok;
    i64 size;
    if (fd == -2) {               /* ENOENT: made, with its directories */
        for (char *c = path + 1; *c; c++)
            if (*c == '/') *c = 0, sc(83, (i64)path, 0755, 0), *c = '/';   /* mkdir; it may be there */
        fd = sc(SYS_open, (i64)path, 1 | 0x40 | 0x80, 0644);   /* O_CREAT | O_EXCL */
        both = 1;
    } else if (fd >= 0 && (size = sc(SYS_lseek, fd, 0, 2)) != 2 * FLOP_SLOT) {
        /* Complete B before touching a recoverable A. */
        if (size >= FLOP_SLOT && size < 2 * FLOP_SLOT) {
            if (io(18, fd, p, FLOP_SLOT, FLOP_SLOT) != FLOP_SLOT) {
                sc(SYS_close, fd, 0, 0);
                return -1;
            }
            if (k == 2)
                return sc(SYS_close, fd, 0, 0) < 0 ? -1 : 0;
        } else
            both = 1;
    }
    if (fd < 0) return -1;
    ok = both ? io(18, fd, p, FLOP_SLOT, 0) == FLOP_SLOT && io(18, fd, p, FLOP_SLOT, FLOP_SLOT) == FLOP_SLOT
              : io(18, fd, p, FLOP_SLOT, (i64)(k - 1) * FLOP_SLOT) == FLOP_SLOT;   /* pwrite64 */
    if (both && sc(77, fd, 2 * FLOP_SLOT, 0) < 0) ok = 0;                       /* ftruncate: a save's size exactly */
    return sc(SYS_close, fd, 0, 0) < 0 || !ok ? -1 : 0;
}

static int put_save(int k)
{
    for (int w = savewhere; w < 2; w++)
        if (*savepath[w] && !put_slot(savepath[w], saveslot, k)) return w;
    return 2;
}

static void write_save(int quitting)
{
    int k, st = 0;
    if (!begun) return;
    if (writer) {
        i64 r;
        do r = io(61 /* wait4 */, writer, &st, quitting ? 0 : 1, 0); while (r == -4);
        if (r == writer || r == -10 /* ECHILD */)
            writer = 0, saved(r < 0 ? -1 : st);
    }
    if (writer || !(k = flop_save(saveslot, quitting))) return;   /* still writing: the core keeps its save */
    if (k < 0) {                      /* the final checkpoint did not fit */
        if ((k = flop_save(saveslot, 0)) > 0)
            saved(put_save(k) << 8);  /* finish an earlier checkpoint, if any */
        savefailed = 1;
        return;
    }
    if (!quitting && (writer = sc(57, 0, 0, 0)) == 0)   /* fork: the child writes, and ends */
        sc(SYS_exit, put_save(k), 0, 0);
    if (writer <= 0) writer = 0, saved(put_save(k) << 8);
}

/* fsync of the file or directory at path: 0, or why not. EINVAL is a file
   system with nothing to force, which is no failure. */
static i64 force(const char *path)
{
    i64 fd = sc(SYS_open, (i64)path, 0x80000 /* O_RDONLY | O_CLOEXEC */, 0), r = fd;
    if (fd >= 0) r = sc(74 /* fsync */, fd, 0, 0), sc(SYS_close, fd, 0, 0);
    return r == -22 ? 0 : r;
}

/* A checkpoint leaves its save in the system's write cache, so play never
   waits for the drive. Quitting forces every place a save went this
   session to storage: the file, its data and its size, then the directory
   that holds its entry. A force that fails where the newest save is says
   the save failed; the game quits either way. */
static void keep(int quitting)
{
    write_save(quitting);
    if (quitting)
        for (int w = 0; w < 2; w++)
            if (dirty >> w & 1) {
                char *p = savepath[w], *s = p, c;
                while (*s) s++;
                while (s > p && s[-1] != '/') s--;
                i64 r = force(p);
                c = *s, *s = 0;
                r |= force(*p ? p : ".");
                *s = c;
                if (r && dirty >> w == 1) savefailed = 1;   /* the newest save's place */
            }
}

/* ---- the program ---- */

/* Whether the n bytes at f spell the string s. */
static int is(const u8 *f, int n, const char *s)
{
    int j = 0;
    while (j < n && f[j] == (u8)s[j]) j++;
    return j == n && !s[j];
}

/* ---- the loop's steps ---- */

static u64 next, retry_sound;     /* when the next tick is due; when to try the sound again */
static u32 shown, cursor, waited; /* the screen asked for, the cursor shown; the game waiting, not in front */
static u32 arrowed;               /* the cursor is the core's arrow, or would be but for a pad in hand */
static struct pointer mouse;
#if FLOP_SIZED && !defined FLOP_DEV
static int ahead, done;           /* the next tick ticked already, under the last stage; the core asked to quit */
#endif

/* The window's events and the sound's; 1 if the game runs (in front),
   0 if it waits. */
static int devices(void)
{
    if (asked) quit(0);           /* asked to end from outside: as from the menu, saving */
    events();
    if (pfd < 0 && now() >= retry_sound) {
        sound();
        retry_sound = now() + 2000000000ul;
    }
    if (pfd >= 0) {
        int connecting = chan == ~0u;
        pump();
        if (connecting && chan != ~0u) stream_ready();
        else if (connecting && now() >= retry_sound) disconnect_sound();
    }
    return front && mapped;
}

/* What the devices did, for the tick. */
static void gather(void)
{
    if (waited) waited = 0, next = now();
    for (int i = 0; i < 32; i++) in.keys[i] = held[i] | tapped[i], tapped[i] = 0;
    in.mouse = (u8)(buttons | btapped);
    btapped = 0;
    in.x = in.y = 0;
    if (!grabbed && want & FLOP_WANT_POINTER && seen) {   /* the system's pointer, in the picture */
        in.mouse |= FLOP_MOUSE_AT | (arrowed ? FLOP_MOUSE_SHOWN : 0);
        in.x = ax;
        in.y = ay;
    }
    in.wheel = (int8_t)(wheel < -127 ? -127 : wheel > 127 ? 127 : wheel);
    wheel -= in.wheel;
    pad_poll(&in);
    if (pointer_hides(&mouse, &in, !grabbed && seen, wx, wy) && in.mouse & FLOP_MOUSE_AT) in.x = -1;   /* hidden */
#if FLOP_TIMED
    ft = fc_tick(&ck, (i64)now(), (i64)made);   /* the tick gathered for is ticked next */
    core_sound = 0;
#endif
}

/* The tick gathered for: a timed core's flop_time, then flop_tick. */
static int tick(void)
{
#if FLOP_TIMED
    flop_time(ft);
    made += FLOP_SAMPLES;
    core_sound = 1;
#endif
    int done = flop_tick(&in, fr.px, au.s);
    flop_gain(au.s);              /* the game's gain, GAME_GAIN (base/gain.h) */
    return done;
}

static void cursor_is(u32 cur)
{
    u32 ca[4] = { 2 | 4 << 16, wid, 0x4000, cur };   /* ChangeWindowAttributes: cursor */
    if (cur != cursor) xsend(ca, sizeof ca);
    cursor = cur;
}

/* Ready for a tick: 1, the devices gathered. Not in front: no grab and
   no tick; silence a tick, which keeps the stream going, and the last
   picture again where the window needs it; 0. */
static int ready(void)
{
    if (!devices()) {
#if FLOP_TIMED
        ck.held = 1;
#endif
        ungrab();
        if (mouse.hidden) mouse.hidden = 0, cursor_is(0);   /* the desktop's mouse again */
        if (redraw) {
            redraw = 0;
            again();
        }
        if (!waited) __builtin_memset(au.s, 0, sizeof au.s);
        waited = 1;
        if (chan != ~0u) psound(0);
        i64 ts[2] = { 0, 1000000000 / FLOP_HZ };
        sc(SYS_clock_nanosleep, 1, 0, (i64)ts);
        return 0;
    }
    gather();
    return 1;
}

#if FLOP_SIZED && !defined FLOP_DEV
/* The same at once, under the last stage: 0 if the game waits, which
   the next turn of the loop sees to. */
static int ready_now(void)
{
    if (!devices()) return 0;
    gather();
    return 1;
}
#endif

/* After a tick: what the core asks for: the save, the screen, the
   cursor, the grab, each pad's feel. */
static void ticked(void)
{
    keep(0);                      /* an arrival's save, written as the game goes on */
    in.dx = in.dy = 0;
    u32 was = want;
    want = screen_want(&sk, flop_want(), most);
    for (int i = 0; i < FLOP_PADS; i++)   /* what the core asks of each pad */
        if (in.pads >> i & 1) {
            struct flop_feel f;
            flop_feel((u32)i, &f);
            pad_feel(i, &f);
        }
    if ((want & 0xff01) != shown) screen(shown = want & 0xff01);
    u32 cur = want & FLOP_WANT_MOUSE ? blank : want & FLOP_WANT_POINTER ? pointer() : 0;
    cur = want & FLOP_WANT_POINTER && !cur ? blank : cur;   /* no arrow: the core draws its own */
    arrowed = cur && cur != blank;
    cursor_is(mouse.hidden ? blank : cur);
    if (!(want & FLOP_WANT_MOUSE))
        ungrab();
    else if (!grabbed && (!(want & 1) || arm || (inside && was & FLOP_WANT_POINTER)))
        grab();
    in.ntyped = 0;
}

/* Steer the clock: a fuller buffer than the target slows the ticks; and
   wait for the next tick's time. */
static void pace(void)
{
    i64 e = pfd >= 0 ? fill - TARGET : 0;
    if (e > 8192) {               /* a backlog, after the output stalled: drop it */
        psend(flush, 35);
        e = 0;
    }
    if (e < -8192) e = -8192;
    next += 1000000000 / FLOP_HZ + e * 16;
    u64 t = now();
    if ((i64)(t - next) > 100000000) next = t;
    i64 ts[2] = { next / 1000000000, next % 1000000000 };
    while (sc(SYS_clock_nanosleep, 1, 1, (i64)ts) == -4) {}
}

static void run(void)
{
    char *d = env_get("DISPLAY"), *a = env_get("XAUTHORITY"), *h = env_get("HOME");
    char num[8], *n = num;
    static u8 xa[8192];
    int i;
#if FLOP_TIMED
    fc_init(&ck, FLOP_RATE);
#endif

    {   /* asked to end from outside (ask_end); SA_RESTORER | SA_RESTART: a slow call goes on after it */
        static const i64 end[4] = { (i64)ask_end, 0x14000000, (i64)flop_restore, 0 };
        for (i = 1; i <= 15; i += i == 2 ? 13 : 1)    /* SIGHUP, SIGINT, SIGTERM */
            io(13 /* rt_sigaction */, i, end, 0, 8);
    }

    /* The display: ":N" or ":N.S"; the socket is the abstract name
       /tmp/.X11-unix/XN, or failing that the file of that name, as libxcb
       dials it: a server whose /tmp/.X11-unix it cannot write listens on
       the name alone (Xvfb under WSL, where WSLg mounts it read-only). */
    if (!d) die();
    while (*d && *d != ':') d++;
    if (*d) d++;
    while (*d >= '0' && *d <= '9' && n < num + 7) *n++ = *d++;
    *n = 0;
    xfd = dial(join("@/tmp/.X11-unix/X", num), 0);
    if (xfd < 0) xfd = dial(join("/tmp/.X11-unix/X", num), 0);
    if (xfd < 0) die();

    /* The cookie: the first MIT-MAGIC-COOKIE-1 for this display number that
       is either for any host or local to this one, by its name. An entry is
       a family, then four counted fields: address, number, name, data. */
    static char uts[6 * 65];      /* uname: the host's name is the second */
    sc(SYS_uname, (i64)uts, 0, 0);
    u32 setup[3 + 5 + 4] = { 'l' | 11 << 16, 0, 0 };
    if (!a && h) a = join(h, "/.Xauthority");
    int len = a ? slurp(a, xa, sizeof xa) : 0;
    for (int k = 0; k + 2 <= len;) {
        int fam = xa[k] << 8 | xa[k + 1], o[4], l[4];
        k += 2;
        for (i = 0; i < 4 && k + 2 <= len; i++) {
            l[i] = xa[k] << 8 | xa[k + 1];
            o[i] = k + 2;
            k += 2 + l[i];
        }
        if (i < 4 || k > len) break;
        if ((fam == 65535 || (fam == 256 && is(xa + o[0], l[0], uts + 65)))
            /* FamilyWild, or FamilyLocal for this host */
            && is(xa + o[1], l[1], num) && is(xa + o[2], l[2], "MIT-MAGIC-COOKIE-1")
            && l[3] == 16) {
            setup[1] = 18 << 16;
            setup[2] = 16;
            u8 *s = (u8 *)(setup + 3);
            for (i = 0; i < 18; i++) s[i] = xa[o[2] + i];
            for (i = 0; i < 16; i++) s[20 + i] = xa[o[3] + i];
            break;
        }
    }
    put(xfd, setup, setup[2] ? sizeof setup : 12);
    get(rb, 8);
    if (rb[0] != 1) die();
    get(rb + 8, *(u16 *)(rb + 6) * 4);
    u32 base = *(u32 *)(rb + 12);
    u8 *f = rb + 40 + (*(u16 *)(rb + 24) + 3) / 4 * 4, *s = f + rb[29] * 8;
    root = *(u32 *)s;
    u32 sw = *(u16 *)(s + 20), sh = *(u16 *)(s + 22);
    visual = *(u32 *)(s + 32);
    u32 bpp = 0;
    depth = s[38];
    /* The pixels go up as 0x00RRGGBB in little-endian 32-bit words: refuse
       a root of any other depth, size or byte order. */
    for (; f < s; f += 8)
        if (f[0] == depth) bpp = f[1];
    if (rb[30] || bpp != 32 || (depth != 24 && depth != 32)) die();
    wid = base + 1, pix = base + 2, gc = base + 3, pic = base + 4, wpic = base + 5;
    blank = base + 6;             /* the blank cursor, and its pixmap and GC at +7 and +8; the
                                     arrow's two cursors at +9 and +10, its pixmap, GC and picture
                                     at +11 to +13; the pixmap between whole scales and its
                                     picture at +14 and +15 (resize) */
    mw = sw, mh = sh;
    /* The keyboard's layout, for what is typed: GetKeyboardMapping, from
       the setup's lowest keycode to its highest. */
    u32 lo = rb[34], hi = rb[35];

    /* RENDER: the picture format of the root visual. */
    render = xext("RENDER", 6);
    u32 rq[3] = { render | 0 << 8 | 3 << 16, 0, 11 };
    xsend(rq, 12);
    xreply();
    u32 pq = render | 1 << 8 | 1 << 16;
    xsend(&pq, 4);
    xreply();
    /* and the one for the arrow: 32 bits, direct, alpha on top, then red */
    for (u32 k = 0; k < *(u32 *)(rb + 8); k++) {
        u8 *a = rb + 32 + k * 28;
        if (a[4] == 1 && a[5] == 32 && *(u16 *)(a + 8) == 16 && *(u16 *)(a + 20) == 24 && *(u16 *)(a + 22) == 255)
            argb = *(u32 *)a;
    }
    u8 *p = rb + 32 + *(u32 *)(rb + 8) * 28;
    u32 nd = *(u32 *)p;
    p += 8;
    while (nd--) {
        u32 nv = *(u16 *)(p + 2);
        p += 8;
        while (nv--) {
            if (*(u32 *)p == visual) fmt = *(u32 *)(p + 4);
            p += 8;
        }
    }
    if (!fmt) die();

    /* BIG-REQUESTS: a frame is longer than a 16-bit request length. */
    u32 big = xext("BIG-REQUESTS", 12) | 1 << 16;
    xsend(&big, 4);
    if (*(u32 *)(xreply() + 8) < sizeof fr.put / 4 + FLOP_W * FLOP_H) die();
#if FLOP_SIZED
    maxreq = *(u32 *)(rb + 8);
#endif

    xfixes = xext("XFIXES", 6);
    u32 fq[3] = { xfixes | 0 << 8 | 3 << 16, 4, 0 };
    xsend(fq, 12);
    xreply();

    /* XKB's detectable autorepeat: a held key sends presses, not the core
       protocol's release-press pairs, which can straddle a tick. */
    u32 xkb = xext("XKEYBOARD", 9);
    u32 ku[2] = { xkb | 0 << 8 | 2 << 16, 1 };          /* UseExtension 1.0 */
    xsend(ku, 8);
    xreply();
    u32 kf[7] = { xkb | 21 << 8 | 7 << 16, 0x100, 1, 1, 0, 0, 0 };   /* PerClientFlags */
    xsend(kf, sizeof kf);
    xreply();
    /* The monitor the pointer is on, by XINERAMA, which Xwayland and
       RandR answer; with none, the whole root. */
    u32 qp[2] = { 38 | 2 << 16, root };              /* QueryPointer */
    xsend(qp, 8);
    int px = *(short *)(xreply() + 16), py = *(short *)(rb + 18);
    if (named(98, "XINERAMA", 8)[8]) {
        u32 qs = rb[9] | 5 << 8 | 1 << 16;          /* QueryScreens */
        xsend(&qs, 4);
        xreply();
        for (u32 k = *(u32 *)(rb + 8), j = 0; j < k && j < 1000; j++) {
            short *r = (short *)(rb + 32 + 8 * j);
            if (!j || (px >= r[0] && py >= r[1] && px < r[0] + (u16)r[2] && py < r[1] + (u16)r[3]))
                mx = r[0], my = r[1], mw = (u16)r[2], mh = (u16)r[3];
        }
    }
    rpx = px - mx, rpy = py - my;
    state = atom("_NET_WM_STATE", 13);
    full = atom("_NET_WM_STATE_FULLSCREEN", 24);
    u32 icon = atom("_NET_WM_ICON", 12), protocols = atom("WM_PROTOCOLS", 12);
    closer = atom("WM_DELETE_WINDOW", 16);
    if (lo >= 8 && hi >= lo) {
        u32 km[2] = { 101 | 2 << 16, lo | (hi - lo + 1) << 8 };
        xsend(km, 8);
        xreply();
        u32 per = rb[1], *ks = (u32 *)(rb + 32);
        for (u32 c = lo; c <= hi && per; c++, ks += per)
            keysym[c][0] = ks[0], keysym[c][1] = per > 1 && ks[1] ? ks[1] : ks[0];
    }

    /* The largest window that fits the monitor with room for a frame
       and a panel. */
    most = mw / FLOP_W < (mh - 64) / FLOP_H ? mw / FLOP_W : (mh - 64) / FLOP_H;
    /* The data file as far as its first section, the card, before the window,
       which opens on it (../base/card.c): as the core's settings start,
       fullscreen and as large as fits. The rest is read with the window
       up, the card showing how far the read has gone; then the world is
       built, about a quarter of a second, under the finished card. */
    data_open();
    want = (most ? most : 1) << 8;
    u32 opened = want;
    /* The window: the size the core asks for, centred on the monitor,
       which the window manager is told is ours to place (WM_NORMAL_HINTS),
       and fullscreen there from the start unless they ask for a window:
       made the monitor's size, the window manager would take it for
       maximized, and keep it so when it leaves fullscreen. Its name and
       class; then mapped. Its icon is the data file's, once it is read. */
    u32 s0 = want >> 8 & 255, ww = FLOP_W * s0, wh = FLOP_H * s0;
    int wx = mx + ((int)mw - (int)ww) / 2, wy = my + ((int)mh - (int)wh) / 2;
    u32 cw[10] = { 1 | 10 << 16, wid, root, (u16)wx | (u32)wy << 16, ww | wh << 16, 1 << 16, 0,
                   0x802, 0, 0x22807f };
    xsend(cw, sizeof cw);
    window_seq = seq;
    u32 nm[6 + (sizeof GAME_NAME + 2) / 4] = { 18 | (u32)(sizeof nm / 4) << 16, wid, 39, 31, 8, sizeof GAME_NAME - 1 };
    __builtin_memcpy(nm + 6, GAME_NAME "\0\0", sizeof nm - 24);     /* WM_NAME, padded to its words */
    xsend(nm, sizeof nm);
#define CLASS GAME_ID "\0" GAME_NAME                                /* WM_CLASS: its instance, its class */
    u32 cl[6 + (sizeof CLASS + 3) / 4] = { 18 | (u32)(sizeof cl / 4) << 16, wid, 67, 31, 8, sizeof CLASS };
    __builtin_memcpy(cl + 6, CLASS, sizeof CLASS);
    xsend(cl, sizeof cl);
    u32 hints[18] = { 1 | 4 | 16, (u32)wx, (u32)wy, ww, wh, FLOP_W, FLOP_H };
    prop(40, 41, 18, hints);                        /* WM_NORMAL_HINTS: US and P position, min size */
    if (!(want & 1)) prop(state, 4, 1, &full);      /* _NET_WM_STATE: fullscreen, from the start */
    prop(protocols, 4, 1, &closer);                 /* WM_PROTOCOLS: the window manager asks us to close */
    /* The blank cursor: a 1 by 1 pixmap of depth 1, cleared by a GC's
       default foreground, 0, as source and mask. */
    u32 bp[4] = { 53 | 1 << 8 | 4 << 16, blank + 1, root, 1 | 1 << 16 };
    xsend(bp, sizeof bp);
    u32 bg[4] = { 55 | 4 << 16, blank + 2, blank + 1, 0 };
    xsend(bg, sizeof bg);
    u32 bf[5] = { 70 | 5 << 16, blank + 1, blank + 2, 0, 1 | 1 << 16 };
    xsend(bf, sizeof bf);
    u32 bc[8] = { 93 | 8 << 16, blank, blank + 1, blank + 1, 0, 0, 0, 0 };
    xsend(bc, sizeof bc);
    u32 map[2] = { 8 | 2 << 16, wid };
    xsend(map, 8);
    u32 cp[4] = { 53 | depth << 8 | 4 << 16, pix, root, FLOP_W | FLOP_H << 16 };
    xsend(cp, sizeof cp);
    frame_seq = seq;
    u32 cg[4] = { 55 | 4 << 16, gc, pix, 0 };
    xsend(cg, sizeof cg);
    u32 c1[5] = { render | 4 << 8 | 5 << 16, pic, pix, fmt, 0 };
    xsend(c1, sizeof c1);
    c1[1] = wpic, c1[2] = wid;
    xsend(c1, sizeof c1);
#if FLOP_SIZED                    /* the card first, at the game's own size, scaled to the window */
    pw = FLOP_W, ph = FLOP_H;
    u32 sf[5] = { render | 30 << 8 | 5 << 16, pic, 8, 0, 0 };
    __builtin_memcpy(sf + 3, "bilinear", 8);
    xsend(sf, sizeof sf);         /* SetPictureFilter */
    bands_start();
#endif
    resize(ww, wh);

    fr.put[0] = 72 | 2 << 8;      /* length 0: the real one follows */
    fr.put[1] = sizeof fr.put / 4 + FLOP_W * FLOP_H;
    fr.put[2] = pix;
    fr.put[3] = gc;
    fr.put[4] = FLOP_W | FLOP_H << 16;
    fr.put[6] = depth << 8;

    show();
    data();
    flop_screen(most);
    flop_init();
    static u32 ic[2 + 64 * 64 + 2 + 32 * 32];
    u32 *q = ic;
    for (u32 side = 64; side >= 32; side /= 2) {
        const void *src = flop_icon(side);
        if (!src) continue;
        *q++ = side, *q++ = side;
        __builtin_memcpy(q, src, side * side * 4);
        q += side * side;
    }
    if (q > ic) prop(icon, 6, q - ic, ic);          /* _NET_WM_ICON, CARDINAL */
#ifdef FLOP_DEV
    /* The tools begin; and whatever they re-enter is ticked through
       unseen under the finished card. */
    flop_dev_begin();
    started = 1;
    while (flop_dev_ahead()) {
#if FLOP_SIZED
        flop_dev_before_sized(&in, fr.px, pw, ph, 0, 0);
#else
        flop_dev_before(&in, fr.px, 0, 0);
#endif
        flop_tick(&in, fr.px, au.s);
    }
#endif
    want = screen_want(&sk, flop_want(), most);

    next = now();
    shown = opened & 0xff01;      /* the settings', if not as it opened */
#ifdef FLOP_DEV
    u64 second = next;
    u32 frames = 0, ns = 0, fps = 0;
#endif
    for (;;) {
#if FLOP_SIZED && !defined FLOP_DEV
        if (!ahead) {             /* not ticked already, under the last picture's last stage */
            if (!ready()) continue;
            layout();             /* the window's size, for this tick's picture */
            done = tick();
        }
        ahead = 0;
        ticked();
        stages(fr.px, ph, FLOP_STAGES - 1);   /* the picture the tick kept, but its last stage, on every thread */
        if (chan != ~0u) psound(1);   /* the tick's sound, before the next tick's */
        /* Behind the clock: the next tick begins on this thread while the
           others draw the last stage (floplib.h), and the picture shows
           when both are done. Never at a new size, which the last stage
           draws at. */
        u32 fw, fh;
        fit(&fw, &fh);
        if (!done && workers && fw == pw && fh == ph && (i64)(now() + last_took - next - 1000000000 / FLOP_HZ) >= 0) {
            last_begin(fr.px);
            if (ready_now()) done = tick(), ahead = 1;
            last_end();
        } else
            stages_last(fr.px);
        show();
        if (done && !ahead) quit(0);
        pace();
#else
        if (!ready()) continue;
#ifdef FLOP_DEV
#if FLOP_TIMED
        flop_dev_time(ft);        /* what the tick's flop_time will be, for the session */
#endif
#if FLOP_SIZED
        int hold = flop_dev_before_sized(&in, fr.px, pw, ph, ns, fps);   /* before the clock starts */
        if (!hold) layout();      /* held, the bands draw the last tick's picture again, at its size */
#else
        int hold = flop_dev_before(&in, fr.px, ns, fps);   /* before the clock starts */
#endif
        u64 t0 = now();
        int done = hold ? 0 : tick();
        if (hold) __builtin_memset(au.s, 0, sizeof au.s);  /* held by the tools: silence */
#else
        int done = tick();
#endif
#if FLOP_SIZED
        stages(fr.px, ph, FLOP_STAGES);   /* the picture the tick kept, drawn on every thread */
#endif
        ticked();
#ifdef FLOP_DEV
        u64 t1 = now();
        ns = t1 - t0;
        frames++;
        if (t1 - second >= 1000000000) fps = frames, frames = 0, second = t1;
#if FLOP_SIZED
        flop_dev_after_sized(fr.px, pw, ph);   /* what the tools draw over it */
#else
        flop_dev_after(fr.px);    /* what the tools draw over it */
#endif
#endif
        show();
        if (chan != ~0u) psound(1);
        if (done) quit(0);
        pace();
#endif
    }
}

void start(i64 *sp);
void start(i64 *sp)
{
    env = (char **)(sp + sp[0] + 2);
    run();
    quit(0);
}

__asm__(".globl _start\n_start:\n"
        "mov %rsp, %rdi\n"
        "and $-16, %rsp\n"
        "call start\n");
