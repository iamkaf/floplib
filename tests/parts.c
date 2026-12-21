/* parts.c: a kit's parts drawn many times over (render/model.h), held to
   what model.h says of them.

   Colours of their own (md_recolour): a set draws as the models would if
   their materials had been made in its colours, to the pixel; that is
   worked out here from the materials' own colours and textures, by
   model.h's words, and put in the models' own images (the oracle), and
   the picture drawn with the set is held to the picture drawn so. Held
   so: a material's own colour (the car's paint); a swap of its texture's
   colours, one material's and every material's, with the paint (md_paint)
   at 0 and moved; under the place's light (md_light) made before the set
   and after; with mips (md_mipmap) made before and after, far off; and
   two sets in one frame on two posed bodies (md_draw_posed), which a
   sized picture's bands draw from an early job. A flat material found by its
   own colour draws as one named, and its name goes first. A set left unchosen, and
   one whose number is gone (md_recolour_clear), draw the models' own
   colours; the sets run out at MD_SETS, and a set with no room keeps
   nothing.

   A part on a posed node (md_attach): every corner of the car's front
   left wheel, posed, turned, scaled and mirrored, lands where the wheel
   made as a part of its own would be drawn, within a millimetre.

   Seams: stands round a pitch, each part drawn by md_draw of its own.
   Parts whose meeting corners land on the same world point (a quarter of
   the ring turned by quarter turns) leave no
   pixel between them, seen from the pitch and from among the seats with
   the seam crossing the near plane and the picture's edges, at every
   size. Parts turned by other angles (a 24th of the ring, by 15 degrees)
   meet only to within a unit or two, and a pixel's centre falls between
   them here and there: counted and printed. Run on behind their
   neighbours by a centimetre (model.h's overlap), they leave none.

   Out of sight: a model md_draw leaves out, placed all round the eye,
   has every corner beyond one side of the view.

   Long faces: a floor 1400 m long in one piece, cut at the picture's
   edges, is hazed as the same floor in pieces 20 m wide, near enough,
   and not as its far ends.

   Light baked in: a floor's vertices' greys (md_colour_light, set after
   md_load) scale each pixel of it by that grey.

   It prints the pictures' hash, which the test built by gcc and by clang
   must print alike. Built sized (render/frame.h's bands), the same
   checks hold through the bands, and with --time W H it times a frame of
   22 posed figures and 200 placements, with sets and without.

     tests/parts   (builds it both ways, each by gcc and by clang)

   It prints what fails, and "parts: all held" with the hash. */

#define _POSIX_C_SOURCE 199309L      /* clock_gettime, for --time */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef GAME_MAX_W
#include "floplib.h"           /* a sized picture's stages */
#endif
#include "render/draw.h"
#include "render/frame.h"
#include "render/place.h"
#include "render/scene.h"
#include "picture.h"
#include "kit.h"
#include "../render/model.c"   /* the images, to make the oracle's colours in */

struct rd_place pl;
const struct rd_place *place = &pl;
int32_t wd_height(int32_t x, int32_t z) { (void)x, (void)z; return -FX_M; }
int sh_on, sh_off;
void sh_dir(int32_t d[3]) { d[0] = 5000, d[1] = 14000, d[2] = -6000; }
void sh_dark(uint32_t *g) { (void)g; }
void sh_decal_now(const struct view *v, const int32_t (*w)[3], int n) { (void)v, (void)w, (void)n; }
void cs_fill(int32_t (*w)[3], int n) { (void)w, (void)n; }

#ifndef FR_MAX_W
#define FR_MAX_W FR_W
#define FR_MAX_H FR_H
#endif
static uint32_t px[FR_MAX_W * FR_MAX_H], want[FR_MAX_W * FR_MAX_H];
static int W = 640, H = 360, fails;
static int32_t bent[256][12];          /* the aerial's nodes, bent: its clip half way */
static uint32_t nblob;
static int body, car, aerial, quarter, slice, overlap, strip;

static void fail(const char *what)
{
    fails++;
    printf("FAIL %s (%d x %d)\n", what, W, H);
}

static void begin(void)
{
#if RD_BANDS
    fr_size(W, H);
#endif
    fr_clear();
    dr_begin();
}

/* the frame finished into p (through every band, in order, when sized) */
static void shot(uint32_t *p)
{
    fr_finish(p);
#if RD_BANDS
    for (int s = 0; s < FLOP_STAGES; s++)
        for (int b = 0; b < (H + FR_BAND - 1) / FR_BAND; b++)
            fr_band(p, b, s);
#endif
    remember(p);
}

static void turned(uint32_t yaw, int32_t b[3][3])
{
    int32_t s = fx_sin(yaw), c = fx_cos(yaw);
    b[0][0] = c, b[1][0] = 0, b[2][0] = -s;
    b[0][1] = 0, b[1][1] = 16384, b[2][1] = 0;
    b[0][2] = s, b[1][2] = 0, b[2][2] = c;
}

/* ---------------------------------------------------------------- the blob */

static uint32_t load(char **paths, int n)
{
    static uint8_t file[9][1 << 18];
    static const char *const names[9] = { "atlas", "body", "wheel", "car", "aerial", "quarter", "slice", "overlap", "strip" };
    uint32_t size[9], at = 4;

    put32(blob, (uint32_t)n);
    for (int k = 0; k < n; k++) {
        size[k] = take(paths[k], file[k], sizeof file[k]);
        put32(blob + at, size[k]);
        at += 4;
        memcpy(blob + at, names[k], strlen(names[k]) + 1);
        at += (uint32_t)strlen(names[k]) + 1;
    }
    for (int k = 0; k < n; k++)
        memcpy(blob + at, file[k], size[k]), at += size[k];
    return at;
}

static void reload(void)
{
    if (md_load(blob, nblob) || md_n != 8)
        fail("the kit did not load");
    body = md_find("body"), car = md_find("car"), aerial = md_find("aerial");
    quarter = md_find("quarter"), slice = md_find("slice"), overlap = md_find("overlap"), strip = md_find("strip");
}

/* ---------------------------------------------------------------- the oracle */

static int named(const char *a, const char *b)
{
    return !b || (a && !strcmp(a, b));
}

/* The models' own images made in the set's colours, by model.h's words,
   from each material's colour and its texture's colours, as loaded. */
static void oracle(const struct md_tint *t, int n)
{
    int i = 0;

    for (int k = 0; k < md_n; k++)
        for (int j = 0; j < md[k].m.materials; j++, i++) {
            struct flm_material ma;
            uint32_t rgb[3];
            flm_material(&md[k].m, j, &ma);
            rgb[0] = ma.base[0], rgb[1] = ma.base[1], rgb[2] = ma.base[2];
            for (int e = 0; e < n; e++)
                if (t[e].from == MD_WHOLE && named(ma.name, t[e].name))
                    rgb[0] = t[e].to >> 16 & 255, rgb[1] = t[e].to >> 8 & 255, rgb[2] = t[e].to & 255;
            for (int c = 0; c < img_n[i]; c++) {
                uint32_t p = ma.texture == FLM_NONE ? 0xffffffffu : txs[img_tex[i]].pal[c], a;
                for (int e = 0; e < n && ma.texture != FLM_NONE; e++)
                    if (t[e].from != MD_WHOLE && (p & 0xffffff) == t[e].from && named(ma.name, t[e].name)) {
                        p = (p & 0xff000000u) | t[e].to;
                        break;
                    }
                a = ma.alpha == FLM_OPAQUE ? 255 : (p >> 24) * ma.base[3] / 255;
                img_own[i][c] = a << 24 | ((p >> 16 & 255) * rgb[0] / 255) << 16 | ((p >> 8 & 255) * rgb[1] / 255) << 8
                              | (p & 255) * rgb[2] / 255;
            }
        }
    if (i != nimg)
        fail("the oracle's images are not the models'");
}

/* ---------------------------------------------------------------- colours of their own */

/* the car and the body side by side, 6 m ahead; at, how far (m) */
static void scene(uint32_t *p, int at)
{
    struct view vw;
    int32_t b[3][3];
    turned(0x8000 + 0x1800, b);
    vw_set(&vw, 0, FX_M, 0, 0, 0);
    begin();
    md_draw(car, &vw, -2 * FX_M * at / 6, 0, at * FX_M, (const int32_t (*)[3])b, 16, 0);
    md_draw(body, &vw, 2 * FX_M * at / 6, FX_M / 2, at * FX_M, (const int32_t (*)[3])b, 16, 0);
    shot(p);
}

static int differ(const uint32_t *a, const uint32_t *b)
{
    int n = 0;
    for (int k = 0; k < W * H; k++)
        n += a[k] != b[k];
    return n;
}

/* the set drawn (want) and the oracle's picture (px) alike, and unlike the models' own (own) */
static void held(const char *what, const uint32_t *own)
{
    char line[160];
    if (differ(want, px)) {
        snprintf(line, sizeof line, "%s: %d pixels not the oracle's", what, differ(want, px));
        fail(line);
    }
    if (own && !differ(want, own)) {
        snprintf(line, sizeof line, "%s: the picture as the models' own", what);
        fail(line);
    }
}

/* t drawn as a set and as the oracle, at the light and the mips given, the
   set made before them (early) or after; the paint at paint */
static void check(const char *what, const struct md_tint *t, int n, uint32_t light, int mips, int early, int paint, int at)
{
    static uint32_t own[FR_MAX_W * FR_MAX_H];
    int s;
    reload();
    s = early ? md_recolour(t, n) : 0;
    md_light(light, -1);
    md_mipmap(mips);
    if (!early)
        s = md_recolour(t, n);
    if (s != 1)
        fail("a set was not made");
    md_paint = paint;
    md_colours = 0;
    scene(own, at);
    md_colours = s;
    scene(want, at);
    md_colours = 0;
    scene(px, at);
    if (differ(px, own))
        fail("a set made but not chosen changed the picture");
    oracle(t, n);
    md_light(light, -1);
    md_mipmap(mips);
    scene(px, at);
    held(what, own);
    md_paint = 0;
}

static void colours(void)
{
    static const struct md_tint paint[] = { { "paint", MD_WHOLE, 0x2060c0 } };
    uint32_t c0, c1, card;
    int ip = -1, ic = -1;

    reload();
    for (int i = 0; i < nimg; i++) {   /* the body's paint and card, and their textures' colours */
        ip = img_name[i] && !strcmp(img_name[i], "kit paint") ? i : ip;
        ic = img_name[i] && !strcmp(img_name[i], "kit card") ? i : ic;
    }
    if (ip < 0 || ic < 0 || img_n[ip] < 3) {
        fail("the body's paint has no texture to swap");
        return;
    }
    c0 = txs[img_tex[ip]].pal[0] & 0xffffff, c1 = txs[img_tex[ip]].pal[2] & 0xffffff;
    card = txs[img_tex[ic]].pal[1] & 0xffffff;
    {
        const struct md_tint swap[] = { { "kit paint", c0, 0x10e020 }, { "kit paint", c1, 0xe01080 }, { 0, card, 0x3040f0 },
                                         { "paint", MD_WHOLE, 0xf0e010 } };
        check("the car's paint its own colour", paint, 1, 0xffffff, 0, 0, 0, 6);
        md_paint_name = "kit paint";
        check("colours of a texture swapped", swap, 4, 0xffffff, 0, 0, 0, 6);
        check("colours of a texture swapped, the paint moved", swap, 4, 0xffffff, 0, 0, 1, 6);
        md_paint_name = 0;
        check("under the place's light, the set made after it", swap, 4, 0x806040, 0, 0, 0, 6);
        check("under the place's light, the set made before it", swap, 4, 0x806040, 0, 1, 0, 6);
        check("with mips, far off, the set made after them", swap, 4, 0xffffff, 4, 0, 0, 30);
        check("with mips, far off, the set made before them", swap, 4, 0xffffff, 4, 1, 0, 30);
    }

    /* a flat material found by its own colour: as naming it would, and its name's own entry over a swap */
    {
        int f = -1;
        for (int i = 0; i < nimg; i++)
            f = img_name[i] && !strcmp(img_name[i], "paint") && img_tex[i] < 0 ? i : f;
        if (f < 0)
            fail("the car's paint is not flat");
        else {
            uint32_t was = (uint32_t)img_base[f][0] << 16 | (uint32_t)img_base[f][1] << 8 | img_base[f][2];
            const struct md_tint flat[] = { { 0, was, 0x2060c0 } }, both[] = { { "paint", MD_WHOLE, 0x2060c0 }, { 0, was, 0xf0e010 } };
            static uint32_t named[FR_MAX_W * FR_MAX_H];
            const struct md_tint *sets[] = { paint, flat, both };
            for (int k = 0; k < 3; k++) {
                reload();
                md_colours = md_recolour(sets[k], k == 2 ? 2 : 1);
                if (md_colours != 1)
                    fail("a set was not made");
                scene(k ? px : named, 6);
                md_colours = 0;
                if (k && differ(px, named))
                    fail(k == 1 ? "a flat material swapped by its colour is not as named" : "a swap over a flat material's name");
            }
        }
    }

    /* one whose number is gone, after md_recolour_clear: the models' own */
    {
        static uint32_t own[FR_MAX_W * FR_MAX_H];
        reload();
        md_colours = 0;
        scene(own, 6);
        md_recolour(paint, 1);
        md_recolour_clear();
        md_colours = 1;
        scene(px, 6);
        md_colours = 0;
        if (differ(px, own))
            fail("a set forgotten still drew its colours");
    }

    /* room: the sets run out at MD_SETS; a set too big keeps nothing */
    {
        static const struct md_tint all[] = { { 0, MD_WHOLE, 0x808080 } };
        int k = 0, img_was, col_was;
        reload();
        while (md_recolour(paint, 1))
            k++;
        if (k != MD_SETS)
            fail("not MD_SETS sets");
        md_recolour_clear();
        while (md_recolour(all, 1))
            ;
        img_was = nset_img, col_was = nset_col;
        if (nset == MD_SETS || md_recolour(all, 1) || nset_img != img_was || nset_col != col_was)
            fail("a set with no room was made, or kept some of it");
        md_recolour_clear();
    }
}

/* two aerials posed, one left in set a and one right in set b */
static void two(int a, int b)
{
    struct view vw;
    int32_t m[3][3];
    turned(0x8000, m);
    vw_set(&vw, 0, 0, 0, 0, 0);
    begin();
    md_colours = a;
    md_draw_posed(aerial, &vw, -FX_M / 2, -FX_M, 3 * FX_M, (const int32_t (*)[3])m, 48, 0, (const int32_t (*)[12])bent, 0);
    md_colours = b;
    md_draw_posed(aerial, &vw, FX_M / 2, -FX_M, 3 * FX_M, (const int32_t (*)[3])m, 48, 1, (const int32_t (*)[12])bent, 0);
    md_colours = 0;
}

static void posed(void)
{
    static const struct md_tint red[] = { { "aerial", MD_WHOLE, 0xe02020 } }, blue[] = { { "aerial", MD_WHOLE, 0x2040f0 } };
    static uint32_t left[FR_MAX_W * FR_MAX_H], right[FR_MAX_W * FR_MAX_H];
    int bad = 0, seen = 0;

    reload();
    md_light(0xf0e0d0, -1);
    if (md_recolour(red, 1) != 1 || md_recolour(blue, 1) != 2)
        fail("the posed bodies' sets were not made");
    two(1, 2);
    shot(want);
    oracle(red, 1), md_light(0xf0e0d0, -1);
    two(0, 0);
    shot(left);
    oracle(blue, 1), md_light(0xf0e0d0, -1);
    two(0, 0);
    shot(right);
    for (int k = 0; k < W * H; k++) {
        uint32_t o = k % W < W / 2 ? left[k] : right[k];
        bad += want[k] != o;
        seen += left[k] != right[k];
    }
    if (bad || !seen)
        fail("two posed bodies in two sets, not each as its oracle");
}

/* ---------------------------------------------------------------- md_attach */

static void attach(void)
{
    static struct flm_trs pose[256];
    static int32_t world[256][12];
    const struct md_model *o;
    int wheel, worst = 0, n = 0;

    reload();
    o = md + car;
    wheel = flm_find(&o->m, "wheel_fl");
    flm_rest(&o->m, pose);
    pose[wheel].r[0] = 6270, pose[wheel].r[1] = 0, pose[wheel].r[2] = 0, pose[wheel].r[3] = 15137;   /* 45 degrees about x */
    pose[wheel].t[1] += 65536 / 5;
    flm_world(&o->m, pose, world);
    for (int mirror = 0; mirror < 2; mirror++) {
        int32_t b[3][3], at[3], turn[3][3];
        const int32_t x = 3 * FX_M + 77, y = -FX_M / 3, z = 7 * FX_M, scale = 24;
        turned(0x2345, b);
        md_cast_posed(car, x, y, z, (const int32_t (*)[3])b, scale, mirror, (const int32_t (*)[12])world, 0);
        md_attach(world[wheel], x, y, z, (const int32_t (*)[3])b, scale, mirror, at, turn);
        for (int i = 0; i < o->nv; i++) {
            int32_t g[3], h[3];
            i64 p[3];
            if (vnode[o->v0 + i] != wheel)
                continue;
            /* the corner in the wheel's own frame, as a part made in it has it: its rest place, the node's undone */
            g[0] = -mv[o->v0 + i][0] * 16, g[1] = mv[o->v0 + i][1] * 16, g[2] = mv[o->v0 + i][2] * 16;
            flm_apply(unrest[o->n0 + wheel], g, h);
            p[0] = -(h[0] >> 4), p[1] = h[1] >> 4, p[2] = h[2] >> 4;
            if (mirror)
                p[0] = -p[0];
            for (int j = 0; j < 3; j++) {   /* md_draw's place_at */
                int32_t q = at[j] + (int32_t)((p[0] * turn[j][0] + p[1] * turn[j][1] + p[2] * turn[j][2]) * scale >> 18);
                int d = abs(q - wp[i][j]);
                worst = d > worst ? d : worst;
            }
            n++;
        }
    }
    if (!n || worst > FX_M / 1000)
        fail("a part on a posed node not where the node puts it");
    printf("attach: %d corners within %d of a metre's %d\n", n, worst, FX_M);
}

/* ---------------------------------------------------------------- seams */

/* Light falling between parts: an empty pixel with drawn ones either
   side, across or down, and no more than 7 empty in the 5 x 5 round it
   (itself and a line of them through it). An outline's dent where two
   parts' edges meet at a corner (the ring's top seen from among the
   seats, a pixel's centre above both) opens onto empty space, and is not
   counted. */
static int cracks(void)
{
    int n = 0;
    for (int y = 2; y < H - 2; y++)
        for (int x = 2; x < W - 2; x++) {
            int k = y * W + x, e = 0;
            if (fr_z[k] || !((fr_z[k - 1] && fr_z[k + 1]) || (fr_z[k - W] && fr_z[k + W])))
                continue;
            for (int j = -2; j <= 2; j++)
                for (int i = -2; i <= 2; i++)
                    e += !fr_z[k + j * W + i];
            n += e <= 7;
        }
    return n;
}

/* the ring of model k, slice i turned by i / slices of a turn (to the
   nearest 65536th) by fx_turn's sines (exact) or fx_sin's, the eye at e
   looking yaw and pitch; the pixels between them */
static int ring(int k, int slices, int exact, const int32_t *e, uint32_t yaw, int32_t pitch)
{
    struct view vw;
    vw_set(&vw, e[0], e[1], e[2], yaw, pitch);
    begin();
    for (int i = 0; i < slices; i++) {
        int32_t b[3][3], sn, cs;
        uint32_t turn = (uint32_t)((i * 65536 + slices / 2) / slices);
        if (exact) {
            fx_turn(turn, &sn, &cs);
            b[0][0] = cs, b[1][0] = 0, b[2][0] = -sn;
            b[0][1] = 0, b[1][1] = 16384, b[2][1] = 0;
            b[0][2] = sn, b[1][2] = 0, b[2][2] = cs;
        } else
            turned(turn, b);
        md_colours = 1 + (i & 1);      /* sets as a venue's: every other slice in the other */
        md_draw(k, &vw, 0, 0, 0, (const int32_t (*)[3])b, 16, 0);
    }
    md_colours = 0;
    shot(px);
    return cracks();
}

static void seams(void)
{
    static const struct md_tint a[] = { { "Seat A", MD_WHOLE, 0xd04030 } }, b[] = { { "Seat B", MD_WHOLE, 0x3050d0 } };
    /* eyes: the pitch's middle up high, low by the stands, and in the middle */
    static const int32_t eyes[][3] = { { 0, 14 * FX_M, 0 }, { 3 * FX_M, 2 * FX_M, -5 * FX_M }, { 0, 5 * FX_M, 0 } };
    int exact = 0, near = 0, nearly[2] = { 0, 0 }, over[2] = { 0, 0 };
    int32_t seat[3];

    reload();
    md_recolour(a, 1), md_recolour(b, 1);
    for (int e = 0; e < 3; e++)
        for (uint32_t yaw = 0; yaw < 65536; yaw += 0x1000 + 0x123) {
            int32_t pitch = e == 0 ? -0x0c00 : -0x0200;
            exact += ring(quarter, 4, 0, eyes[e], yaw, pitch);
            for (int x = 0; x < 2; x++) {
                nearly[x] += ring(slice, 24, x, eyes[e], yaw, pitch);
                over[x] += ring(overlap, 24, x, eyes[e], yaw, pitch);
            }
        }
    /* among the seats, 1.2 m over the second tier on the seam at 45 degrees, looking along the ring and across it:
       the seam and its tiers cross the near plane and the picture's edges */
    seat[0] = seat[2] = (int32_t)((i64)(25 * FX_M) * 11585 / 16384), seat[1] = 3 * FX_M + FX_M * 6 / 5;
    for (uint32_t yaw = 0; yaw < 65536; yaw += 0x0800 + 0x51)
        for (int32_t pitch = -0x1800; pitch <= 0x0400; pitch += 0x0e00)
            near += ring(quarter, 4, 0, seat, yaw, pitch);
    printf("seams: corner on corner %d pixels between parts, %d among the seats; turned by 15 degrees, %d by fx_sin "
           "and %d by fx_turn, and overlapped a centimetre, %d and %d\n", exact, near, nearly[0], nearly[1], over[0], over[1]);
    if (exact || near)
        fail("light between parts whose corners meet");
    if (over[1])
        fail("light between parts turned by fx_turn that overlap");
    if (!nearly[0] || !nearly[1])
        fail("no light between parts turned by other angles: the test sees no seam");
    md_recolour_clear();
}

/* ---------------------------------------------------------------- out of sight */

/* Models placed all round the eye, near and far, turned, scaled and
   mirrored: each one md_draw leaves out before placing a vertex (unseen)
   has every corner, placed as md_draw places it, beyond one side of the
   view (dr_out's), so none of its triangles could have been drawn. How
   many were left out, and how many more could have been, is printed. */
static void out_of_sight(void)
{
    const int models[] = { body, car, slice, md_find("wheel") };
    int left = 0, could = 0;
    struct view vw;

    reload();
    begin();
    vw_set(&vw, FX_M / 3, 2 * FX_M, -FX_M, 0x1234, -0x0300);
    for (int m = 0; m < 4; m++)
        for (uint32_t a = 0; a < 65536; a += 0x0400 + 0x2b)
            for (int r = 1; r <= 64; r *= 2)
                for (int up = -2; up <= 2; up++) {
                    const struct md_model *o = md + models[m];
                    int32_t b[3][3], x = (int32_t)((i64)fx_sin(a) * r * FX_M >> 14) + FX_M / 3,
                                     z = (int32_t)((i64)fx_cos(a) * r * FX_M >> 14) - FX_M, y = 2 * FX_M + up * r * FX_M / 2;
                    int32_t scale = 8 << (r & 3), mirror = (int)(a >> 10) & 1, out = 0x1f;
                    turned(a * 7 + (uint32_t)up * 0x1111, b);
                    place_at(o, x, y, z, (const int32_t (*)[3])b, scale, mirror);
                    for (int i = 0; i < o->nv; i++)
                        out &= dr_out(vw_cam(&vw, wp[i][0], wp[i][1], wp[i][2]));
                    if (unseen(o, &vw, x, y, z, (const int32_t (*)[3])b, scale, mirror)) {
                        left++;
                        if (!out)
                            fail("a model left out that could be seen");
                    } else
                        could += out != 0;
                }
    printf("out of sight: %d placements left out, %d more could have been\n", left, could);
    if (!left)
        fail("no model left out: the test sees none out of sight");
}

/* ---------------------------------------------------------------- long faces */

/* A floor 22 m deep, 101 m off past the stands, from x0 to x1 m in
   pieces each wide m: each piece's two triangles cut by the picture's
   edges where they reach past them. */
static void floor_of(int32_t x0, int32_t x1, int32_t wide)
{
    struct view vw;
    int32_t b[3][3] = { { 16384 * wide, 0, 0 }, { 0, 16384, 0 }, { 0, 0, 16384 * 22 } };
    vw_set(&vw, 0, 37 * FX_M, -83 * FX_M, 0, -0x0d80);
    begin();
    for (int32_t x = x0; x < x1; x += wide)
        md_draw(strip, &vw, (x + wide / 2) * FX_M, 0, 101 * FX_M, (const int32_t (*)[3])b, 16, 0);
    shot(px);
}

/* Each corner the clip makes takes the haze of its own place (draw.h's
   DR_FOG), so a floor 1400 m long in one piece, or 4000, its ends far
   past the haze, draws as the floor in pieces 20 m wide does, but that
   its haze is blended straight across the picture between the corners
   the clip made at its edges, a little paler in the middle, nearer,
   than the pieces' (14 to 17 levels on average here): not in its far ends'
   haze, the sky's own colour (120). */
static void long_faces(void)
{
    static uint32_t pieces[FR_MAX_W * FR_MAX_H];
    static uint8_t in[FR_MAX_W * FR_MAX_H];
    static const int32_t lens[] = { 1400, 4000 };
    int seen = 0, most = 0;
    i64 off = 0;

    reload();
    floor_of(-700, 700, 20);
    memcpy(pieces, px, sizeof(uint32_t) * (size_t)(W * H));
    for (int k = 0; k < W * H; k++)
        seen += in[k] = fr_z[k] != 0;
    for (unsigned j = 0; j < sizeof lens / sizeof *lens; j++) {
        int differ = 0;
        floor_of(-lens[j] / 2, lens[j] / 2, lens[j]);
        for (int k = 0; k < W * H; k++) {
            if (!in[k])
                continue;
            for (int sh = 0; sh < 24; sh += 8)
                off += abs((int)(pieces[k] >> sh & 255) - (int)(px[k] >> sh & 255));
            differ += pieces[k] != px[k];
        }
        most = differ > most ? differ : most;
    }
    off /= 2 * 3 * (seen ? seen : 1);
    printf("long faces: %d pixels of floor; in one piece, %d of them differ from it in pieces, by %d levels on average\n",
           seen, most, (int)off);
    if (!seen || off > 32)
        fail("a long face not drawn as it is in pieces");
}

/* ---------------------------------------------------------------- light baked in */

/* The strip's bands, greys 1, 0.75 and 0.5 in their vertices' colours
   (glTF's, linear: 255, 225 and 188 as glb keeps them, sRGB), near and
   in the sun: drawn with md_colour_light, set after md_load, every pixel
   of the floor is the one drawn without it times its band's grey, within
   the rounding of a level and a pixel. */
static void baked(void)
{
    static uint32_t plain[FR_MAX_W * FR_MAX_H];
    static const int32_t greys[3] = { 255, 225, 188 };   /* the sRGB bytes glb makes of them (FORMAT.md) */
    int32_t b[3][3] = { { 16384 * 4, 0, 0 }, { 0, 16384, 0 }, { 0, 0, 16384 * 4 } };
    int n[3] = { 0, 0, 0 }, odd = 0, floor = 0;
    struct view vw;

    reload();
    vw_set(&vw, 0, 3 * FX_M, 0, 0, -0x1c00);
    for (int pass = 0; pass < 2; pass++) {
        md_colour_light = pass;
        begin();
        md_draw(strip, &vw, 0, 0, 6 * FX_M, (const int32_t (*)[3])b, 16, 0);
        shot(pass ? px : plain);
    }
    md_colour_light = 0;
    for (int k = 0; k < W * H; k++) {
        int best = -1;
        if (!fr_z[k] || (plain[k] >> 8 & 255) < 64)
            continue;
        floor++;
        for (int g = 0; g < 3 && best < 0; g++) {
            int ok = 1;
            for (int sh = 0; sh < 24; sh += 8) {
                int a = (int)(plain[k] >> sh & 255), c = (int)(px[k] >> sh & 255);
                ok &= abs(a * greys[g] / 255 - c) <= 2;
            }
            if (ok)
                best = g;
        }
        if (best < 0)
            odd++;
        else
            n[best]++;
    }
    printf("baked: %d pixels of floor, %d, %d and %d as their bands' greys 255, 225 and 188 scale them, %d otherwise\n",
           floor, n[0], n[1], n[2], odd);
    if (!n[0] || !n[1] || !n[2] || odd > floor / 100)
        fail("a light baked in not scaling what the light shows");
}

/* ---------------------------------------------------------------- the cost */

/* a frame of 22 posed figures (the car, posed) and 200 placements (the
   body, the wheel and the stands), each figure in its side's set and every
   placement in the venue's, or none; tilt-shifted (frame.h's fr_tilt) or
   not; CPU ms, the median of frames */
static double timed(int sets, int tilt, int frames)
{
    static double ms[1001];
    struct view vw;
    for (int f = 0; f < frames; f++) {
        struct timespec t0, t1;
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t0);
        vw_set(&vw, 0, 18 * FX_M, -40 * FX_M, 0, -0x0a00);
        begin();
#if RD_BANDS
        static const struct fr_tilt look = { 29500, 52500, 13000, 819, 294 };   /* 45 .. 80% sharp, 9 pixels of 720 */
        if (tilt)
            fr_tilt(&look);
#else
        (void)tilt;
#endif
        for (int i = 0; i < 200; i++) {
            int32_t b[3][3];
            int k = i % 8 < 4 ? slice : i % 8 < 6 ? body : md_find("wheel");
            turned((uint32_t)(i * 65536 / 24), b);
            md_colours = sets ? 3 : 0;
            if (k == slice)
                md_draw(k, &vw, 0, 0, 0, (const int32_t (*)[3])b, 16, 0);
            else
                md_draw(k, &vw, (i % 20 - 10) * 3 * FX_M, 0, (i / 20 - 5) * 3 * FX_M, (const int32_t (*)[3])b, 16, 0);
        }
        for (int i = 0; i < 22; i++) {
            int32_t b[3][3];
            turned((uint32_t)(i * 7919), b);
            md_colours = sets ? 1 + (i >= 11) : 0;
            md_draw_posed(car, &vw, (i % 11 - 5) * 4 * FX_M, 0, (i / 11 * 8 - 4) * FX_M, (const int32_t (*)[3])b, 8, 0,
                          (const int32_t (*)[12])bent, 0);
        }
        md_colours = 0;
        fr_finish(px);
#if RD_BANDS
        for (int s = 0; s < FLOP_STAGES; s++)
            for (int b = 0; b < (H + FR_BAND - 1) / FR_BAND; b++)
                fr_band(px, b, s);
#endif
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t1);
        ms[f] = (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
    }
    for (int i = 0; i < frames; i++)   /* the median */
        for (int j = i + 1; j < frames; j++)
            if (ms[j] < ms[i]) {
                double t = ms[i];
                ms[i] = ms[j], ms[j] = t;
            }
    return ms[frames / 2];
}

static int time_it(int frames)
{
    static const struct md_tint home[] = { { "paint", MD_WHOLE, 0xd02020 }, { "rim", MD_WHOLE, 0xffffff } },
                                away[] = { { "paint", MD_WHOLE, 0x2040e0 }, { "rim", MD_WHOLE, 0x101010 } },
                                venue[] = { { "Seat A", MD_WHOLE, 0x20a040 }, { "Seat B", MD_WHOLE, 0xf0f0f0 },
                                            { "kit paint", MD_WHOLE, 0xc0c0c0 } };
    struct timespec t0, t1;
    double none, with, tilted, make;
    static struct flm_trs pose[256];

    reload();
    flm_rest(&md[car].m, pose);
    flm_world(&md[car].m, pose, bent);
    md_mipmap(3);
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t0);
    for (int r = 0; r < 100; r++) {
        md_recolour_clear();
        md_recolour(home, 2), md_recolour(away, 2), md_recolour(venue, 3);
    }
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t1);
    make = ((t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6) / 100;
    timed(0, 0, 3), timed(1, 0, 3), timed(0, 1, 3);   /* warm */
    none = timed(0, 0, frames);
    with = timed(1, 0, frames);
    {                                  /* the tilt-shift's cost: a frame with it and one without, in turn, so a
                                          busy machine slows both alike; the median of the differences */
        static double d[1001];
        for (int f = 0; f < frames; f++)
            d[f] = timed(0, 1, 1) - timed(0, 0, 1);
        for (int i = 0; i < frames; i++)
            for (int j = i + 1; j < frames; j++)
                if (d[j] < d[i]) {
                    double t = d[i];
                    d[i] = d[j], d[j] = t;
                }
        tilted = d[frames / 2];
    }
    {
        int tris = 22 * md[car].nt;
        for (int i = 0; i < 200; i++)
            tris += md[i % 8 < 4 ? slice : i % 8 < 6 ? body : md_find("wheel")].nt;
        printf("%d x %d: %d triangles a frame; %.3f ms without sets, %.3f with (%+.3f); three sets made in %.3f ms; "
               "tilt-shifted %+.3f\n", W, H, tris, none, with, with - none, make, tilted);
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 10) {
        fprintf(stderr, "usage: parts ATLAS BODY WHEEL CAR AERIAL QUARTER SLICE OVERLAP STRIP [--time W H [FRAMES]]\n");
        return 2;
    }
    for (int k = 0; k < FR_RAMPS; k++)
        pl.look.ramp[k].n = 4, pl.look.ramp[k].e[0] = 1, pl.look.ramp[k].e[1] = 2, pl.look.ramp[k].e[2] = 4,
        pl.look.ramp[k].e[3] = 6;
    for (int k = 0; k < 16; k++)
        pl.look.pal[k] = (uint32_t)(k * 15) << 16 | (uint32_t)(k * 13) << 8 | (uint32_t)(k * 11);
    pl.far = 400 * FX_M;
    pl.sun_yaw = 0x6b00, pl.sun_up = 0x1b00, pl.shade = 128;
    pl.sky = (struct sky){ .top = 110, .low = 255, .climb = 0x3700 };
    fr_look(&pl.look);
    nblob = load(argv + 1, 9);
    reload();
    {
        static struct flm_trs pose[256];
        const struct flm *m = &md[aerial].m;
        flm_rest(m, pose);
        flm_pose(m, 0, 65536 / 2, pose);
        flm_world(m, pose, bent);
    }
    if (argc >= 13 && !strcmp(argv[10], "--time")) {
        W = atoi(argv[11]), H = atoi(argv[12]);
        if (W < 16 || H < 16 || W > FR_MAX_W || H > FR_MAX_H)
            return 2;
        return time_it(argc > 13 ? atoi(argv[13]) : 51);
    }
#if RD_BANDS
    static const int sizes[][2] = { { 640, 360 }, { 1280, 720 }, { 1920, 1080 } };
#else
    static const int sizes[][2] = { { FR_W, FR_H } };
#endif
    for (unsigned s = 0; s < sizeof sizes / sizeof *sizes; s++) {
        W = sizes[s][0], H = sizes[s][1];
        colours();
        posed();
        seams();
        out_of_sight();
        long_faces();
        baked();
    }
    attach();
    fails += changed(RD_BANDS ? 0x8cc42657u : 0x3521440au);
    if (fails)
        printf("parts: %d failed, hash %08x\n", fails, pictures);
    else
        printf("parts: all held, hash %08x\n", pictures);
    return fails != 0;
}
