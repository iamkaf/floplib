/* model.c: the renderer's models (render/model.h), held to what a kit
   of two parts must do: the blob of an atlas and two models loads; each
   is found by name and the body's sockets are where glTF puts them;
   drawn, the body covers pixels near the middle of the picture, in its
   materials' colours; mirrored, it covers the picture mirrored; a paint
   moves only the paint's material; the place's light dims every colour
   but those that give light, and white leaves the picture as it was;
   what gives light, with its ramp set, is drawn at its full colour; a
   material with an emissive colour gives light only when the game says
   so (md_glow_emissive), the car's lamps and nothing else; and it prints a hash of the pictures, which the same
   test built by gcc and by clang must print alike. Lit after
   (md_normals), every face is drawn at full level with its normal kept
   per pixel, turned to the eye, and without it none is kept; with mips
   (md_mipmap), the body far off is drawn otherwise, and close, where a
   texel spans pixels, as it was; and so, at a slant, with four taps
   (dr_img_aniso) and without. Built with -DMD_POSED=1
   it holds posed drawing too: at the rest pose it is the picture drawn at
   rest, every node hidden it draws nothing, and every node moved a metre
   to the side moves the picture; lit after, every node twice its size,
   its normals stay turned to the eye; md_spin turns a node about its own
   axes, and md_wear shows the two named of a model's faces at full size
   and hides no node that is not one. Light baked in (md_colour_light): the
   painted car, its vertices coloured, is drawn darker and never
   brighter, its faces' share of the sun no larger and some smaller,
   while the body, which has no colours, is drawn as without it.

     cc -O2 -I tests -I . -o model tests/model.c render/draw.c render/frame.c \
        render/view.c render/tex.c base/fix.c model/flm.c -lm
     model ATLAS.flm BODY.flm WHEEL.flm CAR.flm PAINTED.flm   (tools/glb -t ATLAS each .glb, CONTRIBUTING.md)

   It prints what fails, and "model: all held" with the hash. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "render/draw.h"
#include "render/frame.h"
#include "picture.h"
#include "render/place.h"
#include "kit.h"
#include "../render/model.c"  /* check the baked triangles and their images */

struct rd_place pl;
const struct rd_place *place = &pl;
int sh_on;
void sh_dir(int32_t d[3]) { d[0] = 0, d[1] = 16384, d[2] = 0; }
void sh_dark(uint32_t *g) { (void)g; }
static int cast_n;
void cs_fill(int32_t (*w)[3], int n) { (void)w, (void)n, cast_n++; }

static uint32_t px[FR_W * FR_H], first[FR_W * FR_H];
static int fails;

static void fail(const char *what)
{
    fails++;
    printf("FAIL %s\n", what);
}

/* model k at 6 m ahead of the eye, turned by yaw; the triangles drawn */
static int draw(int k, uint32_t yaw, int mirror)
{
    struct view vw;
    int32_t b[3][3], s = fx_sin(yaw), c = fx_cos(yaw), n;

    b[0][0] = c, b[1][0] = 0, b[2][0] = -s;
    b[0][1] = 0, b[1][1] = 16384, b[2][1] = 0;
    b[0][2] = s, b[1][2] = 0, b[2][2] = c;
    vw_set(&vw, 0, FX_M, 0, 0, 0);
    fr_clear();
    dr_begin();
    n = md_draw(k, &vw, 0, 0, 6 * FX_M, (const int32_t (*)[3])b, 16, mirror);
    fr_finish(px);
    remember(px);
    return n;
}

static int covered(void)
{
    int i, n = 0;

    for (i = 0; i < FR_W * FR_H; i++)
        n += fr_z[i] != 0;
    return n;
}

int main(int argc, char **argv)
{
    struct flm_trs t;
    uint32_t n;
    int body = 0, wheel = 1, k, near = 0, all = 0, differ = 0;

    if (argc != 6) {
        fprintf(stderr, "usage: model ATLAS.flm BODY.flm WHEEL.flm CAR.flm PAINTED.flm\n");
        return 2;
    }
    for (k = 0; k < FR_RAMPS; k++)
        pl.look.ramp[k].n = 1;
    pl.sun_up = 0x2000, pl.shade = 128, pl.far = 4000 * FX_M;
    fr_look(&pl.look);
    /* A 16 m edge across a 12 by 16 m slope gives a 3:4:5 normal.
       Even its first nonzero component squared is 2^64 in Q12 metres. */
    {
        const int32_t a[] = { 0, 0, 0 }, b[] = { 16 * FX_M, 0, 0 }, c[] = { 0, 12 * FX_M, 16 * FX_M };
        int16_t v[3];
        if (!face_normal(v, a, b, c, 0) || v[0] || v[1] != 13107 || v[2] != -9830)
            fail("the large slope lost its unit normal");
        if (face_normal(v, a, b, a, 0))
            fail("a triangle with no area has a normal");
    }
    /* Three vertices facing +z overrule the winding, even when their
       sum times the face's area would overflow a signed 64-bit word. */
    {
        const int d = 20480 * FX_M;
        const int32_t a[] = { -d, -d, 0 }, b[] = { d, -d, 0 }, c[] = { -d, d, 0 };
        const i64 hint[] = { 0, 0, 3 * 127 };
        int16_t v[3];
        if (!face_normal(v, a, b, c, hint) || v[0] || v[1] || v[2] != 16384)
            fail("the large face turned away from its vertices' normals");
    }
    /* The last two components are d*d and 1-d*d. Rounding before
       testing the hint can lose the single unit that turns the face. */
    {
        const int d = 16 * FX_M;
        const int32_t a[] = { 0, 0, 0 }, b[] = { d, 1, 0 }, c[] = { 1, d, d };
        const i64 hint[] = { 0, -1, -1 };
        int16_t v[3];
        if (!face_normal(v, a, b, c, hint) || v[1] >= 0 || v[2] <= 0)
            fail("a nearly perpendicular hint did not turn the face");
    }
    n = make(argv + 1);

    if (md_load(blob, n) || md_n != 3)
        fail("the blob did not load as three models");
    if ((body = md_find("body")) != 0 || (wheel = md_find("wheel")) != 1 || md_find("roof") != -1)
        fail("not found by name");
    if (md_socket(body, "socket_wheel_FL", &t) || md_socket(body, "socket_nothing", &t) != -1)
        fail("the body's sockets");
    else if (t.t[1] <= 0)
        fail("the front left wheel's socket is not above the ground");
    if (md[body].radius <= 0 || md[body].nt <= 0 || md[wheel].nt <= 0)
        fail("a model with no triangles or no size");

    /* The kit has long narrow patches both ways round. A mip texel
       must fit twice across each axis, even on the shorter one. */
    for (int i = 0; i < md[body].nt; i++) {
        const struct tri *q = mt + md[body].t0 + i;
        const struct dr_img *im = img + q->img;
        if (!q->lod)
            continue;
        for (int axis = 0; axis < 2; axis++) {
            int span = 0;
            for (int j = 0; j < 3; j++) {
                int a = md[body].v0 + q->v[j], b = md[body].v0 + q->v[(j + 1) % 3];
                int d = abs(muv[a][axis] - muv[b][axis]);
                if (d > span)
                    span = d;
            }
            if ((span << (axis ? im->hlog : im->wlog)) < (2 << q->lod) * 65536)
                fail("mip too wide for the short side of an atlas patch");
        }
    }

    /* The card and the paint share the kit atlas. At (22, 2) three
       texels are grey (51), one clear black. Only the card ignores it. */
    md_mipmap(1);
    for (int i = 0; i < md[body].m.materials; i++) {
        struct flm_material ma;
        flm_material(&md[body].m, i, &ma);
        uint32_t want = ma.alpha == FLM_OPAQUE ? 0xff262626u : 0xbf333333u;
        if (!img[i].mips || img[i].mip[16 + 11] != want)
            fail("the card and opaque paint did not filter clear black differently");
    }
    if (md_load(blob, n))
        fail("the blob did not reload after making mips");
    for (int i = 0; i < nimg; i++)
        if (img[i].mips || img[i].mip)
            fail("a reloaded image kept its old mips");

    /* from the front, turned to the eye */
    if (draw(body, 0x8000, 0) <= 0 || (all = covered()) < 1000)
        fail("the body, from in front, drew little or nothing");
    for (k = 0; k < FR_W * FR_H; k++)
        near += fr_z[k] && abs(k % FR_W - FR_W / 2) < FR_W / 3;
    if (near * 10 < all * 9)
        fail("the body is not in the middle of the picture");
    memcpy(first, px, sizeof px);

    /* mirrored: the same picture, mirrored (to within a pixel's rounding at the edges) */
    draw(body, 0x8000, 1);
    {
        int same = 0, cov = 0;
        for (k = 0; k < FR_W * FR_H; k++) {
            int x = k % FR_W, m = k - x + (FR_W - 1 - x);
            if (fr_z[k]) {
                cov++;
                same += (first[m] & 0xffffff) == (px[k] & 0xffffff);
            }
        }
        if (same * 10 < cov * 8)
            fail("mirrored, it is not the picture mirrored");
    }

    /* a paint naming no material changes nothing */
    md_paint = 3;
    draw(body, 0x8000, 0);
    for (k = 0; k < FR_W * FR_H; k++)
        differ += px[k] != first[k];
    if (differ)
        fail("a paint with no material named moved a colour");
    md_paint = 0;

    /* the paint named: loaded again, its material moves and the rest stay */
    md_paint_name = "kit paint";
    if (md_load(blob, n))
        fail("the blob did not load again");
    draw(body, 0x8000, 0);
    differ = 0;
    for (k = 0; k < FR_W * FR_H; k++)
        differ += px[k] != first[k];
    if (differ)
        fail("named, the paint at 0 moved a colour");
    md_paint = 1;
    draw(body, 0x8000, 0);
    {
        int moved = 0, kept = 0;
        for (k = 0; k < FR_W * FR_H; k++)
            if (fr_z[k])
                moved += px[k] != first[k], kept += px[k] == first[k];
        if (!moved || !kept)
            fail("the paint did not move its material alone");
    }
    md_paint = 0, md_paint_name = 0;

    /* the place's light: dimmed, no colour brighter and most darker; white, the picture as it was */
    md_light(0x606060, -1);
    draw(body, 0x8000, 0);
    {
        int darker = 0, brighter = 0, cov = 0;
        for (k = 0; k < FR_W * FR_H; k++)
            if (fr_z[k]) {
                int j, d = 0, b = 0;
                for (j = 0; j < 24; j += 8)
                    d |= (px[k] >> j & 255) < (first[k] >> j & 255), b |= (px[k] >> j & 255) > (first[k] >> j & 255);
                cov++, darker += d, brighter += b;
            }
        if (brighter || darker * 10 < cov * 9)
            fail("the place's light did not dim every colour");
    }
    md_light(0xffffff, -1);
    draw(body, 0x8000, 0);
    if (memcmp(px, first, sizeof px))
        fail("the place's light, white, changed the picture");

    /* what gives light: every colour the body's images have (each texel
       times each material's colour, and each colour alone) */
    {
        static uint32_t rgb[4096];
        const struct flm *m = &md[body].m, *at = m->shared ? m->shared : m;
        struct flm_texture tx;
        int i, x, y, nr = 0, ramp = 3;
        flm_texture(at, 0, &tx);
        for (i = 0; i < m->materials; i++) {
            struct flm_material ma;
            flm_material(m, i, &ma);
            rgb[nr++] = (uint32_t)ma.base[0] << 16 | (uint32_t)ma.base[1] << 8 | ma.base[2];
            for (y = 0; y < tx.h && at->textures; y += 1)
                for (x = 0; x < tx.w && nr < 4096; x++) {
                    uint32_t c = flm_texel(at, 0, x, y);
                    rgb[nr++] = ((c >> 16 & 255) * ma.base[0] / 255) << 16 | ((c >> 8 & 255) * ma.base[1] / 255) << 8
                              | (c & 255) * ma.base[2] / 255;
                }
        }
        md_glow_rgb = rgb, md_glow_n = nr;
        if (md_load(blob, n))
            fail("the blob did not load with colours that give light");
        md_light(0x404040, -1);        /* every colour gives light: none dimmed, none drawn so */
        draw(body, 0x8000, 0);
        if (memcmp(px, first, sizeof px))
            fail("a colour that gives light was dimmed, or drawn so with no ramp");
        pl.glow = 1 << ramp;
        md_light(0x404040, ramp);      /* drawn so: none darker, some brighter (unshaded) */
        draw(body, 0x8000, 0);
        {
            int brighter = 0, darker = 0;
            for (k = 0; k < FR_W * FR_H; k++)
                if (fr_z[k])
                    for (i = 0; i < 24; i += 8)
                        darker += (px[k] >> i & 255) < (first[k] >> i & 255), brighter += (px[k] >> i & 255) > (first[k] >> i & 255);
            if (darker || !brighter)
                fail("what gives light was not drawn at its full colour");
        }
        pl.glow = 0, md_glow_rgb = 0, md_glow_n = 0;
        if (md_load(blob, n))
            fail("the blob did not load again");
    }

    /* what gives light by its material: the car's head and tail lamps are emissive, its paint, glass, tyres and
       rims not. Unasked, nothing of it is drawn on the ramp that gives light; asked, the lamps are, at their full
       colour, and only they: the rest is dimmed as before. */
    {
        int car = md_find("car"), ramp = 3, lit[2] = { 0, 0 }, i;
        static uint32_t dim[FR_W * FR_H];
        for (i = 0; i < 2; i++) {
            md_glow_emissive = i;
            if (md_load(blob, n))
                fail("the blob did not load, asked for emissive light");
            pl.glow = 1 << ramp;
            md_light(0x404040, ramp);
            draw(car, 0, 0);           /* from behind: the tail lamps */
            draw(car, 0x8000, 0);      /* from in front: the head lamps */
            for (k = 0; k < FR_W * FR_H; k++)
                lit[i] += fr_z[k] && (fr_g[k] & 15) == (uint32_t)ramp;
            if (!i)
                memcpy(dim, px, sizeof px);
        }
        if (lit[0])
            fail("an emissive material gave light though the game did not ask");
        if (!lit[1])
            fail("asked, the car's emissive lamps did not give light");
        for (k = 0; k < FR_W * FR_H; k++)
            if (fr_z[k] && (fr_g[k] & 15) != (uint32_t)ramp && px[k] != dim[k]) {
                fail("asked, a material with no emissive colour changed");
                break;
            }
        pl.glow = 0, md_glow_emissive = 0;
        md_light(0xffffff, -1);
        if (md_load(blob, n))
            fail("the blob did not load again");
    }
#if MD_POSED
    {   /* posed: at rest the same picture; every part hidden, none; every part moved, moved */
        static struct flm_trs pose[256];
        static int32_t world[256][12];
        static uint8_t hide[256];
        struct view vw;
        int32_t b[3][3] = { { -16384, 0, 0 }, { 0, 16384, 0 }, { 0, 0, -16384 } };
        int same = 0, cov = 0, moved = 0, i;
        vw_set(&vw, 0, FX_M, 0, 0, 0);
        flm_rest(&md[body].m, pose);
        flm_world(&md[body].m, pose, world);
        draw(body, 0x8000, 0);
        memcpy(first, px, sizeof px);
        fr_clear();
        dr_begin();
        if (md_draw_posed(body, &vw, 0, 0, 6 * FX_M, (const int32_t (*)[3])b, 16, 0, (const int32_t (*)[12])world, 0) <= 0)
            fail("posed at rest, it drew nothing");
        fr_finish(px);
        remember(px);
        for (k = 0; k < FR_W * FR_H; k++)
            if (fr_z[k])
                cov++, same += px[k] == first[k];
        if (same * 100 < cov * 99)
            fail("posed at rest, it is not the picture drawn at rest");
        for (i = 0; i < md[body].m.nodes; i++)
            hide[i] = 1;
        if (md_draw_posed(body, &vw, 0, 0, 6 * FX_M, (const int32_t (*)[3])b, 16, 0, (const int32_t (*)[12])world, hide))
            fail("every part hidden, it drew something");
        for (i = 0; i < md[body].m.nodes; i++)
            world[i][3] += 65536 / 2;  /* half a metre along glTF's x: its left, the picture's right, turned to the eye */
        fr_clear();
        dr_begin();
        md_draw_posed(body, &vw, 0, 0, 6 * FX_M, (const int32_t (*)[3])b, 16, 0, (const int32_t (*)[12])world, 0);
        fr_finish(px);
        remember(px);
        for (k = 0; k < FR_W * FR_H; k++)
            if (fr_z[k])
                moved += k % FR_W >= FR_W / 2 ? 1 : -1;
        if (moved <= 0)
            fail("every part moved aside, the picture did not move");
    }
#endif

    /* the wheel alone */
    if (draw(wheel, 0x4000, 0) <= 0 || covered() < 50)
        fail("the wheel drew nothing");

    /* far: narrower than md_far pixels, not drawn; wider, drawn as before */
    {
        struct view vw;
        int32_t b[3][3] = { { 16384, 0, 0 }, { 0, 16384, 0 }, { 0, 0, 16384 } };
        int32_t w = (int32_t)((int64_t)2 * md[body].radius * VW_F / (6 * FX_M));
        vw_set(&vw, 0, FX_M, 0, 0, 0);
        md_far = w + 2;
        fr_clear(), dr_begin();
        if (md_draw(body, &vw, 0, 0, 6 * FX_M, (const int32_t (*)[3])b, 16, 0))
            fail("narrower than md_far, it was drawn");
        remember(NULL);
        md_far = w - 2;
        fr_clear(), dr_begin();
        if (md_draw(body, &vw, 0, 0, 6 * FX_M, (const int32_t (*)[3])b, 16, 0) <= 0)
            fail("wider than md_far, it was not drawn");
        remember(NULL);
        md_far = 0;

        /* cast to the sun: some triangles, fewer than all of them */
        int every, lit;
        cast_n = 0;
        md_cast(body, 0, 0, 6 * FX_M, (const int32_t (*)[3])b, 16, 0);
        every = cast_n;
        md_cast_sun = 1, cast_n = 0;
        md_cast(body, 0, 0, 6 * FX_M, (const int32_t (*)[3])b, 16, 0);
        lit = cast_n, md_cast_sun = 0;
#if MD_POSED
        {   /* posed at rest, the same triangles to the sun */
            static struct flm_trs pose[256];
            static int32_t world[256][12];
            flm_rest(&md[body].m, pose);
            flm_world(&md[body].m, pose, world);
            md_cast_sun = 1, cast_n = 0;
            md_cast_posed(body, 0, 0, 6 * FX_M, (const int32_t (*)[3])b, 16, 0, (const int32_t (*)[12])world, 0);
            md_cast_sun = 0;
            if (cast_n != lit)
                fail("posed at rest, cast to the sun, not the triangles cast at rest");
        }
#endif
        if (every != md[body].nt || lit <= 0 || lit >= every)
            fail("cast to the sun, not fewer triangles than all of them");
    }

    /* lit after (md_normals): every face drawn at full level, its normal kept per pixel, turned to the eye */
    {
        static uint32_t nbuf[FR_W * FR_H];
        int drawn = 0, bad = 0, away = 0;
        int64_t sz = 0;
        md_normals = 1, dr_nbuf = nbuf;
        memset(nbuf, 0, sizeof nbuf);
        draw(body, 0x8000, 0);
        for (k = 0; k < FR_W * FR_H; k++) {
            int32_t x, y, z, l;
            if (!fr_z[k])
                continue;
            drawn++;
            x = (int8_t)(nbuf[k] & 255), y = (int8_t)(nbuf[k] >> 8 & 255), z = (int8_t)(nbuf[k] >> 16 & 255);
            l = x * x + y * y + z * z;
            if (!(nbuf[k] >> 24 & 1) || l < 127 * 127 * 9 / 10 || l > 128 * 128 * 11 / 10 || (fr_g[k] >> 8 & 255) != 255)
                bad++;
            away += z > 64;            /* the eye looks along +z: a face turned to it looks back along -z */
            sz += z;
        }
        if (!drawn || bad)
            fail("lit after, a face not at full level, or its normal not kept");
        if (sz >= 0 || away * 20 > drawn)
            fail("lit after, the normals not turned to the eye");
#if MD_POSED
        {   /* posed, every node twice its size: its normals longer than one, kept turned to the eye */
            static struct flm_trs pose[256];
            static int32_t world[256][12];
            struct view vw;
            int32_t b[3][3] = { { -16384, 0, 0 }, { 0, 16384, 0 }, { 0, 0, -16384 } };
            flm_rest(&md[body].m, pose);
            for (k = 0; k < md[body].m.nodes; k++)
                pose[k].s[0] = pose[k].s[1] = pose[k].s[2] = 2 * 65536;
            flm_world(&md[body].m, pose, world);
            vw_set(&vw, 0, FX_M, 0, 0, 0);
            memset(nbuf, 0, sizeof nbuf);
            fr_clear();
            dr_begin();
            md_draw_posed(body, &vw, 0, 0, 12 * FX_M, (const int32_t (*)[3])b, 16, 0, (const int32_t (*)[12])world, 0);
            fr_finish(px);
            drawn = away = 0, sz = 0;
            for (k = 0; k < FR_W * FR_H; k++) {
                int32_t z = (int8_t)(nbuf[k] >> 16 & 255);
                if (!fr_z[k])
                    continue;
                drawn++, away += z > 64, sz += z;
            }
            if (!drawn || sz >= 0 || away * 20 > drawn)
                fail("lit after, posed at twice its size, the normals not turned to the eye");
        }
#endif
        md_normals = 0, dr_nbuf = 0;
        memset(nbuf, 0, sizeof nbuf);
        draw(body, 0x8000, 0);
        for (k = 0; k < FR_W * FR_H && !nbuf[k]; k++)
            ;
        if (k < FR_W * FR_H)
            fail("not lit after, the normals kept all the same");
    }

    /* mips: far off, the picture changes; close, where a texel spans pixels, it is as it was */
    {
        static uint32_t plain[FR_W * FR_H];
        struct view vw;
        int32_t b[3][3] = { { 16384, 0, 0 }, { 0, 16384, 0 }, { 0, 0, 16384 } };
        int far = 0, nearby = 0, n2 = 0;
        vw_set(&vw, 0, FX_M, 0, 0, 0);
        for (int pass = 0; pass < 4; pass++) {   /* far without, far with, close without, close with */
            int32_t at = pass < 2 ? 30 * FX_M : 2 * FX_M;
            md_mipmap(pass & 1 ? 4 : 0);
            fr_clear(), dr_begin();
            md_draw(body, &vw, 0, 0, at, (const int32_t (*)[3])b, 16, 0);
            fr_finish(px);
            remember(px);
            if (!(pass & 1))
                memcpy(plain, px, sizeof px);
            else
                for (k = 0; k < FR_W * FR_H; k++)
                    if (fr_z[k]) {
                        n2 += pass == 3;
                        if (px[k] != plain[k])
                            *(pass == 1 ? &far : &nearby) += 1;
                    }
        }
        md_mipmap(0);
        if (!far)
            fail("mips, far off: the picture as it was");
        if (!n2 || nearby * 50 > n2)
            fail("mips, close: the picture not as it was");
    }

    /* at a slant (dr_img_aniso): the body laid nearly flat, far off, is drawn otherwise with four taps than with
       one; close, where a texel spans pixels, it is as it was */
    {
        static uint32_t one[FR_W * FR_H];
        struct view vw;
        int32_t b[3][3] = { { 16384, 0, 0 }, { 0, 2845, -16135 }, { 0, 16135, 2845 } };   /* turned 80 degrees about x */
        int far = 0, nearby = 0, n2 = 0;
        vw_set(&vw, 0, FX_M, 0, 0, 0);
        md_mipmap(4);
        for (int pass = 0; pass < 4; pass++) {   /* far with one tap, far with four, close with one, close with four */
            int32_t at = pass < 2 ? 12 * FX_M : 2 * FX_M;
            dr_img_aniso = pass & 1 ? 4 : 1;
            fr_clear(), dr_begin();
            md_draw(body, &vw, 0, 0, at, (const int32_t (*)[3])b, 16, 0);
            fr_finish(px);
            remember(px);
            if (!(pass & 1))
                memcpy(one, px, sizeof px);
            else
                for (k = 0; k < FR_W * FR_H; k++)
                    if (fr_z[k]) {
                        n2 += pass == 3;
                        if (px[k] != one[k])
                            *(pass == 1 ? &far : &nearby) += 1;
                    }
        }
        dr_img_aniso = 1;
        md_mipmap(0);
        if (!far)
            fail("at a slant, far off: four taps drew as one");
        if (!n2 || nearby * 50 > n2)
            fail("at a slant, close: the picture not as it was");
        printf("at a slant: %d pixels far off drawn otherwise, %d of %d close\n", far, nearby, n2);
    }

    /* light baked in (md_colour_light): the painted car darker, never brighter, its share of the sun scaled; the
       body, with no colours, as it was (none of it in the pictures' hash) */
    {
        static uint32_t was[2][FR_W * FR_H], wg[2][FR_W * FR_H];
        char *paths[4] = { argv[1], argv[2], argv[3], argv[5] };
        int32_t b[3][3] = { { -16384, 0, 0 }, { 0, 16384, 0 }, { 0, 0, -16384 } };
        int darker = 0, brighter = 0, cov = 0, less = 0, more = 0, moved = 0;
        struct view vw;
        vw_set(&vw, 0, FX_M, 0, 0, 0);
        n = make(paths);
        for (int pass = 0; pass < 2; pass++) {
            md_colour_light = pass;
            if (md_load(blob, n) || md_find("car") != 2)
                fail("the blob with the painted car did not load");
            for (int m = 0; m < 2; m++) {   /* the painted car, then the body */
                fr_clear(), dr_begin(), sh_on = 1;   /* as sh_begin sets it, after dr_begin */
                md_draw(m ? 0 : 2, &vw, 0, 0, 6 * FX_M, (const int32_t (*)[3])b, 16, 0);
                fr_finish(px);
                if (!m)
                    memcpy(wg[pass], fr_g, sizeof fr_g);
                if (!pass)
                    memcpy(was[m], px, sizeof px);
                else
                    for (k = 0; k < FR_W * FR_H; k++) {
                        if (m) {
                            moved += px[k] != was[1][k];
                            continue;
                        }
                        if (!fr_z[k])
                            continue;
                        int dk = 0, bk = 0;
                        for (int c = 0; c < 24; c += 8)
                            dk |= (px[k] >> c & 255) < (was[0][k] >> c & 255), bk |= (px[k] >> c & 255) > (was[0][k] >> c & 255);
                        cov++, darker += dk, brighter += bk;
                        less += wg[1][k] >> 24 < wg[0][k] >> 24, more += wg[1][k] >> 24 > wg[0][k] >> 24;
                    }
            }
        }
        sh_on = 0, md_colour_light = 0;
        if (!cov || darker * 2 < cov || brighter)
            fail("light baked in, the painted car not darker, or brighter somewhere");
        if (!less || more)
            fail("light baked in, the painted car's share of the sun not scaled");
        if (moved)
            fail("light baked in, the body, with no colours, changed");
        printf("light baked in: %d of %d pixels of the painted car darker\n", darker, cov);
    }

#if MD_POSED
    {   /* md_spin: a node turned about its own axes, to fx_sin's 0.002 */
        int16_t q[4] = { 0, 0, 0, 16384 };
        md_spin(q, 1, 16384);          /* a quarter turn about y */
        if (q[0] || q[1] < 11545 || q[1] > 11605 || q[2] || q[3] < 11545 || q[3] > 11605)
            fail("md_spin, a quarter turn about y");
        md_spin(q, 0, 16384);          /* then about its own x: half a turn each of x, y and w, and -z */
        for (k = 0; k < 4; k++)
            if ((k == 2 ? -q[k] : q[k]) < 8140 || (k == 2 ? -q[k] : q[k]) > 8220)
                fail("md_spin, about its own x after y");
        md_spin(q, 0, -16384), md_spin(q, 1, -16384), md_spin(q, 2, 16384);   /* each spin keeps 0.998 of its length */
        if (q[0] < -40 || q[0] > 40 || q[1] < -40 || q[1] > 40 || q[2] < 11400 || q[2] > 11605 || q[2] - q[3] < -10 || q[2] - q[3] > 10)
            fail("md_spin, turned back, then about z");
    }
    {   /* md_wear: of eyes_, mouth_ and ears_ faces, the two worn shown at full size; no other node hidden */
        static struct flm_trs pose[256];
        static uint8_t hide[256];
        int car = md_find("car"), fl = flm_find(&md[car].m, "wheel_fl"), lit = flm_find(&md[car].m, "lights_front");
        if (!a_face("eyes_open") || !a_face("mouth_") || !a_face("ears_back") || a_face("eyes") || a_face("head") || a_face("mouth"))
            fail("md_wear, a face's name");
        flm_rest(&md[car].m, pose);
        pose[fl].s[0] = pose[fl].s[1] = pose[fl].s[2] = 100;
        memset(hide, 7, sizeof hide);
        if (md_wear(car, pose, hide, "wheel_fl", "lights_front") != 2 || pose[fl].s[1] != 65536 || pose[lit].s[2] != 65536)
            fail("md_wear, the two named not found and at full size");
        for (k = 0; k < md[car].m.nodes; k++)
            if (hide[k])
                fail("md_wear, a node that is no face hidden");
        if (md_wear(car, pose, hide, 0, "eyes_open") || md_wear(-1, pose, hide, "eyes_open", 0))
            fail("md_wear, found what is not there");
    }
#endif
    fails += changed(MD_POSED ? 0x354cd938u : 0xd1132fd0u);
    if (fails)
        printf("model: %d failed, hash %08x\n", fails, pictures);
    else
        printf("model: all held, hash %08x\n", pictures);
    return fails != 0;
}
