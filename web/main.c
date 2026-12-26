/* web/main.c: the web shell's half in WebAssembly. The core and this file
   are one wasm32 module, freestanding, with no C library; the other half
   is the page's script (web/shell.html), which owns the canvas, the sound,
   the input devices, the clock and the save. This half only holds the
   buffers the two share and calls the core as floplib.h says, so the page
   needs to know nothing of C but where the buffers are.

   The page reads and writes the buffers in the module's memory: the
   input before each tick, the picture and the sound after it, and the
   save's bytes. The data file and a kept save are put after the module's
   own memory (__heap_base) by the page, which grows the memory to hold
   them; the core keeps what it needs at flop_load and flop_keep, so the
   page may overwrite them afterwards.

   Exported, besides the core's own floplib.h functions that the page
   calls directly (flop_tick is called through web_tick):

     web_info(k)          the manifest's numbers and names, by k (below)
     web_input()          the struct flop_input the next tick reads
     web_touch()          the struct flop_touch flop_touch reads
     web_time()           the struct flop_time flop_time reads
     web_pixels()         the picture (FLOP_MAX_W by FLOP_MAX_H words at most)
     web_rgba(n)          the picture's first n pixels as a canvas's bytes
     web_audio()          the tick's sound
     web_feel(n)          pad n's struct flop_feel, as flop_feel wrote it
     web_ds5_buf()        a report the page hands in: 512 bytes, its id first
     web_ds5_begin(n, bt, edge, nfw)
                          pad n is a DualSense the page holds (by WebHID), by
                          Bluetooth or USB, an Edge or not, its firmware's
                          feature report 0x20 in web_ds5_buf (nfw 0: none)
     web_ds5_read(n, len) its input report, len bytes in web_ds5_buf
     web_ds5_feel(n)      flop_feel for pad n made into its own reports, as
                          the native shells send them (../base/ds5.c): the
                          triggers' effects, the motors, the lights and the
                          haptic waveform; their bytes in web_ds5_out
     web_ds5_still(n)     its motors, triggers and waveform stopped, the
                          same way; their bytes in web_ds5_out
     web_ds5_out()        those reports: each its length (two bytes, low
                          first), then its bytes, its id first
     web_slot()           the save's slot, FLOP_SLOT bytes, as flop_save wrote it
     web_pointer()        flop_pointer, into web_pointer_px()'s FLOP_POINTER_W
                          by FLOP_POINTER_H words: its number
     web_start(data, n, save, m, most)
                          flop_load, flop_keep (m 0: no save), flop_screen and
                          flop_init: flop_load's result
     web_kept()           what flop_keep said of the save web_start gave it
                          (0 when it gave none): 1 taken, -1 refused
     web_tick(w, h, skip) a tick: flop_tick, and for a sized game first
                          flop_size(w, h) and after it every band of every
                          stage on this one thread, but none where skip is
                          1 (a tick the page will not show, which the game
                          is told) or 2 (the same, and it is not told:
                          web/check.mjs); flop_tick's result
   and in a module made to draw on a GPU too (web/build --gpu):
     web_arm(on)          the ticks from here keep their frames as a list
                          (render/list.h) in place of drawing them, or draw
                          them again
     web_listed()         the last tick's frame: -1 drawn, its picture in
                          web_pixels; 0 listed; else listed, lacking what
                          list.h's FR_LACKS_ bits say
     web_list()           the list, a struct fr_list */

#include "../floplib.h"
#include "../base/gain.h"
#if RD_LIST
#include "../render/list.h"
#endif

static struct flop_input input;
static struct flop_touch touch;
static struct flop_time stamps;
static uint32_t pixels[FLOP_MAX_W * FLOP_MAX_H];
static uint32_t rgba[FLOP_MAX_W * FLOP_MAX_H];
static int16_t audio[FLOP_SAMPLES * FLOP_CHANNELS];
static struct flop_feel feel;
static uint8_t slot[FLOP_SLOT];
static uint32_t pointer[FLOP_POINTER_W * FLOP_POINTER_H];

#define WEB __attribute__((visibility("default")))

WEB struct flop_input *web_input(void) { return &input; }
WEB struct flop_touch *web_touch(void) { return &touch; }
WEB struct flop_time *web_time(void) { return &stamps; }
WEB uint32_t *web_pixels(void) { return pixels; }
WEB int16_t *web_audio(void) { return audio; }
WEB uint8_t *web_slot(void) { return slot; }

/* The picture's first n pixels as a canvas takes them: the bytes R, G, B
   and A, A opaque. */
WEB uint32_t *web_rgba(uint32_t n)
{
    for (uint32_t i = 0; i < n && i < FLOP_MAX_W * FLOP_MAX_H; i++) {
        uint32_t p = pixels[i];
        rgba[i] = 0xff000000u | (p & 0xff) << 16 | (p & 0xff00) | (p >> 16 & 0xff);
    }
    return rgba;
}

WEB struct flop_feel *web_feel(uint32_t n)
{
    flop_feel(n, &feel);
    return &feel;
}

/* A DualSense the page holds by WebHID: the Gamepad API reads it, but
   gives a page no way to its triggers' effects, lights or haptics, so
   flop_feel goes to it as its own reports, made as the native shells make
   them (../base/ds5.c, ds5-native's protocol). The page sends each. */
#include "../base/ds5.c"

static struct ds5 ds5s[FLOP_PADS];
static uint8_t ds5_in[512];
static uint8_t ds5_out[4096];
static uint32_t ds5_n;

static void ds5_put(void *to, const uint8_t *r, uint32_t n)
{
    (void)to;
    if (ds5_n + 2 + n > sizeof ds5_out)
        return;                        /* more than a tick sends: the rest waits for the session's next */
    ds5_out[ds5_n++] = (uint8_t)n, ds5_out[ds5_n++] = (uint8_t)(n >> 8);
    for (uint32_t i = 0; i < n; i++)
        ds5_out[ds5_n++] = r[i];
}

WEB uint8_t *web_ds5_buf(void) { return ds5_in; }
WEB uint8_t *web_ds5_out(void) { return ds5_out; }
WEB void web_ds5_begin(uint32_t n, int bt, int edge, uint32_t nfw)
{
    if (n < FLOP_PADS)
        ds5_begin(&ds5s[n], bt, edge, 0, 0, nfw ? ds5_in : 0, nfw > sizeof ds5_in ? sizeof ds5_in : nfw);
}
WEB void web_ds5_read(uint32_t n, uint32_t len)
{
    if (n < FLOP_PADS)
        ds5_read(&ds5s[n], ds5_in, len > sizeof ds5_in ? sizeof ds5_in : len);
}
WEB uint32_t web_ds5_feel(uint32_t n)
{
    ds5_n = 0;
    if (n < FLOP_PADS) {
        flop_feel(n, &feel);
        ds5_feel(&ds5s[n], &feel, ds5_put, 0);
    }
    return ds5_n;
}
WEB uint32_t web_ds5_still(uint32_t n)
{
    ds5_n = 0;
    if (n < FLOP_PADS)
        ds5_still(&ds5s[n], ds5_put, 0);
    return ds5_n;
}
/* the pad is the Gamepad API's here (shell.html), and the waveform never goes to a sound card */
static void (*const ds5_unused[])(void) __attribute__((unused)) = {(void (*)(void))ds5_pad, (void (*)(void))ds5_usb};

/* flop_pointer into the buffer web_pointer_px gives: its number, which
   changes whenever the shape does. */
WEB uint32_t web_pointer(void) { return flop_pointer(pointer); }
WEB uint32_t *web_pointer_px(void) { return pointer; }

#ifndef GAME_ID
#define GAME_ID GAME_NAME
#endif
#ifndef GAME_TOUCH
#define GAME_TOUCH ""
#endif

/* k: 0 GAME_W, 1 GAME_H, 2 GAME_HZ, 3 GAME_RATE, 4 GAME_CHANNELS,
   5 FLOP_SLOT, 6 FLOP_POINTER_W, 7 FLOP_POINTER_H, 8 FLOP_SIZED,
   9 FLOP_MAX_W, 10 FLOP_MAX_H, 11 the game's gain (base/gain.h's
   FLOP_GAIN_Q: 4096 is 0 dB, which the page plays the sound at); 16 GAME_NAME, 17 GAME_ID, 18 GAME_SAVE,
   19 GAME_DATA, 20 GAME_TOUCH (the on-screen controls, "" for none), each
   the address of its string, ended by a zero byte. */
WEB uint32_t web_info(uint32_t k)
{
    switch (k) {
    case 0: return GAME_W;
    case 1: return GAME_H;
    case 2: return GAME_HZ;
    case 3: return GAME_RATE;
    case 4: return GAME_CHANNELS;
    case 5: return FLOP_SLOT;
    case 6: return FLOP_POINTER_W;
    case 7: return FLOP_POINTER_H;
    case 8: return FLOP_SIZED;
    case 9: return FLOP_MAX_W;
    case 10: return FLOP_MAX_H;
    case 11: return FLOP_GAIN_Q;
    case 16: return (uint32_t)(uintptr_t)GAME_NAME;
    case 17: return (uint32_t)(uintptr_t)GAME_ID;
    case 18: return (uint32_t)(uintptr_t)GAME_SAVE;
    case 19: return (uint32_t)(uintptr_t)GAME_DATA;
    case 20: return (uint32_t)(uintptr_t)GAME_TOUCH;
    }
    return 0;
}

static int kept;
WEB int web_kept(void) { return kept; }

WEB int web_start(const void *data, uint32_t n, const void *save, uint32_t m, uint32_t most)
{
    int bad = flop_load(data, n);
    if (m)
        kept = flop_keep(save, m);
    flop_screen(most);
    flop_init();
    return bad;
}

#if RD_LIST
WEB void web_arm(int on) { fr_list_arm(on); }
WEB int web_listed(void) { return fr_list.listed ? (int)fr_list.lacks : -1; }
WEB const struct fr_list *web_list(void) { return &fr_list; }
#endif

WEB int web_tick(uint32_t w, uint32_t h, uint32_t skip)
{
#if RD_LIST
    fr_list.listed = 0;                /* a tick that draws no frame of the renderer's leaves the picture it drew */
#endif
#if FLOP_SIZED
    w = w < 16 ? 16 : w > FLOP_MAX_W ? FLOP_MAX_W : w;
    h = h < 16 ? 16 : h > FLOP_MAX_H ? FLOP_MAX_H : h;
    flop_size(w, h);
    input.unseen = skip == 1;          /* behind: this one's picture is not even worked out; 2, a check's: worked out as ever, its bands left out */
    int quit = flop_tick(&input, pixels, audio);
    if (skip)
        return quit;
    for (uint32_t stage = 0; stage < FLOP_STAGES; stage++)
        for (uint32_t band = 0; band < FLOP_BANDS(h); band++)
            flop_band(pixels, band, stage);
    return quit;
#else
    (void)w, (void)h, (void)skip;
    return flop_tick(&input, pixels, audio);
#endif
}
