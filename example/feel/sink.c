/* sink.c: the Linux shell's DualSense haptics over USB (../../linux/hap.c)
   against a stand-in for the controller's sound card, which sink, beside
   this file, makes: a sound server of its own with a null sink whose
   sysfs.path lies under a made-up USB device. A hosted program: it gives
   hap.c what main.c and pad.c give it, the system calls by the C library's
   syscall(), and a DualSense on USB in slot 0 made of nothing but its
   session, whose hidraw node (hidraw7) is a link under USB (readlink is
   answered here, from the command line).

     sink USB SECONDS [TRACE]

   For SECONDS' worth of the game's ticks, on main.c's clock, the core's waveform for a DualSense
   (here a triangle of 100 Hz on the left actuator and of 50 Hz on the
   right, at 3 kHz) through ds5_feel and hap_feel, as the shell does each
   tick. Then one line: "external" and whether the sound card was taken,
   its rate, the frames written to it, and hap.c's looks; then, once the
   server played, the ticks hap.c dropped and the ticks of silence it
   added, and the latest a tick was, in ms. TRACE, a file: each tick's
   lateness in ns, credit, mean held and frames written. */

#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "../../floplib.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long u64;
typedef long i64;

#include "../../base/ds5.c"

#define DONTWAIT MSG_DONTWAIT
#define NOSIGNAL MSG_NOSIGNAL
#define NONBLOCK SOCK_NONBLOCK

static char hidlink[512];

/* main.c's: the system calls, and readlink of the stand-in's hidraw node. */
static i64 sc(i64 n, i64 a, i64 b, i64 c)
{
    if (n == SYS_readlink && !strcmp((const char *)a, "/sys/class/hidraw/hidraw7")) {
        i64 m = (i64)strlen(hidlink);
        if (m > c) m = c;
        memcpy((char *)b, hidlink, (size_t)m);
        return m;
    }
    long r = syscall(n, a, b, c);
    return r < 0 ? -errno : r;
}

static unsigned long written;    /* bytes of frames sent the server */

static i64 io(i64 n, i64 fd, const void *p, i64 len, i64 flags)
{
    long r = syscall(n, fd, p, len, flags, 0, 0);
    const unsigned char *b = p;
    if (n == SYS_sendto && r == len && len > 20 && (b[4] & b[5] & b[6] & b[7]) != 255)   /* a block of frames */
        written += (unsigned long)(len - 20);
    return r < 0 ? -errno : r;
}

static char *env_get(const char *k) { return getenv(k); }
static struct { u16 family; char path[108]; } sa;

static char *join(const char *a, const char *b)
{
    if (strlen(a) + strlen(b) >= sizeof sa.path) return 0;
    return strcat(strcpy(sa.path, a), b);
}

static int dial(const char *joined, int flags)
{
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | flags, 0);
    sa.family = AF_UNIX;
    if (fd < 0 || !joined || connect(fd, (void *)&sa, (socklen_t)(2 + strlen(joined) + 1)) < 0) {
        if (fd >= 0) close(fd);
        return -1;
    }
    return fd;
}

static int slurp(const char *path, void *buf, int cap)
{
    FILE *f = path ? fopen(path, "rb") : 0;
    int n = f ? (int)fread(buf, 1, (size_t)cap, f) : 0;
    if (f) fclose(f);
    return n;
}

static u64 now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (u64)t.tv_sec * 1000000000ul + (u64)t.tv_nsec;
}

static u32 be(u32 x) { return __builtin_bswap32(x); }
static u32 ld(const u8 *p)
{
    u32 x;
    memcpy(&x, p, 4);
    return be(x);
}

/* pad.c's */
static char *padnum(char *e, int n, const char *tail)
{
    if (n >= 10) *e++ = (char)('0' + n / 10);
    *e++ = (char)('0' + n % 10);
    do *e++ = *tail; while (*tail++);
    return e;
}

static struct pad { int ds, hidn; struct ds5 dsp; } pads[FLOP_PADS];

#include "../../linux/hap.c"

static void nothing(void *to, const uint8_t *r, uint32_t n) { (void)to, (void)r, (void)n; }

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    snprintf(hidlink, sizeof hidlink, "../..%s/%s:1.3/0003:054C:0CE6.0001/hidraw/hidraw7", argv[1],
             strrchr(argv[1], '/') + 1);
    int ticks = atoi(argv[2]) * FLOP_HZ;
    static int16_t w[2 * DS5_FRAMES];
    u64 t0 = now(), next = t0;
    uint32_t i = 0;
    pads[0].ds = 1, pads[0].hidn = 7;
    ds5_begin(&pads[0].dsp, 0, 0, 0, 0, 0, 0);
    FILE *tr = argc > 3 ? fopen(argv[3], "w") : 0;
    long dropped = 0, added = 0, late = 0;
    for (int t = 0; t < ticks; t++) {
        unsigned long w0 = written;
        long l = (long)(now() - next);
        if (l > late) late = l;
        for (int k = 0; k < DS5_FRAMES; k++, i++) {
            int l = (int)(i % 30), r = (int)(i % 60);   /* 3,000 frames a second: 100 Hz and 50 Hz */
            w[2 * k] = (int16_t)((l < 15 ? l : 30 - l) * 2400 - 18000);
            w[2 * k + 1] = (int16_t)((r < 30 ? r : 60 - r) * 1200 - 18000);
        }
        struct flop_feel f = { 0 };
        f.haptic = w;
        ds5_feel(&pads[0].dsp, &f, nothing, 0);
        int going = haps[0].going > 0;
        hap_feel(0);
        long wrote = (long)((written - w0) / DS5P_USB_FRAME), tick = (long)pads[0].dsp.nusb;
        if (going && tick) {
            if (wrote < tick) dropped++;
            added += (wrote - (wrote < tick ? 0 : tick)) / tick;
        }
        if (tr) fprintf(tr, "%d late %ld credit %d held %d wrote %ld\n", t, l, haps[0].credit, haps[0].held / 16, wrote);
        /* main.c's clock: the next tick at once if it is late, but more than
           a tenth of a second behind, from now. */
        next += 1000000000ul / FLOP_HZ;
        if ((i64)(now() - next) > 100000000) next = now();
        struct timespec ts = { (time_t)(next / 1000000000ul), (long)(next % 1000000000ul) };
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, 0) == EINTR) {}
    }
    printf("external %d rate %u frames %lu looks %d dropped %ld added %ld late %ld\n", pads[0].dsp.s.external,
           haps[0].rate, written / DS5P_USB_FRAME, haps[0].tries, dropped, added, late / 1000000);
    if (tr) fclose(tr);
    hap_end(0);
    return 0;
}
