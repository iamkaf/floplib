/* core.c: the example game's core, the whole of it. A square on a sky,
   moved by the arrows, WASD, or any pad's d-pad or left stick, put where a
   finger is on a touchpad, and steered by turning a pad while its L1 is
   held; Space, or a pad's A, strikes a chime, heard from where the square
   is, in a room, and rumbles that pad; Enter, or a pad's R1, knocks, and
   the square knocks as it meets a side. Escape, or a pad's Start, quits.
   A dot in the corner for each pad in its slot, and under it its battery.
   Its colours are the data file's section LOOK (look.py), found by
   ../base/data.c; without it, or with a damaged file, the sky is red.

   The sound is floplib's effects (../sound/sfx.h): the chime is a recipe,
   two layers made as it plays; the knock a recording, the data file's
   section SNDS (sounds.txt, made by ../pack/sounds.c), a little higher or
   lower each time. Both are heard from an ear in the middle of the
   screen, a sound at its edge 4 m to that side and 2 m ahead.

   What a pad can feel (flop_feel), each shown by one thing, for a shell to
   do what it can of it:
   - the motors: while A is held;
   - the lightbar: the square's colour; the player LEDs: the slot's, as a
     console lights them;
   - the triggers: the left resists from a quarter of its pull; the right
     is a gun's, resisting, then giving with a click; while X is held, both
     buzz instead; while Y is held, the right is the pad's own effect,
     given raw (a DualSense's "machine": two strengths in turn);
   - the haptic waveform: while B is held, a low pulse, felt from where
     the square is; and a knock on the side of the pad when the square
     meets that side of the screen.

   It never calls the OS, keeps all its state in `s`, and uses no floating
   point: the same inputs give the same pictures, sound and hash from gcc
   and from clang. */

#include <stdint.h>
#include "../floplib.h"
#include "../base/data.h"
#include "../base/fix.h"
#include "../sound/sfx.h"

#define SIDE 16                /* the square's side, in pixels */
#define MOST 800               /* haptic frames a tick at most: 48 kHz at 60 */
#define KNOCK 4                /* ticks a knock lasts */

static struct {
    int32_t x, y;              /* the square's top left */
    uint32_t ticks;
    uint32_t pulse[FLOP_PADS], click[FLOP_PADS];   /* the waveform's phases */
    uint16_t buttons[FLOP_PADS];
    uint8_t  tone, knocked, pads, held;   /* sounding, knocking (held last tick, so a press starts one); pads present; pads holding A */
    uint8_t  knock[2];         /* ticks left of a knock on the left side, the right */
    uint8_t  battery[FLOP_PADS], charging;
} s;
static uint32_t most = 1;      /* flop_screen's */
static int16_t wave[FLOP_PADS][2 * MOST];   /* each pad's waveform this tick, made by flop_tick */
static uint16_t nwave[FLOP_PADS];           /* its frames; 0 none */

/* LOOK's colours, in look.py's order; red, the error picture, until it is read. */
enum { SKY_TOP, SKY_BOTTOM, SQUARE, SOUNDING, PAD, COLOURS };
static uint32_t look[COLOURS] = { 0x800000u, 0x800000u, 0xf0f0f0u, 0xffe070u, 0x60ff90u };

/* The recipes (../sound/sfx.h): a chime, a struck bell (FM) over its octave, sent to the room. Its level is a placeholder. */
enum { CHIME };
static const struct sfx_recipe recipes[] = {
    [CHIME] = { SFX_UI, 128, 0, 96, 2, 2400, { { SFX_FM, 56, 24, 0, 6000, 880, 880, 0, 2, 900 },
                                              { SFX_SINE, 0, 0, 0, 2400, 1760, 1760, 0, 2, 500 } } },
};
static int knock = -1;                      /* the recording's number (sfx_find) */

int flop_load(const void *data, uint32_t size)
{
    static uint8_t copy[16384];        /* the sections, unpacked: LOOK and SNDS */
    uint32_t used, n, i;
    const uint8_t *p;

    if (flop_data_load(data, size, copy, sizeof copy, 0, &used)
        || !(p = flop_data_section(FLOP_TAG('L', 'O', 'O', 'K'), &n)) || n != 4 * COLOURS)
        return 1;
    for (i = 0; i < COLOURS; i++)
        look[i] = p[4 * i] | (uint32_t)p[4 * i + 1] << 8 | (uint32_t)p[4 * i + 2] << 16;
    if (!(p = flop_data_section(FLOP_TAG('S', 'N', 'D', 'S'), &n)) || sfx_load(p, n) || (knock = sfx_find("knock")) < 0)
        return 1;
    return 0;
}

/* Channel k (16 red, 8 green, 0 blue) of the sky at row y, from top to bottom. */
static uint32_t sky(int y, int k)
{
    int32_t a = (int32_t)(look[SKY_TOP] >> k & 255), b = (int32_t)(look[SKY_BOTTOM] >> k & 255);
    return (uint32_t)(a + (b - a) * y / (FLOP_H - 1)) << k;
}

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

static uint32_t colour(void) { return s.tone ? look[SOUNDING] : look[SQUARE]; }

/* What each pad is asked to do: see the top. */
void flop_feel(uint32_t pad, struct flop_feel *f)
{
    static const uint8_t leds[FLOP_PADS] = { 0x04, 0x0a, 0x15, 0x1b };   /* a console's players 1 to 4 */
    uint16_t b = s.buttons[pad & 3];
    *f = (struct flop_feel){ 0 };
    if (s.held >> pad & 1) f->heavy = 0xc0, f->light = 0x80;
    f->set = FLOP_FEEL_LEDS | FLOP_FEEL_LIGHT;
    f->leds = leds[pad & 3];
    f->rgb = colour();
    if (b & FLOP_PAD_X) {
        f->trigger[0] = (struct flop_trigger){ FLOP_TRIGGER_BUZZ, { 0, 200, 30 } };
        f->trigger[1] = f->trigger[0];
    } else {
        f->trigger[0] = (struct flop_trigger){ FLOP_TRIGGER_RESIST, { 64, 160 } };
        f->trigger[1] = (struct flop_trigger){ FLOP_TRIGGER_WEAPON, { 70, 160, 255 } };
    }
    if (b & FLOP_PAD_Y)   /* a DualSense's mode 0x27: zones 1 to 9, strengths 3 and 7, 5 Hz, 0.3 s each */
        f->trigger[1] = (struct flop_trigger){ FLOP_TRIGGER_PAD, { 0x27, 0x02, 0x02, 3 | 7 << 3, 5, 3 } };
    f->haptic = nwave[pad & 3] ? wave[pad & 3] : 0;
}

void flop_init(void)
{
    static const struct sp_ear ear = { { 0, 0, 0 }, { { FX_ONE, 0, 0 }, { 0, FX_ONE, 0 }, { 0, 0, FX_ONE } }, { 0, 0, 0 } };
    for (uint32_t i = 0; i < sizeof s; i++) ((uint8_t *)&s)[i] = 0;   /* its padding too, which flop_hash reads */
    s.x = (FLOP_W - SIDE) / 2;
    s.y = (FLOP_H - SIDE) / 2;
    sfx_reset();
    sfx_recipes(recipes, sizeof recipes / sizeof recipes[0]);
    sfx_ear(&ear);
    sfx_room(52000, 20000, 256, 1200);      /* a small hall */
}

uint32_t flop_hash(void)
{
    const uint8_t *p = (const uint8_t *)&s;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < sizeof s; i++) h = (h ^ p[i]) * 0x01000193u;
    return h ^ sfx_hash();
}

/* Sound n from where the square is, or at a side (-1 left, 1 right). */
static void sound(int n, int side)
{
    int32_t r = side ? (side < 0 ? 0 : FLOP_W) : s.x + SIDE / 2;
    int32_t p[3] = { (r - FLOP_W / 2) * 8 * FX_M / FLOP_W, 0, 2 * FX_M };
    sfx_start(n, p, 0, 65536, 4096);
}

/* A triangle, -32768 to 32767, from a phase. */
static int32_t tri(uint32_t phase)
{
    uint32_t t = phase >> 16;
    return (int32_t)(t < 32768 ? t : 65535 - t) * 2 - 32768;
}

/* Pad n's waveform this tick, at its rate: the pulse while B is held, from
   where the square is, and the knocks, each on its side; at most 0.8 of
   full scale. */
static void haptic(int n, const struct flop_pad *p)
{
    uint32_t frames = p->haptics / FLOP_HZ, i;
    int32_t r = s.x + SIDE / 2, pulse = p->buttons & FLOP_PAD_B;
    nwave[n] = 0;
    if (!frames || frames > MOST || (!pulse && !s.knock[0] && !s.knock[1])) return;
    for (i = 0; i < frames; i++) {
        int32_t v = pulse ? tri(s.pulse[n]) * 3 / 8 : 0, k = tri(s.click[n]) * 13 / 32;
        int32_t left = v * (FLOP_W - r) / FLOP_W, right = v * r / FLOP_W;
        left += k * (int32_t)(s.knock[0] * frames - i) / (int32_t)(KNOCK * frames) * (s.knock[0] > 0);
        right += k * (int32_t)(s.knock[1] * frames - i) / (int32_t)(KNOCK * frames) * (s.knock[1] > 0);
        wave[n][2 * i] = (int16_t)left, wave[n][2 * i + 1] = (int16_t)right;
        s.pulse[n] += (uint32_t)(80ull * 4294967296ull / p->haptics);
        s.click[n] += (uint32_t)(150ull * 4294967296ull / p->haptics);
    }
    nwave[n] = (uint16_t)frames;
}

int flop_tick(const struct flop_input *in, uint32_t *px, int16_t *audio)
{
    static int32_t lr[2 * FLOP_SAMPLES];
    int dx = 0, dy = 0, quit = flop_key(in, FLOP_KEY_ESCAPE), n, tone = s.tone, knocked = s.knocked;
    int32_t wx = s.x, wy = s.y;
    dx += flop_key(in, FLOP_KEY_RIGHT) || flop_key(in, FLOP_KEY_LETTER('D'));
    dx -= flop_key(in, FLOP_KEY_LEFT) || flop_key(in, FLOP_KEY_LETTER('A'));
    dy += flop_key(in, FLOP_KEY_DOWN) || flop_key(in, FLOP_KEY_LETTER('S'));
    dy -= flop_key(in, FLOP_KEY_UP) || flop_key(in, FLOP_KEY_LETTER('W'));
    s.tone = (uint8_t)flop_key(in, FLOP_KEY_SPACE);
    s.knocked = (uint8_t)flop_key(in, FLOP_KEY_ENTER);
    s.pads = in->pads;
    s.held = s.charging = 0;
    for (n = 0; n < FLOP_PADS; n++) {
        const struct flop_pad *p = &in->pad[n];
        s.buttons[n] = p->buttons;
        s.battery[n] = p->battery;
        if (p->power & FLOP_POWER_CHARGING) s.charging |= (uint8_t)(1 << n);
        if (!(in->pads >> n & 1)) continue;
        dx += (p->buttons & FLOP_PAD_RIGHT || p->lx > 12000) - (p->buttons & FLOP_PAD_LEFT || p->lx < -12000);
        dy += (p->buttons & FLOP_PAD_DOWN || p->ly < -12000) - (p->buttons & FLOP_PAD_UP || p->ly > 12000);
        if (p->buttons & FLOP_PAD_LB) {        /* turning the pad steers: left turns left, tipping it away goes up */
            s.x -= p->gyro[1] / 320;
            s.y -= p->gyro[0] / 320;
        }
        if (p->more & FLOP_MORE_TOUCH0) {      /* a finger puts the square under it */
            s.x = (int32_t)((uint32_t)p->touch[0][0] * (FLOP_W - SIDE) / 65535);
            s.y = (int32_t)((uint32_t)p->touch[0][1] * (FLOP_H - SIDE) / 65535);
        }
        if (p->buttons & FLOP_PAD_A) s.held |= (uint8_t)(1 << n), s.tone = 1;
        if (p->buttons & FLOP_PAD_RB) s.knocked = 1;
        quit |= !!(p->buttons & FLOP_PAD_START);
    }
    s.x += 2 * (dx > 0) - 2 * (dx < 0);
    s.y += 2 * (dy > 0) - 2 * (dy < 0);
    s.x = s.x < 0 ? 0 : s.x > FLOP_W - SIDE ? FLOP_W - SIDE : s.x;
    s.y = s.y < 0 ? 0 : s.y > FLOP_H - SIDE ? FLOP_H - SIDE : s.y;
    for (n = 0; n < 2; n++)
        if (s.knock[n]) s.knock[n]--;
    if (s.x == 0 && wx != 0) s.knock[0] = KNOCK, sound(knock, -1);   /* the square meets a side: knock on it */
    if (s.x == FLOP_W - SIDE && wx != s.x) s.knock[1] = KNOCK, sound(knock, 1);
    if ((s.y == 0 || s.y == FLOP_H - SIDE) && wy != s.y) s.knock[0] = s.knock[1] = KNOCK, sound(knock, 0);
    if (s.tone && !tone) sound(CHIME, 0);
    if (s.knocked && !knocked) sound(knock, 0);
    for (n = 0; n < FLOP_PADS; n++) {
        nwave[n] = 0;
        if (in->pads >> n & 1) haptic(n, &in->pad[n]);
    }
    s.ticks++;

    /* The picture: a sky darkening downward, the square, the pads' dots
       and, under each, its battery, in the pads' colour while it charges. */
    for (int y = 0; y < FLOP_H; y++)
        for (int x = 0; x < FLOP_W; x++) {
            uint32_t c = sky(y, 16) | sky(y, 8) | sky(y, 0);
            if (x >= s.x && x < s.x + SIDE && y >= s.y && y < s.y + SIDE) c = colour();
            for (n = 0; n < FLOP_PADS; n++) {
                if (!(s.pads >> n & 1) || x < 4 + 8 * n || x >= 8 + 8 * n) continue;
                if (y >= 4 && y < 8) c = s.held >> n & 1 ? look[SOUNDING] : look[PAD];
                if (y >= 10 && y < 10 + s.battery[n] / 10) c = s.charging >> n & 1 ? look[PAD] : look[SQUARE];
            }
            px[y * FLOP_W + x] = c;
        }

    /* The sound: the effects, each where it was started, in stereo or
       folded to mono. */
    for (int i = 0; i < 2 * FLOP_SAMPLES; i++) lr[i] = 0;
    sfx_render(lr, FLOP_SAMPLES);
    for (int i = 0; i < FLOP_SAMPLES; i++) {
        int32_t left = sfx_clip16(lr[2 * i]), right = sfx_clip16(lr[2 * i + 1]);
        if (FLOP_CHANNELS == 2) audio[2 * i] = (int16_t)left, audio[2 * i + 1] = (int16_t)right;
        else audio[i] = (int16_t)((left + right) / 2);
    }
    return quit;
}
