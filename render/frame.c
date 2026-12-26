/* frame.c: the frame and the dither finish (frame.h), or the clean one (game.h's RD_CLEAN). */

#include "game.h"
#include "frame.h"
#include "list.h"
#include "../base/fix.h"

uint32_t fr_g[FR_MAX_W * FR_MAX_H];
int32_t  fr_z[FR_MAX_W * FR_MAX_H];

/* Each ramp as palette colours, and n - 1, which turns a level into a
   place along it. The pattern is Bayer's 4 x 4, each threshold centred in
   its step: 8, 24 .. 248. */
static uint32_t col[FR_RAMPS][8];
static uint32_t span[FR_RAMPS];
#if !RD_BANDS
static const uint8_t bayer[16] = { 8, 136, 40, 168, 200, 72, 232, 104, 56, 184, 24, 152, 248, 120, 216, 88 };
#endif

#if RD_CLEAN || RD_BANDS
/* The clean finish (game.h's RD_CLEAN, and every sized picture's): no pattern. Each ramp's 256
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
#if RD_LIST && RD_BANDS
static uint32_t flat_lut[4][FR_RAMPS][256];   /* word_rgb's of each, for a list (list.h) */
#endif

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
uint32_t fr_ic[FR_MAX_W * FR_MAX_H];
int32_t fr_iz[FR_MAX_W * FR_MAX_H];
#if RD_BANDS
int fr_iy0, fr_iy1;
#else
int fr_iy0 = FR_MAX_H, fr_iy1;
#endif
static uint32_t img_dark = 96;
static uint16_t img_k[256];            /* each level's share of the texel, of 256 */
int fr_lit_same;                       /* a texel at full light, unfogged, is itself (fr_blend's pixel blended before) */

#if RD_TINT
static uint16_t tint_k[256][16];       /* by green level and signed difference in steps of eight */
#endif

void fr_img_dark(int dark)
{
    int i;

    img_dark = dark < 0 ? 0 : dark > 256 ? 256 : (uint32_t)dark;
    for (i = 0; i < 256; i++)
        img_k[i] = (uint16_t)(img_dark + ((256 - img_dark) * (uint32_t)i + 127) / 255);
#if RD_TINT
    for (i = 0; i < 256; i++)
        for (int j = 0; j < 16; j++) {
            int l = i + (j < 8 ? j : j - 16) * 8;
            tint_k[i][j] = img_k[l < 0 ? 0 : l > 255 ? 255 : l];
        }
#endif
    fr_lit_same = img_k[255] == 256;      /* always, as the sum gives it; and tint_k[255][0] is it */
}

int fr_img_dark_now(void)
{
    return (int)img_dark;
}

/* Colours of its own (fr_own_ramp): each ramp's, its haze as the flat
   finish pales it, which ramps have them; and the pixels drawn in them,
   each its depth when drawn (0 not one), in a box. */
static uint32_t ocol[FR_RAMPS][8], ospan[FR_RAMPS], ohcol[4][FR_RAMPS][8];
static uint32_t owned, hazergb, hazemax;
#if !RD_BANDS
static int32_t ownz[FR_MAX_W * FR_MAX_H];
static uint8_t ownr[FR_MAX_W * FR_MAX_H];      /* a figure's colours (fr_fig_ramp), 0 none */
#endif
static uint32_t fcol[FR_FIGS][4], fhcol[4][FR_FIGS][4];   /* a figure's colours, and paled by the haze */
/* The boxes drawn so this frame, each a figure's: the finish looks in
   each, not in one box round all of them, which a street's crowd makes the
   whole picture. Past OBOXES, the last grows to hold the rest. */
#define OBOXES 64
#if !RD_BANDS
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
#endif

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
#if !RD_BANDS                          /* a sized picture has no colours of its own (frame.h's bands) */
#define TILE  16
#define TW    ((FR_W + TILE - 1) / TILE)
#define TH    ((FR_H + TILE - 1) / TILE)
#define TILES 4096
static uint32_t lazy, boxno, taken[(FR_MAX_W + TILE - 1) / TILE * ((FR_MAX_H + TILE - 1) / TILE)];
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
#endif

int fr_own(int r)
{
    return owned >> (r & (FR_RAMPS - 1)) & 1;
}

#if !RD_BANDS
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
#endif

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
#if RD_TINT
    const uint16_t *k = tint_k[v >> 8 & 255];
    return (((c >> 16 & 255) * k[c >> 28] >> 8) << 16) | (((c >> 8 & 255) * k[0]) & 0xff00)
         | ((c & 255) * k[c >> 24 & 15] >> 8);
#else
    uint32_t k = img_k[v >> 8 & 255];
    return ((c & 0xff00ff) * k >> 8 & 0xff00ff) | ((c & 0xff00) * k >> 8 & 0xff00);
#endif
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

#if !RD_BANDS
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
#endif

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
#if RD_CLEAN || RD_BANDS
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
#if RD_LIST && RD_BANDS
    for (int k = 0; flat && k < 4; k++)
        for (r = 0; r < FR_RAMPS; r++)
            for (i = 0; i < 256; i++)
                flat_lut[k][r][i] = hcol[k][r][(pos[r][i] + 128) >> 8];
#endif
    fr_img_dark((int)img_dark);
}

#if RD_LIST
/* ---- the frame as a list (list.h) ---- */

#include "draw.h"
#include "pass.h"

static struct fr_lv list_v[FR_LIST_VERTS];
static uint32_t list_tri[3 * FR_LIST_VERTS];
static struct fr_limg list_img[FR_LIST_IMGS];
static uint16_t list_at[2 * FR_LIST_IMGS];   /* where each image is in list_img, 1 on, by its hash */
#if !RD_BANDS
static uint32_t list_sky[FR_MAX_W * FR_MAX_H];
#endif
static struct fr_op list_op[FR_LIST_OPS];
static struct fr_cut list_cut[FR_LIST_CUTS];
static uint32_t seg_from;              /* the corners when the segment began */
static int blended;                    /* the last pass blended a colour (FR_OP_BLENDS) */
static int list_kind;                  /* FR_CUT_DRAW, _LAY or _SHADE: the triangles' now */
static uint8_t list_cells[FR_LIST_CELLS];
static int list_armed;
int fr_listing;
struct fr_list fr_list;
#ifdef RD_TINT
#define RD_TINT_LIST (RD_TINT != 0)
#else
#define RD_TINT_LIST 0
#endif

void fr_list_arm(int on)
{
    list_armed = on != 0;
}

static void list_cut_at(int kind)
{
    if (fr_list.ncut == FR_LIST_CUTS)
        fr_list.lacks |= FR_LACKS_ROOM;
    else
        list_cut[fr_list.ncut++] = (struct fr_cut){ .at = fr_list.ntri, .kind = kind };
}

uint32_t fr_list_seg(void)
{
    if (fr_list.nv != seg_from || blended)   /* what was blended is apart from what comes, with nothing drawn between too */
        fr_list.seg++, seg_from = fr_list.nv, blended = 0;
    if (fr_list.seg > 255)
        fr_list.lacks |= FR_LACKS_ROOM;
    return fr_list.seg;
}

uint8_t *fr_list_cells(uint32_t n)
{
    if (n > FR_LIST_CELLS - fr_list.ncells) {
        fr_list.lacks |= FR_LACKS_ROOM;
        return 0;
    }
    fr_list.ncells += n;
    return list_cells + fr_list.ncells - n;
}

struct fr_lv *fr_list_poly(int n, int kind)
{
    if (kind != list_kind) {
        list_kind = kind, list_cut_at(kind);
        if (kind == FR_CUT_SHADE) {
            const int32_t seg = (int32_t)fr_list_seg();
            if (fr_list.ncut)
                list_cut[fr_list.ncut - 1].seg = seg;
        }
    }
    if (fr_list.nv + (uint32_t)n > FR_LIST_VERTS) {
        fr_list.lacks |= FR_LACKS_ROOM;
        return 0;
    }
    for (int i = 1; i + 1 < n; i++) {  /* a fan, as dr_poly fills it */
        list_tri[fr_list.ntri++] = fr_list.nv;
        list_tri[fr_list.ntri++] = fr_list.nv + (uint32_t)i;
        list_tri[fr_list.ntri++] = fr_list.nv + (uint32_t)i + 1;
    }
    fr_list.nv += (uint32_t)n;
    return list_v + fr_list.nv - n;
}

/* An image by what it holds, not where its record is: a game makes one on
   its stack and it is gone before the frame is drawn. */
uint32_t fr_list_img(const struct dr_img *m)
{
    uint32_t k = fx_hash((uint32_t)(uintptr_t)m->px, (uint32_t)(uintptr_t)m->pal) % (2 * FR_LIST_IMGS);

    for (;; k = (k + 1) % (2 * FR_LIST_IMGS)) {
        const struct fr_limg *o = list_img + list_at[k] - 1;
        if (!list_at[k]) {
            if (fr_list.nimg == FR_LIST_IMGS) {
                fr_list.lacks |= FR_LACKS_ROOM;
                return 1;
            }
            list_img[fr_list.nimg] = (struct fr_limg){ m->px, m->pal, m->mip, m->wlog, m->hlog, m->cutoff, m->mips, m->changed };
            return list_at[k] = (uint16_t)++fr_list.nimg;
        }
        if (o->px == m->px && o->pal == m->pal && o->mip == m->mip && o->wlog == m->wlog && o->hlog == m->hlog
            && o->cutoff == m->cutoff && o->mips == m->mips && o->changed == m->changed)
            return list_at[k];
    }
}

struct fr_op *fr_list_op(int kind, int x0, int y0, int x1, int y1)
{
    const int blends = FR_OP_BLENDS(kind);
    if (fr_listing && !(blends && blended && fr_list.nv == seg_from))   /* what was drawn since the last pass, before this one */
        fr_list_seg();
    blended = fr_listing && blends;
    if (fr_list.nop == FR_LIST_OPS || fr_list.seg > 255) {
        fr_list.lacks |= FR_LACKS_ROOM;
        return 0;
    }
    list_op[fr_list.nop] = (struct fr_op){ .kind = kind, .seg = (int32_t)fr_list.seg, .x0 = x0, .y0 = y0, .x1 = x1, .y1 = y1 };
    return list_op + fr_list.nop++;
}

/* pass.h's, here for a picture in bands too */
void fr_paint(const char *glsl, const void *data, int n)
{
    struct fr_op *o;

    if (!fr_list.listed || fr_listing)
        return;
    if (fr_list.nop > fr_list.finished && list_op[fr_list.nop - 1].kind != FR_OP_PAINT)
        fr_list.lacks |= FR_LACKS_ORDER;   /* done before anything but another is */
    o = fr_list_op(FR_OP_PAINT, 0, 0, 0, 0);
    if (o)
        o->img = (const uint32_t *)glsl, o->v[0] = (int32_t)(uintptr_t)data, o->v[1] = n;
}

void fr_list_cut(int kind)
{
    if (list_kind != FR_CUT_DRAW)
        list_kind = FR_CUT_DRAW, list_cut_at(FR_CUT_DRAW);
    list_cut_at(kind);
}

void fr_list_uncut(void)
{
    fr_list.ncut -= fr_list.ncut > 0;
}

static void list_begin(void)
{
    fr_list.listed = 0;
    fr_listing = list_armed;
    if (!fr_listing)
        return;
    fr_list = (struct fr_list){ .v = list_v, .tri = list_tri, .img = list_img, .op = list_op, .cut = list_cut, .cells = list_cells,
                                .w = FR_W, .h = FR_H, .f = VW_F, .kept = fr_list.kept, .stride = sizeof(struct fr_lv),
                                .has = FR_HAS_DEPTH | (RD_BANDS ? FR_HAS_BOX : 0) | (RD_TINT_LIST ? FR_HAS_TINT : 0) | (RD_FACE ? FR_HAS_FACE : 0) };
#if !RD_BANDS
    fr_list.sky = list_sky;
#endif
#if RD_CLEAN
    fr_list.lut = &lut[0][0], fr_list.sky_tone = lut[RP_SKY];
#endif
    __builtin_memset(list_at, 0, sizeof list_at);
    seg_from = 0, list_kind = FR_CUT_DRAW, blended = 0;
}

#if !RD_BANDS
/* the sky alone, where its picture is wanted, and the game's own pixels clear */
static void list_end(uint32_t *pixels)
{
    int32_t drawn = 0;

    for (int k = 0; k < FR_W * FR_H; k++)
        drawn |= fr_z[k];
    fr_list.lacks |= drawn ? FR_LACKS_DRAWN : 0;
    fr_list.img_dark = (int32_t)img_dark;
    fr_list.finished = fr_list.nop;
    if (!RD_CLEAN || flat || fr_roll || nobox || ntrect)
        fr_list.lacks |= FR_LACKS_FINISH;
    fr_listing = 0;
    if (fr_list.sky) {
        fr_finish(list_sky);
        for (int k = 0; k < FR_W * FR_H; k++)
            list_sky[k] |= fr_g[k] >> 8 << 24;
    }
    for (int k = 0; k < FR_W * FR_H; k++)
        pixels[k] = FR_CLEAR;
    fr_list.listed = 1;
}
#endif
#endif

#if !RD_BANDS
void fr_clear(void)
{
    __builtin_memset(fr_z, 0, sizeof fr_z);
#if RD_LIST
    list_begin();
#endif
}

void fr_near(int32_t z)
{
    for (int i = 0; i < FR_W * FR_H; i++)
        fr_z[i] = fr_z[i] > z ? z : fr_z[i];
}
#endif

/* The view's roll (fr_roll; the lean alone, chosen by eye): the
   picture leaned about its middle, by fr_roll in 1/65536 turn, +
   clockwise. The words and the figures' own colours are read from where
   that puts them, the edge's own pixel past the edge; the dither's
   pattern stays the screen's, so nothing but the edges of things moves,
   and no colour is made that the picture has not (a dash's lean). Every pixel looked up: about twice the plain finish,
   only while it leans. */
int32_t fr_roll;

#if !RD_BANDS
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

#if RD_LIST
    if (fr_listing) {
        list_end(pixels);
        return;
    }
#endif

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
#endif

#if defined GAME_MAX_W && !RD_BANDS
/* ---- a sized picture drawn whole (frame.h's RD_WHOLE) ---- */

#include "view.h"

int fr_w = GAME_W, fr_h = GAME_H;

void fr_size(int w, int h)
{
    fr_w = w < 16 ? 16 : w > FR_MAX_W ? FR_MAX_W : w;
    fr_h = h < 16 ? 16 : h > FR_MAX_H ? FR_MAX_H : h;
    vw_f = fr_w / 2 < fr_h * 8 / 9 ? fr_w / 2 : fr_h * 8 / 9;   /* as the bands' fr_size */
}
#endif

#if RD_BANDS
/* ---- the bands (frame.h): a sized picture, drawn a band at a time ---- */

#include "view.h"
#include "../floplib.h"
_Static_assert(FR_BAND == FLOP_BAND, "the renderer's bands are floplib's");

int fr_w = GAME_W, fr_h = GAME_H;
static uint64_t row_k = ((1ull << 40) + GAME_W - 1) / GAME_W;   /* a pixel's row, (i * row_k) >> 40, for i / fr_w */
int fr_wx0, fr_wy0, fr_wx1 = GAME_W, fr_wy1 = GAME_H;
uint32_t fr_dropped;
uint8_t fr_irow[FR_MAX_H];             /* a row holds an image's pixel this frame (draw.c sets it) */

/* The jobs: each a span of rows and where its function and arg are kept,
   in order, and where each stage begins. 256 K jobs and 24 MB of args
   hold a frame of 60 thousand polygons with room to spare. Two lists, a
   frame's each in turn: the tick keeps its jobs in the one the bands are
   not drawing, so the next tick may begin while the last stage of this
   one is still drawn (floplib.h). */
#define JOBS (1 << 18)
#define ROOM (3 << 20)                 /* in 8-byte words */
#define EARLY 4096
static struct list {
    struct { uint16_t lo, hi; uint32_t at; } job[JOBS];
    uint64_t room[ROOM];
    uint32_t njob, used, staged[FLOP_STAGES - 1];
    int stage_now;
    uint32_t early[EARLY], nearly;     /* the early jobs (fr_early): where each is kept, in order */
} lists[2];
static struct list *kept = lists, *drawn = lists + 1;   /* the list the tick keeps jobs in; the one the bands draw */
static uint32_t cleared = ~0u;         /* the jobs kept when fr_clear's was (fr_cleared), or none this frame */
uint16_t fr_ord[FR_MAX_W * FR_MAX_H];
/* The window, and the saturation the finish gives each colour
   (fr_tilt's): 256 as drawn. */
struct window { int x0, y0, x1, y1, sat; };
#if RD_TILT
static struct fr_tilt tilt;            /* this frame's tilt-shift (fr_tilt), while tilting */
static int tilting;
#else
#define tilting 0
#endif

#if RD_LIST
/* What the jobs of a listed frame laid on it: a byte a band (list.h), and
   whether its rows are clear in the picture, a frame's that the core drew
   never. A band nothing is laid on is neither cleared again nor, in a
   back end, taken again. */
static uint8_t laid[(FR_MAX_H + FR_BAND - 1) / FR_BAND], clear_band[(FR_MAX_H + FR_BAND - 1) / FR_BAND];
static int clear_w;                    /* the picture's width then */

static void laid_band(uint32_t *px, int band, int y0, int y1)
{
    uint32_t i;

    if (clear_w != fr_w) {
        clear_w = fr_w;
        __builtin_memset(clear_band, 0, sizeof clear_band);
    }
    if (!fr_list.listed) {
        clear_band[band] = 0;
        return;
    }
    for (i = 0; i < drawn->njob && (drawn->job[i].lo >= y1 || drawn->job[i].hi <= y0); i++)
        ;
    laid[band] = i < drawn->njob;
    if (!clear_band[band])
        for (uint32_t *p = px + y0 * fr_w, *e = px + y1 * fr_w; p < e; p++)
            *p = FR_CLEAR;
    clear_band[band] = !laid[band];
}

/* a job the game keeps of the world, which the list does not hold */
#define LIST_LACKS() (fr_list.lacks |= fr_listing ? FR_LACKS_DRAWN : 0)
#else
#define LIST_LACKS() ((void)0)
#endif

void fr_size(int w, int h)
{
    w = w < 16 ? 16 : w > FR_MAX_W ? FR_MAX_W : w;
    h = h < 16 ? 16 : h > FR_MAX_H ? FR_MAX_H : h;
    if (w != fr_w || h != fr_h)        /* written only when it changes: the last stage may be reading them */
        fr_w = w, fr_h = h, row_k = ((1ull << 40) + (uint64_t)w - 1) / (uint64_t)w;
    /* 90 degrees across at 16 by 9 (320 at 640 x 360), and never less
       either way: wider shows more across, taller more down */
    vw_f = w / 2 < h * 8 / 9 ? w / 2 : h * 8 / 9;
    kept = drawn == lists ? lists + 1 : lists;
    kept->njob = kept->used = kept->nearly = 0;
    kept->stage_now = 0;
    cleared = ~0u;
    fr_wx0 = fr_wy0 = 0, fr_wx1 = w, fr_wy1 = h;
#if RD_TILT
    tilting = 0;
#endif
#if RD_LIST
    list_begin();
    if ((fr_list.listed = fr_listing)) {   /* a list from here on, its world from fr_clear to fr_finish */
        fr_listing = 0;
        fr_list.sized = fr_list.empty = 1, fr_list.laid = laid;
    }
#endif
}

void fr_window(int x0, int y0, int x1, int y1)
{
    fr_wx0 = x0 < 0 ? 0 : x0 > fr_w ? fr_w : x0;
    fr_wy0 = y0 < 0 ? 0 : y0 > fr_h ? fr_h : y0;
    fr_wx1 = x1 < fr_wx0 ? fr_wx0 : x1 > fr_w ? fr_w : x1;
    fr_wy1 = y1 < fr_wy0 ? fr_wy0 : y1 > fr_h ? fr_h : y1;
}

void *fr_defer(fr_job *fn, int lo, int hi, uint32_t size)
{
    struct list *l = kept;
    uint32_t need = 1 + (size + 7) / 8, at = l->used;

    LIST_LACKS();
    lo = lo < 0 ? 0 : lo;
    hi = hi > fr_h ? fr_h : hi;
    if (lo >= hi)
        return 0;
    if (l->njob == JOBS || need > ROOM - l->used || size > 65535) {
        fr_dropped++;
        return 0;
    }
    l->job[l->njob].lo = (uint16_t)lo;
    l->job[l->njob].hi = (uint16_t)hi;
    l->job[l->njob++].at = at;
    __builtin_memcpy(l->room + at, &fn, sizeof fn);
    l->used += need;
    return l->room + at + 1;
}

void *fr_early(fr_job *fn, uint32_t size)
{
    struct list *l = kept;
    uint32_t need = 1 + (size + 7) / 8, at = l->used;

    LIST_LACKS();
    if (l->nearly == EARLY || size > ROOM * 8 || need > ROOM - l->used) {
        fr_dropped++;
        return 0;
    }
    l->early[l->nearly++] = at;
    __builtin_memcpy(l->room + at, &fn, sizeof fn);
    l->used += need;
    return l->room + at + 1;
}

void *fr_more(uint32_t size)
{
    struct list *l = kept;
    uint32_t need = (size + 7) / 8, at = __atomic_fetch_add(&l->used, need, __ATOMIC_RELAXED);

    if (need > ROOM || at > ROOM - need) {
        __atomic_fetch_add(&fr_dropped, 1, __ATOMIC_RELAXED);
        return 0;
    }
    return l->room + at;
}

void fr_stage(void)
{
    if (kept->stage_now + 2 < FLOP_STAGES)
        kept->staged[++kept->stage_now] = kept->njob;
}

void fr_band(uint32_t *px, int band, int stage)
{
    int y0 = band * FR_BAND, y1 = y0 + FR_BAND > fr_h ? fr_h : y0 + FR_BAND;
    struct list *l = stage ? drawn : kept;
    uint32_t a, b, i;

    if (y0 >= y1)
        return;
    if (!stage) {                      /* the early jobs, shared out over the bands in turn */
        uint32_t bands = (uint32_t)(fr_h + FR_BAND - 1) / FR_BAND;
        if (!band)                     /* the stages after draw this list, whatever the next tick keeps */
            drawn = l;
        for (i = (uint32_t)band; i < l->nearly; i += bands) {
            fr_job *fn;
            __builtin_memcpy(&fn, l->room + l->early[i], sizeof fn);
            fn(l->room + l->early[i] + 1, px, y0, y1);
        }
        return;
    }
#if RD_LIST
    if (stage == 1)
        laid_band(px, band, y0, y1);
#endif
    if (--stage > l->stage_now)
        return;
    a = l->staged[stage];
    b = stage < l->stage_now ? l->staged[stage + 1] : l->njob;
    for (i = a; i < b; i++)
        if (l->job[i].lo < y1 && l->job[i].hi > y0) {
            fr_job *fn;
            __builtin_memcpy(&fn, l->room + l->job[i].at, sizeof fn);
            fn(l->room + l->job[i].at + 1, px, l->job[i].lo > y0 ? l->job[i].lo : y0, l->job[i].hi < y1 ? l->job[i].hi : y1);
        }
}

static void clear_job(const void *arg, uint32_t *px, int y0, int y1)
{
    (void)arg, (void)px;
    __builtin_memset(fr_z + y0 * fr_w, 0, (uint32_t)((y1 - y0) * fr_w) * sizeof *fr_z);
}

void fr_clear(void)
{
#if RD_LIST
    if (fr_list.listed) {
        fr_listing = 1, fr_list.empty = 0;
        fr_list.flat = flat != 0, fr_list.haze = hazergb, fr_list.hazemax = hazemax, fr_list.tones[0] = fr_list.tones[1] = 0;
        for (int r = 0; r < FR_RAMPS; r++)
            fr_list.tones[r >> 3] |= (span[r] + 1) << 4 * (r & 7);
#if RD_CLEAN
        fr_list.lut = flat ? &flat_lut[0][0][0] : &lut[0][0];   /* a look given since fr_size is this frame's */
#endif
        return;
    }
#endif
    cleared = fr_defer(clear_job, 0, fr_h, 0) ? kept->njob : ~0u;
}

uint32_t fr_kept(void)
{
    return kept->njob;
}

void *fr_kept_arg(uint32_t i, fr_job **fn)
{
    __builtin_memcpy(fn, kept->room + kept->job[i].at, sizeof *fn);
    return kept->room + kept->job[i].at + 1;
}

uint32_t fr_cleared(void)
{
    return cleared;
}

/* A counting sort, largest key first, stable: two passes over the keys. */
void fr_order(uint32_t from, const uint16_t *key)
{
    static uint32_t at[FR_KEYS + 1];
    static struct { uint16_t lo, hi; uint32_t at; } moved[JOBS];
    uint32_t n = kept->njob - from, i;

    if (from > kept->njob || n < 2)
        return;
    __builtin_memset(at, 0, sizeof at);
    for (i = 0; i < n; i++)
        at[FR_KEYS - (key[i] & (FR_KEYS - 1))]++;
    for (i = 1; i <= FR_KEYS; i++)
        at[i] += at[i - 1];
    for (i = 0; i < n; i++)
        __builtin_memcpy(&moved[at[FR_KEYS - 1 - (key[i] & (FR_KEYS - 1))]++], &kept->job[from + i], sizeof moved[0]);
    __builtin_memcpy(&kept->job[from], moved, n * sizeof moved[0]);
}

static void near_job(const void *arg, uint32_t *px, int y0, int y1)
{
    int32_t z = *(const int32_t *)arg, *p = fr_z + y0 * fr_w, *e = fr_z + y1 * fr_w;
    (void)px;
    for (; p < e; p++) {
        if (*p <= z)
            continue;
        /* Keep a visible image attached to the surface as its depth
           changes. An image hidden behind it must stay hidden. */
        int i = (int)(p - fr_z);
        fr_iz[i] = fr_iz[i] == *p ? z : 0;
        *p = z;
    }
}

#if RD_LIST
/* ---- a sized game's own (list.h) ---- */

void fr_list_far(int x0, int y0, int x1, int y1, uint32_t w)
{
    const i64 a = (i64)1 << 28;        /* 65 km ahead; each corner half a 256th of a pixel past its own place, which the cut to a whole one then gives */
    struct fr_lv *o;

    x0 = x0 < fr_wx0 ? fr_wx0 : x0, y0 = y0 < fr_wy0 ? fr_wy0 : y0;
    x1 = x1 > fr_wx1 ? fr_wx1 : x1, y1 = y1 > fr_wy1 ? fr_wy1 : y1;
    if (!fr_listing || x0 >= x1 || y0 >= y1 || !(o = fr_list_poly(4, FR_CUT_DRAW)))
        return;
    for (int k = 0; k < 4; k++) {
        const i64 x = 2 * (k == 1 || k == 2 ? x1 : x0) - fr_w, y = fr_h - 2 * (k > 1 ? y1 : y0);   /* in half pixels */
        o[k] = (struct fr_lv){ .r = (int32_t)((x * 256 + (x < 0 ? -1 : 1)) * a / (512 * VW_F)), .u = (int32_t)((y * 256 + (y < 0 ? -1 : 1)) * a / (512 * VW_F)),
                               .a = (int32_t)a, .w = w & 0xffff0fu, .im = fr_list.seg << 24 };
    }
}

void fr_list_veil(uint32_t rgb, int a)
{
    struct fr_op *o = fr_listing ? fr_list_op(FR_OP_VEIL, fr_wx0, fr_wy0, fr_wx1, fr_wy1) : 0;

    if (o)
        o->v[0] = (int32_t)rgb, o->v[1] = a;
    if (fr_listing)
        fr_near(1);
}

void fr_list_bend(int x, int y, int r, int width, int32_t z)
{
    const int y0 = y - r < 0 ? 0 : y - r, y1 = y + r > fr_h ? fr_h : y + r;
    struct fr_op *o = fr_list.listed && !fr_listing && y0 < y1 ? fr_list_op(FR_OP_BEND, 0, y0, fr_w, y1) : 0;

    if (o)
        o->v[0] = x, o->v[1] = y, o->v[2] = r, o->v[3] = width, o->v[4] = z;
}

void fr_list_fade(const struct fr_fade *f)
{
    if (fr_list.listed)
        fr_list.fade = *f, fr_list.fades = 1;
}

/* the world's end: its size and look, and from here on what the game lays over it */
static void list_end(const struct window *wn)
{
    fr_list.img_dark = (int32_t)img_dark;
    fr_list.finished = fr_list.nop;
    if (!RD_CLEAN || fr_roll)
        fr_list.lacks |= FR_LACKS_FINISH;
    fr_list.wx0 = wn->x0, fr_list.wy0 = wn->y0, fr_list.wx1 = wn->x1, fr_list.wy1 = wn->y1;
    fr_listing = 0;
    kept->njob = 0;                    /* what was laid before the world is under it */
    fr_stage();
}
#endif

void fr_near(int32_t z)
{
#if RD_LIST
    if (fr_listing) {
        fr_list_seg();
        fr_list_cut(FR_CUT_NEAR);
        if (fr_list.ncut)
            list_cut[fr_list.ncut - 1].z = z, list_cut[fr_list.ncut - 1].seg = (int32_t)fr_list.seg;
        return;
    }
#endif
    int32_t *a = fr_defer(near_job, 0, fr_h, sizeof z);
    if (a)
        *a = z;
}

/* ---- a sky of the game's own (fr_sky) ---- */

static uint32_t sky_at[(FR_MAX_W / FR_SKY + 2) * (FR_MAX_H / FR_SKY + 2)];   /* stage 1's, which is done before the next tick */

/* two corners' bytes, two at a time in 16 bits each, `to` sixteenths of the way; twice over, 256 times the mean */
static inline uint32_t toward(uint32_t a, uint32_t b, uint32_t to) { return a * (FR_SKY - to) + b * to; }

static void own_sky_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const uint32_t over = *(const uint32_t *)arg, odd = 0xff00ff;
    const int wide = (fr_w + FR_SKY - 1) / FR_SKY + 1;

    (void)px;
    for (int y = y0; y < y1; y++) {
        const uint32_t *c = sky_at + y / FR_SKY * wide, *d = c + wide, down = (uint32_t)y % FR_SKY;
        uint32_t *g = fr_g + y * fr_w;
        const int32_t *z = fr_z + y * fr_w;
        for (int x = fr_wx0; x < fr_wx1;) {
            const int i = x / FR_SKY, e = (i + 1) * FR_SKY < fr_wx1 ? (i + 1) * FR_SKY : fr_wx1;
            const uint32_t la = toward(c[i] & odd, d[i] & odd, down), lb = toward(c[i + 1] & odd, d[i + 1] & odd, down);
            const uint32_t ha = toward(c[i] >> 8 & odd, d[i] >> 8 & odd, down), hb = toward(c[i + 1] >> 8 & odd, d[i + 1] >> 8 & odd, down);
            for (; x < e; x++) {
                const uint32_t h = toward(ha, hb, (uint32_t)x % FR_SKY);   /* fog, amount */
                if (z[x]) {
                    g[x] = (g[x] & 0xffff0f) | RP_SKY << 4 | (h & 0xff000000);
                    continue;
                }
                const uint32_t l = toward(la, lb, (uint32_t)x % FR_SKY);   /* glow, level */
                g[x] = RP_SKY | over << 4 | (l & 0xff00) | (h & 0xff00) << 8 | (l & 0xff000000);
            }
        }
    }
}

uint32_t *fr_sky(int over)
{
    uint32_t *a;

#if RD_LIST
    if (fr_listing) {
        fr_list.sky = sky_at, fr_list.sky_over = over;
        fr_list.sky_seg = fr_list_seg();
        fr_list.lacks |= flat ? FR_LACKS_FINISH : 0;
        return sky_at;
    }
#endif
    if ((a = fr_defer(own_sky_job, fr_wy0, fr_wy1, sizeof *a)))
        *a = (uint32_t)over;
    return sky_at;
}

/* The finished picture, before its edges are smoothed, and each pixel's
   lightness (FXAA's luma), for the smoothing's stage. */
static uint32_t out[FR_MAX_W * FR_MAX_H];
static uint8_t lu[FR_MAX_W * FR_MAX_H];

/* A word's colour, with no pattern: the flat finish's own (each level its
   nearest entry, the haze in quarters: it has no pattern to take away),
   or the clean one's. */
static inline uint32_t word_rgb(uint32_t v)
{
    uint32_t r = v & 15;
    if (flat)
        return hcol[(hz[v >> 16 & 255] + 128) >> 8][r][(pos[r][v >> 8 & 255] + 128) >> 8];
    return clean(v);
}

static inline uint32_t image_rgb(uint32_t v, uint32_t c)
{
    return flat ? img_px(v, c, 128) : fogged(lit_texel(v, c), v);
}

/* Resolve just the pixels that receive translucent paint. Keep their
   colour as a fully lit image at the same depth. The sky has no depth,
   so use 1, behind any drawable surface. */
void fr_blend(int i, uint32_t rgb, unsigned alpha)
{
    uint32_t v = fr_g[i], c = fr_ic[i];
    int32_t z = fr_z[i], iz = fr_iz[i];

    /* A pixel blended before (smoke over smoke) is its colour at full
       light, unfogged: image_rgb gives it back as it is. */
    if (!(v == FR_WORD(0, 255, 0, 0) && iz && iz == z && fr_lit_same && !(c >> 24)))
        c = iz && iz == z ? image_rgb(v, c) : word_rgb(v);
    fr_ic[i] = mixc(c, rgb, alpha);
    if (!z)
        fr_z[i] = z = 1;
    fr_iz[i] = z;
    fr_irow[(uint64_t)(uint32_t)i * row_k >> 40] = 1;   /* i / fr_w, without dividing */
    fr_g[i] = FR_WORD(0, 255, 0, 0);
}

uint32_t fr_colour(int ramp, int level)
{
    return lut[ramp][level];
}

#if RD_TILT
/* c pushed from its lightness by s / 256 (frame.h's fr_tilt) */
static uint32_t saturate(uint32_t c, int32_t s)
{
    int32_t r = (int32_t)(c >> 16 & 255), g = (int32_t)(c >> 8 & 255), b = (int32_t)(c & 255);
    int32_t l = (77 * r + 150 * g + 29 * b) >> 8;
    r = l * 256 + (r - l) * s, g = l * 256 + (g - l) * s, b = l * 256 + (b - l) * s;
    r = r < 0 ? 0 : r > 0xffff ? 255 : r >> 8;
    g = g < 0 ? 0 : g > 0xffff ? 255 : g >> 8;
    b = b < 0 ? 0 : b > 0xffff ? 255 : b >> 8;
    return (uint32_t)(r << 16 | g << 8 | b);
}
#define SATURATED(c) (sat == 256 ? (c) : saturate((c), sat))
#else
#define SATURATED(c) (c)
#endif

static void finish_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct window *wn = arg;
#if RD_TILT
    int32_t sat = wn->sat;
#endif
    (void)px;
    for (int y = y0; y < y1; y++) {
        int row = y * fr_w, imgs = fr_irow[y], in = y >= wn->y0 && y < wn->y1;
        int i = row + (in ? wn->x0 : 0), e = row + (in ? wn->x1 : 0);
        uint32_t last = ~fr_g[i], c = 0, lv = 0, lc = 0, lrgb = ~0u;
        fr_irow[y] = 0;
        if (imgs) {                    /* outside the window, an image's pixels are let go unseen */
            __builtin_memset(fr_iz + row, 0, (uint32_t)(i - row) * sizeof *fr_iz);
            __builtin_memset(fr_iz + e, 0, (uint32_t)(row + fr_w - e) * sizeof *fr_iz);
        }
        for (; i < e; i++) {
            uint32_t v = fr_g[i];
            if (imgs && fr_iz[i]) {
                if (fr_iz[i] != fr_z[i])
                    c = SATURATED(word_rgb(v));
                else if (lrgb != ~0u && v == lv && fr_ic[i] == lc)   /* a face's texel, as the pixel before */
                    c = lrgb;
                else
                    c = lrgb = SATURATED(image_rgb(v, fr_ic[i])), lv = v, lc = fr_ic[i];
                fr_iz[i] = 0;
                last = ~v;             /* this colour is not the word's */
            } else if (v != last)
                c = SATURATED(word_rgb(v)), last = v;
            out[i] = c;
            lu[i] = (uint8_t)(((c >> 16 & 255) * 77 + (c >> 8 & 255) * 150 + (c & 255) * 29) >> 8);
        }
    }
}

/* FXAA's quality pass (Lottes, 2011), in whole numbers: a pixel on an
   edge, found by its lightness against its four neighbours', is blended
   with its neighbour across the edge by how far it lies from the middle
   of the edge's step, which a search along the edge finds, each way, to
   where the edge's lightness ends; a pixel alone (a stair's corner, a
   thin line) by how far it stands out. Lightness is a byte; offsets are
   Q8 of a pixel. */
static const uint8_t reach[] = { 1, 1, 2, 2, 2, 2, 4, 8 };   /* the search's steps */

static inline int L(const struct window *wn, int x, int y)
{
    x = x < wn->x0 ? wn->x0 : x >= wn->x1 ? wn->x1 - 1 : x;
    y = y < wn->y0 ? wn->y0 : y >= wn->y1 ? wn->y1 - 1 : y;
    return lu[y * fr_w + x];
}

static inline int iabs(int a) { return a < 0 ? -a : a; }

/* An edge's pixel (x, y), whose four neighbours' lightness are n, s, we
   and e, and the range they span with it: its colour, blended. The
   window (frame.h) is its frame: nothing outside it was drawn this frame,
   and what lies there is an earlier frame's. Away from the window's sides
   (by more than the search reaches) the lightness is read directly; near
   them through L(), held to the window. */
#define REACH 24                       /* past the search's 22 pixels and the side it reads */
static uint32_t edge_px(const struct window *wn, int x, int y, int m, int n, int s, int we, int e, int range)
{
    int w = fr_w, i = y * w + x;
    int inside = x >= wn->x0 + REACH && x < wn->x1 - REACH && y >= wn->y0 + REACH && y < wn->y1 - REACH;
    const uint8_t *c = lu + i;
    int nw, ne, sw, se;
    if (inside)
        nw = c[-w - 1], ne = c[-w + 1], sw = c[w - 1], se = c[w + 1];
    else
        nw = L(wn, x - 1, y - 1), ne = L(wn, x + 1, y - 1), sw = L(wn, x - 1, y + 1), se = L(wn, x + 1, y + 1);
    /* a pixel alone: how far it stands from its neighbours' mean, eased */
    int sub = iabs(2 * (n + s + we + e) + nw + ne + sw + se - 12 * m) * 256 / (12 * range);
    sub = sub > 256 ? 256 : sub;
    sub = (768 - 2 * sub) * (sub * sub >> 8) >> 8;
    sub = (sub * sub >> 8) * 3 / 4;
    /* which way the edge runs: across the rows (horizontal) or down them */
    int eh = iabs(nw + sw - 2 * we) + 2 * iabs(n + s - 2 * m) + iabs(ne + se - 2 * e);
    int ev = iabs(nw + ne - 2 * n) + 2 * iabs(we + e - 2 * m) + iabs(sw + se - 2 * s);
    int horz = eh >= ev;
    int ln = horz ? n : we, ls = horz ? s : e;
    int gn = iabs(ln - m), gs = iabs(ls - m), pairn = gn >= gs, grad = pairn ? gn : gs;
    int sign = pairn ? -1 : 1, pair = (pairn ? ln : ls) + m;   /* the two sides' sum, at twice lightness */
    int below = 2 * m < pair;          /* the middle darker than the edge's mean */
    /* along the edge, half a pixel towards the other side: two pixels' sum */
    int ax = horz ? 1 : 0, ay = horz ? 0 : 1, ox = horz ? 0 : sign, oy = horz ? sign : 0;
    int along = horz ? 1 : w, across = horz ? sign * w : sign;
    int kn = 0, kp = 0, en = 0, ep = 0, dn = 0, dp = 0;
    for (unsigned j = 0; j < sizeof reach && !(dn && dp); j++) {
        if (!dn) {
            kn += reach[j];
            en = inside ? c[-along * kn] + c[-along * kn + across] - pair
                        : L(wn, x - ax * kn, y - ay * kn) + L(wn, x - ax * kn + ox, y - ay * kn + oy) - pair;
            dn = 2 * iabs(en) >= grad || (horz ? x - kn <= wn->x0 : y - kn <= wn->y0);
        }
        if (!dp) {
            kp += reach[j];
            ep = inside ? c[along * kp] + c[along * kp + across] - pair
                        : L(wn, x + ax * kp, y + ay * kp) + L(wn, x + ax * kp + ox, y + ay * kp + oy) - pair;
            dp = 2 * iabs(ep) >= grad || (horz ? x + kp >= wn->x1 - 1 : y + kp >= wn->y1 - 1);
        }
    }
    int dst = kn < kp ? kn : kp, good = kn < kp ? (en < 0) != below : (ep < 0) != below;
    int off = good ? 128 - dst * 256 / (kn + kp) : 0;
    off = off > sub ? off : sub;
    int qx = x + ox, qy = y + oy;
    qx = qx < wn->x0 ? wn->x0 : qx >= wn->x1 ? wn->x1 - 1 : qx;
    qy = qy < wn->y0 ? wn->y0 : qy >= wn->y1 ? wn->y1 - 1 : qy;
    return mixc(out[i], out[qy * w + qx], (uint32_t)off);
}

typedef uint8_t bytes __attribute__((vector_size(16)));
static inline bytes vmax(bytes a, bytes b) { return a ^ ((a ^ b) & (bytes)(a < b)); }
static inline bytes vmin(bytes a, bytes b) { return a ^ ((a ^ b) & (bytes)(b < a)); }

static void edges_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct window *wn = arg;
    int w = fr_w, x0 = wn->x0, xe = wn->x1, fast = xe - 1;   /* the window is the frame: edge_px */
    for (int y = y0; y < y1; y++) {
        const uint8_t *r = lu + y * w, *up = y > wn->y0 ? r - w : r, *dn = y + 1 < wn->y1 ? r + w : r;
        const uint32_t *o = out + y * w;
        uint32_t *d = px + y * w;
        for (int x = wn->x0; x < xe; x++) {
            /* sixteen at a time, away from the sides: copied, then those that are an edge's blended */
            while (x > x0 && x + 16 <= fast) {
                bytes m, n, s, we, e, hi, lo, range;
                __builtin_memcpy(&m, r + x, 16), __builtin_memcpy(&n, up + x, 16), __builtin_memcpy(&s, dn + x, 16);
                __builtin_memcpy(&we, r + x - 1, 16), __builtin_memcpy(&e, r + x + 1, 16);
                hi = vmax(vmax(vmax(m, n), vmax(s, we)), e);
                lo = vmin(vmin(vmin(m, n), vmin(s, we)), e);
                range = hi - lo;
                /* range * 8 < hi, in a byte: range < (hi + 7) / 8 */
                bytes edge = (bytes)(range >= 8) & (bytes)(range >= (hi >> 3) + ((bytes)((hi & 7) != 0) & 1));
                uint64_t two[2];
                __builtin_memcpy(two, &edge, 16);
                __builtin_memcpy(d + x, o + x, 16 * sizeof *d);
                for (int k = 0; k < 2; k++)
                    for (uint64_t b = two[k]; b;) {
                        const int j = 8 * k + (__builtin_ctzll(b) >> 3), i = x + j;
                        b &= ~((uint64_t)255 << 8 * (j & 7));
                        d[i] = edge_px(wn, i, y, r[i], up[i], dn[i], r[i - 1], r[i + 1], range[j]);
                    }
                x += 16;
            }
            if (x >= xe)
                break;
            int m = r[x], n = up[x], s = dn[x];
            int we = x > x0 ? r[x - 1] : m, e = x + 1 < xe ? r[x + 1] : m;
            int hi = m > n ? m : n, lo = m < n ? m : n;
            hi = hi > s ? hi : s, hi = hi > we ? hi : we, hi = hi > e ? hi : e;
            lo = lo < s ? lo : s, lo = lo < we ? lo : we, lo = lo < e ? lo : e;
            /* no edge: 1/32 at least, and an eighth of the brightest */
            d[x] = hi - lo < 8 || (hi - lo) * 8 < hi ? o[x] : edge_px(wn, x, y, m, n, s, we, e, hi - lo);
        }
    }
}

#if RD_TILT
/* ---- the tilt-shift (frame.h's fr_tilt) ----

   The halved picture: each pair of rows' 2 x 2 pixels summed, red, green
   and blue each at most 4 x 255, three in a 64-bit word 21 bits apart,
   the last row or column taken twice where the picture's size is odd.
   A band's box sums go up to 1020 x 41 x 41, under 2 to the 21, so the
   three are added and taken away as one number. */
#define HALF_W ((FR_MAX_W + 1) / 2)
#define LANE 0x1fffffull
#define LANES(k) ((uint64_t)(k) * (1 | 1ull << 21 | 1ull << 42))
static uint64_t half[HALF_W * ((FR_MAX_H + 1) / 2)];

struct tilted {
    struct window wn;
    int32_t top, bottom, fall;         /* the sharp band and the fall, in 1/256 of a pixel */
    int32_t most;                      /* the whole radius, in 1/256 of a halved pixel */
};

/* the blur's radius at a row's place, pos (1/256 of a pixel down the
   picture), in 1/256 of a halved pixel */
static int32_t radius_at(const struct tilted *t, int32_t pos)
{
    int32_t d = pos < t->top ? t->top - pos : pos > t->bottom ? pos - t->bottom : 0;
    if (!d)
        return 0;
    return d >= t->fall ? t->most : (int32_t)((int64_t)t->most * d / t->fall);
}

/* Stage 1, after the finish: the band's rows halved. */
static void half_job(const void *arg, uint32_t *px, int y0, int y1)
{
    int w = fr_w, hw = (w + 1) >> 1, last = fr_h - 1;
    (void)arg, (void)px;
    for (int y = y0 & ~1; y < y1; y += 2) {   /* a band begins on an even row */
        const uint32_t *a = out + y * w, *b = out + (y < last ? y + 1 : y) * w;
        uint64_t *d = half + (y >> 1) * hw;
        for (int x = 0; x < hw; x++) {
            int x1 = 2 * x + 1 < w ? 2 * x + 1 : 2 * x;
            uint32_t p = a[2 * x], q = a[x1], r = b[2 * x], s = b[x1];
            uint32_t rb = (p & 0xff00ffu) + (q & 0xff00ffu) + (r & 0xff00ffu) + (s & 0xff00ffu);
            uint32_t g = (p & 0xff00u) + (q & 0xff00u) + (r & 0xff00u) + (s & 0xff00u);
            d[x] = (uint64_t)(rb >> 16) << 42 | (uint64_t)(g >> 8) << 21 | (rb & 0xffffu);
        }
    }
}

/* Stage 2, a band of the picture: its rows smoothed where they are sharp
   or growing blurred (edges_job), and blurred where they blur. The halved
   rows it needs (one past each end, for the spreading back) are blurred
   each by its own radius r, a box of 2r + 1 halved rows (as many as lie
   in the picture) by 2r + 1 columns (the side's taken again past it): a
   running sum down the rows' columns, the rows let in and out as the box
   moves, then a running sum along. Each blurred halved pixel then lies
   at the middle of its 2 x 2, and a pixel takes the four nearest, 9, 3, 3
   and 1 sixteenths. */
#define TILT_ROWS (FR_BAND / 2 + 2)
/* Its room: never on the stack (a core's frames stay under 4 KB, which
   Windows' stack takes without probes; pack/image), but a slot of these,
   the first free, taken and given back. As many as the bands, so one is
   always free; the first few, used over and over, stay in the cache. */
#define TILT_SLOTS ((FR_MAX_H + FR_BAND - 1) / FR_BAND)
static struct { uint64_t blur[TILT_ROWS][HALF_W], col[HALF_W], row[HALF_W]; } tilt_room[TILT_SLOTS];
static uint8_t tilt_busy[TILT_SLOTS];
static void tilt_job(const void *arg, uint32_t *px, int y0, int y1)
{
    const struct tilted *t = arg;
    int w = fr_w, h = fr_h, hw = (w + 1) >> 1, hh = (h + 1) >> 1;
    int32_t mix[FR_BAND];
    int any = 0;
    for (int y = y0; y < y1; y++) {
        int32_t m = radius_at(t, y * 256 + 128);
        mix[y - y0] = m > 256 ? 256 : m;   /* the first halved pixel's radius mixed in */
        any |= m;
    }
    if (!any) {
        edges_job(&t->wn, px, y0, y1);
        return;
    }
    int slot = 0;
    while (__atomic_exchange_n(&tilt_busy[slot], 1, __ATOMIC_ACQUIRE))
        slot = slot + 1 < TILT_SLOTS ? slot + 1 : 0;
    uint64_t (*blur)[HALF_W] = tilt_room[slot].blur, *col = tilt_room[slot].col, *row = tilt_room[slot].row;
    int h0 = (y0 >> 1) - 1, h1 = ((y1 - 1) >> 1) + 2, a = 0, b = 0;
    h0 = h0 < 0 ? 0 : h0, h1 = h1 > hh ? hh : h1;
    __builtin_memset(col, 0, (uint32_t)hw * sizeof *col);
    for (int hy = h0; hy < h1; hy++) {
        int r = (radius_at(t, hy * 512 + 256) + 255) >> 8;
        int na = hy - r < 0 ? 0 : hy - r, nb = hy + r + 1 > hh ? hh : hy + r + 1;
        if (hy == h0)
            a = b = na;
        /* out before in, so no sum is ever more than the box's */
        for (; a < na; a++)
            for (int x = 0; x < hw; x++) col[x] -= half[a * hw + x];
        for (; b > nb; b--)
            for (int x = 0; x < hw; x++) col[x] -= half[(b - 1) * hw + x];
        for (; a > na; a--)
            for (int x = 0; x < hw; x++) col[x] += half[(a - 1) * hw + x];
        for (; b < nb; b++)
            for (int x = 0; x < hw; x++) col[x] += half[b * hw + x];
        /* along: the sum of col[x - r .. x + r], each end held to the side;
           each of the three divided by n, rounded, by a product */
        uint64_t n = (uint64_t)4 * (uint64_t)(b - a) * (uint64_t)(2 * r + 1), inv = ((uint64_t)1 << 40) / n + 1;
        uint64_t s = LANES(n / 2), *d = blur[hy - h0];
        for (int k = -r; k <= r; k++)
            s += col[k < 0 ? 0 : k >= hw ? hw - 1 : k];
        for (int x = 0; x < hw; x++) {
            d[x] = ((s >> 42) * inv >> 40) << 42 | ((s >> 21 & LANE) * inv >> 40) << 21 | ((s & LANE) * inv >> 40);
            int o = x - r, i = x + r + 1;
            s -= col[o < 0 ? 0 : o];
            s += col[i >= hw ? hw - 1 : i];
        }
    }
    for (int y = y0; y < y1; y++) {
        int32_t m = mix[y - y0];
        uint32_t *p = px + y * w;
        if (m < 256)
            edges_job(&t->wn, px, y, y + 1);
        if (!m)
            continue;
        /* the halved row it lies nearer, 3/4, and the other, 1/4 */
        int k = y >> 1, o = y & 1 ? k + 1 : k - 1;
        o = o < 0 ? 0 : o >= hh ? hh - 1 : o;
        const uint64_t *near = blur[k - h0], *far = blur[o - h0];
        for (int x = 0; x < hw; x++)
            row[x] = 3 * near[x] + far[x];
        /* then along: pixel 2j takes 3/4 of halved pixel j and 1/4 of
           j - 1, pixel 2j + 1 3/4 of j and 1/4 of j + 1 */
        uint64_t left = row[0], mid = row[0];
        for (int j = 0; j < hw; j++) {
            uint64_t right = row[j + 1 < hw ? j + 1 : j], v = 3 * mid + left + LANES(8), u = 3 * mid + right + LANES(8);
            uint32_t c = (uint32_t)(v >> 46) << 16 | (uint32_t)(v >> 25 & 255) << 8 | (uint32_t)(v >> 4 & 255);
            uint32_t e = (uint32_t)(u >> 46) << 16 | (uint32_t)(u >> 25 & 255) << 8 | (uint32_t)(u >> 4 & 255);
            if (m < 256)
                c = mixc(p[2 * j], c, (uint32_t)m), e = 2 * j + 1 < w ? mixc(p[2 * j + 1], e, (uint32_t)m) : e;
            p[2 * j] = c;
            if (2 * j + 1 < w)
                p[2 * j + 1] = e;
            left = mid, mid = right;
        }
    }
    __atomic_store_n(&tilt_busy[slot], 0, __ATOMIC_RELEASE);
}

void fr_tilt(const struct fr_tilt *t)
{
    tilting = t != 0;
    if (t)
        tilt = *t;
}
#endif

void fr_finish(uint32_t *pixels)
{
    struct window wn = { fr_wx0, fr_wy0, fr_wx1, fr_wy1, 256 }, *a;
    int tilted = tilting && !wn.x0 && !wn.y0 && wn.x1 == fr_w && wn.y1 == fr_h;
    (void)pixels, (void)tilted;
#if RD_TILT
    if (tilted)
        wn.sat = tilt.sat < 0 ? 0 : tilt.sat;
#endif
#if RD_LIST
    if (fr_listing) {
#if RD_TILT
        if (tilted) {                  /* as below */
            int64_t h = fr_h, most = (int64_t)tilt.blur * h >> 9;
            fr_list.tilted = 1, fr_list.sat = wn.sat;
            fr_list.top = (int32_t)(tilt.top * h >> 8), fr_list.bottom = (int32_t)(tilt.bottom * h >> 8);
            fr_list.fall = (int32_t)(tilt.fall * h >> 8);
            fr_list.most = (int32_t)(most < 0 ? 0 : most > 20 * 256 ? 20 * 256 : most);
        }
#endif
        list_end(&wn);
        return;
    }
#endif
    if ((a = fr_defer(finish_job, 0, fr_h, sizeof wn)))   /* every row: images let go outside the window */
        *a = wn;
#if RD_TILT
    if (tilted)
        fr_defer(half_job, 0, fr_h, 0);
#endif
    fr_stage();
#if RD_TILT
    if (tilted) {
        struct tilted *t = fr_defer(tilt_job, 0, fr_h, sizeof *t);
        int64_t h = fr_h, most = (int64_t)tilt.blur * h >> 9;
        if (t) {
            t->wn = wn;
            t->top = (int32_t)(tilt.top * h >> 8), t->bottom = (int32_t)(tilt.bottom * h >> 8);
            t->fall = (int32_t)(tilt.fall * h >> 8);
            t->most = (int32_t)(most < 0 ? 0 : most > 20 * 256 ? 20 * 256 : most);
        }
        return;
    }
#endif
    if ((a = fr_defer(edges_job, wn.y0, wn.y1, sizeof wn)))
        *a = wn;
}
#endif
