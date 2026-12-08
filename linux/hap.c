/* hap.c: a DualSense's haptics over USB, for the Linux shell, through the
   sound server as the game's own sound goes. Over USB the controller is a
   sound card too, its four channels the speaker's two and the actuators'
   two (../ds5/ds5p.h); the server has it as a sink. Included by main.c
   after its sound, whose names it uses, where the game plays a waveform
   (GAME_HAPTICS); pad.c calls hap_feel after each DualSense's ds5_feel, and
   hap_end as it lets one go.

   Found by the controller it belongs to: the sink whose sysfs.path lies
   under the USB device the controller's hidraw node lies under
   (/sys/class/hidraw/hidrawN is a link into it: the device, then its
   interface, its HID device, "hidraw" and the node). Each DualSense on USB
   in a slot has its own connection to the server, at protocol version 13,
   the first to give a sink's properties and the last before its ports'
   lists, so every sink in the list has the same fifteen fields. Once it is
   named (PipeWire knows its sinks only then), it asks for the sinks, takes its controller's if that has four channels, and
   makes a stream on it at the sink's own rate and channel map, so that the
   server neither mixes nor resamples it, held to that sink (no_move): when
   the controller goes, its stream ends, and never moves to the speakers.

   Each tick the core's waveform, or silence, goes there, upsampled to the
   sink's rate by ds5_feel. The stream has no prebuf, so a server that
   runs short plays on: what it missed is silence in its place, and what
   came too late is not played, so the waveform stays in step with the
   game and the delay does not grow. It starts with four ticks of silence,
   and nothing more goes until the server asks for some: it plays once the
   sink wakes, a tick or two later, and what came meanwhile would only be
   delay. What the server has asked for and not had (credit) says how full
   its buffer is, three ticks when it asks for nothing; but it asks a
   quantum at a time, not a tick, and late when it is late, so one tick's
   look can be a tick or more off. The mean of what it holds after each
   tick's write (held), over about a quarter of a second, is kept at two
   ticks to six, about three and a half as it starts, which leaves the
   game about three ticks late before the controller runs short, as the
   game's own sound does; so the controller's clock cannot drift the
   stream into gaps or delay, under two a tick of silence goes after this
   one, and over six this one is dropped. A clock drifts by a tick in
   seconds at the quickest, while a game that was late catches up in a
   tick or two, which barely moves the mean: dropping or padding on one
   look put the waveform out of step on a busy machine, where nothing had
   run short. A server that stalls may still play silence and keep what
   it held, and that delay is what a drop trims. Until the stream is
   there, and with no server, no such sink, or a server that refuses or is
   silent for two seconds, the waveform plays as rumble (ds5.c); a
   controller's sink is looked for five times, two seconds apart, then not
   until it comes again. Sound never waits: nothing here blocks. */

#if DS5_RATE

#define HAP_TRIES 5
#define HAP_WAIT  2000000000ul    /* ns: the server's time to answer, and between looks */

static struct hap {
    int on, fd;                   /* connected to the server, by fd */
    int tries;
    u32 chan, rate;               /* the stream, once made (rate is then not 0) */
    int credit;                   /* bytes asked for and not yet given */
    int held, going;              /* the mean of the bytes held, times 16; the server has asked since the lead */
    u64 next;                     /* when to look again, or the server's time to answer */
    int have;
    u8 rb[1 << 16];               /* what the server sent: the list of sinks is the longest */
} haps[FLOP_PADS];

static u8 hq[640], hcookie[256];  /* a packet being made; the cookie */
static int hn;
static struct { u32 hdr[5]; int16_t s[5 * DS5_USB_MOST * DS5P_USB_CHANNELS]; } hw;   /* a tick, and silence */

static void hb(u8 b) { hq[hn++] = b; }
static void hraw(const void *p, int n) { __builtin_memcpy(hq + hn, p, (u64)n), hn += n; }
static void h32(u32 v) { v = be(v), hraw(&v, 4); }
static void hl(u32 v) { hb('L'), h32(v); }
static void hs(const char *s) { hb('t'); do hb((u8)*s); while (*s++); }
/* A proplist of one string, its nul in its length. */
static void hprop(const char *k, const char *v, int n) { hb('P'), hs(k), hl((u32)n), hb('x'), h32((u32)n), hraw(v, n), hb('N'); }
static void hcmd(u32 cmd, u32 tag) { hn = 20, hl(cmd), hl(tag); }

static int hsend(struct hap *h, const void *p, int n)
{
    return io(SYS_sendto, h->fd, p, n, NOSIGNAL | DONTWAIT) == n;
}

/* The packet made, as a command (channel ~0). */
static int hdone(struct hap *h)
{
    u32 hdr[5] = { be((u32)hn - 20), ~0u, 0, 0, 0 };
    __builtin_memcpy(hq, hdr, 20);
    return hsend(h, hq, hn);
}

/* Gone, or never there: rumble, and look again in two seconds. */
static void hap_fail(int k)
{
    struct hap *h = &haps[k];
    if (h->on) sc(SYS_close, h->fd, 0, 0);
    h->on = 0, h->rate = 0;
    h->tries++, h->next = now() + HAP_WAIT;
    ds5_usb(&pads[k].dsp, 0);
}

/* The controller in slot k let go: its stream ends with its connection. */
static void hap_end(int k)
{
    struct hap *h = &haps[k];
    if (h->on) sc(SYS_close, h->fd, 0, 0);
    h->on = 0, h->rate = 0, h->tries = 0, h->next = 0;
}

/* The tagged value at p, before e: past it, or 0. */
static const u8 *hskip(const u8 *p, const u8 *e)
{
    if (p >= e) return 0;
    switch (*p++) {
    case 't':
        while (p < e && *p) p++;
        return p < e ? p + 1 : 0;
    case 'N': case '1': case '0': return p;
    case 'B': return p + 1;
    case 'L': case 'V': return p + 4;
    case 'a': return p + 6;                          /* a sample spec: format, channels, rate */
    case 'R': case 'r': case 'T': case 'U': return p + 8;
    case 'm': return p < e ? p + 1 + *p : 0;         /* a channel map: n, then n positions */
    case 'v': return p < e ? p + 1 + 4 * *p : 0;     /* a volume: n, then n of 4 bytes */
    case 'x': return p + 4 <= e ? p + 4 + ld(p) : 0;
    case 'P':                                        /* a proplist: key, length, value, ..., null */
        while (p && p < e && *p != 'N') p = hskip(hskip(hskip(p, e), e), e);
        return p && p < e ? p + 1 : 0;
    }
    return 0;
}

/* The proplist at p, before e, has sysfs.path under usb (n bytes). Each
   property is its key, its length, and its value with the length. */
static int hunder(const u8 *p, const u8 *e, const char *usb, int n)
{
    static const char key[] = "sysfs.path";
    for (p++; p < e && *p == 't';) {
        const u8 *l = hskip(p, e), *x = l ? hskip(l, e) : 0, *next = x ? hskip(x, e) : 0;
        if (!next || next > e || *l != 'L' || *x != 'x') return 0;
        if (l - p == 1 + sizeof key && !__builtin_memcmp(p + 1, key, sizeof key) && ld(x + 1) > (u32)n
            && !__builtin_memcmp(x + 5, usb, (u64)n) && x[5 + n] == '/')
            return 1;
        p = next;
    }
    return 0;
}

/* The USB device of slot k's hidraw node, as its sysfs.path begins:
   "/devices/.../usb1/1-3". Its length, or 0. */
static int husb(int k, char *out)
{
    char path[32] = "/sys/class/hidraw/hidraw", l[256];
    int m, e, s;
    padnum(path + 24, pads[k].hidn, "");
    m = e = (int)sc(SYS_readlink, (i64)path, (i64)l, sizeof l);
    if (m <= 0 || m >= (int)sizeof l) return 0;
    for (int c = 0; c < 4; c++)
        while (e > 0 && l[--e] != '/') {}
    for (s = 0; s + 9 <= e && __builtin_memcmp(l + s, "/devices/", 9); s++) {}
    if (s + 9 > e) return 0;
    __builtin_memcpy(out, l + s, (u64)(e - s));
    return e - s;
}

/* The server's list of sinks, after the command and the tag: the stream
   made on its controller's, or 0 if it has none. Each sink is fifteen
   fields at version 13: its index, name, description, sample spec,
   channel map, module, volume, mute, monitor's index and name, latency,
   driver, flags, proplist and requested latency. */
static int hsinks(int k, const u8 *p, const u8 *e)
{
    struct hap *h = &haps[k];
    char usb[256];
    int n = husb(k, usb);
    while (n && p < e) {
        const u8 *f[15];
        for (int i = 0; i < 15; i++) {
            f[i] = p;
            if (!(p = hskip(p, e)) || p > e) return 0;
        }
        if (*f[0] != 'L' || *f[3] != 'a' || *f[4] != 'm' || *f[13] != 'P') return 0;
        if (f[3][2] != DS5P_USB_CHANNELS || f[4][1] != DS5P_USB_CHANNELS || !hunder(f[13], p, usb, n)) continue;
        u32 rate = ld(f[3] + 3), tick = rate / FLOP_HZ * DS5P_USB_FRAME;
        hcmd(3, 4);                                  /* CREATE_PLAYBACK_STREAM, tag 4 */
        hb('a'), hb(3), hb(DS5P_USB_CHANNELS), h32(rate);   /* s16le, at the sink's rate */
        hraw(f[4], 2 + DS5P_USB_CHANNELS);           /* the sink's channel map */
        hl(ld(f[0] + 1)), hb('N');                   /* the sink, by its index */
        hl(~0u), hb('0');                            /* maxlength: the server's; not corked */
        hl(3 * tick), hl(0), hl(tick), hl(0);        /* tlength; prebuf: none, so it plays on; minreq; sync id */
        hb('v'), hb(DS5P_USB_CHANNELS);
        for (int i = 0; i < DS5P_USB_CHANNELS; i++) h32(0x10000);   /* full volume */
        hraw("0000010", 7);                          /* no_remap ... no_move (1), variable_rate */
        hb('0'), hb('0');                            /* not muted; adjust_latency */
        hprop("media.name", GAME_NAME, sizeof GAME_NAME);
        h->rate = rate;
        return hdone(h);
    }
    return 0;
}

/* What the server sent, read and acted on: 0 if it is to be given up. */
static int hpump(int k)
{
    struct hap *h = &haps[k];
    i64 r = io(SYS_recvfrom, h->fd, h->rb + h->have, (i64)sizeof h->rb - h->have, DONTWAIT);
    if (r == 0 || (r < 0 && r != -11)) return 0;
    if (r > 0) h->have += (int)r;
    u8 *p = h->rb;
    while (p + 20 <= h->rb + h->have) {
        u32 n = ld(p);
        if (n > sizeof h->rb - 20) return 0;
        if (p + 20 + n > h->rb + h->have) break;
        u8 *m = p + 20;
        if (n >= 10) {
            u32 cmd = ld(m + 1), tag = ld(m + 6);
            if (cmd == 0 || cmd == 64) return 0;     /* ERROR; PLAYBACK_STREAM_KILLED */
            if (cmd == 2 && tag == 1 && (n < 15 || (ld(m + 11) & 0xffff) < 13)) return 0;   /* AUTH: too old */
            if (cmd == 2 && tag == 2) {              /* the client named: PipeWire knows its sinks only now */
                hcmd(22, 3);                         /* GET_SINK_INFO_LIST */
                if (!hdone(h)) return 0;
            }
            if (cmd == 2 && tag == 3 && !hsinks(k, m + 10, m + n)) return 0;   /* the sinks: none of its own */
            if (cmd == 2 && tag == 4) {              /* the stream: its channel, and what it asks for first */
                if (n < 25 || !ds5_usb(&pads[k].dsp, h->rate)) return 0;
                h->chan = ld(m + 11), h->credit = (int)ld(m + 21);
                h->tries = 0, h->going = -1;          /* the lead to go */
            }
            if (cmd == 61 && n >= 20 && h->rate && ld(m + 11) == h->chan) {   /* REQUEST: the server is playing */
                h->credit += (int)ld(m + 16);
                if (!h->going) h->going = 1;
            }
        }
        p += 20 + n;
    }
    h->have -= (int)(p - h->rb);
    __builtin_memmove(h->rb, p, (u64)h->have);
    return 1;
}

/* Slot k's DualSense after its ds5_feel: by USB, its haptics there. */
static void hap_feel(int k)
{
    struct hap *h = &haps[k];
    struct ds5 *d = &pads[k].dsp;
    char *x;
    if (d->s.bt) return;
    if (!h->on) {
        if (h->tries >= HAP_TRIES || now() < h->next || !(x = env_get("XDG_RUNTIME_DIR"))) return;
        if ((h->fd = dial(join(x, "/pulse/native"), NONBLOCK)) < 0) {
            hap_fail(k);
            return;
        }
        h->on = 1;
        if ((x = env_get("HOME"))) slurp(join(x, "/.config/pulse/cookie"), hcookie, sizeof hcookie);
        h->next = now() + HAP_WAIT, h->have = 0;
        hcmd(8, 1), hl(13), hb('x'), h32(256), hraw(hcookie, 256);   /* AUTH, version 13 */
        int ok = hdone(h);
        hcmd(9, 2), hprop("application.name", GAME_NAME, sizeof GAME_NAME);   /* SET_CLIENT_NAME */
        if (!ok || !hdone(h)) hap_fail(k);
        return;
    }
    if (!hpump(k) || (!d->s.external && now() >= h->next)) {
        hap_fail(k);
        return;
    }
    if (!d->s.external) return;
    int n = (int)(d->nusb * DS5P_USB_FRAME), tick = (int)(h->rate / FLOP_HZ * DS5P_USB_FRAME), quiet = 0;
    if (h->going < 0) {                              /* the lead: four ticks of silence */
        n = 0, quiet = 4, h->going = 0, h->held = 16 * 4 * tick;
    } else if (!h->going) {
        n = 0;                                       /* not playing yet: the lead is there */
    } else if (h->held > 16 * 6 * tick) {
        n = 0, h->held -= 16 * tick;                 /* over six held: dropped */
    } else if (h->held < 16 * 2 * tick) {
        quiet = 1, h->held += 16 * tick;             /* under two: a tick of silence after */
    }
    __builtin_memcpy(hw.s, d->usb, (u64)n);
    __builtin_memset((u8 *)hw.s + n, 0, (u64)(quiet * tick));
    n += quiet * tick;
    h->credit -= n;
    if (h->going > 0) h->held += 3 * tick - h->credit - h->held / 16;   /* what it holds now, into the mean */
    if (!n) return;
    hw.hdr[0] = be((u32)n), hw.hdr[1] = be(h->chan);
    if (!hsend(h, &hw, 20 + n)) hap_fail(k);
}

#endif
