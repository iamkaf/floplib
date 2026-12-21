/* book.c: a look of an old storybook (ui.h). Almendra's pen-drawn letters,
   a carved and gilded frame that is a painted picture (frame.c) stretched
   by ux_slice, a flask of oil for a meter, seals of red wax for buttons,
   and blots of ink that run together for a wipe.

   The colours: hue 56, dark and rich, by a roll; its gold and its pale,
   and one red, the wax. */

#include "ui.h"
#include "faces/book.h"

#define NIGHT 0x17160a
#define GOLD  0xd8b548
#define PALE  0xf0e6b4
#define DIM   0x9a8f58
#define WAX   0xa81f33

static int words_w(const char *s, int size) { ink_use(&face_book), ink_track = 0; return ink_words_w(s, size); }
static void say(int x, int y, const char *s, int size, uint32_t rgb) { ink_use(&face_book), ink_track = 0, ink_halo_w = 0; ink_words(x, y, s, size, rgb, 256); }
static void mid(int cx, int y, const char *s, int size, uint32_t rgb) { say(cx - words_w(s, size) / 2, y, s, size, rgb); }

static void frame(uint32_t *px, int x, int y, int w, int h)
{
    for (int j = 0; j < h && frame_px; j++) {
        const uint8_t *row = frame_px + ux_slice(j, h, 96, 30, 30, 1) * 96 * 3;
        for (int i = 0; i < w; i++) {
            const uint8_t *p = row + ux_slice(i, w, 96, 30, 30, 1) * 3;
            px[(y + j) * FLOP_W + x + i] = (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
        }
    }
}

/* a page of dark vellum, lit from its middle, in the frame */
static void ground(uint32_t *px, const struct screen *s)
{
    (void)s;
    frame(px, 0, 0, FLOP_W, FLOP_H);
    for (int y = 26; y < FLOP_H - 26; y++)
        for (int x = 26; x < FLOP_W - 26; x++) {
            const int u = x - 640, v = (y - 330) * 3 / 2, d = (u * u + v * v) >> 11, k = d > 256 ? 0 : 256 - d;
            px[y * FLOP_W + x] = mixed(NIGHT, 0x4a4218, k);
        }
}

/* a flourish, out from (x, y) toward d */
static void flourish(int x, int y, int d, int r, uint32_t rgb)
{
    ink_move(x, y), ink_quad(x + d * r, y - r / 2, x + d * r * 2, y), ink_quad(x + d * r * 5 / 2, y + r / 3, x + d * r * 9 / 4, y - r / 3);
    ink_quad(x + d * r * 2, y - r * 2 / 3, x + d * r * 7 / 4, y - r / 4), ink_stroke(F(2.5), rgb, 256);
    ink_ring(x + d * r / 2, y + r / 4, r / 14 + F(1), r / 7 + F(2), rgb, 256);
}

static void title(const struct screen *s, const char *a, const char *b)
{
    char all[64];
    int n = 0;

    for (; *a && n < 40; a++) all[n++] = *a;
    all[n++] = ' ';
    for (; *b && n < 60; b++) all[n++] = *b;
    all[n] = 0;
    n = words_w(all, F(60)) / 2;
    ink_words(F(640) - n, F(150), all, F(60), GOLD, s->t < 40 ? (int)s->t * 32 / 5 : 256);
    flourish(F(640) - n - F(24), F(134), -1, F(44), GOLD), flourish(F(640) + n + F(24), F(134), 1, F(44), GOLD);
}

static void choice(const struct screen *s, int k, const char *words)
{
    const int on = k == s->at, y = F(244 + k * 58), size = F(on ? 31 : 24), w = words_w(words, size) / 2, in = s->moved < 14 ? 14 - s->moved : 0;

    mid(F(640), y, words, size, on ? PALE : DIM);
    if (on)
        flourish(F(640) - w - F(18) - in * F(2), y - F(10), -1, F(26), WAX), flourish(F(640) + w + F(18) + in * F(2), y - F(10), 1, F(26), WAX);
}

static void panel(uint32_t *px, const struct screen *s, const char *head, const char *words)
{
    char row[96];
    int y = 500, n;

    (void)s;
    frame(px, 280, 400, 720, 224);
    mid(F(640), F(466), head, F(27), GOLD);
    for (; (n = ux_row(words, row, sizeof row, F(590), F(19), words_w)); words += n, y += 34)
        mid(F(640), F(y + 8), row, F(19), PALE);
}

/* a round flask: its oil rocks as it falls */
static void meter(const struct screen *s, const char *name)
{
    const int cx = 1118, cy = 470, r = 84;
    const int level = (int)((int64_t)(2 * r - 8) * s->oil.shown >> 16), late = (int)((int64_t)(2 * r - 8) * s->oil.trail >> 16);

    ink_ring(F(cx), F(cy), F(r + 14), F(28), 0xffe9a0, s->oil.flash / 6);
    for (int j = 1; j < 2 * r - 4; j += 2) {   /* what is in it, a line at a time from the foot */
        const int half = (int)fx_sqrt((uint64_t)((r - 5) * (r - 5) - (j + 4 - r) * (j + 4 - r) > 0 ? (r - 5) * (r - 5) - (j + 4 - r) * (j + 4 - r) : 0));
        const int rock = (int)((int64_t)turn_sin((int32_t)s->t * 900) * (3 + s->oil.flash / 24) >> 14);
        const int y = cy + r - 4 - j;
        for (int i = -half; i < half; i += 6) {   /* its surface leans with the rocking */
            const int up = j - i * rock / r;
            if (up <= level || up <= late)
                ink_box(cx + i, y - 1, cx + (i + 6 < half ? i + 6 : half), y + 1, up <= level ? mixed(0x7a5a10, 0xf0c040, j * 256 / (2 * r)) : 0x4a3a14, 256);
        }
    }
    ink_ring(F(cx), F(cy), F(r), F(5), PALE, 200);
    ink_move(F(cx - 20), F(cy - r + 4)), ink_to(F(cx - 20), F(cy - r - 38)), ink_to(F(cx - 30), F(cy - r - 46)), ink_stroke(F(5), PALE, 200);
    ink_move(F(cx + 20), F(cy - r + 4)), ink_to(F(cx + 20), F(cy - r - 38)), ink_to(F(cx + 30), F(cy - r - 46)), ink_stroke(F(5), PALE, 200);
    ink_box(cx - 17, cy - r - 58, cx + 17, cy - r - 20, 0x7a4a22, 256);
    ink_move(F(cx - 50), F(cy - 30)), ink_quad(F(cx - 44), F(cy - 58), F(cx - 18), F(cy - 62)), ink_stroke(F(6), 0xffffff, 130);
    mid(F(cx), F(cy + r + 42), name, F(24), GOLD);
}

/* a seal of wax, its edge run out unevenly, what is on it raised */
static int button_w(const struct ux_button *b, int size) { return b->letters && b->letters[1] ? words_w(b->letters, size * 4 / 5) + size * 2 : size * 5 / 2; }
static void button(void *to, int x, int y, const struct ux_button *b, int size)
{
    const int w = button_w(b, size), cx = x + w / 2, cy = y - size * 2 / 5, r = size * 5 / 4;

    (void)to;
    for (int pass = 0; pass < 2; pass++) {
        for (int k = 0; k <= 24; k++) {
            const int32_t a = k % 24 * 65536 / 24;
            const int run = r * (244 + (int)(fx_hash((uint32_t)(k % 24), 5) % 36)) / 256 - (pass ? size / 6 : 0);
            (k ? ink_to : ink_move)(cx + (int)((int64_t)run * w / (2 * r) * turn_sin(a) >> 14), cy + (int)((int64_t)run * turn_cos(a) >> 14) - (pass ? size / 14 : 0));
        }
        ink_fill(pass ? WAX : 0x5e0d1b, 256);
    }
    for (int pass = 0; pass < 2; pass++) {   /* its shade under it, then itself */
        const int o = pass ? 0 : F(1.5);
        const uint32_t rgb = pass ? 0xffdfc8 : 0x4a0713;
        ux_sign(b->sign, cx, cy + o, b->sign >= UX_UP ? size * 2 / 3 : size * 3 / 7, F(3), rgb, 256);
        if (b->letters)
            say(cx - words_w(b->letters, size * 4 / 5) / 2, cy + size * 2 / 5 + o, b->letters, size * 4 / 5, rgb);
    }
}
static void prompt(void *to, int x, int y, const char *s, int size) { (void)to; say(x, y, s, size, PALE); }
static void prompts(const struct screen *s, const struct ux_ask *a, int n)
{
    ux_asks(&skin_book.asks, 0, s->hand, a, n, F(640) - ux_asks_w(&skin_book.asks, s->hand, a, n, F(17)) / 2, F(670), F(17), 0);
}

/* ink dropped on the page: each blot spreads from its own place in its own time, its edge uneven */
static void wipe(uint32_t *px, int32_t shut, int opening)
{
    enum { BLOTS = 16 };
    int bx[BLOTS], by[BLOTS], br[BLOTS];

    (void)opening;
    for (int k = 0; k < BLOTS; k++) {
        const uint32_t h = fx_hash((uint32_t)k, 11);
        const int32_t t = shut - (int32_t)(h >> 20) * 5;   /* some fall later */
        bx[k] = (k % 4) * 340 + (int)(h % 220) + 20, by[k] = (k / 4) * 190 + (int)((h >> 9) % 130) + 10;
        br[k] = t <= 0 ? 0 : (int)((int64_t)420 * t >> 16);
    }
    for (int y = 0; y < FLOP_H; y++)
        for (int x = 0; x < FLOP_W; x++)
            for (int k = 0; k < BLOTS && shut < UX_FULL; k++) {
                const int u = x - bx[k], v = y - by[k], ragged = (int)((turn_sin(u * 900 + v * 300) + turn_sin(v * 1100 - u * 500 + k * 9000)) >> 11), r = br[k] + ragged;
                if (br[k] && r > 0 && u * u + v * v < r * r) {
                    px[y * FLOP_W + x] = 0x0b0a05;
                    break;
                }
            }
    if (shut >= UX_FULL)
        ink_box(0, 0, FLOP_W, FLOP_H, 0x0b0a05, 256);
}

const struct skin skin_book = {
    .pace = { 14, 60, 8, 5 }, .shut = 44, .hold = 8, .open = 40,
    .asks = { words_w, prompt, button_w, button, 130, 520 },
    .ground = ground, .title = title, .choice = choice, .panel = panel, .meter = meter, .prompts = prompts, .wipe = wipe,
};
