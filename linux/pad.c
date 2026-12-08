/* pad.c: the Linux shell's gamepads, through evdev, by raw system calls.
   Included by main.c, which has sc(). pad_poll() once a tick fills the
   input's pads (floplib.h's flop_pad), each in the slot it took when it
   came, zeros in a slot with none; pad_lost() when the game comes back to
   the front, or goes from it; pad_rumble() each tick with the core's
   motors for each slot (flop_feel).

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
   end) takes the effect away, and the motors stop. */

#define EV_IOC(nr, len) (i64)((2ul << 30) | ((u64)(len) << 16) | ('E' << 8) | (nr))
#define EVIOCGID        EV_IOC(0x02, 8)        /* struct input_id: bus, vendor, product, version */
#define EVIOCGKEY       EV_IOC(0x18, 96)
#define EVIOCGBITKEY    EV_IOC(0x21, 96)       /* EVIOCGBIT(EV_KEY, 96) */
#define EVIOCGABS(c)    EV_IOC(0x40 + (c), 24)
#define EVIOCSFF        (i64)((1ul << 30) | (48ul << 16) | ('E' << 8) | 0x80)   /* _IOW: struct ff_effect */

static struct pad {
    int on, fd, num, xpad, fx, kind;          /* open; its eventN; fx: the rumble's effect id, once uploaded, or -1; FLOP_KIND_ */
    unsigned rum;                             /* the motors as last sent: flop_feel's heavy, light << 8 */
    unsigned held, tapped;                    /* bit k: BTN_SOUTH + k; 15 to 18 the d-pad's buttons */
    int v[0x16], lo[0x16], hi[0x16];          /* each axis, by ABS_ code, and its range */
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
    *d = (struct pad){ 0 };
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
        d->on = 1, d->num = n, d->fx = -1, d->tapped = 0;
        d->xpad = m >= 5 && __builtin_memcmp(link + m - 5, "/xpad", 5) == 0;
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
    for (int k = 0; k < FLOP_PADS; k++)
        if (pads[k].on) padclose(&pads[k]);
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
        while ((r = sc(0 /* read */, d->fd, (i64)ev, sizeof ev)) > 0)
            for (unsigned i = 0; i < r / sizeof ev[0]; i++) {
                int b, c = ev[i].code, v = ev[i].value;
                if (ev[i].type == 1 && (b = padkey(c)) >= 0) {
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
