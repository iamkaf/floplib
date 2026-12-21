/* harness.c: the example's core and the shells' DualSense code
   (../../base/ds5.c), with a DualSense made of bytes: ten seconds of a
   player pressing each button the example answers, by USB or by
   Bluetooth, through the input reports a controller sends, and every
   report the shells would send back, for reference.rs to hold against
   what ds5-native's Rust crate sends for the same effects. A hosted
   program; nothing here opens a device.

     harness usb|bt|audio [RATE]

   audio is USB with the controller's sound card open at RATE (48000 if
   not given), as the shells open it: first "l" and the sound card's
   stream as ds5p.h has it, its rate, channels, frame's bytes and the left
   actuator's channel. Each tick, on lines of their own: "i" and the
   DualSense's buttons, the pad's (floplib.h's) and the motion clock; "w"
   and the waveform the core asked for, or "-"; then "r" and each report
   sent; and with audio, "a" and the frames for the sound card, as bytes,
   or "-". At the end "s", the game ending, and the reports that still the
   pad. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../floplib.h"
#include "../../base/ds5.c"

static void put(void *to, const uint8_t *r, uint32_t n)
{
    (void)to;
    printf("r ");
    for (uint32_t i = 0; i < n; i++) printf("%02x", r[i]);
    printf("\n");
}

/* What the player holds at tick t: DS5P_* buttons. */
static uint32_t held(int t)
{
    if (t >= 30 && t < 60) return DS5P_CROSS;                    /* A: the motors and the tone */
    if (t >= 60 && t < 90) return DS5P_CIRCLE;                   /* B: the pulse */
    if (t >= 90 && t < 120) return DS5P_SQUARE;                  /* X: the triggers buzz */
    if (t >= 120 && t < 150) return DS5P_TRIANGLE;               /* Y: the right's raw effect */
    if (t >= 150 && t < 240) return DS5P_LEFT;                   /* to the left side: a knock */
    if (t >= 240 && t < 400) return DS5P_RIGHT | (t >= 300 ? DS5P_CIRCLE : 0);   /* the pulse moves right; a knock */
    if (t >= 400 && t < 430) return DS5P_CROSS | DS5P_CIRCLE;    /* the motors over the waveform */
    if (t >= 430 && t < 470) return DS5P_L1;                     /* turning steers */
    return 0;
}

int main(int argc, char **argv)
{
    int bt = argc > 1 && !strcmp(argv[1], "bt"), audio = argc > 1 && !strcmp(argv[1], "audio");
    static struct ds5 d;
    flop_init();
    ds5_begin(&d, bt, 0, 0, 0, 0, 0);
    if (audio) {
        uint32_t rate = argc > 2 ? (uint32_t)atoi(argv[2]) : DS5P_USB_RATE;
        if (!ds5_usb(&d, rate)) return 1;
        printf("l %d %d %d %d %u\n", DS5P_USB_RATE, DS5P_USB_CHANNELS, DS5P_USB_FRAME, DS5P_USB_HAPTICS, rate);
    }
    for (int t = 0; t < 600; t++) {
        uint8_t r[DS5P_INPUT_BT] = { 0 }, *p = r + (bt ? 2 : 1);
        uint32_t b = held(t), ts = 9000000u + 50000u * (uint32_t)t;   /* 1/3 us a unit: 50,000 a tick */
        static const uint8_t hat[16] = { 8, 0, 4, 8, 6, 7, 5, 8, 2, 1, 3, 8, 8, 8, 8, 8 };   /* by up 1, down 2, left 4, right 8 */
        r[0] = bt ? 0x31 : 0x01;
        p[0] = p[1] = p[2] = p[3] = 128;
        p[7] = (uint8_t)((b & 15) << 4 | hat[(b & DS5P_UP ? 1 : 0) | (b & DS5P_DOWN ? 2 : 0) | (b & DS5P_LEFT ? 4 : 0)
                                            | (b & DS5P_RIGHT ? 8 : 0)]);
        p[8] = (uint8_t)(b >> 4);
        p[9] = (uint8_t)(b >> 12 & 7);
        if (b & DS5P_L1) p[15] = 0x60, p[17] = 0xf8;   /* gyro: tipping away, turning right */
        p[27] = (uint8_t)ts, p[28] = (uint8_t)(ts >> 8), p[29] = (uint8_t)(ts >> 16), p[30] = (uint8_t)(ts >> 24);
        p[32] = t >= 480 && t < 520 ? 7 : 0x80;   /* a finger on the touchpad */
        p[33] = 0x00, p[34] = 0x34, p[35] = 0x12;
        p[36] = 0x80;
        p[47] = (uint8_t)((d.s.sent.right[0] & ~5) != 0) | (uint8_t)((d.s.sent.left[0] & ~5) != 0) << 4;   /* the effects it runs */
        p[52] = 0x07;                             /* the battery at 75 */
        if (bt) ds5p_seal(DS5P_SEED_INPUT, r, DS5P_INPUT_BT);
        ds5_read(&d, r, bt ? DS5P_INPUT_BT : DS5P_INPUT_USB);

        struct flop_input in;
        memset(&in, 0, sizeof in);
        ds5_pad(&d, &in.pad[0]);
        in.pads = 1;
        static uint32_t px[FLOP_W * FLOP_H];
        static int16_t au[FLOP_SAMPLES * FLOP_CHANNELS];
        flop_tick(&in, px, au);
        struct flop_feel f;
        flop_feel(0, &f);
        printf("i %u %u %u\nw ", b, in.pad[0].buttons, ts);
        if (!f.haptic) printf("-");
        for (int i = 0; f.haptic && i < 2 * in.pad[0].haptics / FLOP_HZ; i++)
            printf("%04x", (uint16_t)f.haptic[i]);
        printf("\n");
        ds5_feel(&d, &f, put, 0);
        if (audio) {
            printf("a ");
            if (!d.nusb) printf("-");
            for (uint32_t i = 0; i < d.nusb * DS5P_USB_CHANNELS; i++) printf("%02x%02x", d.usb[i] & 255, (uint16_t)d.usb[i] >> 8);
            printf("\n");
        }
    }
    printf("s\n");
    ds5_still(&d, put, 0);
    return 0;
}
