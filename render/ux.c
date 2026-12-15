/* render/ux.c: how a game's interface works (ux.h). */

#include "ux.h"
#include "../base/fix.h"

/* ---- buttons */

struct ux_button ux_button(int hand, uint32_t button, const char *key)
{
    static const uint8_t arrow[16] = { 0, UX_UP, UX_DOWN, UX_UPDOWN, UX_LEFT, 0, 0, 0, UX_RIGHT, 0, 0, 0, UX_SIDES, 0, 0, UX_WAYS };
    static const uint8_t keyed[10] = { UX_UP, UX_DOWN, UX_LEFT, UX_RIGHT, UX_UPDOWN, UX_SIDES, UX_WAYS, UX_LMB, UX_RMB, UX_WHEEL };
    struct ux_button b = { UX_KEY, UX_LETTERS, 0, 0 };
    const int ds = hand == HAND_PLAYSTATION;

    if (hand <= 0) {
        if (!key || !*key || (uint8_t)*key > 10)
            b.letters = key;
        else
            b.sign = keyed[*key - 1], b.body = b.sign >= UX_LMB ? UX_MOUSE : UX_KEY;
        return b;
    }
    _Static_assert((FLOP_PAD_UP | FLOP_PAD_DOWN | FLOP_PAD_LEFT | FLOP_PAD_RIGHT) == 15 && FLOP_PAD_UP == 1 && FLOP_PAD_DOWN == 2
                   && FLOP_PAD_LEFT == 4, "arrow[] is by the d-pad's bits");
    if (button && button < 16) {
        b.body = UX_DPAD, b.sign = arrow[button];
        return b;
    }
    b.letters = hand_name(hand, button);
    switch (button) {
    case FLOP_PAD_A: case FLOP_PAD_B: case FLOP_PAD_X: case FLOP_PAD_Y:
        b.body = UX_FACE, b.place = button == FLOP_PAD_A ? 0 : button == FLOP_PAD_B ? 1 : button == FLOP_PAD_X ? 2 : 3;
        if (ds)
            b.sign = (uint8_t)(UX_CROSS + b.place);
        break;
    case FLOP_PAD_LB: case FLOP_PAD_RB: b.body = UX_BUMPER; break;
    case HAND_LT: case HAND_RT: b.body = UX_TRIGGER; break;
    case FLOP_PAD_START: b.body = UX_SMALL, b.sign = hand == HAND_NINTENDO ? 0 : UX_LINES; break;   /* Nintendo's +, in letters */
    case FLOP_PAD_BACK: b.body = UX_SMALL, b.sign = hand == HAND_NINTENDO ? 0 : UX_PAGES; break;
    case UX_LSTICK: b.body = UX_STICK, b.letters = "L"; break;
    case UX_RSTICK: b.body = UX_STICK, b.letters = "R"; break;
    default: b.body = UX_STICK;        /* a stick pressed: L3, RS */
    }
    if (b.sign)
        b.letters = 0;
    return b;
}

/* ---- a line of prompts */

static int asks(const struct ux_look *l, void *to, int hand, const struct ux_ask *a, int n, int x, int y, int size, struct ux_box *at, int draw)
{
    int first = 1, glued = 0;          /* glued: after words that lead into its button */

    for (int k = 0; k < n; k++) {
        const int shown = hand > 0 ? a[k].button != 0 : a[k].key != 0, words = a[k].words && *a[k].words;
        int from;
        if (at)
            at[k] = (struct ux_box){ x, y, 0, size };
        if (!shown && (a[k].button || a[k].key))
            continue;
        from = x += first ? 0 : (glued ? l->gap : l->apart) * size / 256;
        if (shown) {
            const struct ux_button b = ux_button(hand, a[k].button, a[k].key);
            if (draw)
                l->button(to, x, y, &b, size);
            x += l->button_w(&b, size) + (words ? l->gap * size / 256 : 0);
        }
        if (words) {
            if (draw)
                l->words(to, x, y, a[k].words, size);
            x += l->words_w(a[k].words, size);
        }
        if (at)
            at[k].x = from, at[k].w = x - from;
        first = 0, glued = !shown;
    }
    return x;
}

int ux_asks(const struct ux_look *l, void *to, int hand, const struct ux_ask *a, int n, int x, int y, int size, struct ux_box *at)
{
    return asks(l, to, hand, a, n, x, y, size, at, 1);
}

int ux_asks_w(const struct ux_look *l, int hand, const struct ux_ask *a, int n, int size) { return asks(l, 0, hand, a, n, 0, 0, size, 0, 0); }

/* ---- words in rows */

int ux_row(const char *s, char *row, int most, int wide, int size, int (*words_w)(const char *s, int size))
{
    int len = 0, fits = 0;

    for (;;) {
        while (s[len] && s[len] != ' ' && s[len] != '\n' && len < most - 1)
            row[len] = s[len], len++;
        row[len] = 0;
        if (fits && (words_w(row, size) > wide || (s[len] && s[len] != ' ' && s[len] != '\n')))   /* too wide, or cut short by `most` */
            break;
        fits = len;
        if (s[len] != ' ' || len >= most - 1)
            break;
        row[len] = ' ', len++;
    }
    row[fits] = 0;
    while (s[fits] == ' ')
        fits++;
    return s[fits] == '\n' ? fits + 1 : fits;
}

/* ---- a painted frame, stretched */

int ux_slice(int d, int n, int size, int a, int b, int s)
{
    const int mid = n - (a + b) * s;

    if (d < a * s || (mid <= 0 && d < n / 2))
        return d / s < size ? d / s : size - 1;
    if (d >= n - b * s || mid <= 0)
        return size - 1 - (n - 1 - d) / s < 0 ? 0 : size - 1 - (n - 1 - d) / s;
    return a + (d - a * s) * (size - a - b) / mid;
}

/* ---- a meter's motion */

const struct ux_pace UX_PACE = { 64, 30, 26, 17 };

static int32_t toward(int32_t at, int32_t to, int k)   /* k of 256 of the way, and one at least */
{
    const int32_t step = (int32_t)((int64_t)(to - at) * k / 256);

    return !k ? to : at + (step ? step : (to > at) - (to < at));
}

void ux_meter_now(struct ux_meter *m, int32_t v)
{
    v = v < 0 ? 0 : v > UX_FULL ? UX_FULL : v;
    *m = (struct ux_meter){ v, v, v, 0, 0, 0 };
}

void ux_meter_set(struct ux_meter *m, int32_t v, const struct ux_pace *p)
{
    v = v < 0 ? 0 : v > UX_FULL ? UX_FULL : v;
    if (v == m->value)
        return;
    m->way = v > m->value ? 1 : -1;
    m->value = v, m->flash = 255, m->wait = (p ? p : &UX_PACE)->wait;
}

void ux_meter_tick(struct ux_meter *m, const struct ux_pace *p)
{
    p = p ? p : &UX_PACE;
    m->shown = toward(m->shown, m->value, p->ease);
    if (m->wait)
        m->wait--;
    else
        m->trail = toward(m->trail, m->shown, p->drain);
    m->trail = m->trail < m->shown ? m->shown : m->trail;
    m->flash = m->flash > p->fade ? (uint8_t)(m->flash - p->fade) : 0;
}

/* ---- a wipe's timing */

void ux_wipe_go(struct ux_wipe *w, int shut, int hold, int open)
{
    *w = (struct ux_wipe){ 1, (uint16_t)(shut < 1 ? 1 : shut), (uint16_t)(hold < 0 ? 0 : hold), (uint16_t)(open < 0 ? 0 : open) };
}

int ux_wipe_tick(struct ux_wipe *w)
{
    if (!w->t)
        return 0;
    if (++w->t > w->shut + w->hold + w->open + 1)
        w->t = 0;
    return w->t == w->shut + 1;
}

int32_t ux_wipe_shut(const struct ux_wipe *w)
{
    const int t = w->t - 1, open = w->shut + w->hold + w->open - t;

    return !w->t ? 0 : t < w->shut ? fx_ease(t, w->shut) : t <= w->shut + w->hold ? UX_FULL : fx_ease(open, w->open);
}

/* ---- something landing */

int ux_settle(int t, int amp, int len)
{
    const int64_t left = len - t;

    if (t < 0)
        return amp;
    if (t >= len)
        return 0;
    return (int)((int64_t)amp * left * left / ((int64_t)len * len) * fx_cos((uint32_t)(t * 39322 / len) & 0xffff) >> 14);
}

/* ---- numbers as words */

char *ux_num(char *s, int32_t n, int w)
{
    char t[12];
    uint32_t v = n < 0 ? 0u - (uint32_t)n : (uint32_t)n;
    int k = 0, i = 0;

    do t[k++] = (char)('0' + v % 10), v /= 10; while (v);
    if (n < 0)
        t[k++] = '-';
    while (k + i < w)
        s[i++] = ' ';
    while (k)
        s[i++] = t[--k];
    s[i] = 0;
    return s;
}

char *ux_time(char *s, uint32_t ticks)
{
    const uint32_t cs = (uint32_t)((uint64_t)ticks * 100 / FLOP_HZ), sec = cs / 100 % 60, c = cs % 100;
    char *p = s;

    ux_num(p, (int32_t)(cs / 6000), 1);
    while (*p)
        p++;
    *p++ = ':';
    *p++ = (char)('0' + sec / 10), *p++ = (char)('0' + sec % 10);
    *p++ = '.';
    *p++ = (char)('0' + c / 10), *p++ = (char)('0' + c % 10);
    *p = 0;
    return s;
}
