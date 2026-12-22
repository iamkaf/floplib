/* clock.h: a shell's song clock, for floplib.h's flop_time. Which frame of
   the core's sound the player hears at any moment, from what the sound
   device says now and then; and each press and release, by the time it
   happened, as the frame heard then.

   The shell tells it:
   - fc_made, whenever what it hands the device stops following the
     core's frames one for one (silence put in, a tick dropped): from
     which device frame on, the core's frame less the device's;
   - fc_see, whenever the device says where it is: the device's frame
     heard at a moment (ns, the shell's monotonic clock);
   - fc_stamp, for each press and release: when it happened, on the same
     clock, from the event's own time where the system gives one;
   - fc_tick, before each tick: the time the tick begins and the first
     frame it will make; it gives the struct flop_time to hand the core.

   The device's reports are noisy and come late; the clock is a line
   through them, frames against time, its slope the device's own rate
   (a sound card's crystal is off the shell's clock by a few in a
   million), kept by a phase-locked loop: each report moves the line a
   share of the way to it. Reports far off the line three times in a row
   (the device stalled, a tick dropped, the stream flushed) start it again
   there; one alone is a late report, and is let go. Shell code:
   doubles are fine here, nothing of it reaches the core but integers. */

#ifndef FLOP_CLOCK_H
#define FLOP_CLOCK_H

#define FC static __attribute__((unused))   /* a shell takes what it needs */

struct flop_clock {
    double rate;            /* frames a second, as the manifest says */
    double t0, h0, slope;   /* the line: device frame h0 heard at t0 ns, slope frames a ns */
    struct { double from, offset; } seg[8];   /* from device frame from on, the core's frame less the device's */
    int nseg;
    int have;               /* the line holds a report */
    int far;                /* reports in a row far off the line */
    double raw, step;       /* fc_step's: the counter's last, and the least it moves by */
    int odd;                /* its moves lately that were no whole number of steps */
    int known;              /* FLOP_KNOWN_*, of the reports */
    double jump;            /* frames off the line that start it again */
    struct { uint8_t kind, down; uint16_t code; int64_t t; } ev[FLOP_STAMPS];
    int nev, lost;
    int held;               /* the shell held the game since the last tick: it sets this */
    struct flop_time time;
};

FC void fc_init(struct flop_clock *c, double rate)
{
    __builtin_memset(c, 0, sizeof *c);
    c->rate = rate;
    c->slope = rate / 1e9;
    c->jump = rate / 100;   /* 10 ms */
}

/* From device frame from on, the core's frame is the device's and offset. */
FC void fc_made(struct flop_clock *c, double from, double offset)
{
    if (c->nseg && c->seg[c->nseg - 1].offset == offset) return;
    if (c->nseg == 8) {
        for (int i = 1; i < 8; i++) c->seg[i - 1] = c->seg[i];
        c->nseg--;
    }
    c->seg[c->nseg].from = from, c->seg[c->nseg].offset = offset, c->nseg++;
}

/* The core's frame that device frame d holds. */
FC double fc_core(const struct flop_clock *c, double d)
{
    int i = c->nseg - 1;
    while (i > 0 && d < c->seg[i].from) i--;
    return d + (i >= 0 ? c->seg[i].offset : 0);
}

/* The device's frame heard at t ns. */
FC double fc_device_at(const struct flop_clock *c, int64_t t)
{
    return c->h0 + ((double)t - c->t0) * c->slope;
}

/* A device counter that moves in steps, a sound server's quanta (its read
   index): the middle of the step it is in, as its frame heard is anywhere
   from the count to the next step. Reading the count as it is would put
   the clock half a step behind (5 to 10 ms), by as much more or less as
   the server's quantum changes. The step is the least move seen, while
   every move lately is a whole number of it; a counter that moves by
   anything else is taken as it is. */
FC double fc_step(struct flop_clock *c, double raw)
{
    double d = raw - c->raw;
    c->raw = raw;
    if (d > 0.5) {
        if (!c->step || d < c->step - 0.5) c->step = d, c->odd = 32;
        double k = d / c->step, r = (k - (double)(int64_t)(k + 0.5)) * c->step;   /* k > 0: no floor, which a freestanding shell lacks */
        if (r > 0.5 || r < -0.5) c->odd = 32;
        else if (c->odd) c->odd--;
    }
    return raw + (c->odd || c->step < 64 ? 0 : c->step / 2);
}

/* A report: device frame h heard at t; known, FLOP_KNOWN_*. */
FC void fc_see(struct flop_clock *c, int64_t t, double h, int known)
{
    double p = fc_device_at(c, t), e = h - p, dt = (double)t - c->t0;
    double far = c->jump + (c->odd || c->step < 64 ? 0 : c->step);   /* a stepped counter's reports spread a step */
    int off = e > far || e < -far || dt <= 0;
    c->known = known;
    if (!c->have || dt > 1e9 || (off && ++c->far >= 3)) {
        c->have = 1, c->far = 0, c->t0 = (double)t, c->h0 = h, c->slope = c->rate / 1e9;
        return;
    }
    if (off) return;   /* one far off, or out of order: a report late, not the sound moved; wait for more */
    c->far = 0;
    /* a second-order loop: the phase a share of the way, the slope a little */
    c->h0 = p + e / 16, c->t0 = (double)t;
    c->slope += e / 1024 / (dt < 1e6 ? 1e6 : dt);
    double lo = c->rate / 1e9 * 0.99, hi = c->rate / 1e9 * 1.01;
    c->slope = c->slope < lo ? lo : c->slope > hi ? hi : c->slope;
}

/* A press (down 1) or release at t ns. */
FC void fc_stamp(struct flop_clock *c, int kind, int code, int down, int64_t t)
{
    if (c->nev == FLOP_STAMPS) { c->lost++; return; }
    int i = c->nev++;
    while (i > 0 && c->ev[i - 1].t > t) c->ev[i] = c->ev[i - 1], i--;   /* in the order they happened */
    c->ev[i].kind = (uint8_t)kind, c->ev[i].down = (uint8_t)down, c->ev[i].code = (uint16_t)code, c->ev[i].t = t;
}

/* The tick beginning at now ns, whose first frame is made: its flop_time.
   With no report, the line is the tick clock's: heard is made, now. */
FC const struct flop_time *fc_tick(struct flop_clock *c, int64_t now, int64_t made)
{
    if (!c->have) c->t0 = (double)now, c->h0 = (double)made, c->nseg = 0, c->known = FLOP_KNOWN_TICK;
    double base = (double)made;
    struct flop_time *f = &c->time;
    double h = fc_core(c, fc_device_at(c, now)) - base;
    f->heard = (int32_t)(h < -1e9 ? -1e9 : h > 0 ? 0 : h);
    f->n = (uint8_t)c->nev, f->lost = (uint8_t)(c->lost > 255 ? 255 : c->lost), f->known = (uint8_t)c->known, f->held = (uint8_t)c->held;
    for (int i = 0; i < c->nev; i++) {
        double a = fc_core(c, fc_device_at(c, c->ev[i].t < now ? c->ev[i].t : now)) - base;
        a = a > f->heard ? f->heard : a < -1e9 ? -1e9 : a;
        f->s[i] = (struct flop_stamp){ c->ev[i].kind, c->ev[i].down, c->ev[i].code, (int32_t)(a < 0 ? a - 0.5 : a + 0.5) };
    }
    for (int i = c->nev; i < FLOP_STAMPS; i++) f->s[i] = (struct flop_stamp){ 0 };
    c->nev = c->lost = c->held = 0;
    return f;
}

#endif
