/* check/faults/wander.c: a player with no aim, who presses whatever there is:
   a core on floplib.h run headless by input made from a seed, as every
   shell might give it, to reach the pages, the ends of lists and the
   mixtures of keys no script thought of. It judges nothing: the checks the
   core is built with (check/faults/cc.py) do. The same seed gives the same
   play, whatever the machine.

       wander [-d data] [-r seed] [-n ticks] [-t seconds] [-k save]

   -d data      the data file given to flop_load
   -r seed      which play (1)
   -n ticks     how many ticks at most (36000)
   -t seconds   and how long at most (60)
   -k save      a save to begin with, any version's

   It is a shell too: it keeps the game's save as it is written, leaves the
   game and comes back to it, now and then with the save cut short or
   damaged; draws a sized game at several sizes; has a pad come and go, of
   each maker; and types, long names too. */

#define _DEFAULT_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../../floplib.h"
#include "../harness/kit.h"

int  flop_keep(const void *file, uint32_t size) __attribute__((weak));
int  flop_save(void *p, int quitting) __attribute__((weak));
void flop_saved(int where) __attribute__((weak));
void flop_screen(uint32_t most) __attribute__((weak));
const void *flop_icon(uint32_t side) __attribute__((weak));
uint32_t flop_pointer(uint32_t *px) __attribute__((weak));
void flop_feel(uint32_t pad, struct flop_feel *f) __attribute__((weak));
void flop_touch(const struct flop_touch *t) __attribute__((weak));
const char *flop_goal(void) __attribute__((weak));

static uint32_t state;
static uint32_t rnd(uint32_t n)            /* 0 to n - 1 */
{
    state ^= state << 13, state ^= state >> 17, state ^= state << 5;
    return (uint32_t)((uint64_t)state * n >> 32);
}

static const uint8_t KEYS[] = {            /* the ones games use, the likeliest more than once */
    FLOP_KEY_ENTER, FLOP_KEY_ENTER, FLOP_KEY_ENTER, FLOP_KEY_SPACE, FLOP_KEY_SPACE, FLOP_KEY_SPACE,
    FLOP_KEY_UP, FLOP_KEY_UP, FLOP_KEY_DOWN, FLOP_KEY_DOWN, FLOP_KEY_DOWN, FLOP_KEY_LEFT, FLOP_KEY_LEFT,
    FLOP_KEY_RIGHT, FLOP_KEY_RIGHT, FLOP_KEY_RIGHT, FLOP_KEY_ESCAPE, FLOP_KEY_TAB, FLOP_KEY_BACKSPACE, FLOP_KEY_LSHIFT,
    FLOP_KEY_LCTRL, FLOP_KEY_LETTER('W'), FLOP_KEY_LETTER('W'), FLOP_KEY_LETTER('A'), FLOP_KEY_LETTER('S'),
    FLOP_KEY_LETTER('D'), FLOP_KEY_LETTER('E'), FLOP_KEY_LETTER('Q'), FLOP_KEY_LETTER('R'), FLOP_KEY_LETTER('F'),
};
static const uint16_t PAD[] = {
    FLOP_PAD_A, FLOP_PAD_A, FLOP_PAD_A, FLOP_PAD_A, FLOP_PAD_B, FLOP_PAD_X, FLOP_PAD_Y, FLOP_PAD_UP, FLOP_PAD_DOWN,
    FLOP_PAD_DOWN, FLOP_PAD_LEFT, FLOP_PAD_RIGHT, FLOP_PAD_RIGHT, FLOP_PAD_LB, FLOP_PAD_RB, FLOP_PAD_START,
    FLOP_PAD_BACK, FLOP_PAD_LS, FLOP_PAD_RS,
};
static const uint16_t VENDOR[] = { 0, FLOP_VENDOR_SONY, FLOP_VENDOR_NINTENDO, FLOP_VENDOR_MICROSOFT };

/* What the player does for a while: `in` held for `ticks`. */
static uint32_t choose(struct flop_input *in, uint32_t w, uint32_t h, int device)
{
    int32_t x = in->x, y = in->y;
    struct flop_pad was = in->pad[0];
    memset(in, 0, sizeof *in);
    in->x = x, in->y = y;
    if (device == 1) {                     /* a pad in the first slot, its kind and maker kept */
        struct flop_pad *p = &in->pad[0];
        in->pads = 1;
        p->kind = was.kind ? was.kind : 1 + rnd(2);
        p->vendor = was.kind ? was.vendor : VENDOR[rnd(4)];
        p->haptics = FLOP_HAPTICS && p->kind == FLOP_KIND_DUALSENSE ? 3000 : 0;
    }
    if (rnd(4) == 0)                       /* nothing, a moment or a while */
        return rnd(8) ? 1 + rnd(20) : 60 + rnd(400);
    if (device == 1) {
        struct flop_pad *p = &in->pad[0];
        if (rnd(3))
            p->buttons = PAD[rnd(sizeof PAD / sizeof *PAD)];
        if (rnd(6) == 0)
            p->buttons |= PAD[rnd(sizeof PAD / sizeof *PAD)];
        if (rnd(3) == 0)
            p->lx = (int16_t)(rnd(65536) - 32768), p->ly = (int16_t)(rnd(65536) - 32768);
        if (rnd(4) == 0)
            p->rx = (int16_t)(rnd(65536) - 32768), p->ry = (int16_t)(rnd(65536) - 32768);
        if (rnd(4) == 0)
            p->rt = (uint8_t)rnd(256);
        if (rnd(6) == 0)
            p->lt = (uint8_t)rnd(256);
    } else if (device == 2) {              /* the mouse, where the core has it: its pointer, or its motion */
        if (rnd(2))
            in->x = (int32_t)rnd(w), in->y = (int32_t)rnd(h);
        in->mouse = rnd(2) ? FLOP_MOUSE_LEFT : (uint8_t)(rnd(8) ? 0 : 1u << rnd(3));
        in->wheel = (int8_t)(rnd(6) ? 0 : (int)rnd(7) - 3);
        in->dx = (int32_t)rnd(81) - 40, in->dy = (int32_t)rnd(41) - 20;
    } else {
        unsigned k = rnd(24) ? KEYS[rnd(sizeof KEYS)] : 4 + rnd(228);
        in->keys[k >> 3] |= (uint8_t)(1u << (k & 7));
        if (rnd(4) == 0)
            k = KEYS[rnd(sizeof KEYS)], in->keys[k >> 3] |= (uint8_t)(1u << (k & 7));
        if (rnd(12) == 0) {                /* a burst of typing: a long name fills any box */
            in->ntyped = (uint8_t)(1 + rnd(FLOP_TYPED));
            for (int i = 0; i < in->ntyped; i++)
                in->typed[i] = (char)(rnd(20) ? 'A' + rnd(26) + 32 * rnd(2) : 32 + rnd(224));
        }
    }
    return rnd(5) ? 1 + rnd(12) : 20 + rnd(160);
}

int main(int argc, char **argv)
{
    static uint32_t pixels[FLOP_MAX_W * FLOP_MAX_H], pointer[FLOP_POINTER_W * FLOP_POINTER_H];
    static int16_t audio[FLOP_SAMPLES * FLOP_CHANNELS];
    static uint8_t file[2 * FLOP_SLOT], slot[FLOP_SLOT];
    static const uint16_t SIZE[][2] = { { FLOP_W, FLOP_H }, { FLOP_W, FLOP_H }, { 1280, 800 }, { 1024, 768 }, { FLOP_H, FLOP_W },
                                        { 1920, 1080 }, { 333, 217 } };
    const char *data = 0, *save = 0;
    long ticks = 36000, seconds = 60;
    uint32_t seed = 1, w = FLOP_W, h = FLOP_H, left = 0, kept = 0, starts = 1, writes = 0;
    int opt, device = 1, quit = 0;
    struct flop_input in, now;
    size_t n;

    while ((opt = getopt(argc, argv, "d:r:n:t:k:")) != -1)
        switch (opt) {
        case 'd': data = optarg; break;
        case 'r': seed = (uint32_t)strtoul(optarg, 0, 10); break;
        case 'n': ticks = atol(optarg); break;
        case 't': seconds = atol(optarg); break;
        case 'k': save = optarg; break;
        default: fprintf(stderr, "usage: wander [-d data] [-r seed] [-n ticks] [-t seconds] [-k save]\n"); return 2;
        }
    state = seed * 2654435761u | 1;
    for (int i = 0; i < 8; i++)
        rnd(2);
    unsigned char *bytes = data ? flop_slurp(data, &n) : 0;
    if (data && !bytes) {
        fprintf(stderr, "wander: cannot read %s\n", data);
        return 2;
    }
    if (flop_load(bytes ? (void *)bytes : "", bytes ? (uint32_t)n : 0))
        puts("# data refused");
    free(bytes);                           /* the core keeps what it needs */
    if (save && (bytes = flop_slurp(save, &n))) {
        kept = n < sizeof file ? (uint32_t)n : (uint32_t)sizeof file;
        memcpy(file, bytes, kept);
        if (flop_keep)
            printf("# the save: %d\n", flop_keep(bytes, (uint32_t)n));
        free(bytes);
    }
    if (flop_screen)
        flop_screen(1 + rnd(8));
    flop_init();
    if (flop_icon)                         /* after it, as the shells ask */
        flop_icon(64), flop_icon(32), flop_icon(7);
    memset(&in, 0, sizeof in);
    uint64_t end = flop_nanos() + (uint64_t)seconds * 1000000000u;
    long t;
    for (t = 0; t < ticks && ((t & 15) || flop_nanos() < end); t++) {
        if (!left) {
            if (rnd(150) == 0)
                device = (int)rnd(3);
            left = choose(&in, w, h, device);
            if (FLOP_SIZED && rnd(400) == 0) {
                const uint16_t *s = SIZE[rnd(sizeof SIZE / sizeof *SIZE)];
                w = s[0] < FLOP_MAX_W ? s[0] : FLOP_MAX_W, h = s[1] < FLOP_MAX_H ? s[1] : FLOP_MAX_H;
                w = w < 16 ? 16 : w, h = h < 16 ? 16 : h;
            }
        }
        left--;
        now = in;
        uint32_t want = flop_want();
        if (device != 2 || !(want & (FLOP_WANT_MOUSE | FLOP_WANT_POINTER)))
            now.mouse = 0, now.wheel = 0, now.dx = now.dy = 0;
        if (want & FLOP_WANT_POINTER && !(want & FLOP_WANT_MOUSE)) {
            now.mouse |= FLOP_MOUSE_AT | FLOP_MOUSE_SHOWN;
            now.x = now.x < (int32_t)w ? now.x : (int32_t)w - 1, now.y = now.y < (int32_t)h ? now.y : (int32_t)h - 1;
            now.dx = now.dy = 0;
            if (device == 1)
                now.x = -1;
        } else {
            now.x = now.y = 0;
        }
        if (left && in.ntyped)
            in.ntyped = 0;
        int drawn = t % (seed & 1 ? 6 : 48) == 0;      /* a drawn tick is most of the time: the even seeds draw few, and get far */
        now.unseen = !drawn;
#if FLOP_TIMED
        static struct flop_input last;
        struct flop_time tm;
        memset(&tm, 0, sizeof tm);
        tm.heard = -(int32_t)(FLOP_RATE / 20);
        for (unsigned k = 0; k < 256 && tm.n < FLOP_STAMPS; k++)
            if ((last.keys[k >> 3] ^ now.keys[k >> 3]) >> (k & 7) & 1)
                tm.s[tm.n++] = (struct flop_stamp){ FLOP_STAMP_KEY, now.keys[k >> 3] >> (k & 7) & 1, (uint16_t)k,
                                                    tm.heard - (int32_t)rnd(FLOP_SAMPLES) };
        for (unsigned b = 1; b < 0x10000 && tm.n < FLOP_STAMPS; b <<= 1)
            if ((last.pad[0].buttons ^ now.pad[0].buttons) & b)
                tm.s[tm.n++] = (struct flop_stamp){ FLOP_STAMP_PAD, !!(now.pad[0].buttons & b), (uint16_t)b,
                                                    tm.heard - (int32_t)rnd(FLOP_SAMPLES) };
        last = now;
        flop_time(&tm);
#endif
        if (flop_touch && device == 2 && rnd(3) == 0) {
            struct flop_touch f;
            memset(&f, 0, sizeof f);
            f.n = 1, f.p[0].id = 1 + (uint16_t)rnd(3), f.p[0].down = (uint8_t)rnd(2);
            f.p[0].x = (int32_t)rnd(w + 40) - 20, f.p[0].y = (int32_t)rnd(h + 40) - 20;
            flop_touch(&f);
        }
#if FLOP_SIZED
        flop_size(w, h);
        quit = flop_tick(&now, pixels, audio);
        for (uint32_t s = 0; drawn && s < FLOP_STAGES; s++)
            for (uint32_t b = 0; b < FLOP_BANDS(h); b++)
                flop_band(pixels, b, s);
#else
        quit = flop_tick(&now, pixels, audio);
#endif
        (void)flop_hash();
        if (flop_pointer && drawn)
            flop_pointer(pointer);
        if (flop_goal)
            (void)flop_goal();
        for (uint32_t p = 0; flop_feel && p < FLOP_PADS; p++)
            if (now.pads >> p & 1) {
                struct flop_feel f;
                flop_feel(p, &f);
            }
        int leave = quit || rnd(4000) == 0;
        int k = flop_save ? flop_save(slot, leave) : 0;
        if (k > 0) {
            memcpy(file + (size_t)(k - 1) * FLOP_SLOT, slot, FLOP_SLOT);
            kept = sizeof file, writes++;
            if (flop_saved)
                flop_saved(rnd(20) ? 0 : (int)rnd(3) - 1);
        }
        if (leave) {                       /* out, and in again with the save, now and then a spoilt one */
            uint32_t size = kept;
            uint8_t *copy = malloc(size + 1u);
            memcpy(copy, file, size);
            if (size && rnd(6) == 0)
                size = rnd(size);
            else if (size && rnd(6) == 0)
                for (uint32_t i = rnd(8) + 1; i--;)
                    copy[rnd(size)] = (uint8_t)rnd(256);
            uint8_t *whole = malloc(size ? size : 1);      /* its own size, so a read past it is seen */
            memcpy(whole, copy, size);
            free(copy);
            if (flop_keep && size)
                flop_keep(whole, size);
            free(whole);
            flop_init();
            starts++, left = 0;
        }
    }
    printf("wandered %ld ticks from seed %u: %u starts, %u saves\n", t, seed, starts, writes);
    return 0;
}
