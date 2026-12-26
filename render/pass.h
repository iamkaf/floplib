/* pass.h: what a game lays over a whole frame, each one call with two
   forms: on the frame's own buffers, drawn by the core, or kept in the
   frame's list (list.h) for a GPU to do the same sums. A game that calls
   these in place of its own loops over fr_g, fr_z and the finished pixels
   looks the same drawn either way; a floppy's build has the first form
   alone. For a picture drawn at once (not frame.h's bands), but fr_paint,
   which is for either.

   In the order a frame is drawn:

     fr_clear, the world
     fr_lay       an image over what is drawn in a box, or on a pane before it
     fr_open      a hole in what is drawn, the far side drawn through it,
     fr_shut      and back
     fr_shadow    a soft round shadow under what stands on a floor, kept, and
     fr_shadows   all that were, laid on what is drawn
     the sky, fr_finish
     fr_glow      the light round what is bright
     fr_light     all the picture lit by coloured lamps
     fr_dim, fr_toward   all the picture, or a part, darker or nearer a colour
     fr_grade     all the picture graded, each pixel by its colour and place
     fr_sea       a sheet of liquid over what is drawn
     the game's own pixels: opaque, or by fr_keep and fr_mix, which read
     what is under them
     fr_hold      the picture kept, or
     fr_held      the one kept laid over it, spreading and fading
     fr_under     the one kept in its place, for a game to draw over

   After fr_finish a listed frame's pixels hold only what the game lays
   (FR_CLEAR elsewhere), and their top byte how much of the GPU's picture
   shows through, so a pixel of the game's own has none, 0x00RRGGBB, and
   one that keeps part of what is under it is made by fr_keep or fr_mix.
   What reads the picture any other way finds it missing. */

#ifndef RD_PASS_H
#define RD_PASS_H

#include "draw.h"
#include "list.h"

/* An image over what is drawn: on every pixel of an image's (dr_img)
   within depth of p along axis (0, 1 or 2: x, y, z) and r of it along the
   other two, the texel and its light eased towards the image's by its
   alpha. Q12 metres. The image is side by side pixels, straight 0xAARRGGBB,
   its texels across and down along (z, -y), (x, z) or (x, -y) (as
   decal.h's); its light is light, 0 .. 255. pane 1: it is on a pane at `at`
   along axis, and lies where the line of sight crosses that, whatever is
   behind it in the box (breath on a glass door, on the shelves behind).
   Nothing with the eye in the box or a corner of it behind. */
struct fr_laid {
    int32_t p[3], r, depth, at;
    const uint32_t *img;
    int side;
    uint8_t axis, pane, light;
};
void fr_lay(const struct view *v, const struct fr_laid *l);

/* A hole: where the polygon d, n corners as dr_poly takes them, shows past
   what is drawn, everything behind it is taken away, and until fr_shut
   only that hole is drawn in. 0 if none of it shows: nothing is opened, and
   fr_shut is not called. One at a time. */
int  fr_open(const struct dv *d, int n, int ramp);
void fr_shut(void);

/* A shadow on a level floor, round, darkest in the middle, its edge soft:
   at (x, y, z), y the floor's, seen by v, of that radius and strength
   (0 .. 255). fr_shadows darkens what lies on those floors, as deep as they
   are within a two hundredth, and forgets them. v's pitch is fr_shadows's. */
void fr_shadow(const struct view *v, int32_t x, int32_t y, int32_t z, int32_t radius, int strength);
void fr_shadows(const struct view *v);

/* Colours left as they are by fr_dim: green from `green` up, with red and
   blue under theirs. Where the game's own pixel lets some of the picture
   through (fr_keep, fr_mix), a listed frame asks it of the two apart. */
struct fr_spare { uint8_t green, red, blue; };

/* The finished picture from (x0, y0) to before (x1, y1), each channel
   keep of 256 of what it was; spare 0, or what stays. */
void fr_dim(uint32_t *px, int x0, int y0, int x1, int y1, int keep, const struct fr_spare *spare);

/* All of it nearer a colour: each channel (red, green, blue) by `by` of
   `of` of the way, cut to a whole step. */
struct fr_hue { uint8_t to[3], by[3]; int of; };
void fr_toward(uint32_t *px, const struct fr_hue *h);

/* All of it graded, each pixel made again from its own colour and where it
   is, in five steps, each left out by a 0 where it says:
     its colours richer, each channel's way from its lightness (77 red, 150
     green and 29 blue of 256) times sat of 256; then its contrast, the way
     from 128 times contrast of 256; each cut to 0 .. 255;
     the bright tinted: tint of 2048 of the way to the channel times a
     colour of 255, the colour top at row 0 to low at row low_y and on, so
     far as its lightness (before the first step) is over bright, all of it
     at bright + bright_span, and its row over high, all of it at
     high - high_span;
     toward a colour, edge, farther from (cx, cy): dx and dy 256 at rx and
     ry pixels from it, d = (dx dx + (dy dy tall >> 8)) >> 8, by
     (d - from) most / span of 256, cut to 0 .. most;
     light added round (wx, wy): l = wmost - (dx dx + dy dy wtall) / wdiv,
     dx and dy in pixels, cut to 0 .. wmost, and each channel l warm / of
     more, cut to 255.
   Each in whole numbers, its quotients cut toward 0 and its shifts down
   toward less. In a listed frame the GPU does the sums to its picture, and
   a pixel of the game's own is graded here, one that lets some of the
   picture through as if its own colour were all of it. */
struct fr_grade {
    int16_t sat, contrast;
    uint8_t top[3], low[3], bright, bright_span;
    int16_t high, high_span, low_y, tint;
    uint8_t edge[3];
    int16_t cx, cy, rx, ry, tall, from, span, most;
    uint8_t warm[3], of;
    int16_t wx, wy, wtall, wmost;
    int32_t wdiv;
};
void fr_grade(uint32_t *px, const struct fr_grade *g);

/* A level sheet of liquid at height y over what is drawn (it reads the
   depth), seen by v. Where the eye is over it, each pixel whose ray
   reaches it before what is drawn there is the liquid's: its colour from
   trough to crest by two waves drifting across it (each pair of pixels
   along a row sharing them), the sky (`far`) in it at grazing angles, a
   glint and a fleck here and there (in 2 m squares, changing every eighth
   tick), and what is drawn under it seen through, the more of the liquid
   and the more toward `deep` the deeper it is, as deep as it goes at
   `clear` under it; where nothing is drawn, the liquid out to the haze
   (`far`), more of it the farther and the more grazing. Past 1 km it is
   never over what is drawn. With the eye under it, everything is seen
   through it, from trough toward deep, the farther the murkier, as murky
   as it goes at `murk`, the surface over the eye as far as it goes. The
   disc (cx, cy) of radius rad pixels, with what is drawn there nearer than
   `a`, is kept readable: the liquid thinned over it (rad 0: none). Q12
   metres. In a listed frame the GPU does the sums to its picture, and the
   game's own pixels laid before it go under it there too: one a frame. */
struct fr_sea {
    int32_t y, clear, murk, tick;
    uint32_t crest, trough, deep, far, glint, fleck;
    int32_t cx, cy, rad, a;
};
void fr_sea(const struct view *v, uint32_t *px, const struct fr_sea *s);

/* The finished picture lit by coloured lamps, before any of the game's own
   pixels: each channel (red, green, blue) of what is drawn times the light
   everywhere, `all` of 256, and `by` of 256 of each lamp whose reach it is
   in, times (1 - d * d / reach / reach) squared, d how far it is from the
   lamp. It is asked at one corner of every two by two pixels. Where nothing
   is drawn, a colour a row, from none[0] at the picture's top to none[1] at
   its foot. Q12 metres; FR_LAMPS lamps at most. */
#define FR_LAMPS 16
struct fr_lamp { int32_t x, y, z, reach, by[3]; };
struct fr_lit { int32_t all[3]; uint32_t none[2]; int n; const struct fr_lamp *lamp; };
void fr_light(const struct view *v, uint32_t *px, const struct fr_lit *l);

/* From one picture to the next. fr_hold keeps the picture as it stands, the
   game's own pixels with it; fr_held brings it to `up` of 256 of itself and
   lays the one kept over that, keep of 256 of the way to it, so much of it
   across the whole picture from its middle as zoom says (Q16, 65536 all of
   it, less as it swells). The last of a frame: nothing is laid after
   either. With none kept (a listed frame after one drawn, or a drawn one
   after one listed) what is behind comes up alone.

   fr_under puts the one kept in this one's place, whole, and what the game
   lays after it is over it: a curtain, or any shape of its own that closes
   on the screen before. The last of these passes, but not of the frame.
   With none kept, black is there instead. */
void fr_hold(const uint32_t *px);
void fr_held(uint32_t *px, int32_t zoom, int up, int keep);
void fr_under(uint32_t *px);

#if RD_LIST
/* A listed frame's picture made again by a game's own shader, in place of
   the loops of its own over the finished picture and fr_z that a build
   without the list runs: ask fr_list.listed, and call this or those. After
   fr_finish, before any other call on the finished picture and before the
   game lays a pixel; more than one are done in order, each to what the one
   before it made. In a picture in bands the loops are a job after fr_finish
   (frame.h's fr_defer), what the finish did to the picture (its edges
   smoothed, its tilt-shift) is done by then, and a bend or a fade is after
   (list.h). `glsl` is GLSL ES 3.00 that says

     uvec3 own(ivec2 p, uvec3 c)

   the colour of pixel p (0, 0 the picture's top left), 0 .. 255 each, from
   c, what it is. It has

     ivec2 size          the picture's
     float depth(p)      fr_z there, 0 where nothing is drawn
     uint word(p)        fr_g there as it was drawn: its ramp, level and fog
                         (FR_WORD), before what is laid on it or shades it;
                         0 where nothing is drawn
     uint texel(p)       the texel there, 0xXXRRGGBB, 0 where what is
                         seen is no image (fr_ic is an image's under it);
                         before what is laid on it (fr_lay)
     uint face(p)        the faces' word there (draw.h's dr_nbuf), 0 where
                         what is seen is no image; in a build with RD_FACE
     uint level(p)       the word's level less the light's shadows (shadow.h,
                         cast.h): what md_normals leaves (model.h)
     uvec3 seen(p)       the picture before this pass
     int data(i)         data's word i; float real(i), and vec3 real3(i)
     ZK                  FR_ZK, as a float
     uvec3 rgb(w)        a colour 0xRRGGBB apart
     uvec3 blend(c, w, k)  k of 256 of the way from c to 0xRRGGBB (fr_mix)

   `glsl` is a string kept for good (its address names it), `data` n words
   as they are when the frame is shown. One that is not GLSL sends the
   page back to the core's picture, and fails a check of it. */
void fr_paint(const char *glsl, const void *data, int n);
#endif

/* A pixel of the picture with keep of 256 of it left, 0 .. 256; and one k of
   256 of the way to a colour. What shows through it, in a listed frame,
   goes with it. */
static inline uint32_t fr_keep(uint32_t c, uint32_t keep)
{
    return (RD_LIST ? (c >> 24) * keep >> 8 << 24 : 0) | ((c & 0xff00ff) * keep >> 8 & 0xff00ff) | ((c & 0xff00) * keep >> 8 & 0xff00);
}

static inline uint32_t fr_mix(uint32_t c, uint32_t to, int k)
{
    uint32_t r = ((c >> 16 & 255) * (256 - k) + (to >> 16 & 255) * k) >> 8;
    uint32_t g = ((c >> 8 & 255) * (256 - k) + (to >> 8 & 255) * k) >> 8;
    uint32_t b = ((c & 255) * (256 - k) + (to & 255) * k) >> 8;
    return (RD_LIST ? (c >> 24) * (256 - k) >> 8 << 24 : 0) | r << 16 | g << 8 | b;
}

/* The light round what is bright, straight after fr_finish (or fr_paint): every pixel
   whose green is over `over` is gathered, warm if its blue is under
   `warm_under`, else cool, in cells of 8 by 8, each counting for warm or
   cool (0 .. 255); blurred over the cells twice, and laid back smoothly, divided for
   each channel (red, green, blue). Here, whole, so that a game's constants
   are the compiler's. */
struct fr_glow { uint8_t over, warm_under, warm, cool, warm_by[3], cool_by[3]; };
#if RD_LIST
void fr_list_glow(const struct fr_glow *k);
#endif
static inline void fr_glow(uint32_t *px, const struct fr_glow k)
{
    enum { W = (FR_MAX_W + 7) / 8, H = (FR_MAX_H + 7) / 8 };
    /* 64 pixels at 255, weighted by up to 16 in the blur and 64 in
       interpolation. Give each sum its own 32 bits. */
    static uint64_t a[H][W], b[H][W];
    const int cols = (FR_W + 7) / 8, rows = (FR_H + 7) / 8;
    /* Gather and interpolate even a partial cell. Keep the original blur
       and far neighbour at the last whole cell (or the only cell). */
    const int w = FR_W < 8 ? cols : FR_W / 8, h = FR_H < 8 ? rows : FR_H / 8;

#if RD_LIST
    if (fr_list.listed) {
        fr_list_glow(&k);
        return;
    }
#endif
    __builtin_memset(a, 0, sizeof a);
    for (int y = 0; y < FR_H; y++) {
        const uint32_t *row = px + y * FR_W;
        uint64_t *cells = a[y / 8];
        for (int x = 0; x < FR_W; x++) {
            uint32_t c = row[x];
            if ((c >> 8 & 255) > k.over)
                cells[x / 8] += (c & 255) < k.warm_under ? (uint64_t)k.warm << 32 : k.cool;
        }
    }
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                b[y][x] = a[y][x ? x - 1 : 0] + 2 * a[y][x] + a[y][x + 1 < w ? x + 1 : w - 1];
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                a[y][x] = (b[y ? y - 1 : 0][x] + 2 * b[y][x] + b[y + 1 < h ? y + 1 : h - 1][x]) >> 4 & 0xffff0000ffffULL;
    }
    for (int y = 0; y < FR_H; y++) {
        int v = y < 4 ? 0 : y - 4, r = v / 8, s = r + 1 < h ? r + 1 : h - 1, g = v % 8;
        /* the row's two rows of cells blended once for it: the same sums as blending each pixel's four */
        uint64_t col[W], any = 0;
        for (int l = 0; l < cols; l++)
            col[l] = a[r][l] * (8 - g) + a[s][l] * g, any |= a[r][l] | a[s][l];
        if (!any)
            continue;
        for (int x = 0; x < FR_W; x++) {
            int u = x < 4 ? 0 : x - 4, l = u / 8, m = l + 1 < w ? l + 1 : w - 1;
            if (!(a[r][l] | a[s][l] | a[r][m] | a[s][m]))
                continue;
            uint64_t q = col[l] * (8 - u % 8) + col[m] * (u % 8);
            uint32_t cool = (uint32_t)q / 64, warm = q >> 38, c = px[y * FR_W + x];
            uint32_t R = (c >> 16) + warm / k.warm_by[0] + cool / k.cool_by[0];
            uint32_t G = (c >> 8 & 255) + warm / k.warm_by[1] + cool / k.cool_by[1];
            uint32_t B = (c & 255) + warm / k.warm_by[2] + cool / k.cool_by[2];
            px[y * FR_W + x] = (R > 255 ? 255 : R) << 16 | (G > 255 ? 255 : G) << 8 | (B > 255 ? 255 : B);
        }
    }
}

#endif
