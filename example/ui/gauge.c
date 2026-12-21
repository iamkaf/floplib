/* gauge.c: a look of an instrument's printed plate (ui.h). Share Tech
   Mono's even letters, hairlines and ticks, nothing filled but what is
   chosen; a panel that is a field of dots, worked out for each pixel; a
   dial and its needle for a meter; and an iris of eight blades for a wipe.

   The colours: hue 306, light and rich, by a roll; one dark ink of the
   same hue for every line, and a green, its opposite, for the needle. */

#include "ui.h"
#include "faces/gauge.h"

#define PLATE 0xf7c1ec
#define INK   0x3b0a45
#define LIVE  0x007a4d
#define HAIR  F(1.25)

static int words_w(const char *s, int size) { ink_use(&face_gauge), ink_track = size / 10; return ink_words_w(s, size); }
static void say(int x, int y, const char *s, int size, uint32_t rgb) { ink_use(&face_gauge), ink_track = size / 10, ink_halo_w = 0; ink_words(x, y, s, size, rgb, 256); }
static void line(int x0, int y0, int x1, int y1) { ink_rule(F(x0), F(y0), F(x1), F(y1), HAIR, INK, 256); }
static const char *caps(const char *s)
{
    static char up[128];
    int i = 0;

    for (; s[i] && i < 127; i++)
        up[i] = (char)(s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i]);
    up[i] = 0;
    return up;
}

static void ground(uint32_t *px, const struct screen *s)
{
    (void)s;
    for (int i = 0; i < FLOP_W * FLOP_H; i++)
        px[i] = PLATE;
    for (int x = 40; x <= 1240; x += 20)   /* a rule along the top and the foot */
        line(x, 30, x, x % 100 == 40 ? 46 : 37), line(x, 690, x, x % 100 == 40 ? 674 : 683);
    line(40, 30, 1240, 30), line(40, 690, 1240, 690);
}

static void title(const struct screen *s, const char *a, const char *b)
{
    const int w = (int)((int64_t)F(1200) * fx_ease(s->t, 40) >> 16);
    char all[64];
    int n = 0;

    for (; *a && n < 40; a++) all[n++] = *a;
    all[n++] = ' ';
    for (; *b && n < 60; b++) all[n++] = *b;
    all[n] = 0;
    ink_use(&face_gauge), ink_track = F(20), ink_halo_w = 0;
    ink_words(F(40), F(118), caps(all), F(40), INK, 256);
    ink_rule(F(40), F(142), F(40) + w, F(142), HAIR, INK, 256);
}

/* side by side under the title, each its number and its name, the chosen one struck solid */
static void choice(const struct screen *s, int k, const char *words)
{
    const int x = 40 + k * 400, on = k == s->at, w = on ? 400 * (s->moved < 8 ? s->moved + 1 : 9) / 9 : 0;
    const char num[3] = { '0', (char)('1' + k), 0 };

    if (w)
        ink_box(x, 142, x + w, 206, INK, 256);
    line(x + 400, 142, x + 400, 206), line(x, 206, x + 400, 206);
    say(F(x + 18), F(182), num, F(12), w > 60 ? PLATE : INK);
    say(F(x + 64), F(184), caps(words), F(18), w > 200 ? PLATE : INK);
}

/* no edge at all: a field of dots that thins out downward, and a rule down its side */
static void panel(uint32_t *px, const struct screen *s, const char *head, const char *words)
{
    char row[96];
    int y = 356, n;

    (void)s;
    for (int j = 250; j < 640; j++)
        for (int i = 660; i < 1240; i++) {
            const int u = i % 10 - 5, v = j % 10 - 5, r = 9 * (640 - j) / 390;
            if (u * u + v * v < r)
                px[j * FLOP_W + i] = 0xe58fd4;
        }
    line(660, 250, 660, 640);
    ink_box(684, 262, 1216, 312, PLATE, 256);
    say(F(696), F(298), caps(head), F(22), INK);
    for (; (n = ux_row(words, row, sizeof row, F(500), F(15), words_w)); words += n, y += 38) {
        ink_box(684, y - 26, 696 + words_w(row, F(15)) / INK_F + 12, y + 11, PLATE, 256);
        say(F(696), F(y), row, F(15), INK);
    }
}

static void polar(int32_t a, int r, int *x, int *y) { *x = F(350) + (int)((int64_t)r * turn_sin(a) >> 14), *y = F(500) - (int)((int64_t)r * turn_cos(a) >> 14); }
static int32_t angle(int32_t v) { return -23000 + (int32_t)((int64_t)v * 46000 >> 16); }   /* the scale's, 0 to UX_FULL */

static void meter(const struct screen *s, const char *name)
{
    char num[8];
    int x, y, u, v;

    for (int k = 0; k <= 50; k++) {
        const int32_t a = angle(k * UX_FULL / 50);
        polar(a, F(218), &x, &y), polar(a, F(k % 5 ? 208 : 194), &u, &v), ink_rule(x, y, u, v, k % 5 ? HAIR : F(2.5), INK, 256);
        if (k % 10 == 0)
            polar(a, F(168), &x, &y), ux_num(num, k * 2, 1), say(x - words_w(num, F(12)) / 2, y + F(6), num, F(12), INK);
    }
    for (int32_t at = s->oil.shown; at < s->oil.trail; at += 700)   /* what was lost: hatched, until it goes */
        polar(angle(at), F(228), &x, &y), polar(angle(at), F(244), &u, &v), ink_rule(x, y, u, v, HAIR, INK, 256);
    polar(angle(s->oil.shown), F(186), &x, &y), polar(angle(s->oil.shown) + 32768, F(40), &u, &v);
    ink_rule(u, v, x, y, F(4) + s->oil.flash / 8, LIVE, 256);
    ink_ring(F(350), F(500), F(6), F(12), INK, 256);
    ux_num(num, (int32_t)((int64_t)s->oil.shown * 100 >> 16), 3);
    say(F(350) - words_w(num, F(30)) / 2, F(624), num, F(30), INK);
    say(F(350) - words_w(caps(name), F(12)) / 2, F(652), caps(name), F(12), INK);
}

/* a button: its letters in square brackets; a face button's shape in a lozenge */
static int button_w(const struct ux_button *b, int size) { return b->letters ? words_w(b->letters, size) + size * 2 : size * 5 / 2; }
static void button(void *to, int x, int y, const struct ux_button *b, int size)
{
    const int w = button_w(b, size), cx = x + w / 2, cy = y - size / 2, h = size * 5 / 4;

    (void)to;
    if (b->body == UX_FACE) {
        ink_move(cx, cy - h), ink_to(cx + h, cy), ink_to(cx, cy + h), ink_to(cx - h, cy), ink_close();
        ink_stroke(HAIR, INK, 256);
    } else
        for (int d = -1; d <= 1; d += 2) {
            ink_move(cx + d * (w / 2 - size / 3), cy - h * 4 / 5), ink_to(cx + d * w / 2, cy - h * 4 / 5);
            ink_to(cx + d * w / 2, cy + h * 4 / 5), ink_to(cx + d * (w / 2 - size / 3), cy + h * 4 / 5);
            ink_stroke(HAIR, INK, 256);
        }
    ux_sign(b->sign, cx, cy, b->body == UX_FACE ? size * 2 / 5 : size * 4 / 5, HAIR, LIVE, 256);
    if (b->letters)
        say(cx - words_w(b->letters, size) / 2, y, b->letters, size, LIVE);
}
static void prompt(void *to, int x, int y, const char *s, int size) { (void)to; say(x, y, caps(s), size, INK); }
static void prompts(const struct screen *s, const struct ux_ask *a, int n)
{
    ux_asks(&skin_gauge.asks, 0, s->hand, a, n, F(1240) - ux_asks_w(&skin_gauge.asks, s->hand, a, n, F(13)), F(664), F(13), 0);
}

/* eight blades close on the middle, turning as they come */
static void wipe(uint32_t *px, int32_t shut, int opening)
{
    const int r = (int)((int64_t)F(800) * (UX_FULL - shut) >> 16);
    const int32_t turn = (int32_t)((int64_t)shut * (opening ? -16000 : 16000) >> 16);

    (void)px;
    ink_move(0, 0), ink_to(0, F(720)), ink_to(F(1280), F(720)), ink_to(F(1280), 0), ink_close();
    for (int k = 0; k < 8 && r; k++)
        (k ? ink_to : ink_move)(F(640) + (int)((int64_t)r * turn_sin(turn + k * 8192) >> 14), F(360) - (int)((int64_t)r * turn_cos(turn + k * 8192) >> 14));
    ink_fill(INK, 256);
    for (int k = 0; k < 8 && shut; k++) {   /* a blade's edge, out from each corner */
        const int32_t a = turn + k * 8192;
        const int x = F(640) + (int)((int64_t)r * turn_sin(a) >> 14), y = F(360) - (int)((int64_t)r * turn_cos(a) >> 14);
        ink_rule(x, y, x + (int)((int64_t)F(1500) * turn_sin(a + 12288) >> 14), y - (int)((int64_t)F(1500) * turn_cos(a + 12288) >> 14), HAIR, PLATE, 256);
    }
}

const struct skin skin_gauge = {
    .pace = { 22, 50, 12, 9 }, .shut = 30, .hold = 4, .open = 30,
    .asks = { words_w, prompt, button_w, button, 170, 560 },
    .ground = ground, .title = title, .choice = choice, .panel = panel, .meter = meter, .prompts = prompts, .wipe = wipe,
};
