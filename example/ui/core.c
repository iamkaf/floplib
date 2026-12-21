/* core.c: one screen, a title, a menu, a panel, a meter, prompts and a
   wipe, in three looks that share nothing (paper.c, gauge.c, book.c;
   ui.h's struct skin). Up and down choose; left and right spend the oil and
   fill it; Enter or a pad's lowest button wipes to the next look; Escape
   or a pad's right button quits. Everything here is how it works, and
   names no colour, no typeface and no place. */

#include "ui.h"
#include "../../base/data.h"

static const struct skin *const skins[] = { &skin_paper, &skin_gauge, &skin_book };
enum { SKINS = sizeof skins / sizeof *skins };

static const char *const choice[CHOICES] = { "Set off", "The map", "Settings" };
static const char *const about[CHOICES][2] = {
    { "The last ferry", "It leaves at dusk, with you or without. Bring a lamp, and oil enough for the far side." },
    { "Nine islands", "Six are drawn. The rest you were told about by people who had only heard." },
    { "Sound and sight", "How loud the sea is, how large the words are, and which hand holds the lamp." },
};
static const struct ux_ask asks[] = {
    { FLOP_PAD_UP | FLOP_PAD_DOWN, UX_K_UPDOWN, "choose" },
    { FLOP_PAD_LEFT | FLOP_PAD_RIGHT, UX_K_SIDES, "oil" },
    { FLOP_PAD_A, "Enter", "next look" },
    { FLOP_PAD_B, "Esc", "quit" },
};

static struct {
    struct screen s;
    struct ux_wipe wipe;
    int skin, wiping;                  /* the look now; the one whose wipe it is */
    uint32_t held;
} g;
static uint32_t most = 1;
const uint8_t *frame_px;

int flop_load(const void *data, uint32_t size)
{
    static uint8_t copy[96 * 96 * 3];
    uint32_t used, n;

    if (flop_data_load(data, size, copy, sizeof copy, 0, &used) || !(frame_px = flop_data_section(FLOP_TAG('F', 'R', 'A', 'M'), &n)) || n != sizeof copy)
        return frame_px = 0, 1;
    return 0;
}

int  flop_keep(const void *file, uint32_t size) { (void)file; (void)size; return 0; }
int  flop_save(void *p, int quitting) { (void)p; (void)quitting; return 0; }
void flop_saved(int where) { (void)where; }
void flop_screen(uint32_t m) { most = m; }
const void *flop_icon(uint32_t side) { (void)side; return 0; }
uint32_t flop_pointer(uint32_t *px) { for (int i = 0; i < FLOP_POINTER_W * FLOP_POINTER_H; i++) px[i] = 0; return 0; }
uint32_t flop_want(void) { return (most < 2 ? most : 2) << 8 | FLOP_WANT_WINDOW; }
void flop_feel(uint32_t pad, struct flop_feel *f) { (void)pad; *f = (struct flop_feel){ 0 }; }

void flop_init(void)
{
    uint8_t *p = (uint8_t *)&g;

    for (uint32_t i = 0; i < sizeof g; i++)
        p[i] = 0;
    g.s.hand = HAND_NEW, g.s.moved = 255;
    ux_meter_now(&g.s.oil, UX_FULL * 7 / 10);
}

uint32_t flop_hash(void)
{
    const uint8_t *p = (const uint8_t *)&g;
    uint32_t h = 0x811c9dc5u;

    for (uint32_t i = 0; i < sizeof g; i++)
        h = (h ^ p[i]) * 0x01000193u;
    return h;
}

/* what is held, as the menu's own five: the d-pad's four bits, and OK */
#define OK 16u
static uint32_t menu(const struct flop_input *in)
{
    static const uint8_t key[4] = { FLOP_KEY_UP, FLOP_KEY_DOWN, FLOP_KEY_LEFT, FLOP_KEY_RIGHT };
    uint32_t m = flop_key(in, FLOP_KEY_ENTER) ? OK : 0;

    for (int k = 0; k < 4; k++)
        m |= flop_key(in, key[k]) ? 1u << k : 0;
    for (int n = 0; n < FLOP_PADS; n++)
        if (in->pads >> n & 1)
            m |= (in->pad[n].buttons & 15) | (in->pad[n].buttons & FLOP_PAD_A ? OK : 0);
    return m;
}

int flop_tick(const struct flop_input *in, uint32_t *px, int16_t *audio)
{
    const struct skin *k = skins[g.skin];
    const uint32_t now = menu(in), press = now & ~g.held;
    int quit = flop_key(in, FLOP_KEY_ESCAPE);

    for (int n = 0; n < FLOP_PADS; n++)
        quit |= (in->pads >> n & 1) && in->pad[n].buttons & FLOP_PAD_B;
    for (int i = 0; i < FLOP_SAMPLES * FLOP_CHANNELS; i++)
        audio[i] = 0;

    g.held = now, g.s.t++, g.s.moved += g.s.moved < 255;
    g.s.hand = hand_used(in, g.s.hand);
    if (!g.wipe.t) {
        if (press & (FLOP_PAD_UP | FLOP_PAD_DOWN))
            g.s.was = g.s.at, g.s.moved = 0, g.s.at = ux_next(g.s.at, CHOICES, press & FLOP_PAD_UP ? -1 : 1, 7);
        if (press & FLOP_PAD_LEFT)
            ux_meter_set(&g.s.oil, g.s.oil.value - UX_FULL / 5, &k->pace);
        if (press & FLOP_PAD_RIGHT)
            ux_meter_set(&g.s.oil, g.s.oil.value + UX_FULL / 5, &k->pace);
        if (press & OK)
            g.wiping = g.skin, ux_wipe_go(&g.wipe, k->shut, k->hold, k->open);
    }
    ux_meter_tick(&g.s.oil, &k->pace);
    if (ux_wipe_tick(&g.wipe))         /* covered whole: the next look */
        g.skin = (g.skin + 1) % SKINS, g.s.t = 0;

    k = skins[g.skin];
    ink_onto(px);
    ink_halo_w = ink_slant = ink_track = 0, ink_wide = 256;
    k->ground(px, &g.s);
    k->title(&g.s, "Long Way", "Home");
    for (int i = 0; i < CHOICES; i++)
        k->choice(&g.s, i, choice[i]);
    k->panel(px, &g.s, about[g.s.at][0], about[g.s.at][1]);
    k->meter(&g.s, "Oil");
    k->prompts(&g.s, asks, sizeof asks / sizeof *asks);
    if (g.wipe.t)
        skins[g.wiping]->wipe(px, ux_wipe_shut(&g.wipe), g.wipe.t > g.wipe.shut);
    return quit;
}
