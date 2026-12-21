/* paper.c: a look of cut paper (ui.h). Lilita One's fat letters stuck on
   one by one, sheets cut by hand that throw a shadow, pennants on a string
   for a meter, and a wipe of two torn sheets that meet.

   The colours: hue 196, light and rich, by a roll; white, two deeper blues
   and one yellow round it. */

#include "ui.h"
#include "faces/paper.h"

#define SKY   0x7fd0ea
#define DEEP  0x10607f
#define MID   0x35a3c8
#define SHEET 0xf8fcfd
#define SUN   0xffd84a
#define SHADE 0x0a3a50

static int jag(int k, int n) { return (int)(fx_hash((uint32_t)k, 77) % (uint32_t)(2 * n + 1)) - n; }   /* -n .. n */

/* a sheet cut by hand, no edge quite straight, over its shadow */
static void sheet(int x, int y, int w, int h, int seed, int rough, uint32_t rgb, int lift)
{
    for (int pass = 0; pass < 2; pass++) {
        const int ox = pass ? 0 : F(lift), oy = pass ? 0 : F(lift) * 3 / 2;
        const int px[8] = { x, x + w / 2, x + w, x + w, x + w, x + w / 2, x, x }, py[8] = { y, y, y, y + h / 2, y + h, y + h, y + h, y + h / 2 };
        for (int k = 0; k < 8; k++)
            (k ? ink_to : ink_move)(px[k] + jag(seed * 16 + k, F(rough)) + ox, py[k] + jag(seed * 16 + k + 8, F(rough)) + oy);
        ink_fill(pass ? rgb : SHADE, pass ? 256 : 90);
    }
}

static int words_w(const char *s, int size) { ink_use(&face_paper), ink_track = 0; return ink_words_w(s, size); }
static void say(int x, int y, const char *s, int size, uint32_t rgb) { ink_use(&face_paper), ink_track = 0, ink_halo_w = 0; ink_words(x, y, s, size, rgb, 256); }

/* a row of hills, cut from one sheet */
static void hills(int y, int high, int wide, int from, uint32_t rgb)
{
    for (int pass = 0; pass < 2; pass++) {
        const int up = pass ? 0 : F(9);
        ink_move(0, F(720)), ink_to(0, F(y) - up);
        for (int x = from; x < 1280; x += wide)
            ink_quad(F(x + wide / 2), F(y - high) - up, F(x + wide), F(y) - up);
        ink_to(F(1290), F(720));
        ink_fill(pass ? rgb : SHADE, pass ? 256 : 50);
    }
}

static void ground(uint32_t *px, const struct screen *s)
{
    for (int i = 0; i < FLOP_W * FLOP_H; i++)
        px[i] = SKY;
    ink_ring(F(530) + F(4), F(480) + F(7), F(55), F(110), SHADE, 70);
    ink_ring(F(530), F(480), F(55), F(110), SUN, 256);
    hills(560, 210, 460, -160, 0x5bbedd), hills(625, 170, 380, -60, MID);
    hills(690, 90 + (int)(turn_sin((int32_t)s->t * 200) * 6 >> 14), 300, -120, DEEP);
}

static void title(const struct screen *s, const char *a, const char *b)
{
    int x = F(76), n = 0;

    ink_use(&face_paper), ink_track = 0;
    for (int row = 0; row < 2; row++, x = F(150))
        for (const char *p = row ? b : a; *p; p++, n++) {   /* a letter at a time, each stuck on a little askew */
            const char c[2] = { *p, 0 };
            const int drop = ux_settle((int)s->t - n * 3, F(-420), 26), y = F(row ? 268 : 148) + jag(n + 40, F(7)) + drop, size = F(86) + jag(n + 60, F(6));
            ink_halo = SHADE, ink_halo_w = F(7);
            ink_words(x + F(4), y + F(8), c, size, SHADE, 90);
            ink_halo = SHEET;
            ink_words(x, y, c, size, n % 3 == 0 ? 0xe2447c : n % 3 == 1 ? DEEP : MID, 256);
            x += ink_words_w(c, size) + F(9);
        }
    ink_halo_w = 0;
}

static void choice(const struct screen *s, int k, const char *words)
{
    const int on = k == s->at, out = on ? F(46) - ux_settle(s->moved, F(46), 22) : k == s->was && s->moved < 10 ? F(46) * (10 - s->moved) / 10 : 0;
    const int x = F(70 + k * 22) + out, y = F(330 + k * 84), size = F(27), w = words_w(words, size) + F(70);

    sheet(x, y, w, F(62), 3 + k, 4, on ? SUN : SHEET, on ? 9 : 4);
    say(x + F(34), y + F(45), words, size, on ? SHADE : DEEP);
}

static void panel(uint32_t *px, const struct screen *s, const char *head, const char *words)
{
    char row[96];
    int y = F(396), n;

    (void)px;
    sheet(F(690), F(306), F(520), F(236), 9 + s->at, 9, SHEET, 9);
    sheet(F(884), F(284), F(130), F(40), 20, 3, 0xe2447c, 3);   /* the tape it hangs by */
    say(F(734), y - F(24), head, F(27), DEEP);
    for (y += F(22); (n = ux_row(words, row, sizeof row, F(440), F(18), words_w)); words += n, y += F(35))
        say(F(734), y, row, F(18), 0x2b6d86);
}

static void meter(const struct screen *s, const char *name)
{
    const int n = 10, whole = ux_of(s->oil.shown, n), late = ux_of(s->oil.trail, n), sway = s->oil.flash * s->oil.way / 16;
    const int x0 = 690, y0 = 88;

    say(F(x0 - 6), F(y0 - 14), name, F(24), DEEP);
    ink_move(F(x0 - 10), F(y0)), ink_quad(F(x0 + 235), F(y0 + 46 + sway), F(x0 + 480), F(y0));
    ink_stroke(F(4), SHADE, 256);
    for (int k = 0; k < n; k++) {      /* the lost let go one by one, and hang pale */
        const int d = 2 * k - n + 1, x = F(x0 + 10 + k * 46), fall = k >= whole && k < late ? F(16) : 0;
        const int y = F(y0) + F(23 + sway / 2) * (n * n - d * d) / (n * n) + fall, on = k < whole;
        for (int pass = 0; pass < 2; pass++) {
            const int o = pass ? 0 : F(3);
            ink_move(x + o, y + o), ink_to(x + F(38) + o, y + o), ink_to(x + F(19) + o + fall / 2, y + F(48) + o), ink_fill(!pass ? SHADE : on ? k % 2 ? SUN : 0xe2447c : fall ? SHEET : 0xa9ddee, pass ? 256 : 90);
        }
    }
}

/* what a button is: a round sticker for a face, a cut tag for the rest */
static int button_w(const struct ux_button *b, int size)
{
    return b->body == UX_FACE || !b->letters ? size * 9 / 4 : words_w(b->letters, size * 3 / 4) + size * 5 / 4;
}
static void button(void *to, int x, int y, const struct ux_button *b, int size)
{
    static const uint32_t rgb[4] = { MID, 0xe2447c, 0x6a4fc0, 0x1d9c74 };
    const int w = button_w(b, size), cx = x + w / 2, cy = y - size / 2, r = size * 9 / 8;

    (void)to;
    if (b->body == UX_FACE) {
        ink_ring(cx + F(2), cy + F(4), r / 2, r, SHADE, 110), ink_ring(cx, cy, r / 2, r, SHEET, 256);
        ink_ring(cx, cy, r * 3 / 8, r * 3 / 4, rgb[b->place], 256);
        ux_sign(b->sign, cx, cy, r * 3 / 8, F(4), SHEET, 256);
    } else {
        sheet(x, cy - r, w, 2 * r, 30, 2, SHEET, 3);
        ux_sign(b->sign, cx, cy, r * 5 / 8, F(3), 0xe2447c, 256);
    }
    if (b->letters)
        say(cx - words_w(b->letters, size * 3 / 4) / 2, cy + size * 3 / 8, b->letters, size * 3 / 4, b->body == UX_FACE ? SHEET : 0xe2447c);
}
static void prompt(void *to, int x, int y, const char *s, int size) { (void)to; say(x, y, s, size, SHEET); }
static void prompts(const struct screen *s, const struct ux_ask *a, int n) { ux_asks(&skin_paper.asks, 0, s->hand, a, n, F(60), F(688), F(19), 0); }

/* two torn sheets come in from the sides and meet, tooth in tooth */
static void wipe(uint32_t *px, int32_t shut, int opening)
{
    (void)px, (void)opening;
    for (int side = 0; side < 2; side++)
        for (int pass = 0; pass < 2; pass++) {
            const int in = (int)((int64_t)F(720) * shut >> 16) + (pass ? 0 : F(10)), far = side ? F(1280) : 0, d = side ? -1 : 1;
            ink_move(far - d * F(60), F(-20));
            for (int k = 0; k <= 12; k++)
                ink_to(far + d * (in - F(70)) + ((k + side) % 2 ? d * F(44) : 0) + d * jag(k + side * 20, F(8)), F(k * 62 - 12));
            ink_to(far - d * F(60), F(740)), ink_fill(!pass ? SHADE : side ? 0xe2447c : SUN, pass ? 256 : 110);
        }
}

const struct skin skin_paper = {
    .pace = { 0, 26, 40, 12 }, .shut = 24, .hold = 6, .open = 26,
    .asks = { words_w, prompt, button_w, button, 120, 380 },
    .ground = ground, .title = title, .choice = choice, .panel = panel, .meter = meter, .prompts = prompts, .wipe = wipe,
};
