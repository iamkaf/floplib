/* ds5.c: a DualSense through its own reports, for both shells, which
   find it, open it and move its bytes (hidraw on Linux, the HID class
   driver on Windows); included by each shell's pad.c. What the bytes mean
   is ds5-native's protocol, in freestanding C (../ds5/, pinned in
   ../ds5/ds5.sha256), whose session sends only what changed. Here: a
   report into floplib.h's pad, and flop_feel into reports.

   The pad: the face buttons by place (cross is A, circle B, square X,
   triangle Y), Create as Back and Options as Start, the PS button, the
   touchpad's press and the mute button as FLOP_MORE_*; both touch points,
   the battery, the motion sensors by the controller's calibration, and
   FLOP_POWER_WIRED over USB. The sticks run 0 to 255 on the wire, so
   -32768 + 257 v, up made +. The motion's axes are the controller's own
   (floplib.h's are written from them).

   The feel:
   - the motors as the DualSense's rumble, which silences the haptics
     while either is turning;
   - the player LEDs and the lightbar only when the core sets them, else
     left as the system has them; over Bluetooth, held back until the
     controller's connection animation is done (ds5-native's rule);
   - the triggers: a place along the pull, 0 to 255, as one of the
     effect's ten zones (place * 10 / 256), a strength 0 to 255 as 0 to 8
     (0 is none); RESIST is ds5-native's Feedback, WEAPON its Weapon (from
     zone 2 to 7, to a later zone up to 8), BUZZ its Vibration, PAD the
     eleven bytes as they are;
     Another program with the controller open (a game left running behind)
     can wipe an effect with a report of its own. The controller's input
     reports say what each trigger is doing, so an effect gone that the
     core still asks for is sent again (ds5_hold), and from then on a
     steady rumble is too, ten times a second;
   - the haptic waveform, where the game plays one (GAME_HAPTICS), at
     3,000 frames a second (when FLOP_HZ divides it), whichever way the
     controller is connected. Over Bluetooth, sent 32 frames at a time as
     report 0x32, 16 bits made 8; a stream goes on 24 silent blocks after
     the core's waveform stops, as ds5-native's does, so the controller's
     buffer ends cleanly. Over USB the controller's haptics are its sound
     card's last two channels: once the shell has that open (ds5_usb, at
     the rate it was opened at), each tick's waveform, or silence, goes
     there, upsampled by straight lines between frames (ds5-native's
     ds5p_upsample), for the shell to write; until then, and where it
     cannot, the waveform plays as rumble, each block's peak on its side,
     as ds5-native's session does over USB without its audio. */

#include "../ds5/ds5p.c"

#if FLOP_HAPTICS && DS5P_HAPTICS_RATE % FLOP_HZ == 0
#define DS5_RATE   DS5P_HAPTICS_RATE
#define DS5_FRAMES (DS5P_HAPTICS_RATE / FLOP_HZ)   /* frames a tick */
#else
#define DS5_RATE   0                               /* none asked for, or no whole number of frames a tick */
#define DS5_FRAMES 0
#endif
#define DS5_USB_TOP  96000                         /* the highest sound card rate taken */
#define DS5_USB_MOST (DS5_FRAMES * (DS5_USB_TOP / DS5P_HAPTICS_RATE) + 1)   /* its frames a tick, at most */

struct ds5 {
    struct ds5p_session s;
    struct ds5p_calibration cal;
    struct ds5p_input in;          /* the last report's */
    uint32_t seen;                 /* buttons held in any report since the last tick */
    uint8_t  doing;                /* the effects the triggers say they run: the right's in the low half, the left's in the high, 0 none */
    uint8_t  ran, tries, shared;   /* bit k: trigger k's effect has run since it was sent; sends unanswered; another program writes too */
    uint16_t since;                /* ticks since the triggers or the motors were last sent */
    uint8_t  voice;                /* the core's waveform ran to the last block's end */
    uint16_t nacc;                 /* frames waiting for a whole block */
    int16_t  acc[2 * DS5P_BLOCK];
    struct ds5p_upsampler up;      /* USB: to the sound card's rate, while it is open */
    uint32_t nusb;                 /* frames in usb */
    int16_t  usb[DS5_USB_MOST * DS5P_USB_CHANNELS];   /* this tick's, for the sound card */
};

typedef void ds5_send(void *to, const uint8_t *report, uint32_t n);

/* A controller just opened: by Bluetooth or USB, an Edge or not, with the
   feature reports it gave (0x05 and 0x20, each 0 if it gave none). */
static void ds5_begin(struct ds5 *d, int bt, int edge, const uint8_t *cal, uint32_t ncal, const uint8_t *fw,
                      uint32_t nfw)
{
    ds5p_session_init(&d->s, bt, edge);
    d->s.depth = DS5P_DEPTH_BALANCED;              /* the core's frames come a tick's worth at a time */
    ds5p_calibration_init(&d->cal);
    if (cal && (!bt || ds5p_verify(DS5P_SEED_FEATURE, cal, ncal))) ds5p_calibration(cal, ncal, &d->cal);
    if (fw && (!bt || ds5p_verify(DS5P_SEED_FEATURE, fw, nfw))) {
        int32_t v = ds5p_firmware(fw, nfw);
        if (v >= 0) d->s.v2 = v >= 0x0215;
    }
    d->in = (struct ds5p_input){ 0 };
    d->in.lx = d->in.ly = d->in.rx = d->in.ry = 128;
    d->seen = 0, d->nacc = 0, d->voice = 0;
    d->doing = d->ran = d->tries = d->shared = 0, d->since = 0;
}

/* Over USB, the controller's sound card, opened by the shell at rate
   frames a second, or closed (0). While it is open, each ds5_feel leaves
   the tick's waveform, or silence, in usb: nusb frames of
   DS5P_USB_CHANNELS, for the shell to write there; and the waveform is not
   rumble. 1 if taken: 0 by Bluetooth, without GAME_HAPTICS, or past
   DS5_USB_TOP. */
static inline int ds5_usb(struct ds5 *d, uint32_t rate)
{
    if (!DS5_RATE || d->s.bt || rate > DS5_USB_TOP) rate = 0;
    ds5p_upsampler_init(&d->up, rate);
    d->s.external = rate != 0;
    d->nusb = d->nacc = 0, d->voice = 0;
    return rate != 0;
}

/* An input report, as it came. */
static void ds5_read(struct ds5 *d, const uint8_t *r, uint32_t n)
{
    if (ds5p_parse(r, n, &d->in)) return;
    ds5p_session_input(&d->s, &d->in);
    d->seen |= d->in.buttons;
    if (d->in.full && n >= 49) d->doing = r[r[0] == 0x31 ? 49 : 48];
}

static int16_t ds5_axis(uint8_t v, int up) { return (int16_t)(up ? 32767 - 257 * v : 257 * v - 32768); }

/* The pad as floplib.h has it, from the reports since the last tick. */
static void ds5_pad(struct ds5 *d, struct flop_pad *g)
{
    static const uint8_t to[16] = {   /* DS5P_* bit k: the flop_pad bit (log 2), 16 for none */
        14, 12, 13, 15, 8, 9, 16, 16, 5, 4, 6, 7, 16, 16, 16, 0,
    };
    const struct ds5p_input *in = &d->in;
    uint32_t b = in->buttons | d->seen, out = 0, k;
    d->seen = 0;
    for (k = 0; k < 16; k++)
        if (b >> k & 1 && to[k] < 16) out |= 1u << to[k];
    out |= (b & DS5P_RIGHT ? FLOP_PAD_RIGHT : 0) | (b & DS5P_DOWN ? FLOP_PAD_DOWN : 0)
         | (b & DS5P_LEFT ? FLOP_PAD_LEFT : 0);
    g->buttons = (uint16_t)out;
    g->lt = in->l2, g->rt = in->r2;
    g->lx = ds5_axis(in->lx, 0), g->ly = ds5_axis(in->ly, 1);
    g->rx = ds5_axis(in->rx, 0), g->ry = ds5_axis(in->ry, 1);
    g->kind = FLOP_KIND_DUALSENSE;
    g->more = (uint8_t)((b & DS5P_PS ? FLOP_MORE_HOME : 0) | (b & DS5P_TOUCHPAD ? FLOP_MORE_TOUCHPAD : 0)
                        | (b & DS5P_MUTE ? FLOP_MORE_MUTE : 0));
    g->battery = in->full ? in->battery : 0;
    g->power = (uint8_t)((in->full && in->charge == DS5P_CHARGING ? FLOP_POWER_CHARGING : 0)
                         | (d->s.bt ? 0 : FLOP_POWER_WIRED));
    g->haptics = DS5_RATE;
    g->vendor = 0x054c;                /* Sony */
    for (k = 0; k < 3; k++) {
        g->gyro[k] = in->full ? ds5p_gyro16(&d->cal, (int)k, in->gyro[k]) : 0;
        g->accel[k] = in->full ? ds5p_accel8192(&d->cal, (int)k, in->accel[k]) : 0;
    }
    for (k = 0; k < 2; k++) {
        const struct ds5p_touch *t = &in->touch[k];
        uint32_t x = t->x >= DS5P_TOUCH_W ? DS5P_TOUCH_W - 1 : t->x, y = t->y >= DS5P_TOUCH_H ? DS5P_TOUCH_H - 1 : t->y;
        int on = in->full && t->active;
        if (on) g->more |= (uint8_t)(FLOP_MORE_TOUCH0 << k);
        g->touch[k][0] = (uint16_t)(on ? x * 65535 / (DS5P_TOUCH_W - 1) : 0);
        g->touch[k][1] = (uint16_t)(on ? y * 65535 / (DS5P_TOUCH_H - 1) : 0);
    }
}

/* A trigger's effect as its eleven bytes. */
static void ds5_trigger(uint8_t *b, const struct flop_trigger *t)
{
#define ZONE(x)  ((uint8_t)((x) * 10 >> 8))
#define FORCE(x) ((uint8_t)(((x) * 8 + 254) / 255))
    uint8_t from = ZONE(t->p[0]), to;
    switch (t->kind) {
    case FLOP_TRIGGER_RESIST:
        ds5p_trigger_feedback(b, from, FORCE(t->p[1]));
        break;
    case FLOP_TRIGGER_WEAPON:
        from = from < 2 ? 2 : from > 7 ? 7 : from;
        to = ZONE(t->p[1]);
        to = to <= from ? from + 1 : to > 8 ? 8 : to;
        ds5p_trigger_weapon(b, from, to, FORCE(t->p[2]));
        break;
    case FLOP_TRIGGER_BUZZ:
        ds5p_trigger_vibration(b, from, FORCE(t->p[1]), t->p[2]);
        break;
    case FLOP_TRIGGER_PAD:
        for (int i = 0; i < DS5P_TRIGGER; i++) b[i] = t->p[i];
        break;
    default:
        ds5p_trigger_off(b);
    }
#undef ZONE
#undef FORCE
}

/* Sends what the session has to send. */
static void ds5_drain(struct ds5 *d, ds5_send *send, void *to)
{
    static uint8_t r[DS5P_HAPTICS_REPORT];
    uint32_t n;
    while ((n = ds5p_poll(&d->s, r))) send(to, r, n);
}

/* The effects held: one the core still asks for that another program has
   wiped goes again as it is noticed, and one never seen to run a tenth of
   a second later, ten times at most (a controller that doesn't say).
   sent[0] is changed so the session finds it differs. */
static void ds5_hold(struct ds5 *d)
{
    uint8_t *now[2] = { d->s.out.right, d->s.out.left }, *sent[2] = { d->s.sent.right, d->s.sent.left };
    int k, fresh = 0;
    if (!d->s.has_sent) return;
    if (d->since < 0xffff) d->since++;
    for (k = 0; k < 2; k++)
        if (!ds5p__same(now[k], sent[k], DS5P_TRIGGER)) d->ran &= (uint8_t)~(1 << k), fresh = 1;
    if (d->s.out.low != d->s.sent.low || d->s.out.high != d->s.sent.high) fresh = 1;
    if (fresh) {                                    /* the session sends it */
        d->since = 0, d->tries = 0;
        return;
    }
    for (k = 0; k < 2; k++) {
        if (now[k][0] == 0 || now[k][0] == 0x05) continue;   /* none asked for */
        if (d->doing >> 4 * k & 15) {
            d->ran |= (uint8_t)(1 << k), d->tries = 0;
            continue;
        }
        if (d->ran >> k & 1) d->shared = 1;
        else if (d->since < FLOP_HZ / 10 || d->tries >= 10) continue;
        else d->tries++;
        sent[k][0] ^= 0xff, d->ran &= (uint8_t)~(1 << k), d->since = 0;
    }
    if (d->shared && (d->s.out.low | d->s.out.high) && d->since >= FLOP_HZ / 10) d->s.sent.low ^= 0xff, d->since = 0;
}

/* What the core asks of this pad this tick (flop_feel), sent. */
static void ds5_feel(struct ds5 *d, const struct flop_feel *f, ds5_send *send, void *to)
{
    struct ds5p_output *o = &d->s.out;
    const int16_t *w = DS5_FRAMES ? f->haptic : 0;
    o->low = f->heavy, o->high = f->light;
    o->own = (uint8_t)((f->set & FLOP_FEEL_LIGHT ? DS5P_OWN_LIGHTBAR : 0) | (f->set & FLOP_FEEL_LEDS ? DS5P_OWN_LEDS : 0));
    o->r = (uint8_t)(f->rgb >> 16), o->g = (uint8_t)(f->rgb >> 8), o->b = (uint8_t)f->rgb;
    o->leds = f->leds & 31, o->instant = 0;
    ds5_trigger(o->left, &f->trigger[0]);
    ds5_trigger(o->right, &f->trigger[1]);
    ds5_hold(d);
    /* The waveform: on the sound card, every tick, while it is open. Else
       a block at a time, while the core gives one and while the session
       goes on after it (the stream's tail, or a rumble that one more silent
       block stops). It plays as ds5-native's mixer would play it as one
       voice: there as a block begins if it ran to the last one's end or
       starts now, and still playing at its end while the core gives it. */
    if (DS5_RATE && d->s.external)
        d->nusb = ds5p_upsample(&d->up, w, DS5_FRAMES, d->usb);
    else if (w || d->voice || (d->s.bt ? d->s.streaming : d->s.fb_low | d->s.fb_high)) {
        for (int i = 0; i < DS5_FRAMES; i++) {
            d->acc[2 * d->nacc] = w ? w[2 * i] : 0;
            d->acc[2 * d->nacc + 1] = w ? w[2 * i + 1] : 0;
            if (++d->nacc == DS5P_BLOCK) {
                d->nacc = 0;
                ds5p_tick(&d->s, d->acc, w || d->voice, !!w);
                d->voice = !!w;
                ds5_drain(d, send, to);
            }
        }
    } else
        d->nacc = 0;
    ds5_drain(d, send, to);
}

/* Still: the motors, the triggers and the waveform stopped, the lights left
   as they are, as the window goes from the front or the game ends. */
static void ds5_still(struct ds5 *d, ds5_send *send, void *to)
{
    struct ds5p_output *o = &d->s.out;
    o->low = o->high = 0;
    ds5p_trigger_off(o->left);
    ds5p_trigger_off(o->right);
    d->s.streaming = d->s.pending = 0;
    d->s.fb_low = d->s.fb_high = 0;
    d->nacc = 0, d->voice = 0;
    ds5_drain(d, send, to);
}
