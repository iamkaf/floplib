/* list.c: the frame kept as a list (render/list.h) is the picture. Frames
   of random polygons, walls and floors near and far, through every edge of
   the view and behind the eye, plain, glowing, fogged, with images that
   repeat, cut out and have mips, seen at a slant with up to four taps, a
   faces' word on each, the sun's share in some, and patches and
   shadows lying on them, are drawn; then listed; then the list is
   drawn back through dr_poly, its corners as they are in it. The picture
   drawn back is the one drawn, to the pixel. A listed frame leaves the
   game's pixels clear, gives the sky as the finish has it, and says what
   it lacks. Built without RD_LIST it draws the same frames and prints the
   same digest: tests/list holds the two to each other. */

#include <stdio.h>
#include <string.h>
#include "render/draw.h"
#include "render/frame.h"
#include "render/list.h"
#include "picture.h"
#include "render/place.h"

struct rd_place pl;
const struct rd_place *place = &pl;
int sh_on = 1;
void sh_dir(int32_t d[3]) { d[0] = 0, d[1] = 16384, d[2] = 0; }
void sh_dark(uint32_t *g)                /* shadow.c's rule, the levels of a ramp aside */
{
    const uint32_t of = *g >> 24, l = *g >> 8 & 255;
    if (of && of < 254)
        *g = (*g & 0xff00ffu) | (l > of ? l - of : 0) << 8;
}

#define FRAMES 60
#define POLYS  400
#define GLOWS  3                       /* this ramp glows */
static uint32_t drawn[FR_W * FR_H], faces[FR_W * FR_H];
static struct view vw;
static uint32_t seed;

static uint32_t rnd(uint32_t n)
{
    return fx_hash(seed++, 77) % n;
}

static int32_t span(int32_t n)         /* -n .. n */
{
    return (int32_t)rnd(2 * (uint32_t)n + 1) - n;
}

/* ---- the images: 64 x 64 with mips, 16 x 16 cut out, 8 x 32 plain ---- */
static uint8_t texel[3][64 * 64];
static uint32_t tones[3][256], small[64 * 64];
static struct dr_img img[3] = {
    { .px = texel[0], .pal = tones[0], .wlog = 6, .hlog = 6, .mips = 4, .mip = small },
    { .px = texel[1], .pal = tones[1], .wlog = 4, .hlog = 4, .cutoff = 128 },
    { .px = texel[2], .pal = tones[2], .wlog = 3, .hlog = 5 },
};

static void images(void)
{
    for (int k = 0; k < 3; k++)
        for (uint32_t i = 0; i < 64 * 64; i++)
            texel[k][i] = (uint8_t)fx_hash(i, (uint32_t)k);
    for (int k = 0; k < 3; k++)
        for (uint32_t i = 0; i < 256; i++)
            tones[k][i] = (fx_hash(i, 9 + (uint32_t)k) & 0xffffff) | (k == 1 && i % 3 == 0 ? 0 : 0xff000000u);
    for (uint32_t i = 0; i < 64 * 64; i++)
        small[i] = fx_hash(i, 20) | 0xff000000u;
}

static void poly(void)
{
    struct dv d[4];
    int n = 3 + (int)rnd(2), ramp = 1 + (int)rnd(6), kind = (int)rnd(8);
    int32_t x = span(6 * FX_M), y = span(4 * FX_M), z = (int32_t)rnd(16 * FX_M) - FX_M, size = FX_M / 4 + (int32_t)rnd(4 * FX_M);
    int32_t e[2][3] = { { span(size), span(size), span(size) }, { span(size), span(size), span(size) } };
    int32_t us = (int32_t)rnd(8 * 65536), u0 = span(1 << 24), v0 = span(1 << 24);

    for (int i = 0; i < n; i++) {
        int p = i == 1 || i == 2, q = i >= 2;
        d[i].c = vw_cam(&vw, x + p * e[0][0] + q * e[1][0], y + p * e[0][1] + q * e[1][1], z + p * e[0][2] + q * e[1][2]);
        d[i].l = (int32_t)rnd(300) - 20;
        d[i].f = (int32_t)rnd(200);
        d[i].u = u0 + p * us, d[i].v = v0 + q * us;
    }
    if (kind < 4) {
        dr_img = img + kind % 3;
        dr_img_lod = kind == 3 ? 1 : 15;
        dr_img_aniso = 1 + (int)rnd(4);
        dr_nrm = rnd(1 << 30) + 1;
    }
    dr_s = kind & 1 ? (int32_t)rnd(160) : -1;
    dr_poly(d, n, ramp, (int)rnd(2) | DR_FLAT | (kind == 7 ? DR_FOG : 0) | (kind == 6 ? DR_OWN : 0));
    dr_img = 0;
    dr_img_lod = 15, dr_img_aniso = 1;
    dr_s = -1;
    if (kind == 5 || kind == 2) {      /* a patch on it, or a shadow, from corner to middle */
        for (int i = 1; i < n; i++)
            d[i].c.r = (d[i].c.r + d[0].c.r) / 2, d[i].c.u = (d[i].c.u + d[0].c.u) / 2, d[i].c.a = (d[i].c.a + d[0].c.a) / 2;
        dr_lay = kind == 5, dr_decal = kind == 5 ? 0 : 5;
        dr_poly(d, n, ramp % 6 + 1, DR_FLAT);
        dr_lay = dr_decal = 0;
    }
}

static void sky(void)
{
    for (int i = 0; i < FR_W * FR_H; i++) {
        uint32_t l = (uint32_t)(i / FR_W) * 200 / FR_H + 20;
        fr_g[i] = fr_z[i] ? (fr_g[i] & 0xff0fff0fu) | RP_SKY << 4 : FR_WORD(RP_SKY, l, GLOWS, 90) | 200u << 24;
        fr_g[i] = fr_z[i] ? (fr_g[i] & 0x00ffffffu) | l << 24 : fr_g[i];
    }
}

static void frame(int f, uint32_t *to)
{
    seed = (uint32_t)f * 100000;
    vw_set(&vw, 0, 0, -2 * FX_M, (uint32_t)span(4000), span(3000));
    fr_clear();
    dr_begin();
    memset(faces, 0, sizeof faces);
    for (int i = 0; i < POLYS; i++)
        poly();
    sky();
    fr_finish(to);
}

#if RD_LIST
static uint32_t listed[FR_W * FR_H], back[FR_W * FR_H], was[FR_W * FR_H];

/* The list through dr_poly again: its light and its fog are worked out, so
   DR_OWN and no lamp; a glow's fog, halved in it, is doubled for dr_poly
   to halve. */
static void draw_back(void)
{
    const struct fr_list *l = &fr_list;

    fr_clear();
    dr_begin();
    for (uint32_t i = 0, c = 0, shade = 0; i < l->ntri; i += 3) {
        struct dv d[3];
        struct dr_img m;
        const struct fr_lv *o = l->v + l->tri[i];
        int ramp = (int)(o->w & 15);
        for (; c < l->ncut && l->cut[c].at <= i; c++)
            dr_lay = l->cut[c].kind == FR_CUT_LAY, shade = l->cut[c].kind == FR_CUT_SHADE;
        for (int k = 0; k < 3; k++) {
            o = l->v + l->tri[i + (uint32_t)k];
            d[k] = (struct dv){ .c = { o->r, o->u, o->a }, .l = (int32_t)(o->w >> 8 & 255),
                                .f = (int32_t)(o->w >> 16 & 255) << (ramp == GLOWS), .u = o->s, .v = o->t };
        }
        if (!dr_lay && o->im & 0xffff) {
            const struct fr_limg *p = l->img + (o->im & 0xffff) - 1;
            m = (struct dr_img){ p->px, p->pal, p->wlog, p->hlog, p->cutoff, p->mips, p->mip, p->changed };
            dr_img = &m;
            dr_img_lod = (int)(o->im >> 16 & 15), dr_img_aniso = o->taps, dr_nrm = o->face;
        }
        dr_decal = shade ? ramp : 0;   /* its ramp's bits say how near */
        dr_s = (int32_t)(o->w >> 24);
        dr_poly_any(d, 3, ramp, DR_OWN | DR_FLAT, 0);
        dr_decal = 0, dr_s = -1;
        dr_img = 0;
        dr_img_lod = 15, dr_img_aniso = 1;
    }
    dr_lay = 0;
    sky();
    fr_finish(back);
}
#endif

int main(void)
{
    int fails = 0;
    uint32_t tris = 0, imgs = 0;

    images();
    dr_nbuf = faces;
    vw_set(&vw, 0, 0, 0, 0, 0);
    pl.glow = 1u << GLOWS;
    pl.far = 20 * FX_M;
    for (int r = 0; r < 16; r++) {
        pl.look.ramp[r].n = 8;
        for (int i = 0; i < 8; i++)
            pl.look.ramp[r].e[i] = (uint8_t)((r + i) & 15);
    }
    for (uint32_t i = 0; i < 16; i++)
        pl.look.pal[i] = fx_hash(i, 5) & 0xffffff;
    fr_look(&pl.look);
    fr_img_dark(40);
    for (int f = 0; f < FRAMES; f++) {
        frame(f, drawn);
        remember(drawn);
#if RD_LIST
        int off = 0, clear = 0, skies = 0, fogs = 0, others = 0;
        memcpy(was, faces, sizeof was);
        fr_list_arm(1);
        frame(f, listed);
        fr_list_arm(0);
        if (!fr_list.listed || fr_list.lacks || !fr_list.ntri) {
            printf("FAIL frame %d: listed %d, lacks %x, %u corners\n", f, fr_list.listed, fr_list.lacks, fr_list.ntri);
            return 1;
        }
        tris += fr_list.ntri / 3, imgs += fr_list.nimg;
        const uint32_t *under = fr_list.sky;
        memset(faces, 0, sizeof faces);
        draw_back();
        for (int i = 0; i < FR_W * FR_H; i++) {
            off += back[i] != drawn[i];
            others += faces[i] != was[i];
            clear += listed[i] != FR_CLEAR;
            skies += !fr_z[i] && (under[i] & 0xffffff) != drawn[i];
            fogs += fr_g[i] >> (fr_z[i] ? 24 : 8) << 24 != (under[i] & 0xff000000u);
        }
        if (off || others || clear || skies || fogs || fr_list.listed) {
            printf("FAIL frame %d: %d pixels drawn back are not the picture's, %d have another face's word, %d of the sky's are not, %d of its fog's, %d not left clear\n", f, off, others, skies, fogs, clear);
            fails++;
        }
#endif
    }
#if RD_LIST
    /* what a list does not hold is said, and so is a list past its room */
    fr_list_arm(1);
    seed = 1;
    fr_clear();
    dr_begin();
    dr_soft = 12;
    while (!fr_list.lacks)
        poly();
    dr_soft = 0;
    if (fr_list.lacks != FR_LACKS_LAID)
        printf("FAIL a soft edge: lacks %x\n", fr_list.lacks), fails++;
    fr_list.lacks = 0;
    while (!fr_list.lacks)
        poly();
    if (fr_list.lacks != FR_LACKS_ROOM || fr_list.nv > FR_LIST_VERTS)
        printf("FAIL a full list: lacks %x, %u corners\n", fr_list.lacks, fr_list.nv), fails++;
    fr_finish(listed);
    fr_list_arm(0);
    fprintf(stderr, "list: %d frames listed and drawn back, %u triangles, %u images\n", FRAMES, tris, imgs);
#endif
    (void)tris, (void)imgs;
    printf("%08x\n", pictures);
    return fails != 0;
}
