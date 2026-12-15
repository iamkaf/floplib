/* dev/mark.c: marks, in a dev build: Tab (or the key the game's manifest
   names, GAME_MARK_KEY, with GAME_MARK_NAME to show, where its own
   controls use Tab) holds the game and opens a note over the picture as it
   stands, for as many words as it takes: Enter keeps them, with the
   picture, in the session (keep.c), Shift and Enter begins a new line, and
   Escape discards the mark. A pad does the same: both sticks pressed
   together (L3 and R3) on any pad open a note, A keeps it and B discards
   it, whatever is printed on them; words typed meanwhile are its, and a
   mark kept from the pad with none says "(pad mark)". The
   dev build says so in a corner all the time, and plainly for its first
   15 seconds. Whoever reads a mark can play the session again to its tick
   (check/replay/replay show SESSION TICK) and see the same moment.

   In the session's directory:

       marks.txt        a line a mark, as it is kept:
                            mark <n> <tick> <seconds since 1970, UTC> <the words>
                        n counts from 1; tick is the picture on the screen
                        when Tab was pressed, as a harness numbers them
                        (tick t is the picture after tick t ran); the words
                        as typed, Windows-1252, their lines made one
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
                                     the note, or the corner's words, drawn
                                     over the picture */

/* The note is ink's (render/ink.c) on a picture of one size, FLOP_W by
   FLOP_H, whatever the game's is (dev.c shrinks a sized one's). It and what
   it needs are this file's own copies, under names of their own: a core
   that draws with them too is linked into the same program. */
#undef GAME_MAX_W
#undef GAME_MAX_H
#include "../floplib.h"
#include "../base/hand.h"

#define RD_GAME_H                       /* render/game.h's settings, all ink.c reads of them */
#define RD_BANDS 0
#define RD_LIST 0
#undef RD_INK_FONT
#define RD_INK_FONT "dev/mark-font.h"   /* Noto Sans Medium */
#define fx_sin      mk_fx_sin
#define fx_cos      mk_fx_cos
#define fx_turn     mk_fx_turn
#define fx_sin8     mk_fx_sin8
#define fx_sin22    mk_fx_sin22
#define fx_atan2_8  mk_fx_atan2_8
#define fx_sqrt     mk_fx_sqrt
#define fx_hash     mk_fx_hash
#define fx_len      mk_fx_len
#define fx_angle    mk_fx_angle
#define fx_angle_fine  mk_fx_angle_fine
#define fx_angle_fine8 mk_fx_angle_fine8
#define tx_shadow mk_tx_shadow
#define tx_star   mk_tx_star
#define tx_pad    mk_tx_pad
#define tx_glyph  mk_tx_glyph
#define tx_width  mk_tx_width
#define tx_text   mk_tx_text
#define tx_centre mk_tx_centre
#define tx_right  mk_tx_right
#define ink_w     mk_ink_w
#define ink_h     mk_ink_h
#define ink_begin mk_ink_begin
#define ink_onto  mk_ink_onto
#define ink_box   mk_ink_box
#define ink_line  mk_ink_line
#define ink_dot   mk_ink_dot
#define ink_text  mk_ink_text
#define ink_centre mk_ink_centre
#define ink_right mk_ink_right
#define ink_edges mk_ink_edges
#define ink_side  mk_ink_side
#define ink_rule  mk_ink_rule
#define ink_ring  mk_ink_ring
#define ink_move  mk_ink_move
#define ink_to    mk_ink_to
#define ink_quad  mk_ink_quad
#define ink_close mk_ink_close
#define ink_fill  mk_ink_fill
#define ink_stroke mk_ink_stroke
#define ink_track mk_ink_track
#define ink_slant mk_ink_slant
#define ink_wide  mk_ink_wide
#define ink_halo_w mk_ink_halo_w
#define ink_halo  mk_ink_halo
#define ink_use   mk_ink_use
#define ink_words mk_ink_words
#define ink_words_w mk_ink_words_w
#define ink_words_centre mk_ink_words_centre
#define ink_words_right mk_ink_words_right
#define keep mk_ink_keep
#define put  mk_ink_put
#include "../base/fix.c"
#include "../render/text.c"
#include "../render/ink.c"
#undef keep
#undef put

const char *flop_keep_dir(void);
uint32_t    flop_keep_ticks(void);

#ifndef GAME_MARK_KEY
#define GAME_MARK_KEY  FLOP_KEY_TAB      /* the key that marks */
#define GAME_MARK_NAME "Tab"
#endif
#define CHORD   (FLOP_PAD_LS | FLOP_PAD_RS) /* both sticks pressed: the pad's mark */
#define BUTTONS (FLOP_MOUSE_LEFT | FLOP_MOUSE_RIGHT | FLOP_MOUSE_MIDDLE | FLOP_MOUSE_BACK | FLOP_MOUSE_FORWARD)
#define SHIFTED(in) (flop_key(in, 0xe1) || flop_key(in, 0xe5))
#define WORDS   65536                    /* far more than a note's */

static int hand;                         /* what is in the player's hand (base/hand.h), for the note's prompts */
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

static const char *file_in(const char *dir, const char *name, uint32_t num, const char *ext)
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

#define PNG_ROW (1 + 3 * FLOP_W)
#define RAW   (PNG_ROW * FLOP_H)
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
        uint8_t *r = raw + y * PNG_ROW;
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
    for (char *c = p - 1; --c > line;)       /* its lines, one */
        if (*c == '\n')
            *c = ' ';
    if (flop_dev_write(file_in(dir, "mark-", marks, ".png"), png, encode(px), 0)
        || flop_dev_write(file_in(dir, "marks.txt", 0, 0), line, (uint32_t)(p - line), 1))
        put(saying, "Could not keep the mark");
    else
        put(dec(put(saying, "Kept mark "), marks), " with this picture");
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
    hand = hand_used(in, hand);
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
            typing = 0, say("Mark discarded", 2);
        else if (c == 10 && SHIFTED(in) && n < WORDS)
            words[n++] = (char)c;
        else if (c == 10)
            typing = 0, keep(pixels, dir);
        else if (c >= ' ' && c != 127 && n < WORDS)
            words[n++] = (char)c;
        words[n] = 0;
    }
    if (typing && (keep_pad || drop_pad)) {
        typing = 0;
        if (drop_pad)
            say("Mark discarded", 2);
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

/* ---- drawn over the picture, as large on any: UNITS of these across it */

#define UNITS   640
#define U(v)    ((v) * FLOP_W / UNITS)            /* whole units of ink's, pixels here */
#define F(v)    ((v) * INK_F * FLOP_W / UNITS)    /* its sixteenths */
#define WIDE    340                               /* the note, and what its field holds */
#define ROWS    4
#define ROW     14
#define TALL    (24 + 12 + ROWS * ROW + 10 + 16 + 26 + 10)
#define PANEL   0x303647
#define PAPER   0x1f2430
#define BAR     0x4a526b
#define EDGE    0x10131d
#define INK     0xe5eaf7
#define SOFT    0xaeb7cd
#define GOLD    0xf9ae5a

/* Words of the font's letters: an accented one of Windows-1252 as its plain one. */
static const char *plain(const char *s, int len)
{
    static const char base[65] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    static char b[256];
    int k = 0;
    for (; k < len && k < (int)sizeof b - 1; k++)
        b[k] = (uint8_t)s[k] >= 0xc0 ? base[(uint8_t)s[k] - 0xc0] : s[k];
    b[k] = 0;
    return b;
}

static int wide(const char *s, int len) { return ink_words_w(plain(s, len), F(8)); }

/* Where the line of the note that starts at s ends, and where the next
   begins: at a new line, or full, after its last space if it has one. */
static const char *wrap(const char *s, const char **next)
{
    int w = 0;
    const char *sp = 0;
    for (const char *c = s;; c++) {
        if (!*c || *c == '\n')
            return *next = *c ? c + 1 : c, c;
        if ((w += wide(c, 1)) > F(WIDE - 40) && c > s)
            return *next = sp && *c != ' ' ? sp + 1 : c + (*c == ' '), sp && *c != ' ' ? sp : c;
        if (*c == ' ')
            sp = c;
    }
}

/* A button of the note, right to left from x: its word, and the key or the
   pad's button that presses it. The x left of it. */
static int button(int x, int y, const char *word, const char *key, int circle, uint32_t fill, uint32_t ink)
{
    int ds = hand == HAND_PLAYSTATION, cap = hand > 0 ? F(15) : ink_words_w(key, F(6)) + F(10);
    int w = ink_words_w(word, F(8)) + cap + F(26), left = x - w, cx = x - F(9) - cap / 2, cy = y + F(11);

    ink_box(left / INK_F, y / INK_F, x / INK_F, (y + F(22)) / INK_F, fill, 256);
    ink_words(left + F(9), y + F(15), word, F(8), ink, 256);
    if (hand > 0) {
        ink_ring(cx, cy, F(1), F(15), EDGE, 256);
        if (!ds)
            ink_words_centre(cx, cy + F(4), hand_name(hand, circle ? FLOP_PAD_B : FLOP_PAD_A), F(8), INK, 256);
        else if (circle)
            ink_ring(cx, cy, F(4), F(2) * 3 / 4, INK, 256);
        else
            ink_rule(cx - F(3), cy - F(3), cx + F(3), cy + F(3), F(2) * 3 / 4, INK, 256),
            ink_rule(cx - F(3), cy + F(3), cx + F(3), cy - F(3), F(2) * 3 / 4, INK, 256);
    } else {
        ink_box((cx - cap / 2) / INK_F, (cy - F(7)) / INK_F, (cx + cap / 2) / INK_F, (cy + F(7)) / INK_F, EDGE, 256);
        ink_words_centre(cx, cy + F(3), key, F(6), INK, 256);
    }
    return left;
}

/* The note, Floppy Club's own in shape and words: a title, the field, how to
   begin a line, and what keeps it and discards it. */
static void note(void)
{
    int x = (UNITS - WIDE) / 2, y = (FLOP_H * UNITS / FLOP_W - TALL) / 2, lines = 0, from;
    const char *s, *end, *next;

    ink_box(U(x) - 1, U(y) - 1, U(x + WIDE) + 1, U(y + TALL) + 1, EDGE, 256);
    ink_box(U(x), U(y), U(x + WIDE), U(y + TALL), PANEL, 256);
    ink_box(U(x), U(y), U(x + WIDE), U(y + 24), BAR, 256);
    ink_words(F(x + 12), F(y + 16), "Mark this moment", F(9), 0xffffff, 256);
    y += 24 + 8;
    ink_box(U(x + 12), U(y), U(x + WIDE - 12), U(y + ROWS * ROW + 8), PAPER, 256);
    for (s = words;; s = next) {
        lines++, end = wrap(s, &next);
        if (!*end)
            break;
    }
    from = lines - ROWS;                          /* the last of them, where it writes */
    y += ROW;
    for (s = words;; s = next) {
        end = wrap(s, &next);
        if (from-- <= 0) {
            int w = wide(s, (int)(end - s));
            ink_words(F(x + 19), F(y), plain(s, (int)(end - s)), F(8), INK, 256);
            if (!*end)                            /* the caret, after the last letter */
                ink_rule(F(x + 21) + w, F(y - 9), F(x + 21) + w, F(y + 1), F(1), GOLD, 256);
            y += ROW;
        }
        if (!*end)
            break;
    }
    y = (FLOP_H * UNITS / FLOP_W - TALL) / 2 + 24 + 8 + ROWS * ROW + 8;
    ink_words(F(x + 12), F(y + 14), "Shift + Enter for a new line", F(6), SOFT, 256);
    from = button(F(x + WIDE - 12), F(y + 20), "Discard", "Esc", 1, BAR, INK);
    button(from - F(8), F(y + 20), "Keep", "Enter", 0, GOLD, 0x221e2c);
}

/* A line of words on a strip across the picture, its top at y. */
static void strip(int y, const char *s)
{
    ink_box(0, U(y), FLOP_W, U(y + 20), EDGE, 200);
    ink_words_centre(F(UNITS / 2), F(y + 14), s, F(8), INK, 256);
}

void flop_mark_after(uint32_t *px)
{
    frames++;
    ink_onto(px);
    if (typing) {
        note();
        return;
    }
    if (said && frames < until)
        strip(FLOP_H * UNITS / FLOP_W / 2 - 10, said);
    if (frames < 15 * FLOP_HZ)
        strip(4, "Press " GAME_MARK_NAME " or L3 + R3 to mark this moment");
    ink_halo = EDGE, ink_halo_w = F(1);
    ink_words(F(5), F(FLOP_H * UNITS / FLOP_W - 6), GAME_MARK_NAME ", L3 + R3: mark", F(6), INK, 256);
    ink_halo_w = 0;
}
