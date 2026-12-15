/* tests/web/probe.c: a core for web/check.mjs to play (tests/web/check),
   which every part of that check can see: a press of a key, the mouse's
   left button, a finger or a pad's button counts one and sounds a tone for
   a tenth of a second; the count is the picture's colour and its save
   (base/save.h), written as it changes; flop_touch takes the fingers. Built with
   -DLOOK=1, it turns a view by the mouse (FLOP_WANT_MOUSE), which the
   page captures, and the motion turns it; with -DQUIT=1 too, Escape ends
   it. -DSHY=1 sounds only for Q, a
   key the check's tries never press, so its sound is the steps'. -DGOAL=1
   tells two goals (flop_goal), at the first press and at the third. Two more
   are broken on purpose, for the check to fail: -DFORGET=1 never takes
   its save back, -DDEAF=1 makes no sound. Its manifest is probe.h. */
#include "../../floplib.h"
#include "../../base/save.h"

#ifndef LOOK
#define LOOK 0
#endif
#ifndef QUIT
#define QUIT 0
#endif
#ifndef FORGET
#define FORGET 0
#endif
#ifndef DEAF
#define DEAF 0
#endif
#ifndef SHY
#define SHY 0
#endif
static struct { uint32_t count, saved, sounding, turn, held, phase, q; } s;
static struct save sv = { FLOP_TAG('P', 'R', 'O', 'B'), 1, 0, 0, 0, 0, 0, 0, 0 };
static uint32_t kept;                          /* the count a save held */
static uint8_t fingers;

int flop_load(const void *data, uint32_t size) { (void)data; return size == 0; }
int flop_keep(const void *file, uint32_t size)
{
    if (FORGET)
        return 0;
    return save_keep(&sv, file, size, &kept, sizeof kept, 0);
}
int flop_save(void *p, int quitting)
{
    (void)quitting;
    if (s.count == s.saved)
        return 0;
    s.saved = s.count;
    return save_write(&sv, p, &s.count, sizeof s.count);
}
void flop_saved(int where) { save_saved(&sv, where); }
void flop_init(void)
{
    save_fresh(&sv);
    s = (__typeof__(s)){ kept, kept, 0, 0, 0, 0, 0 };
}
void flop_screen(uint32_t most) { (void)most; }
const void *flop_icon(uint32_t side) { (void)side; return 0; }
uint32_t flop_pointer(uint32_t *px)
{
    for (int i = 0; i < FLOP_POINTER_W * FLOP_POINTER_H; i++) px[i] = i < 4 ? 0xffffffffu : 0;
    return 1;
}
uint32_t flop_want(void) { return 1u << 8 | FLOP_WANT_WINDOW | (LOOK ? FLOP_WANT_MOUSE : FLOP_WANT_POINTER); }
uint32_t flop_hash(void) { return s.count * 2654435761u ^ s.turn * 40503u ^ s.sounding; }
#if GOAL
const char *flop_goal(void) { return s.count > 2 ? "third-press" : s.count ? "first-press" : 0; }
#endif
void flop_feel(uint32_t pad, struct flop_feel *f) { (void)pad; *f = (struct flop_feel){ 0 }; }
void flop_touch(const struct flop_touch *t)
{
    uint8_t n = 0;
    for (uint32_t i = 0; i < t->n; i++) n += t->p[i].down;
    fingers = n;
}

int flop_tick(const struct flop_input *in, uint32_t *pixels, int16_t *audio)
{
    uint32_t held = 0;
    for (int i = 0; i < 32; i++) held |= in->keys[i];
    held = (held ? 1 : 0) | (in->mouse & FLOP_MOUSE_LEFT ? 2 : 0) | (fingers ? 4 : 0);
    for (int n = 0; n < FLOP_PADS; n++)
        if (in->pads >> n & 1 && in->pad[n].buttons) held |= 8;
    uint32_t q = flop_key(in, FLOP_KEY_LETTER('Q'));
    if (held & ~s.held)                         /* a press: counted, and a tone */
        s.count++, s.sounding = SHY ? s.sounding : FLOP_HZ / 10;
    if (SHY && q && !s.q)
        s.sounding = FLOP_HZ / 10;
    s.q = q;
    s.held = held;
    s.turn += (uint32_t)in->dx;
    for (int i = 0; i < FLOP_W * FLOP_H; i++)
        pixels[i] = (i % FLOP_W < 8 && i / FLOP_W < 8) ? 0xffffffu : (s.count * 0x2f1b07u + (s.turn & 0xff)) & 0xffffff;
    for (int i = 0; i < FLOP_SAMPLES; i++) {
        int16_t v = 0;
        if (s.sounding && !DEAF)
            v = (s.phase++ / 50 & 1) ? 6000 : -6000;    /* 480 Hz */
        audio[2 * i] = audio[2 * i + 1] = v;
    }
    if (s.sounding) s.sounding--;
    return QUIT && flop_key(in, FLOP_KEY_ESCAPE);
}
