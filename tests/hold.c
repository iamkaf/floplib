/* tests/hold.c: a DualSense's feel held against another program (base/ds5.c's
   ds5_hold), on a controller made of bytes that does what its reports say:
   alone, an effect is sent once; wiped, it is back within three ticks and a
   steady rumble within a tenth of a second; one that never says what its
   triggers do is sent ten times more and no further. By USB and Bluetooth. */
#include <stdio.h>
#include <string.h>
#include "../floplib.h"
#include "../base/ds5.c"

static uint8_t doing, motor;
static int sent, bad;

static void put(void *to, const uint8_t *r, uint32_t n)
{
    const uint8_t *c = r + (r[0] == 0x31 ? 3 : 1);
    (void)to, (void)n;
    sent++;
    if (c[0] & 4) doing = (uint8_t)((doing & 0xf0) | ((c[10] & ~5) != 0));
    if (c[0] & 8) doing = (uint8_t)((doing & 15) | ((c[21] & ~5) != 0) << 4);
    motor = c[3];
}

static void hold(int ok, const char *what, int bt)
{
    if (!ok) printf("FAIL %s, by %s\n", what, bt ? "Bluetooth" : "USB"), bad = 1;
}

static void tick(struct ds5 *d, int bt, const struct flop_feel *f, int says)
{
    uint8_t r[DS5P_INPUT_BT] = { 0 }, *p = r + (bt ? 2 : 1);
    r[0] = bt ? 0x31 : 0x01;
    p[7] = 8, p[47] = says ? doing : 0;
    if (bt) ds5p_seal(DS5P_SEED_INPUT, r, DS5P_INPUT_BT);
    ds5_read(d, r, bt ? DS5P_INPUT_BT : DS5P_INPUT_USB);
    ds5_feel(d, f, put, 0);
}

int main(void)
{
    for (int bt = 0; bt < 2; bt++) {
        static struct ds5 d;
        struct flop_feel f = { 0 };
        doing = motor = 0;
        ds5_begin(&d, bt, 0, 0, 0, 0, 0);
        tick(&d, bt, &f, 1);
        for (int k = 0; k < 2; k++) f.trigger[k].kind = FLOP_TRIGGER_RESIST, f.trigger[k].p[1] = 200;
        f.heavy = 90;
        sent = 0;
        for (int t = 0; t < 600; t++) tick(&d, bt, &f, 1);
        hold(sent == 1 && doing == 0x11, "alone, sent once", bt);
        int off = 0, still = 0, worst = 0;
        for (int t = 0; t < 600; t++) {
            if (t % 23 == 0) doing = (t / 23) % 3 == 0 ? 0 : (t / 23) % 3 == 1 ? 0x10 : 0x01, motor = 0;
            tick(&d, bt, &f, 1);
            off = doing == 0x11 ? 0 : off + 1, still = motor ? 0 : still + 1;
            if (off > worst) worst = off;
            hold(off < 3 && still <= FLOP_HZ / 10, "wiped, back at once", bt);
        }
        struct flop_feel none = { 0 };
        tick(&d, bt, &none, 1);
        sent = 0;
        for (int t = 0; t < 100; t++) tick(&d, bt, &none, 1);
        hold(!sent && !doing, "none asked for, none sent", bt);
        ds5_begin(&d, bt, 0, 0, 0, 0, 0);
        f.heavy = 0, sent = 0;
        for (int t = 0; t < 1200; t++) tick(&d, bt, &f, 0);
        hold(sent <= 21, "a controller that doesn't say, let be", bt);
        struct flop_pad pad;
        ds5_pad(&d, &pad);
        ds5_still(&d, put, 0);
        hold(!doing, "stilled", bt);
    }
    if (!bad) puts("ok   a DualSense's feel held against another program");
    return bad;
}
