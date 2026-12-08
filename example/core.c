/* core.c: the example game's core, the whole of it. A square on a sky,
   moved by the arrows, WASD, or any pad's d-pad or left stick; Space, or a
   pad's A, sounds a tone, heard from where the square is, and rumbles that
   pad; each pad's lightbar is the square's colour. A dot in the corner for
   each pad in its slot. Escape, or a pad's Start, quits. It never calls the OS, keeps all its state in `s`, and
   uses no floating point: the same inputs give the same pictures, sound
   and hash from gcc and from clang. */

#include <stdint.h>
#include "../floplib.h"

#define SIDE 16                /* the square's side, in pixels */

static struct {
    int32_t x, y;              /* the square's top left */
    uint32_t phase;            /* the tone's, a whole turn in 2^32 */
    uint32_t ticks;
    uint8_t  tone, pads, held; /* sounding; pads present; pads holding A */
} s;
static uint32_t most = 1;      /* flop_screen's */

int  flop_load(const void *data, uint32_t size) { (void)data; (void)size; return 0; }
int  flop_keep(const void *file, uint32_t size) { (void)file; (void)size; return 0; }
int  flop_save(void *p, int quitting) { (void)p; (void)quitting; return 0; }   /* nothing to save */
void flop_saved(int where) { (void)where; }
void flop_screen(uint32_t m) { most = m; }
const void *flop_icon(uint32_t side) { (void)side; return 0; }
uint32_t flop_pointer(uint32_t *px)
{
    for (int i = 0; i < FLOP_POINTER_W * FLOP_POINTER_H; i++) px[i] = 0;
    return 0;
}
uint32_t flop_want(void) { return (most < 3 ? most : 3) << 8 | FLOP_WANT_WINDOW; }
/* Each pad: its motors while its A is held, the lightbar the square's
   colour, and the player LED of its slot; nothing for the triggers and
   no waveform. A shell does what it can of it. */
void flop_feel(uint32_t pad, struct flop_feel *f)
{
    *f = (struct flop_feel){ 0 };
    if (s.held >> pad & 1) f->heavy = 0xc0, f->light = 0x80;
    f->set = FLOP_FEEL_LEDS | FLOP_FEEL_LIGHT;
    f->leds = (uint8_t)(1u << pad);
    f->rgb = s.tone ? 0xffe070u : 0xf0f0f0u;
}

void flop_init(void)
{
    s.x = (FLOP_W - SIDE) / 2;
    s.y = (FLOP_H - SIDE) / 2;
    s.phase = s.ticks = 0;
    s.tone = s.pads = s.held = 0;
}

uint32_t flop_hash(void)
{
    const uint8_t *p = (const uint8_t *)&s;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < sizeof s; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

int flop_tick(const struct flop_input *in, uint32_t *px, int16_t *audio)
{
    int dx = 0, dy = 0, quit = flop_key(in, FLOP_KEY_ESCAPE);
    dx += flop_key(in, FLOP_KEY_RIGHT) || flop_key(in, FLOP_KEY_LETTER('D'));
    dx -= flop_key(in, FLOP_KEY_LEFT) || flop_key(in, FLOP_KEY_LETTER('A'));
    dy += flop_key(in, FLOP_KEY_DOWN) || flop_key(in, FLOP_KEY_LETTER('S'));
    dy -= flop_key(in, FLOP_KEY_UP) || flop_key(in, FLOP_KEY_LETTER('W'));
    s.tone = (uint8_t)flop_key(in, FLOP_KEY_SPACE);
    s.pads = in->pads;
    s.held = 0;
    for (int n = 0; n < FLOP_PADS; n++) {
        const struct flop_pad *p = &in->pad[n];
        if (!(in->pads >> n & 1)) continue;
        dx += (p->buttons & FLOP_PAD_RIGHT || p->lx > 12000) - (p->buttons & FLOP_PAD_LEFT || p->lx < -12000);
        dy += (p->buttons & FLOP_PAD_DOWN || p->ly < -12000) - (p->buttons & FLOP_PAD_UP || p->ly > 12000);
        if (p->buttons & FLOP_PAD_A) s.held |= (uint8_t)(1 << n), s.tone = 1;
        quit |= !!(p->buttons & FLOP_PAD_START);
    }
    s.x += 2 * (dx > 0) - 2 * (dx < 0);
    s.y += 2 * (dy > 0) - 2 * (dy < 0);
    s.x = s.x < 0 ? 0 : s.x > FLOP_W - SIDE ? FLOP_W - SIDE : s.x;
    s.y = s.y < 0 ? 0 : s.y > FLOP_H - SIDE ? FLOP_H - SIDE : s.y;
    s.ticks++;

    /* The picture: a sky darkening downward, the square, the pads' dots. */
    for (int y = 0; y < FLOP_H; y++)
        for (int x = 0; x < FLOP_W; x++) {
            uint32_t c = (uint32_t)(40 + y / 3) << 16 | (uint32_t)(60 + y / 2) << 8 | (uint32_t)(150 - y / 2);
            if (x >= s.x && x < s.x + SIDE && y >= s.y && y < s.y + SIDE)
                c = s.tone ? 0xffe070u : 0xf0f0f0u;
            for (int n = 0; n < FLOP_PADS; n++)
                if (s.pads >> n & 1 && y >= 4 && y < 8 && x >= 4 + 8 * n && x < 8 + 8 * n)
                    c = s.held >> n & 1 ? 0xffe070u : 0x60ff90u;
            px[y * FLOP_W + x] = c;
        }

    /* The sound: a 440 Hz triangle while the tone sounds, each channel as
       loud as the square is near its side. */
    for (int i = 0; i < FLOP_SAMPLES; i++) {
        int32_t v = 0;
        if (s.tone) {
            uint32_t t = s.phase >> 16;                       /* 0 to 65535, a turn */
            v = (int32_t)(t < 32768 ? t : 65535 - t) - 16384; /* -16384 to 16383 */
            v /= 4;
            s.phase += (uint32_t)(440ull * 4294967296ull / FLOP_RATE);
        }
        int32_t r = s.x + SIDE / 2;                           /* 0 to FLOP_W */
        int16_t left = (int16_t)(v * (FLOP_W - r) / FLOP_W), right = (int16_t)(v * r / FLOP_W);
        if (FLOP_CHANNELS == 2) audio[2 * i] = left, audio[2 * i + 1] = right;
        else audio[i] = (int16_t)v;
    }
    return quit;
}
