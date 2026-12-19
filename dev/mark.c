/* dev/mark.c: marks, in a dev build: Tab (or the key the game's manifest
   names, GAME_MARK_KEY, with GAME_MARK_NAME to show, where its own
   controls use Tab) holds the game and takes up to
   four lines of words over the picture as it stands; Enter keeps them,
   with the picture, in the session (keep.c), and Escape drops them. A
   pad does the same: both sticks pressed together (L3 and R3) on any pad
   open a mark, A keeps it and B drops it; words typed meanwhile are
   its, and a mark kept from the pad with none says "(pad mark)". The
   dev build says so in a corner all the time, and plainly for its first
   15 seconds. Whoever reads a mark can play the session again to its tick
   (check/replay/replay show SESSION TICK) and see the same moment.

   In the session's directory:

       marks.txt        a line a mark, as it is kept:
                            mark <n> <tick> <seconds since 1970, UTC> <the words>
                        n counts from 1; tick is the picture on the screen
                        when Tab was pressed, as a harness numbers them
                        (tick t is the picture after tick t ran); the words
                        as typed, Windows-1252, on one line
       mark-<n>.png     the picture, as the game drew it, without this

   Freestanding, as keep.c is. dev.c calls it:

       flop_mark_before(in, pixels)  before each tick, with the picture as
                                     the game left it: 1 holds the game (a
                                     mark is taking its words, or has just
                                     been kept or dropped), and what was
                                     typed is the mark's. Keys, mouse
                                     and pad buttons still down when a
                                     mark ends reach the game only once
                                     let go.
       flop_mark_after(pixels)       after each tick, or each frame held:
                                     the words, or the corner's note, drawn
                                     over the picture */

#include <stdint.h>
#include "../floplib.h"

/* The font, render/text.c, under names of our own: a core that draws with
   it too is linked into the same program. */
#define tx_shadow mk_tx_shadow
#define tx_star   mk_tx_star
#define tx_pad    mk_tx_pad
#define tx_glyph  mk_tx_glyph
#define tx_width  mk_tx_width
#define tx_text   mk_tx_text
#define tx_centre mk_tx_centre
#define tx_right  mk_tx_right
#include "../render/text.c"

const char *flop_keep_dir(void);
uint32_t    flop_keep_ticks(void);

#ifndef GAME_MARK_KEY
#define GAME_MARK_KEY  FLOP_KEY_TAB      /* the key that marks */
#define GAME_MARK_NAME "Tab"
#endif
#define CHORD   (FLOP_PAD_LS | FLOP_PAD_RS) /* both sticks pressed: the pad's mark */
#define BUTTONS (FLOP_MOUSE_LEFT | FLOP_MOUSE_RIGHT | FLOP_MOUSE_MIDDLE | FLOP_MOUSE_BACK | FLOP_MOUSE_FORWARD)
#define LEFT    (FLOP_W / 16)            /* the box's margin */
#define WRAP    ((FLOP_W - 2 * LEFT) / 6) /* letters a line of it holds */
#define WORDS   (4 * WRAP)               /* four lines at most */
#define GOLD    0xffd060

static int typing, tab, n;
static char words[WORDS + 1];
static uint32_t marks, tick, frames, until;
static const char *said;
static char saying[64];
static uint8_t keys[32], buttons;        /* still down from a mark: not the game's until let go */
static uint16_t pad[FLOP_PADS], was_pad[FLOP_PADS]; /* the same of each pad's; each pad's last frame */

/* ---- words */

static char *put(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    *p = 0;
    return p;
}

static char *dec(char *p, uint64_t v)
{
    char d[24];
    int k = 0;
    do
        d[k++] = (char)('0' + v % 10);
    while ((v /= 10));
    while (k)
        *p++ = d[--k];
    *p = 0;
    return p;
}

static const char *path(const char *dir, const char *name, uint32_t num, const char *ext)
{
    static char b[1100];
    char *p = put(put(b, dir), "/");
    p = put(p, name);
    if (ext)
        put(dec(p, num), ext);
    return b;
}

static void say(const char *s, uint32_t seconds)
{
    said = s;
    until = frames + seconds * FLOP_HZ;
}

/* ---- the picture as a PNG: deflate's stored blocks, no compression */

#define ROW   (1 + 3 * FLOP_W)
#define RAW   (ROW * FLOP_H)
#define BLOCK 65535
static uint8_t png[8 + 25 + 8 + 2 + RAW + 5 * (RAW / BLOCK + 1) + 4 + 4 + 12];
static uint8_t raw[RAW];

static uint32_t crc(uint32_t c, const uint8_t *p, uint32_t len)
{
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++)
                v = v & 1 ? 0xedb88320u ^ v >> 1 : v >> 1;
            table[i] = v;
        }
    c = ~c;
    while (len--)
        c = table[(c ^ *p++) & 255] ^ c >> 8;
    return ~c;
}

static uint8_t *be(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v;
    return p + 4;
}

/* A chunk: its length, its type and data (already at p + 8), its CRC. */
static uint8_t *chunk(uint8_t *p, const char *type, uint32_t len)
{
    be(p, len);
    __builtin_memcpy(p + 4, type, 4);
    return be(p + 8 + len, crc(0, p + 4, 4 + len));
}

static uint32_t encode(const uint32_t *px)
{
    static const uint8_t sig[8] = { 137, 'P', 'N', 'G', 13, 10, 26, 10 };
    uint8_t *p = png, *d;
    uint32_t a = 1, b = 0, left = RAW, at = 0;

    for (uint32_t y = 0; y < FLOP_H; y++) {   /* each row: filter 0, then R, G, B */
        uint8_t *r = raw + y * ROW;
        *r++ = 0;
        for (uint32_t x = 0; x < FLOP_W; x++) {
            uint32_t v = px[y * FLOP_W + x];
            *r++ = (uint8_t)(v >> 16), *r++ = (uint8_t)(v >> 8), *r++ = (uint8_t)v;
        }
    }
    __builtin_memcpy(p, sig, 8);
    p += 8;
    d = be(be(p + 8, FLOP_W), FLOP_H);
    d[0] = 8, d[1] = 2, d[2] = d[3] = d[4] = 0;  /* 8 bits, RGB, deflate, no filter choice, no interlace */
    p = chunk(p, "IHDR", 13);
    d = p + 8;
    *d++ = 0x78, *d++ = 1;                       /* zlib: deflate, a 32 KB window */
    while (left) {
        uint32_t k = left < BLOCK ? left : BLOCK;
        *d++ = left == k;                        /* stored, the last or not */
        *d++ = (uint8_t)k, *d++ = (uint8_t)(k >> 8), *d++ = (uint8_t)~k, *d++ = (uint8_t)(~k >> 8);
        for (uint32_t i = 0; i < k; i++) {
            uint8_t c = raw[at + i];
            *d++ = c;
            a = (a + c) % 65521;
            b = (b + a) % 65521;
        }
        at += k, left -= k;
    }
    d = be(d, b << 16 | a);
    p = chunk(p, "IDAT", (uint32_t)(d - (p + 8)));
    p = chunk(p, "IEND", 0);
    return (uint32_t)(p - png);
}

/* ---- a mark */

static void keep(const uint32_t *px, const char *dir)
{
    static char line[WORDS + 80];
    char *p = put(line, "mark ");

    marks++;
    p = dec(put(dec(put(dec(p, marks), " "), tick), " "), flop_dev_wall());
    p = put(put(put(p, " "), words), "\n");
    if (flop_dev_write(path(dir, "mark-", marks, ".png"), png, encode(px), 0)
        || flop_dev_write(path(dir, "marks.txt", 0, 0), line, (uint32_t)(p - line), 1))
        put(saying, "Could not keep the mark");
    else
        put(dec(put(saying, "Kept: mark "), marks), ", with this picture");
    say(saying, 3);
}

int flop_mark_before(struct flop_input *in, const uint32_t *pixels)
{
    const char *dir = flop_keep_dir();
    int was = tab, held = typing, chord = 0, keep_pad = 0, drop_pad = 0;

    for (int i = 0; i < 32; i++) {               /* down since a mark: let go, then the game's */
        keys[i] &= in->keys[i];
        in->keys[i] &= (uint8_t)~keys[i];
    }
    buttons &= in->mouse;
    in->mouse &= (uint8_t)~buttons;
    for (int i = 0; i < FLOP_PADS; i++) {
        uint16_t b = in->pad[i].buttons, now = (uint16_t)(b & ~was_pad[i]);
        chord |= (b & CHORD) == CHORD && (now & CHORD);
        keep_pad |= !!(now & FLOP_PAD_A);
        drop_pad |= !!(now & FLOP_PAD_B);
        was_pad[i] = b;
        pad[i] &= b;
        in->pad[i].buttons &= (uint16_t)~pad[i];
    }
    tab = flop_key(in, GAME_MARK_KEY) || chord;
    if (!typing && tab && !was) {
        if (!dir)
            say("Marks are not kept: the session could not be written", 3);
        else {
            typing = 1, n = 0, words[0] = 0;   /* what the key itself typed is not the words' */
            tick = flop_keep_ticks() ? flop_keep_ticks() - 1 : 0;
            in->ntyped = 0;
            return 1;
        }
    }
    if (!held)
        return 0;
    for (int i = 0; i < in->ntyped && typing; i++) {
        uint8_t c = (uint8_t)in->typed[i];
        if (c == 8)
            n -= n > 0;
        else if (c == 27)
            typing = 0, say("No mark", 2);
        else if (c == 10)
            typing = 0, keep(pixels, dir);
        else if (c >= ' ' && c != 127 && n < WORDS)
            words[n++] = (char)c;
        words[n] = 0;
    }
    if (typing && (keep_pad || drop_pad)) {
        typing = 0;
        if (drop_pad)
            say("No mark", 2);
        else {
            if (!n)
                put(words, "(pad mark)");
            keep(pixels, dir);
        }
    }
    in->ntyped = 0;
    __builtin_memset(in->typed, 0, sizeof in->typed);
    if (!typing) {                               /* ended: what is down now stays the mark's */
        __builtin_memcpy(keys, in->keys, sizeof keys);
        buttons = in->mouse & BUTTONS;
        for (int i = 0; i < FLOP_PADS; i++)
            pad[i] = in->pad[i].buttons;
    }
    return 1;
}

/* ---- drawn over the picture */

static void shade(uint32_t *px, int x, int y, int w, int h)
{
    for (int j = y < 0 ? 0 : y; j < y + h && j < FLOP_H; j++)
        for (int i = x < 0 ? 0 : x; i < x + w && i < FLOP_W; i++)
            px[j * FLOP_W + i] = px[j * FLOP_W + i] >> 2 & 0x3f3f3f;
}

/* Where the line of the words that starts at s ends: at a space, when full. */
static const char *wrap(const char *s)
{
    const char *cut = s, *sp;
    while (*cut && cut - s < WRAP)
        cut++;
    if (!*cut)
        return cut;
    for (sp = cut; sp > s && *sp != ' '; sp--)
        ;
    return sp > s ? sp + 1 : cut;
}

void flop_mark_after(uint32_t *px)
{
    char b[WRAP + 8], *p;
    const char *s, *cut;
    int lines = 1, y;

    frames++;
    if (typing) {
        for (s = words; *(cut = wrap(s)); s = cut)
            lines++;
        y = FLOP_H - 3 * LEFT - lines * 10;
        shade(px, LEFT / 2, y - 8, FLOP_W - LEFT, 24 + lines * 10);
        put(dec(put(b, "Mark "), marks + 1), ": enter or A keeps it, esc or B drops it");
        tx_text(px, LEFT, y, b, 1, GOLD);
        for (s = words, y += 14; lines--; s = cut, y += 10) {
            int x;
            cut = wrap(s);
            for (p = b; s < cut;)
                *p++ = *s++;
            *p = 0;
            x = tx_text(px, LEFT, y, b, 1, 0xffffff);
            if (!*cut)                           /* the cursor, after the last letter */
                for (int j = 0; j < 7; j++)
                    for (int i = 0; i < 5; i++)
                        px[(y + j) * FLOP_W + x + i] = GOLD;
        }
        return;
    }
    if (said && frames < until) {
        shade(px, 0, FLOP_H / 2 - 10, FLOP_W, 20);
        tx_centre(px, FLOP_W / 2, FLOP_H / 2 - 3, said, 1, GOLD);
    }
    if (frames < 15 * FLOP_HZ) {
        shade(px, 0, 4, FLOP_W, 15);
        tx_centre(px, FLOP_W / 2, 8, "Press " GAME_MARK_NAME " or L3+R3 to mark this moment", 1, GOLD);
    }
    tx_text(px, 4, FLOP_H - 11, GAME_MARK_NAME ", L3+R3: mark", 1, GOLD);
}
