/* decal.c: the shadows parts lay themselves (render/shadow.h's sh_decal and
   sh_decal_now), laid while an image is on for the faces (draw.h's
   dr_img), as a game may leave it: they shade the floor exactly as with
   none, they shade it at all, and the image is on after. On a floor of a
   plain ramp, and on one that is an image itself.

   tests/cast builds it by gcc and by clang, with RD_CLEAN and without, and
   runs each. It prints what fails, and "decal: all held". */
#include <stdio.h>
#include <string.h>
#include "render-game.h"
#include "render/draw.h"
#include "render/frame.h"
#include "render/shadow.h"
#include "casters.h"

#define M(x) ((int32_t)((x) * FX_M))

static struct rd_place pl;
const struct rd_place *place = &pl;
int32_t wd_height(int32_t x, int32_t z) { (void)x, (void)z; return 0; }
int nsolid;
void cast_solid(int i, sh_solid_fn *out) { (void)i, (void)out; }

static const uint8_t tex[1] = { 0 };
static const uint32_t pal[1] = { 0xff808080u };
static const struct dr_img img = { .px = tex, .pal = pal };
static struct view vw;
struct seen { int32_t z[FR_W * FR_H], iz[FR_W * FR_H]; uint32_t g[FR_W * FR_H], ic[FR_W * FR_H]; };
static struct seen bare, plain, with;

static void look(struct seen *to, int now, const struct dr_img *under, const struct dr_img *left)
{
    static const int32_t ground[4][3] = { { M(-6), 0, M(20) }, { M(6), 0, M(20) }, { M(6), 0, M(1) }, { M(-6), 0, M(1) } };
    static const int32_t mark[4][3] = { { M(-1), 0, M(6) }, { M(1), 0, M(6) }, { M(1), 0, M(4) }, { M(-1), 0, M(4) } };
    struct dv d[4];

    fr_look(&pl.look);
    fr_clear();
    dr_begin();
    sh_begin();
    for (int i = 0; i < 4; i++)
        d[i] = (struct dv){ .c = vw_cam(&vw, ground[i][0], ground[i][1], ground[i][2]), .l = 230 };
    dr_img = under;
    dr_poly(d, 4, RP_STONE, DR_FLAT);
    dr_img = left;
    if (now >= 0)
        (void)(now ? sh_decal_now(&vw, mark, 4) : sh_decal(mark, 4));
    sh_light(&vw);
    if (dr_img != left)
        printf("FAIL the image that was on is not after\n");
    dr_img = 0;
    memcpy(to->z, fr_z, sizeof fr_z), memcpy(to->g, fr_g, sizeof fr_g);
    for (int i = 0; i < FR_W * FR_H; i++) {   /* an image's are only where it is what is seen */
        const int on = fr_z[i] && fr_iz[i] == fr_z[i];
        to->iz[i] = on, to->ic[i] = on ? fr_ic[i] : 0;
    }
}

int main(void)
{
    int fails = 0;

    pl.far = M(60), pl.haze = M(40), pl.sun_up = 7000;
    for (int r = 0; r < 16; r++)
        pl.look.ramp[r].n = 2, pl.look.ramp[r].e[1] = (uint8_t)r;
    vw_set(&vw, 0, M(1.6), 0, 0, -900);
    sh_make();
    for (int floor = 0; floor < 2; floor++)
        for (int now = 0; now < 2; now++) {
            const struct dr_img *under = floor ? &img : 0;
            int shaded = 0;
            look(&bare, -1, under, 0);
            look(&plain, now, under, 0);
            look(&with, now, under, &img);
            for (int i = 0; i < FR_W * FR_H; i++)
                shaded += plain.g[i] != bare.g[i];
            if (shaded < 1000 || memcmp(plain.z, bare.z, sizeof bare.z) || memcmp(plain.ic, bare.ic, sizeof bare.ic))
                fails++, printf("FAIL %s on %s: %d pixels shaded, and only shaded\n", now ? "sh_decal_now" : "sh_decal", floor ? "an image" : "a ramp", shaded);
            if (memcmp(&with, &plain, sizeof with))
                fails++, printf("FAIL %s on %s: laid otherwise while an image is on\n", now ? "sh_decal_now" : "sh_decal", floor ? "an image" : "a ramp");
        }
    if (!fails)
        printf("decal: all held\n");
    return fails != 0;
}
