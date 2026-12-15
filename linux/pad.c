/* pad.c: the Linux shell's gamepads, through evdev, by raw system calls.
   Included by main.c, which has sc(). pad_poll() once a tick fills the
   input's pads (floplib.h's flop_pad), each in the slot it took when it
   came, zeros in a slot with none; pad_lost() when the game comes back to
   the front, or goes from it, and as it ends; pad_feel() each tick with
   what the core asks of each slot's pad (flop_feel).

   Which devices: up to FLOP_PADS of /dev/input/eventN, N under 64, each
   with BTN_SOUTH, the first of the buttons the kernel's gamepad
   specification gives a gamepad (Documentation/input/gamepad.rst). That
   passes over keyboards and mice, some keyboards' joystick-like
   interfaces among them, and the cheap pads only hid-generic drives,
   whose buttons are in no known order. The user may open a pad and
   nothing else in /dev/input: systemd's 70-uaccess.rules gives the person
   at the seat every ID_INPUT_JOYSTICK device.

   Hotplug, both ways: with a slot free, it looks again once a second (64
   open()s, nearly all refused at once, or passed over as a pad it has);
   a pad pulled out fails its next read with ENODEV, and frees its slot.
   Looking once a second also covers a pad whose permission udev sets a
   moment after its node appears.

   Read by events: a press and release inside one tick still reaches the
   game, as the keyboard's taps do. If the kernel's queue overflowed
   (SYN_DROPPED), the whole state is asked for again.

   The places: the spec puts the face buttons by place, but xpad, the
   driver of most Xbox-style pads, is older than the rule and sends the
   left button (X) as BTN_NORTH and the top one (Y) as BTN_WEST; a pad
   whose driver is xpad has the two swapped back (unproven: no xpad pad
   has been read yet).

   Triggers: ABS_Z and ABS_RZ (xpad, hid-playstation), else ABS_HAT2Y and
   ABS_HAT2X (the spec), else the buttons BTN_TL2 and BTN_TR2 (hid-nintendo:
   a Switch pad's triggers are on or off). The d-pad: ABS_HAT0X and
   ABS_HAT0Y, or the BTN_DPAD_* buttons; both are read.

   Rumble: evdev's force feedback, which xpad, hid-playstation and
   hid-nintendo all give: one FF_RUMBLE effect uploaded (EVIOCSFF) with
   the core's two motors, then
   played by writing an EV_FF event; uploaded again over itself as the
   motors change, and stopped by another write when both are 0. It needs
   the device opened to write, which uaccess allows; one opened only to
   read, or a pad with no force feedback, refuses, and plays on still.
   Each upload lasts a second at most, should the game stall; closing the
   device (pad_lost, as the window goes from the front, or the game's
   end) takes the effect away, and the motors stop.

   A DualSense is read and driven through its own reports instead, by
   hidraw (../base/ds5.c), which gives what evdev's gamepad does not: the
   motion sensors, the touch points, the battery, the triggers' effects,
   the lights and the haptic waveform. Its hidraw node is the one whose
   HID device is its event device's: /sys/class/hidraw/hidrawM/device and
   /sys/class/input/eventN/device/device end in the same name. Over USB
   and Bluetooth alike, hid-playstation having switched a Bluetooth one to
   full reports, and it is asked again. The person at the seat may open it
   where a udev rule gives them the node (Steam's steam-devices, or
   ds5-native's udev/70-ds5-native.rules); where none does, the pad is read
   by evdev as any other, and rumbles by its force feedback.
   pad_feel gives each pad what the core asks of it; pad_lost stills a
   DualSense's motors, triggers and waveform before it lets it go, as
   closing hidraw would leave them as they were. Over USB, its waveform
   goes to its sound card, by the sound server (hap.c). */

#include "../base/ds5.c"

#if DS5_RATE
static void hap_feel(int k), hap_end(int k);   /* hap.c: a DualSense's haptics over USB */
#else
#define hap_feel(k) ((void)0)
#define hap_end(k) ((void)0)
#endif

#define EV_IOC(nr, len) (i64)((2ul << 30) | ((u64)(len) << 16) | ('E' << 8) | (nr))
#define EVIOCGID        EV_IOC(0x02, 8)        /* struct input_id: bus, vendor, product, version */
#define EVIOCGKEY       EV_IOC(0x18, 96)
#define EVIOCGBITKEY    EV_IOC(0x21, 96)       /* EVIOCGBIT(EV_KEY, 96) */
#define EVIOCGABS(c)    EV_IOC(0x40 + (c), 24)
#define EVIOCSFF        (i64)((1ul << 30) | (48ul << 16) | ('E' << 8) | 0x80)   /* _IOW: struct ff_effect */
#define HIDIOCGFEATURE(len) (i64)((3ul << 30) | ((u64)(len) << 16) | ('H' << 8) | 0x07)

static struct pad {
    int on, fd, num, xpad, fx, kind, vendor;  /* open; its eventN; fx: the rumble's effect id, once uploaded, or -1; FLOP_KIND_; USB's */
    unsigned rum;                             /* the motors as last sent: flop_feel's heavy, light << 8 */
    unsigned held, tapped;                    /* bit k: BTN_SOUTH + k; 15 to 18 the d-pad's buttons */
    int v[0x16], lo[0x16], hi[0x16];          /* each axis, by ABS_ code, and its range */
    int ds, hid, hidn;                        /* a DualSense read by hidraw, its node, and its number */
    struct ds5 dsp;
} pads[FLOP_PADS];
static int padwait;

/* Bit k of held, BTN_SOUTH + k, in floplib.h's bits; BTN_TL2 and BTN_TR2
   (8 and 9) are the triggers when there are no analogue ones. */
static const u16 padbit[19] = {
    FLOP_PAD_A, FLOP_PAD_B, 0, FLOP_PAD_Y, FLOP_PAD_X, 0, FLOP_PAD_LB, FLOP_PAD_RB, 0, 0,
    FLOP_PAD_BACK, FLOP_PAD_START, 0, FLOP_PAD_LS, FLOP_PAD_RS,
    FLOP_PAD_UP, FLOP_PAD_DOWN, FLOP_PAD_LEFT, FLOP_PAD_RIGHT,
};

/* A key's code as a bit of held, or -1. */
static int padkey(int code)
{
    return code >= 0x130 && code <= 0x13e ? code - 0x130 : code >= 0x220 && code <= 0x223 ? code - 0x220 + 15 : -1;
}

/* The whole state, asked of the kernel; 0 if the device is gone. */
static int padask(struct pad *d)
{
    u8 k[96];
    int c;
    if (sc(16 /* ioctl */, d->fd, EVIOCGKEY, (i64)k) < 0) return 0;
    d->held = 0;
    for (c = 0x130; c <= 0x223; c++)
        if (padkey(c) >= 0 && k[c >> 3] >> (c & 7) & 1) d->held |= 1u << padkey(c);
    for (c = 0; c < 0x16; c++) {
        int a[6] = { 0 };
        if (!(0x33003f >> c & 1)) continue;   /* the sticks, the triggers and the hats */
        if (sc(16, d->fd, EVIOCGABS(c), (i64)a) < 0) return 0;
        d->v[c] = a[0], d->lo[c] = a[1], d->hi[c] = a[2];
    }
    return 1;
}

/* Axis c, from its range to lo..hi; mid if the pad has no such axis. */
static int padaxis(const struct pad *d, int c, int lo, int hi)
{
    i64 r = d->hi[c] - d->lo[c];
    if (r <= 0) return lo + (hi - lo + 1) / 2;
    return lo + (int)((i64)(d->v[c] - d->lo[c]) * (hi - lo) / r);
}

static void padclose(struct pad *d)
{
    sc(3, d->fd, 0, 0);
    if (d->ds) sc(3, d->hid, 0, 0), hap_end((int)(d - pads));
    *d = (struct pad){ 0 };
}

static void padsend(void *to, const u8 *r, u32 n) { sc(1 /* write */, *(int *)to, (i64)r, n); }

/* path's link's last part, into name (64 bytes): its length, or 0. */
static int padlast(const char *path, char *name)
{
    char l[128];
    i64 m = sc(89 /* readlink */, (i64)path, (i64)l, sizeof l), s = m;
    while (s > 0 && l[s - 1] != '/') s--;
    if (m <= 0 || m - s >= 64) return 0;
    __builtin_memcpy(name, l + s, (u64)(m - s));
    return (int)(m - s);
}

/* n as decimal at e (under 100), and then tail: past the tail's nul. */
static char *padnum(char *e, int n, const char *tail)
{
    if (n >= 10) *e++ = (char)('0' + n / 10);
    *e++ = (char)('0' + n % 10);
    do *e++ = *tail; while (*tail++);
    return e;
}

/* Event device n is a DualSense: read and drive it by its hidraw node, if
   the person may open it. bus is evdev's: 3 USB, 5 Bluetooth. */
static void padhid(struct pad *d, int n, unsigned bus, unsigned product)
{
    char sys[48] = "/sys/class/input/event", hp[40] = "/sys/class/hidraw/hidraw", dev[16] = "/dev/hidraw";
    char a[64], b[64];
    static u8 cal[DS5P_FEATURE_CALIBRATION_SIZE], fw[DS5P_FEATURE_FIRMWARE_SIZE];
    int la, m, fd;
    padnum(sys + 22, n, "/device/device");
    if (!(la = padlast(sys, a))) return;
    for (m = 0; m < 64; m++) {
        padnum(hp + 24, m, "/device");
        if (padlast(hp, b) != la || __builtin_memcmp(a, b, (u64)la)) continue;
        padnum(dev + 11, m, "");
        fd = (int)sc(2 /* open */, (i64)dev, 2 | 0x800 | 0x80000 /* O_RDWR | O_NONBLOCK | O_CLOEXEC */, 0);
        if (fd < 0) return;                    /* not the person's: evdev, then */
        cal[0] = DS5P_FEATURE_CALIBRATION, fw[0] = DS5P_FEATURE_FIRMWARE;
        int nc = (int)sc(16, fd, HIDIOCGFEATURE(sizeof cal), (i64)cal);
        int nf = (int)sc(16, fd, HIDIOCGFEATURE(sizeof fw), (i64)fw);
        ds5_begin(&d->dsp, bus == 5, product == DS5P_EDGE, nc > 0 ? cal : 0, nc > 0 ? (u32)nc : 0, nf > 0 ? fw : 0,
                  nf > 0 ? (u32)nf : 0);
        sc(3, d->fd, 0, 0);                    /* its evdev node is not read */
        d->fd = -1;
        d->ds = 1, d->hid = fd, d->hidn = m;
        return;
    }
}

/* Look for pads for the free slots: event devices with BTN_SOUTH, but
   those already in a slot. */
static void padfind(void)
{
    char path[20] = "/dev/input/event", sys[48] = "/sys/class/input/event", link[64];
    int n, k;
    for (n = 0; n < 64; n++) {
        u8 b[96];
        char *e = path + 16, *s = sys + 22;
        struct pad *d = 0;
        for (k = FLOP_PADS; k--; )
            if (!pads[k].on) d = &pads[k];
            else if (pads[k].num == n) break;
        if (k >= 0) continue;                 /* in a slot already */
        if (!d) return;                       /* every slot taken */
        if (n >= 10) *e++ = *s++ = (char)('0' + n / 10);
        *e++ = *s++ = (char)('0' + n % 10);
        *e = 0;
        __builtin_memcpy(s, "/device/device/driver", 22);
        d->fd = (int)sc(2 /* open */, (i64)path, 2 | 0x800 | 0x80000 /* O_RDWR | O_NONBLOCK | O_CLOEXEC */, 0);
#if FLOP_TIMED
        { static const int mono = 1;   /* EVIOCSCLOCKID: events stamped by CLOCK_MONOTONIC, the shell's clock */
          if (d->fd >= 0) sc(16, d->fd, (i64)((1ul << 30) | (4ul << 16) | ('E' << 8) | 0xa0), (i64)&mono); }
#endif
        if (d->fd == -13)                     /* EACCES, not to write: no rumble, but read it still */
            d->fd = (int)sc(2, (i64)path, 0x800 | 0x80000, 0);
        if (d->fd < 0) continue;
        if (sc(16, d->fd, EVIOCGBITKEY, (i64)b) < 0 || !(b[0x130 >> 3] & 1 << (0x130 & 7)) || !padask(d)) {
            padclose(d);
            continue;
        }
        i64 m = sc(89 /* readlink */, (i64)sys, (i64)link, sizeof link);
        u16 id[4] = { 0 };
        sc(16, d->fd, EVIOCGID, (i64)id);
        d->kind = id[1] == 0x054c && (id[2] == 0x0ce6 || id[2] == 0x0df2) ? FLOP_KIND_DUALSENSE : FLOP_KIND_GENERIC;
        d->on = 1, d->num = n, d->fx = -1, d->tapped = 0, d->vendor = id[1];
        d->xpad = m >= 5 && __builtin_memcmp(link + m - 5, "/xpad", 5) == 0;
        if (d->kind == FLOP_KIND_DUALSENSE) padhid(d, n, id[0], id[2]);
    }
}

/* The pad, from what is held and where the axes are: XInput's twelve
   bytes, its kind and its middle button. */
static void padmake(struct pad *d, struct flop_pad *g)
{
    unsigned h = d->held | d->tapped, b = 0, k;
    int hx = d->v[0x10], hy = d->v[0x11];
    d->tapped = 0;
    if (d->xpad) h = (h & ~0x18u) | (h >> 1 & 8) | (h << 1 & 0x10);   /* BTN_NORTH and BTN_WEST back */
    for (k = 0; k < 19; k++)
        if (h >> k & 1) b |= padbit[k];
    b |= hy < 0 ? FLOP_PAD_UP : hy > 0 ? FLOP_PAD_DOWN : 0;
    b |= hx < 0 ? FLOP_PAD_LEFT : hx > 0 ? FLOP_PAD_RIGHT : 0;
    g->buttons = (u16)b;
    g->kind = (u8)d->kind;
    g->vendor = (u16)d->vendor;
    g->more = h >> 12 & 1 ? FLOP_MORE_HOME : 0;   /* BTN_MODE */
    g->lx = (int16_t)padaxis(d, 0, -32768, 32767);
    g->ly = (int16_t)~padaxis(d, 1, -32768, 32767);   /* up is +: -1 - y, in range both ways */
    g->rx = (int16_t)padaxis(d, 3, -32768, 32767);
    g->ry = (int16_t)~padaxis(d, 4, -32768, 32767);
    g->lt = (u8)(d->hi[2] > d->lo[2] ? padaxis(d, 2, 0, 255) : d->hi[0x15] > d->lo[0x15] ? padaxis(d, 0x15, 0, 255) : h >> 8 & 1 ? 255 : 0);
    g->rt = (u8)(d->hi[5] > d->lo[5] ? padaxis(d, 5, 0, 255) : d->hi[0x14] > d->lo[0x14] ? padaxis(d, 0x14, 0, 255) : h >> 9 & 1 ? 255 : 0);
}

/* Back in front: what the kernel queued meanwhile was pressed in another
   window. Let them go, and ask afresh at the next poll. */
static void pad_lost(void)
{
    for (int k = 0; k < FLOP_PADS; k++) {
        if (pads[k].ds) ds5_still(&pads[k].dsp, padsend, &pads[k].hid);
        if (pads[k].on) padclose(&pads[k]);
    }
    padwait = 0;
}

/* Slot n's motors, m as flop_feel's: the heavy one, the light one << 8.
   struct ff_effect, as u16s: its type FF_RUMBLE, its id (-1 for a new
   one, which the kernel writes back), the replay's length in ms, and the
   rumble's strong and weak magnitudes at bytes 16 and 18. */
static void pad_rumble(int n, unsigned m)
{
    static u16 fx[24] = { 0x50, 0, 0, 0, 0, 1000 };
    struct { i64 t[2]; u16 type, code; int value; } ev = { { 0, 0 }, 0x15 /* EV_FF */, 0, 0 };
    struct pad *d = &pads[n];
    m &= 0xffff;
    if (!d->on || m == d->rum) return;
    d->rum = m;
    if (m) {
        fx[1] = (u16)d->fx;
        fx[8] = (u16)((m & 255) * 257);
        fx[9] = (u16)((m >> 8 & 255) * 257);
        if (sc(16, d->fd, EVIOCSFF, (i64)fx) < 0) return;
        d->fx = (short)fx[1];
    }
    if (d->fx < 0) return;
    ev.code = (u16)d->fx;
    ev.value = m != 0;
    sc(1 /* write */, d->fd, (i64)&ev, sizeof ev);
}

/* What the core asks of slot n's pad (flop_feel): a DualSense's own
   reports, or any other's motors. */
static void pad_feel(int n, const struct flop_feel *f)
{
    if (pads[n].ds) ds5_feel(&pads[n].dsp, f, padsend, &pads[n].hid), hap_feel(n);
    else pad_rumble(n, f->heavy | (unsigned)f->light << 8);
}

static void pad_poll(struct flop_input *in)
{
    static struct { i64 t[2]; u16 type, code; int value; } ev[64];
    int k, free = 0;
    for (k = 0; k < FLOP_PADS; k++) free |= !pads[k].on;
    if (free && padwait-- <= 0) {
        padwait = FLOP_HZ - 1;                  /* once a second */
        padfind();
    }
    in->pads = 0;
    for (k = 0; k < FLOP_PADS; k++) {
        struct pad *d = &pads[k];
        i64 r = 0;
        int dropped = 0;
        in->pad[k] = (struct flop_pad){ 0 };
        if (!d->on) continue;
        if (d->ds) {                          /* a DualSense: its reports, each read whole */
            static u8 rep[128];
            while ((r = sc(0, d->hid, (i64)rep, sizeof rep)) > 0) ds5_read(&d->dsp, rep, (u32)r);
            if (r != -11) {                   /* gone */
                padclose(d);
                continue;
            }
            ds5_pad(&d->dsp, &in->pad[k]);
            in->pads |= (u8)(1u << k);
#if FLOP_TIMED                                /* its presses as they are read: its report's own time is unused */
            static u16 was[FLOP_PADS];
            for (u32 c = was[k] ^ in->pad[k].buttons, bit; c; c &= c - 1)
                bit = c & -c, pad_stamp(k, bit, !!(in->pad[k].buttons & bit), (i64)now());
            was[k] = in->pad[k].buttons;
#endif
            continue;
        }
        while ((r = sc(0 /* read */, d->fd, (i64)ev, sizeof ev)) > 0)
            for (unsigned i = 0; i < r / sizeof ev[0]; i++) {
                int b, c = ev[i].code, v = ev[i].value;
                if (ev[i].type == 1 && (b = padkey(c)) >= 0) {
#if FLOP_TIMED                                /* each press by its own time (EVIOCSCLOCKID's) */
                    unsigned bb = d->xpad && (b == 3 || b == 4) ? 7 - b : b;   /* BTN_NORTH and BTN_WEST back, as padmake */
                    if (bb < 19 && padbit[bb] && v != 2)
                        pad_stamp(k, padbit[bb], v != 0, ev[i].t[0] * 1000000000l + ev[i].t[1] * 1000l);
#endif
                    if (v) d->held |= 1u << b, d->tapped |= 1u << b;
                    else d->held &= ~(1u << b);
                } else if (ev[i].type == 3 && c < 0x16)
                    d->v[c] = v;
                else if (ev[i].type == 0 && c == 3)
                    dropped = 1;              /* SYN_DROPPED: the queue overflowed */
            }
        /* Not EAGAIN: gone (ENODEV), or worse. After an overflow, the state
           is asked for once the queue is empty, so it is as new as can be. */
        if (r != -11 || (dropped && !padask(d))) {
            padclose(d);
            continue;
        }
        padmake(d, &in->pad[k]);
        in->pads |= (u8)(1u << k);
    }
}
