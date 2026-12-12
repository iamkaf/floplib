/* frame.c: the frame and the dither finish (frame.h), or the clean one (game.h's RD_CLEAN). */

#include "game.h"
#include "frame.h"
#include "../base/fix.h"

uint32_t fr_g[FR_W * FR_H];
int32_t  fr_z[FR_W * FR_H];

/* Each ramp as palette colours, and n - 1, which turns a level into a
   place along it. The pattern is Bayer's 4 x 4, each threshold centred in
   its step: 8, 24 .. 248. */
static uint32_t col[FR_RAMPS][8];
static uint32_t span[FR_RAMPS];
static const uint8_t bayer[16] = { 8, 136, 40, 168, 200, 72, 232, 104, 56, 184, 24, 152, 248, 120, 216, 88 };

#if RD_CLEAN
/* The clean finish (game.h's RD_CLEAN): no pattern. Each ramp's 256
   levels as colours, each its two nearest entries mixed by how far it
   lies between them, level 255 the last entry; the overlay mixed over it
   by its amount. What the pattern showed as a mix of pixels, one pixel
   shows in full colour: the same colour, on average, without the grain. */
static uint32_t lut[FR_RAMPS][256];

/* a and b mixed, k / 256 of b (k 0 .. 256): red and blue at once, then green */
static inline uint32_t mixc(uint32_t a, uint32_t b, uint32_t k)
{
    return (((a & 0xff00ffu) * (256 - k) + (b & 0xff00ffu) * k) >> 8 & 0xff00ffu)
           | (((a & 0xff00u) * (256 - k) + (b & 0xff00u) * k) >> 8 & 0xff00u);
}

/* c under word v's overlay, by its amount */
static inline uint32_t fogged(uint32_t c, uint32_t v)
{
    uint32_t amt = v >> 16 & 255;

    return amt ? mixc(c, lut[v >> 4 & 15][v >> 24], amt + (amt >> 7)) : c;
}

/* the soft finish's pixel of word v */
static inline uint32_t clean(uint32_t v)
{
    return fogged(lut[v & 15][v >> 8 & 255], v);
}
#endif

/* A city's finish (look.flat, the architecture study). Each level's place
   along its ramp, pulled towards the nearest entry, so that a face is one
   entry and the pattern mixes two only within a narrow step round the
   midpoint; the haze's amount pulled to quarters the same way. Each
   ramp's entries, then the same a third, two thirds and all of hazemax
   of the way to look.haze, each the nearest palette entry: so a far wall
   is a paler flat tone, not its own tone dotted with sky. */
static int flat;
static uint16_t pos[FR_RAMPS][256];
static uint16_t hz[256];
static uint32_t hcol[4][FR_RAMPS][8];

static uint32_t nearest(const uint32_t *pal, int32_t r, int32_t g, int32_t b)
{
    int32_t i, best = 0, bd = 0x7fffffff;

    for (i = 0; i < 16; i++) {
        int32_t dr = (int32_t)(pal[i] >> 16 & 255) - r, dg = (int32_t)(pal[i] >> 8 & 255) - g;
        int32_t db = (int32_t)(pal[i] & 255) - b, d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return pal[best];
}

static uint16_t pull(uint32_t p)
{
    return (uint16_t)((p & ~255u) + ((p & 255) < 128 ? 0u : 255u));
}

/* Images on faces (draw.h's dr_img): each pixel's texel, 0xAARRGGBB, and
   the depth it was drawn at, 0 none; the rows drawn in this frame. */
uint32_t fr_ic[FR_W * FR_H];
int32_t fr_iz[FR_W * FR_H];
int fr_iy0 = FR_H, fr_iy1;
static uint32_t img_dark = 96;
static uint16_t img_k[256];            /* each level's share of the texel, of 256 */

void fr_img_dark(int dark)
{
    int i;

    img_dark = dark < 0 ? 0 : dark > 256 ? 256 : (uint32_t)dark;
    for (i = 0; i < 256; i++)
        img_k[i] = (uint16_t)(img_dark + ((256 - img_dark) * (uint32_t)i + 127) / 255);
}

/* Colours of its own (fr_own_ramp): each ramp's, its haze as the flat
   finish pales it, which ramps have them; and the pixels drawn in them,
   each its depth when drawn (0 not one), in a box. */
static uint32_t ocol[FR_RAMPS][8], ospan[FR_RAMPS], ohcol[4][FR_RAMPS][8];
static uint32_t owned, hazergb, hazemax;
static int32_t ownz[FR_W * FR_H];
static uint8_t ownr[FR_W * FR_H];      /* a figure's colours (fr_fig_ramp), 0 none */
static uint32_t fcol[FR_FIGS][4], fhcol[4][FR_FIGS][4];   /* a figure's colours, and paled by the haze */
/* The boxes drawn so this frame, each a figure's: the finish looks in
   each, not in one box round all of them, which a street's crowd makes the
   whole picture. Past OBOXES, the last grows to hold the rest. */
#define OBOXES 64
static int32_t obox[OBOXES][4], nobox;

static void add_box(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    int32_t *b;

    if (nobox < OBOXES) {
        b = obox[nobox++];
        b[0] = x0;
        b[1] = y0;
        b[2] = x1;
        b[3] = y1;
        return;
    }
    b = obox[OBOXES - 1];
    b[0] = x0 < b[0] ? x0 : b[0];
    b[1] = y0 < b[1] ? y0 : b[1];
    b[2] = x1 > b[2] ? x1 : b[2];
    b[3] = y1 > b[3] ? y1 : b[3];
}
static int32_t bx0, by0, bx1, by1;                    /* this one's box */

static void own_haze(int r)
{
    int32_t i, k, hr = (int32_t)(hazergb >> 16 & 255), hg = (int32_t)(hazergb >> 8 & 255), hb = (int32_t)(hazergb & 255);

    for (i = 0; i < 8; i++)
        for (k = 0; k < 4; k++) {
            uint32_t c = ocol[r][i];
            int32_t w = k * (int32_t)hazemax / 3, cr = (int32_t)(c >> 16 & 255), cg = (int32_t)(c >> 8 & 255), cb = (int32_t)(c & 255);
            ohcol[k][r][i] = (uint32_t)(cr + (hr - cr) * w / 255) << 16 | (uint32_t)(cg + (hg - cg) * w / 255) << 8
                             | (uint32_t)(cb + (hb - cb) * w / 255);
        }
}

static void fig_haze(int id)
{
    int32_t i, k, hr = (int32_t)(hazergb >> 16 & 255), hg = (int32_t)(hazergb >> 8 & 255), hb = (int32_t)(hazergb & 255);

    for (i = 0; i < 4; i++)
        for (k = 0; k < 4; k++) {
            uint32_t c = fcol[id][i];
            int32_t w = k * (int32_t)hazemax / 3, cr = (int32_t)(c >> 16 & 255), cg = (int32_t)(c >> 8 & 255), cb = (int32_t)(c & 255);
            fhcol[k][id][i] = (uint32_t)(cr + (hr - cr) * w / 255) << 16 | (uint32_t)(cg + (hg - cg) * w / 255) << 8
                              | (uint32_t)(cb + (hb - cb) * w / 255);
        }
}

void fr_fig_ramp(int id, const uint32_t *rgb)
{
    int i;

    if (id < 2 || id >= FR_FIGS)
        return;
    for (i = 0; i < 4; i++)
        fcol[id][i] = rgb[i];
    fig_haze(id);
}

void fr_own_ramp(int r, const uint32_t *rgb, int n)
{
    int i;

    r &= FR_RAMPS - 1;
    if (!(RD_OWN_GIVEN >> r & 1))      /* not a ramp the game gives anyone: refused (game.h) */
        return;
    n = n < 1 ? 1 : n > 8 ? 8 : n;
    ospan[r] = (uint32_t)n - 1;
    for (i = 0; i < 8; i++)
        ocol[r][i] = rgb[i < n ? i : n - 1];
    owned |= 1u << r;
    own_haze(r);
}

/* The box as tiles (fr_own_lazy): which of the picture's TILE x TILE tiles
   this box has taken so far, by the box's number, and those of the frame,
   each the part of its tile inside its box, for the finish. */
#define TILE  16
#define TW    ((FR_W + TILE - 1) / TILE)
#define TH    ((FR_H + TILE - 1) / TILE)
#define TILES 4096
static uint32_t lazy, boxno, taken[TW * TH];
static int16_t trect[TILES][4];
static int ntrect, tfirst;

static void before(int32_t x0, int32_t y0, int32_t x1, int32_t y1);

void fr_own_begin(int x0, int y0, int x1, int y1)
{
    bx0 = x0 < 0 ? 0 : x0;
    by0 = y0 < 0 ? 0 : y0;
    bx1 = x1 > FR_W ? FR_W : x1;
    by1 = y1 > FR_H ? FR_H : y1;
    lazy = 0;
    before(bx0, by0, bx1, by1);
}

void fr_own_lazy(int x0, int y0, int x1, int y1)
{
    bx0 = x0 < 0 ? 0 : x0;
    by0 = y0 < 0 ? 0 : y0;
    bx1 = x1 > FR_W ? FR_W : x1;
    by1 = y1 > FR_H ? FR_H : y1;
    lazy = 1;
    boxno++;
    tfirst = ntrect;
}

/* fr_own_lazy's: something is about to be drawn within (x0, y0, x1, y1):
   each tile of it inside the box that the box has not yet, taken as
   fr_own_begin takes the whole box. Past TILES in a frame, the rest of
   the box at once. */
void fr_own_touch(int x0, int y0, int x1, int y1)
{
    int tx, ty;

    if (!lazy)
        return;
    x0 = x0 < bx0 ? bx0 : x0;
    y0 = y0 < by0 ? by0 : y0;
    x1 = x1 > bx1 ? bx1 : x1;
    y1 = y1 > by1 ? by1 : y1;
    if (x0 >= x1 || y0 >= y1)
        return;
    for (ty = y0 / TILE; ty <= (y1 - 1) / TILE; ty++)
        for (tx = x0 / TILE; tx <= (x1 - 1) / TILE; tx++) {
            int16_t *r;
            if (taken[ty * TW + tx] == boxno)
                continue;
            if (ntrect == TILES) {     /* no room to list more: the box whole, as fr_own_begin (what is taken stays as it is) */
                int k;
                lazy = 0;
                for (k = tfirst; k < ntrect; k++)
                    taken[trect[k][1] / TILE * TW + trect[k][0] / TILE] = 0;
                for (k = by0 / TILE; k <= (by1 - 1) / TILE; k++) {
                    int j;
                    for (j = bx0 / TILE; j <= (bx1 - 1) / TILE; j++) {
                        int32_t a0 = j * TILE < bx0 ? bx0 : j * TILE, b0 = k * TILE < by0 ? by0 : k * TILE;
                        int32_t a1 = (j + 1) * TILE > bx1 ? bx1 : (j + 1) * TILE, b1 = (k + 1) * TILE > by1 ? by1 : (k + 1) * TILE;
                        int q, was = 0;
                        for (q = tfirst; q < ntrect && !was; q++)
                            was = trect[q][0] == a0 && trect[q][1] == b0;
                        if (!was)
                            before(a0, b0, a1, b1);
                    }
                }
                ntrect = tfirst;
                return;
            }
            taken[ty * TW + tx] = boxno;
            r = trect[ntrect++];
            r[0] = (int16_t)(tx * TILE < bx0 ? bx0 : tx * TILE);
            r[1] = (int16_t)(ty * TILE < by0 ? by0 : ty * TILE);
            r[2] = (int16_t)((tx + 1) * TILE > bx1 ? bx1 : (tx + 1) * TILE);
            r[3] = (int16_t)((ty + 1) * TILE > by1 ? by1 : (ty + 1) * TILE);
            before(r[0], r[1], r[2], r[3]);
        }
}

static void before(int32_t bx0, int32_t by0, int32_t bx1, int32_t by1)
{
    int32_t x, y;

    /* what was there before: a depth kept as its complement, which no
       drawn depth is, unless it is one of its own still as drawn */
    for (y = by0; y < by1; y++) {
        int32_t *o = ownz + y * FR_W;
        const int32_t *z = fr_z + y * FR_W;
        /* two pixels at a time where neither is its own still, which is
           nearly all of a box: a box is the whole picture when the thing
           stands by the eye (a duel's begin and end, 8.8 M a tick) */
        for (x = bx0; x + 1 < bx1; x += 2) {
            uint64_t a, b;
            __builtin_memcpy(&a, o + x, 8);
            __builtin_memcpy(&b, z + x, 8);
            a ^= b;
            if ((uint32_t)a && a >> 32) {
                b = ~b;
                __builtin_memcpy(o + x, &b, 8);
            } else {
                if (o[x] != z[x])
                    o[x] = ~z[x];
                if (o[x + 1] != z[x + 1])
                    o[x + 1] = ~z[x + 1];
            }
        }
        for (; x < bx1; x++)
            if (o[x] != z[x])
                o[x] = ~z[x];
    }
}

void fr_own_marked(const uint8_t *mk, const int32_t *box)
{
    int32_t x, y, i, x0 = box[0] < 0 ? 0 : box[0], y0 = box[1] < 0 ? 0 : box[1];
    int32_t x1 = box[2] > FR_W ? FR_W : box[2], y1 = box[3] > FR_H ? FR_H : box[3];

    if (x1 <= x0 || y1 <= y0)
        return;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            i = y * FR_W + x;
            if (!(x & 7) && x + 8 <= x1) {   /* eight unmarked at once, as a word */
                uint64_t w;
                __builtin_memcpy(&w, mk + i, 8);
                if (!w) {
                    x += 7;
                    continue;
                }
            }
            if (mk[i] && mk[i] != FR_WORLD) {
                ownz[i] = fr_z[i];
                ownr[i] = mk[i] > 1 ? mk[i] : 0;
            }
        }
    add_box(x0, y0, x1, y1);
}

/* fr_own_marked, the marks cleared as it goes: a figure's last look at them. */
void fr_own_take(uint8_t *mk, const int32_t *box)
{
    int32_t x, y, i, x0 = box[0] < 0 ? 0 : box[0], y0 = box[1] < 0 ? 0 : box[1];
    int32_t x1 = box[2] > FR_W ? FR_W : box[2], y1 = box[3] > FR_H ? FR_H : box[3];

    if (x1 <= x0 || y1 <= y0)
        return;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            i = y * FR_W + x;
            if (mk[i]) {
                if (mk[i] != FR_WORLD) {
                    ownz[i] = fr_z[i];
                    ownr[i] = mk[i] > 1 ? mk[i] : 0;
                }
                mk[i] = 0;
            }
        }
    add_box(x0, y0, x1, y1);
}

/* fr_own_take, with the edge of a figure drawn in the same pass (a figure's
   rim, which it was): a marked pixel in the box (x0, y0, w, h) whose
   neighbour above, or towards the sun (dx), is not marked or is out of the
   box takes the word edge; with every set, any unmarked neighbour does; a
   pixel above a marked one only every other one, as the sun grazes. The
   marks are cleared a row behind, so each pixel's neighbours are still
   there to be looked at. */
void fr_own_take_rim(uint8_t *mk, const int32_t *box, int x0, int y0, int w, int h, int dx, int every, uint32_t edge)
{
    int32_t x, y, i, bx0_ = box[0] < 0 ? 0 : box[0], by0_ = box[1] < 0 ? 0 : box[1];
    int32_t bx1_ = box[2] > FR_W ? FR_W : box[2], by1_ = box[3] > FR_H ? FR_H : box[3];
    int32_t ex0 = bx0_ > x0 ? bx0_ : x0, ex1 = bx1_ < x0 + w ? bx1_ : x0 + w, ey0 = by0_ > y0 ? by0_ : y0, ey1 = by1_ < y0 + h ? by1_ : y0 + h;

    if (bx1_ <= bx0_ || by1_ <= by0_)
        return;
    for (y = by0_; y <= by1_; y++) {
        if (y < by1_ && y >= ey0 && y < ey1)
            for (x = ex0; x < ex1; x++) {
                int up, side, k;
                i = y * FR_W + x;
                if (!mk[i])
                    continue;
                up = y == y0 || !mk[i - FR_W];
                side = x + dx < x0 || x + dx >= x0 + w || !mk[i + dx];
                if (every)
                    k = up || side || x == x0 || x == x0 + w - 1 || y == y0 + h - 1 || !mk[i - 1] || !mk[i + 1] || !mk[i + FR_W];
                else
                    k = side || (up && (x - x0 + y - y0) % 2 == 0);
                if (k) {
                    fr_world_rim(i, edge);
                    mk[i] = FR_WORLD;
                }
            }
        if (y > by0_)                  /* the row before: made its own, its marks cleared */
            for (x = bx0_; x < bx1_; x++) {
                i = (y - 1) * FR_W + x;
                if (mk[i]) {
                    if (mk[i] != FR_WORLD) {
                        ownz[i] = fr_z[i];
                        ownr[i] = mk[i] > 1 ? mk[i] : 0;
                    }
                    mk[i] = 0;
                }
            }
    }
    add_box(bx0_, by0_, bx1_, by1_);
}

/* A world-coloured rim replaces the figure's material at the same depth. */
void fr_world_rim(int i, uint32_t edge)
{
    fr_g[i] = edge;
    ownz[i] = 0;
}

int fr_owns(int x, int y)
{
    int i = y * FR_W + x;
    return x >= 0 && x < FR_W && y >= 0 && y < FR_H && ownz[i] && ownz[i] == fr_z[i];
}

int fr_own_boxing(void)
{
    return bx1 > bx0 && by1 > by0;
}

int fr_own(int r)
{
    return owned >> (r & (FR_RAMPS - 1)) & 1;
}

static void after(int32_t bx0, int32_t by0, int32_t bx1, int32_t by1);

void fr_own_end(void)
{
    if (lazy) {                        /* the tiles it drew on, each left for the finish */
        int k;
        for (k = tfirst; k < ntrect; k++)
            after(trect[k][0], trect[k][1], trect[k][2], trect[k][3]);
        lazy = 0;
    } else if (bx1 > bx0 && by1 > by0) {
        after(bx0, by0, bx1, by1);
        add_box(bx0, by0, bx1, by1);
    }
    bx1 = by1 = 0;
}

static void after(int32_t bx0, int32_t by0, int32_t bx1, int32_t by1)
{
    int32_t x, y, i;

    for (y = by0; y < by1; y++)
        for (x = bx0; x < bx1; x++) {
            i = y * FR_W + x;
            if (x + 1 < bx1) {         /* two pixels nothing was drawn on: nobody's, at once */
                uint64_t a, b;
                __builtin_memcpy(&a, ownz + i, 8);
                __builtin_memcpy(&b, fr_z + i, 8);
                if (a == ~b) {
                    a = 0;
                    __builtin_memcpy(ownz + i, &a, 8);
                    ownr[i] = ownr[i + 1] = 0;
                    x++;
                    continue;
                }
            }
            if (ownz[i] < 0) {
                ownz[i] = ~ownz[i] == fr_z[i] ? 0 : fr_z[i];
                ownr[i] = 0;
            } else if (ownz[i] != fr_z[i]) {
                ownz[i] = fr_z[i];     /* drawn over again, by its own */
                ownr[i] = 0;
            }                          /* else a figure's own before the box, still as drawn: kept */
        }
}

static void flat_look(const struct look *l)
{
    int32_t r, i, k, hr = (int32_t)(l->haze >> 16 & 255), hg = (int32_t)(l->haze >> 8 & 255), hb = (int32_t)(l->haze & 255);

    for (r = 0; r < FR_RAMPS; r++) {
        for (i = 0; i < 256; i++)
            pos[r][i] = pull((uint32_t)i * span[r]);
        for (i = 0; i < 8; i++)
            for (k = 0; k < 4; k++) {
                uint32_t c = col[r][i];
                int32_t w = k * l->hazemax / 3, cr = (int32_t)(c >> 16 & 255), cg = (int32_t)(c >> 8 & 255), cb = (int32_t)(c & 255);
                hcol[k][r][i] = k ? nearest(l->pal, cr + (hr - cr) * w / 255, cg + (hg - cg) * w / 255, cb + (hb - cb) * w / 255) : c;
            }
    }
    for (i = 0; i < 256; i++)
        hz[i] = pull((uint32_t)i * 3);
}

static inline uint32_t lit_texel(uint32_t v, uint32_t c)
{
    uint32_t k = img_k[v >> 8 & 255];
    return ((c & 0xff00ff) * k >> 8 & 0xff00ff) | ((c & 0xff00) * k >> 8 & 0xff00);
}

/* An image's pixel: its texel c lit by its word v's level, from img_dark
   / 256 of it at level 0 to all of it at 255, and fogged as every pixel
   is: the overlay where its amount beats the pattern's threshold t, or on
   the flat finish paled towards the haze. */
static uint32_t img_px(uint32_t v, uint32_t c, uint32_t t)
{
    uint32_t amt = v >> 16 & 255, o, sh, w;

#if RD_CLEAN
    (void)t;
    if (!flat)
        return fogged(lit_texel(v, c), v);
#else
    if (!flat && amt > t) {
        o = v >> 4 & 15;
        return col[o][((v >> 24) * span[o] + t) >> 8];
    }
#endif
    o = lit_texel(v, c);
    if (!flat || !(w = ((hz[amt] + t) >> 8) * hazemax / 3))
        return o;
    for (c = o, o = 0, sh = 0; sh < 24; sh += 8) {
        int32_t a = (int32_t)(c >> sh & 255), b = (int32_t)(hazergb >> sh & 255);
        o |= (uint32_t)(a + (b - a) * (int32_t)w / 255) << sh;
    }
    return o;
}

/* the images' pixels still in front, over the finished picture; their
   rows left clear for the next frame */
static void images(uint32_t *pixels)
{
    int x, y;

    for (y = fr_iy0; y < fr_iy1; y++) {
        const uint8_t *row = bayer + (y & 3) * 4;
        for (x = 0; x < FR_W; x++) {
            int32_t i = y * FR_W + x;
            if (!fr_iz[i])
                continue;
            if (fr_iz[i] == fr_z[i]) {
                uint32_t v = fr_g[i], t = row[x & 3];
                if (flat || RD_CLEAN)
                    pixels[i] = img_px(v, fr_ic[i], t);
                else if ((v >> 16 & 255) <= t)
                    pixels[i] = lit_texel(v, fr_ic[i]);
                /* Otherwise the overlay won the dither. The finish
                   underneath drew it already, even on a figure. */
            }
            fr_iz[i] = 0;
        }
    }
    fr_iy0 = FR_H;
    fr_iy1 = 0;
}

static struct look given;               /* the last look given, as given: fr_relook's */

void fr_relook(void)
{
    fr_look(&given);
}

void fr_look(const struct look *g)
{
    struct look d = *g;                /* the game may dim every look (game.h's RD_DIM) */
    const struct look *l = &d;
    int r, i;

    given = d;
#ifdef RD_DIM
    RD_DIM(&d);
#endif

    for (r = 0; r < FR_RAMPS; r++) {
        int n = l->ramp[r].n;
        n = n < 1 ? 1 : n > 8 ? 8 : n;
        span[r] = (uint32_t)n - 1;
        for (i = 0; i < 8; i++)
            col[r][i] = l->pal[l->ramp[r].e[i < n ? i : n - 1] & 15];
    }
#if RD_CLEAN
    for (r = 0; r < FR_RAMPS; r++)
        for (i = 0; i < 256; i++) {
            uint32_t p = ((uint32_t)i * span[r] * 256 + 127) / 255, e = p >> 8;
            lut[r][i] = mixc(col[r][e], col[r][e < 7 ? e + 1 : 7], p & 255);
        }
#endif
    flat = l->flat;
    hazergb = l->haze;
    hazemax = l->hazemax;
    for (r = 0; r < FR_RAMPS; r++)
        if (owned >> r & 1)
            own_haze(r);
    for (r = 2; r < FR_FIGS; r++)
        fig_haze(r);
    if (flat)
        flat_look(l);
    fr_img_dark((int)img_dark);
}

void fr_clear(void)
{
    __builtin_memset(fr_z, 0, sizeof fr_z);
}

/* The view's roll (fr_roll; the lean alone, chosen by eye): the
   picture leaned about its middle, by fr_roll in 1/65536 turn, +
   clockwise. The words and the figures' own colours are read from where
   that puts them, the edge's own pixel past the edge; the dither's
   pattern stays the screen's, so nothing but the edges of things moves,
   and no colour is made that the picture has not (a dash's lean). Every pixel looked up: about twice the plain finish,
   only while it leans. */
int32_t fr_roll;

static void finish_rolled(uint32_t *pixels, int32_t a)
{
    int32_t c = fx_cos((uint32_t)a & 0xffff), s = fx_sin((uint32_t)a & 0xffff);   /* Q14 */
    int x, y, k;

    for (y = 0; y < FR_H; y++) {
        const uint8_t *row = bayer + (y & 3) * 4;
        int64_t dy = 2 * y + 1 - FR_H;
        for (x = 0; x < FR_W; x++) {
            int64_t dx = 2 * x + 1 - FR_W;
            /* its source, Q15 of a pixel: its middle turned back by a */
            int32_t ix = (int32_t)(dx * c - dy * s + (FR_W << 14)) >> 15;
            int32_t iy = (int32_t)(dx * s + dy * c + (FR_H << 14)) >> 15, i;
            uint32_t v, t = row[x & 3], r, amt, o;
            ix = ix < 0 ? 0 : ix >= FR_W ? FR_W - 1 : ix;
            iy = iy < 0 ? 0 : iy >= FR_H ? FR_H - 1 : iy;
            i = iy * FR_W + ix;
            v = fr_g[i], r = v & 15, amt = v >> 16 & 255, o = v >> 4 & 15;
#if RD_CLEAN
            (void)o;                   /* the clean finish reads the overlay's ramp in fogged() */
#endif
            if (fr_iz[i] && fr_iz[i] == fr_z[i])   /* an image's */
                pixels[y * FR_W + x] = img_px(v, fr_ic[i], t);
            else if (ownz[i] && ownz[i] == fr_z[i] && ownr[i]) {   /* a figure's, as below */
                uint32_t e = ((v >> 8 & 255) * 3 + 128) >> 8, f2 = ownr[i];
#if RD_CLEAN
                pixels[y * FR_W + x] = flat ? fhcol[(hz[amt] + t) >> 8][f2][e] : fogged(fcol[f2][e], v);
#else
                pixels[y * FR_W + x] = flat ? fhcol[(hz[amt] + t) >> 8][f2][e] : amt <= t ? fcol[f2][e] : col[o][((v >> 24) * span[o] + t) >> 8];
#endif
            } else if (ownz[i] && ownz[i] == fr_z[i] && owned >> r & 1) {
                uint32_t e = ((v >> 8 & 255) * ospan[r] + 128) >> 8;
#if RD_CLEAN
                pixels[y * FR_W + x] = flat ? ohcol[(hz[amt] + t) >> 8][r][e] : fogged(ocol[r][e], v);
#else
                pixels[y * FR_W + x] = flat ? ohcol[(hz[amt] + t) >> 8][r][e] : amt <= t ? ocol[r][e] : col[o][((v >> 24) * span[o] + t) >> 8];
#endif
            } else if (flat)
                pixels[y * FR_W + x] = hcol[(hz[v >> 16 & 255] + t) >> 8][r][(pos[r][v >> 8 & 255] + t) >> 8];
            else
#if RD_CLEAN
                pixels[y * FR_W + x] = clean(v);
#else
                pixels[y * FR_W + x] = amt > t ? col[o][((v >> 24) * span[o] + t) >> 8] : col[r][((v >> 8 & 255) * span[r] + t) >> 8];
#endif
        }
    }
    for (k = 0; k < nobox + ntrect; k++) {   /* the boxes left clear for the next frame */
        const int32_t rc[4] = { k < nobox ? obox[k][0] : trect[k - nobox][0], k < nobox ? obox[k][1] : trect[k - nobox][1],
                                k < nobox ? obox[k][2] : trect[k - nobox][2], k < nobox ? obox[k][3] : trect[k - nobox][3] };
        for (y = rc[1]; y < rc[3]; y++)
            for (x = rc[0]; x < rc[2]; x++)
                ownz[y * FR_W + x] = 0, ownr[y * FR_W + x] = 0;
    }
    nobox = 0;
    ntrect = 0;
    for (y = fr_iy0; y < fr_iy1; y++)
        for (x = 0; x < FR_W; x++)
            fr_iz[y * FR_W + x] = 0;
    fr_iy0 = FR_H;
    fr_iy1 = 0;
}

/* Per pixel: the overlay shows where its amount beats the threshold, and
   then its own level picks between two of its entries, as the pixel's
   level does along its own ramp otherwise. */
void fr_finish(uint32_t *pixels)
{
    const uint32_t *g = fr_g;
    int x, y, k;

    if (fr_roll) {
        finish_rolled(pixels, -fr_roll);
        return;
    }

    /* A face is mostly one word, and the pattern comes round every four
       pixels: so four at a time. Where the four words are the four before
       them (two compares, as two pairs), their four colours are too, and
       are copied; only a new four is looked up, each word of it that
       differs from the one four pixels back. A street or a sky is mostly
       copied. */
    for (y = 0; y < FR_H; y++) {
        const uint8_t *row = bayer + (y & 3) * 4;
        uint32_t last[4], out[4], k;
        uint64_t la, lb, oa = 0, ob = 0, a, b;
        for (k = 0; k < 4; k++)
            last[k] = ~g[k];           /* none yet: no word matches */
        __builtin_memcpy(&la, last, 8);
        __builtin_memcpy(&lb, last + 2, 8);
        for (x = 0; x < FR_W; x += 4, g += 4, pixels += 4) {
            __builtin_memcpy(&a, g, 8);
            __builtin_memcpy(&b, g + 2, 8);
            if (a != la || b != lb) {
                for (k = 0; k < 4; k++) {
                    uint32_t v = g[k];
                    if (v != last[k]) {
                        uint32_t t = row[k], r = v & 15;
                        last[k] = v;
                        if (flat)
                            out[k] = hcol[(hz[v >> 16 & 255] + t) >> 8][r][(pos[r][v >> 8 & 255] + t) >> 8];
                        else {
#if RD_CLEAN
                            out[k] = clean(v);
#else
                            uint32_t o = v >> 4 & 15, amt = v >> 16 & 255;
                            out[k] = amt > t ? col[o][((v >> 24) * span[o] + t) >> 8] : col[r][((v >> 8 & 255) * span[r] + t) >> 8];
#endif
                        }
                    }
                }
                la = a;
                lb = b;
                __builtin_memcpy(&oa, out, 8);
                __builtin_memcpy(&ob, out + 2, 8);
            }
            __builtin_memcpy(pixels, &oa, 8);
            __builtin_memcpy(pixels + 2, &ob, 8);
        }
    }
    pixels -= FR_W * FR_H;
    /* the pixels in colours of their own, still as they were drawn; the
       box they were in is left clear for the next frame */
    for (k = 0; k < nobox + ntrect; k++) {
    /* the boxes, then the tiles of the boxes taken as tiles (fr_own_lazy) */
    const int32_t rc[4] = { k < nobox ? obox[k][0] : trect[k - nobox][0], k < nobox ? obox[k][1] : trect[k - nobox][1],
                            k < nobox ? obox[k][2] : trect[k - nobox][2], k < nobox ? obox[k][3] : trect[k - nobox][3] };
    for (y = rc[1]; y < rc[3]; y++) {
        const uint8_t *row = bayer + (y & 3) * 4;
        for (x = rc[0]; x < rc[2]; x++) {
            int32_t i = y * FR_W + x;
            uint32_t v, t, r, amt, o;
            /* A box is mostly not its figure's, and a crowd's or a wing's
               boxes lie over one another, each pixel cleared by the first:
               what is nobody's is passed two pixels at a time (the lost
               duel's finish, 12 M instructions a tick). */
            if (x + 1 < rc[2]) {
                uint64_t two;
                __builtin_memcpy(&two, ownz + i, 8);
                if (!two) {
                    x++;
                    continue;
                }
            }
            if (!ownz[i])
                continue;
            v = fr_g[i], t = row[x & 3], r = v & 15, amt = v >> 16 & 255, o = v >> 4 & 15;
#if RD_CLEAN
            (void)o;
#endif
            if (ownz[i] == fr_z[i] && ownr[i]) {   /* a figure's: its level picks one of four */
                uint32_t e = ((v >> 8 & 255) * 3 + 128) >> 8, f = ownr[i];
                if (flat)
                    pixels[i] = fhcol[(hz[amt] + t) >> 8][f][e];
#if RD_CLEAN
                else
                    pixels[i] = fogged(fcol[f][e], v);
#else
                else if (amt <= t)
                    pixels[i] = fcol[f][e];
                else
                    pixels[i] = col[o][((v >> 24) * span[o] + t) >> 8];
#endif
            } else if (ownz[i] == fr_z[i] && owned >> r & 1) {
                uint32_t e = ((v >> 8 & 255) * ospan[r] + 128) >> 8;   /* its nearest: one tone a face */
                if (flat)
                    pixels[i] = ohcol[(hz[amt] + t) >> 8][r][e];
#if RD_CLEAN
                else
                    pixels[i] = fogged(ocol[r][e], v);
#else
                else if (amt <= t)
                    pixels[i] = ocol[r][e];
                else
                    pixels[i] = col[o][((v >> 24) * span[o] + t) >> 8];
#endif
            }
            ownz[i] = 0;
            ownr[i] = 0;
        }
    }
    }
    nobox = 0;
    ntrect = 0;
    images(pixels);
}
