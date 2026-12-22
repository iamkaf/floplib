/* model.c: models, read and drawn (model.h). */

#include "model.h"
#include "draw.h"
#include "cast.h"
#include "shadow.h"
#include "list.h"

#ifndef MD_VERTS
#define MD_VERTS  16384
#endif
#ifndef MD_TRIS
#define MD_TRIS   16384
#endif
#ifndef MD_IMAGES
#define MD_IMAGES 256                  /* materials, every model's */
#endif
#ifndef MD_TEX
#define MD_TEX    8                    /* textures, each once */
#endif
#ifndef MD_TEXELS
#define MD_TEXELS (256 * 256)          /* the largest texture */
#endif
#ifndef MD_PIXELS
#define MD_PIXELS (4 * 128 * 128)      /* every texture's texels, a byte each */
#endif
#ifndef MD_PIECES
#define MD_PIECES 2048
#endif
#ifndef MD_NODES
#define MD_NODES  256                  /* nodes, one model's */
#endif
#ifndef MD_POSED_NODES
#define MD_POSED_NODES 1024
#endif
#ifndef MD_POSED_JOINTS
#define MD_POSED_JOINTS 1024           /* every model's skins' joints */
#endif
#ifndef MD_UNPACKED
#define MD_UNPACKED (1 << 20)          /* bytes: every version 3 and 4 model unpacked, and the largest's work (md_load) */
#endif
#ifndef MD_MIP_TEXELS
#define MD_MIP_TEXELS (1 << 18)        /* every image's mips (md_mipmap), a word a texel */
#endif
#ifndef MD_SETS
#define MD_SETS 16                     /* sets of colours (md_recolour) */
#endif
#ifndef MD_SET_IMAGES
#define MD_SET_IMAGES 256              /* images recoloured, every set's */
#endif
#ifndef MD_SET_COLOURS
#define MD_SET_COLOURS 8192            /* and their colours, every one's */
#endif
_Static_assert(MD_IMAGES + MD_SET_IMAGES <= 65536, "an image is named by a u16");

struct md_model md[MD_MODELS];
int md_n;
const char *md_paint_name;
int md_paint;
const uint32_t *md_glow_rgb;
int md_glow_n;
int md_glow_emissive;
int md_far, md_cast_sun, md_near_first;
int md_normals;
int md_colour_light;
#if RD_TINT
uint32_t md_fill;
static uint8_t bounce[MD_VERTS][3];
static uint8_t mocc[MD_VERTS];         /* MD_BOUNCE: its colour's alpha, the occlusion, 255 none */
#endif
int md_level = 256;
static int posed_held;                 /* wp holds the pose kept (pose_kept(), below) */
static int glow_ramp = -1;             /* md_light's */

static int32_t mv[MD_VERTS][3];        /* Q12 m, the renderer's frame */
static int8_t mn[MD_VERTS][3];         /* its normal, Q7; 0s if none */
static int32_t muv[MD_VERTS][2];       /* where on its image, Q16 */
static uint8_t mlit[MD_VERTS];         /* md_colour_light: its colour's grey, what its light is scaled by, 255 none */
static int nv;
static struct tri {
    uint16_t v[3];
    int16_t n[3];                      /* its outward normal, Q14 */
    uint16_t img;                      /* its material's image */
    uint8_t two;                       /* drawn from both sides */
    uint8_t glow;                      /* it gives light (md_glow_rgb, FLM_UNLIT, md_glow_emissive) */
    uint8_t lod;                       /* the deepest mip its patch of the image keeps to (md_mipmap) */
    uint8_t skin;                      /* on a skin: 1, or 3 if its normal is against its corners' winding (face_normal) */
} mt[MD_TRIS];
static int nt;

/* the images: each material's palette over its texture's texels; then,
   from img + MD_IMAGES, the sets' images (md_recolour), each a copy of
   one of them in colours of its own */
static struct dr_img img[MD_IMAGES + MD_SET_IMAGES];
static uint32_t img_pal[MD_IMAGES][256];
static uint32_t img_own[MD_IMAGES][256];   /* the colours as loaded, before md_light's */
static uint16_t img_n[MD_IMAGES + MD_SET_IMAGES];   /* how many */
static uint8_t img_paint[MD_IMAGES];   /* the paint's material: its u moves by md_paint */
static uint8_t img_glow[MD_IMAGES];    /* its material gives light, every colour of it (md_glow_emissive) */
static const char *img_name[MD_IMAGES];    /* its material's name (md_recolour), or 0 */
static int16_t img_tex[MD_IMAGES];     /* its texture (txs), or -1 */
static uint8_t img_base[MD_IMAGES][4]; /* its material's colour (glTF's base colour), sRGB and alpha */
static int nimg;
static uint32_t light_rgb = 0xffffff;  /* md_light's */
/* the sets (md_recolour): each image's in each set, img's index; the
   images of the sets, nset_img of them, each of image set_src's; their
   colours, set_own as made and set_pal as drawn, nset_col words of each */
int md_colours;
static uint16_t set_map[MD_SETS][MD_IMAGES];
static uint16_t set_src[MD_SET_IMAGES];
static uint32_t set_own[MD_SET_COLOURS], set_pal[MD_SET_COLOURS];
static int nset, nset_img, nset_col;
/* the textures, each once, as palette indices, and their colours */
static struct texture { char name[32]; int w, h, n; uint32_t pal[256]; const uint8_t *px; } txs[MD_TEX];
static uint8_t tex_px[MD_PIXELS];
static int ntex, npx;
static struct flm shared;              /* the textures' file the models share */
static int32_t piece[MD_PIECES][2][3];
int32_t (*md_piece)[2][3] = piece;
static int npiece;
#if MD_POSED
static uint16_t vnode[MD_VERTS], tnode[MD_TRIS];   /* the node each vertex and triangle is on */
static int32_t unrest[MD_POSED_NODES][12];         /* each node's rest matrix, inverted (Q16, glTF's frame) */
static int nunrest;
/* A vertex on a skin (vnode SKINNED): where its mesh has it, and its
   normal, the renderer's frame (Q12 m, Q7); its joints, of its model's
   (md_model.j0 on), and their weights, summing to 255. */
#define SKINNED 0xffff
static int32_t skp[MD_VERTS][3];
static int8_t skn[MD_VERTS][3];
static uint8_t skj[MD_VERTS][4], skw[MD_VERTS][4];
static uint16_t jnode[MD_POSED_JOINTS];            /* each joint's node, of its model */
static int32_t jbind[MD_POSED_JOINTS][12];         /* and its inverse bind matrix (Q16, glTF's frame) */
static int njoint;

#endif

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static void copy(char *to, const char *from, int room)
{
    int c = 0;

    while (from[c] && c < room - 1)
        to[c] = from[c], c++;
    to[c] = 0;
}

int md_find(const char *name)
{
    int k;

    for (k = 0; k < md_n; k++)
        if (same(md[k].name, name))
            return k;
    return -1;
}

int md_socket(int k, const char *name, struct flm_trs *trs)
{
    int i;
    struct flm_node n;

    if (k < 0 || k >= md_n || (i = flm_find(&md[k].m, name)) == FLM_NONE)
        return -1;
    flm_node(&md[k].m, i, &n);
    *trs = n.rest;
    return 0;
}

static int lg2(int v)
{
    int k = 0;

    while ((1 << k) < v)
        k++;
    return (1 << k) == v ? k : -1;
}

/* Texture t of model m, each texture once: its texels as indices into
   its colours, the nearest where it has more than 256. -1 if it will not do. */
static int texture(const struct flm *m, int t)
{
    static uint32_t rgba[MD_TEXELS];
    struct flm_texture tx;
    struct texture *o;
    uint8_t *px;
    int k, c;

    flm_texture(m, t, &tx);
    for (k = 0; k < ntex; k++)
        if (same(txs[k].name, tx.name) && txs[k].w == tx.w && txs[k].h == tx.h)
            return k;
    if (ntex == MD_TEX || lg2(tx.w) < 0 || lg2(tx.h) < 0 || tx.w * tx.h > MD_TEXELS || npx + tx.w * tx.h > MD_PIXELS)
        return -1;
    o = txs + ntex;
    copy(o->name, tx.name, sizeof o->name);
    o->w = tx.w, o->h = tx.h, o->n = 0;
    px = tex_px + npx;
    flm_pixels(m, t, rgba);
    for (k = 0; k < tx.w * tx.h; k++) {
        for (c = 0; c < o->n && o->pal[c] != rgba[k]; c++)
            ;
        if (c == o->n) {
            if (o->n < 256)
                o->pal[o->n++] = rgba[k];
            else {                     /* full: the nearest it has */
                i64 best = (i64)1 << 62;
                int j;
                for (j = 0, c = 0; j < 256; j++) {
                    i64 d = 0;
                    int s;
                    for (s = 0; s < 32; s += 8) {
                        i64 e = (i64)(rgba[k] >> s & 255) - (o->pal[j] >> s & 255);
                        d += e * e;
                    }
                    if (d < best)
                        best = d, c = j;
                }
            }
        }
        px[k] = (uint8_t)c;
    }
    o->px = px;
    npx += tx.w * tx.h;
    return ntex++;
}

/* A texel's colour p (0xAARRGGBB) times a material's, base (sRGB and alpha). */
static uint32_t times(uint32_t p, const uint8_t *base, int opaque)
{
    uint32_t r = (p >> 16 & 255) * base[0] / 255, g = (p >> 8 & 255) * base[1] / 255;
    uint32_t b = (p & 255) * base[2] / 255, a = (p >> 24) * base[3] / 255;

    /* Opaque materials ignore alpha, including when colours are
       averaged for mips or compared to share them with another image. */
    if (opaque)
        a = 255;
    return a << 24 | r << 16 | g << 8 | b;
}

/* Material i of model m as an image: its texture's colours times its own, or one texel of it. */
static int image(const struct flm *m, int i)
{
    static uint8_t one = 0;
    struct flm_material ma;
    struct dr_img *o;
    uint32_t *pal;
    int t = -1, c, n;

    if (nimg == MD_IMAGES)
        return -1;
    flm_material(m, i, &ma);
    if (ma.texture != FLM_NONE && (t = texture(m, ma.texture)) < 0)
        return -1;
    o = img + nimg, pal = img_pal[nimg];
    n = t < 0 ? 1 : txs[t].n;
    for (c = 0; c < n; c++)
        pal[c] = times(t < 0 ? 0xffffffffu : txs[t].pal[c], ma.base, ma.alpha == FLM_OPAQUE);
    img_name[nimg] = ma.name, img_tex[nimg] = (int16_t)t;
    for (c = 0; c < 4; c++)
        img_base[nimg][c] = ma.base[c];
    for (c = 0; c < n; c++)
        img_own[nimg][c] = pal[c];
    img_n[nimg] = (uint16_t)n;
    o->px = t < 0 ? &one : txs[t].px;
    o->pal = pal;
    o->mips = 0, o->mip = 0;
    o->wlog = (uint8_t)(t < 0 ? 0 : lg2(txs[t].w));
    o->hlog = (uint8_t)(t < 0 ? 0 : lg2(txs[t].h));
    o->cutoff = ma.alpha == FLM_OPAQUE ? 0 : ma.alpha == FLM_MASK ? (ma.cutoff ? ma.cutoff : 1) : 128;
    dr_img_changed(o);
    img_paint[nimg] = md_paint_name && ma.name && same(ma.name, md_paint_name);
    img_glow[nimg] = (uint8_t)(md_glow_emissive && (ma.emissive[0] | ma.emissive[1] | ma.emissive[2]));
    return nimg++;
}

/* Its pieces: the triangles that share a corner (where they stand, not by
   number: a box's faces are apart in the mesh) are one, and each piece's box
   is kept. A kit of boxes and posts casts as its boxes and posts. */
static int up(uint16_t *set, int a)
{
    while (set[a] != a)
        a = set[a] = set[set[a]];
    return a;
}

static int pieces(struct md_model *o)
{
    static uint16_t set[MD_VERTS], to[MD_VERTS];
    int i, j, k;

    o->c0 = npiece, o->nc = 0;
    for (i = 0; i < o->nv; i++)
        set[i] = (uint16_t)i;
    for (i = 0; i < o->nv; i++)        /* the same place, the same piece */
        for (j = 0; j < i; j++) {
            const int32_t *a = mv[o->v0 + i], *b = mv[o->v0 + j];
            if (a[0] == b[0] && a[1] == b[1] && a[2] == b[2]) {
                set[up(set, i)] = (uint16_t)up(set, j);
                break;
            }
        }
    for (i = 0; i < o->nt; i++) {
        const struct tri *q = mt + o->t0 + i;
        set[up(set, q->v[1])] = (uint16_t)up(set, q->v[0]);
        set[up(set, q->v[2])] = (uint16_t)up(set, q->v[0]);
    }
    for (i = 0; i < o->nv; i++)
        to[i] = 0xffff;
    for (i = 0; i < o->nt; i++)
        for (j = 0; j < 3; j++) {
            int r = up(set, mt[o->t0 + i].v[j]);
            const int32_t *p = mv[o->v0 + mt[o->t0 + i].v[j]];
            if (to[r] == 0xffff) {
                if (npiece == MD_PIECES)
                    return 1;
                to[r] = (uint16_t)o->nc++;
                for (k = 0; k < 3; k++)
                    piece[npiece][0][k] = piece[npiece][1][k] = p[k];
                npiece++;
            }
            for (k = 0; k < 3; k++) {
                int32_t *lo = piece[o->c0 + to[r]][0], *hi = piece[o->c0 + to[r]][1];
                lo[k] = p[k] < lo[k] ? p[k] : lo[k];
                hi[k] = p[k] > hi[k] ? p[k] : hi[k];
            }
        }
    return 0;
}

static int glow_colour(uint32_t c)
{
    int k;

    for (k = 0; k < md_glow_n; k++)
        if ((md_glow_rgb[k] & 0xffffff) == (c & 0xffffff))
            return 1;
    return 0;
}

/* 1 if image i's texel at the middle of vertices a, b, c is a colour that gives light. */
static int glows(int i, int a, int b, int c)
{
    const struct dr_img *o = img + i;
    uint32_t u = (uint32_t)((muv[a][0] + muv[b][0] + muv[c][0]) / 3), v = (uint32_t)((muv[a][1] + muv[b][1] + muv[c][1]) / 3);
    uint32_t w = 1u << o->wlog, h = 1u << o->hlog;

    if (!md_glow_n)
        return 0;
    return glow_colour(o->pal[o->px[((v * h) >> 16 & (h - 1)) * w + ((u * w) >> 16 & (w - 1))]]);
}

/* Image i's colours, as made (own) and as drawn (pal); and the image of
   the models' it was made from, whose colours say which give light. */
static const uint32_t *own_of(int i)
{
    return i < MD_IMAGES ? img_own[i] : set_own + (img[i].pal - set_pal);
}

static int src_of(int i)
{
    return i < MD_IMAGES ? i : set_src[i - MD_IMAGES];
}

/* image i's colours as drawn: as made, times the place's light, but for those that give light, and those a set
   has changed to one that does */
static void relight(int i)
{
    uint32_t r = light_rgb >> 16 & 255, g = light_rgb >> 8 & 255, b = light_rgb & 255, *pal = (uint32_t *)img[i].pal;
    const uint32_t *own = own_of(i), *was = own_of(src_of(i));
    int moved = 0;

    for (int c = 0; c < img_n[i]; c++) {
        uint32_t p = own[c];
        p = img_glow[src_of(i)] || glow_colour(was[c]) || (p != was[c] && glow_colour(p)) ? p
            : (p & 0xff000000u) | ((p >> 16 & 255) * r / 255) << 16 | ((p >> 8 & 255) * g / 255) << 8 | (p & 255) * b / 255;
        moved |= pal[c] != p;
        pal[c] = p;
    }
    if (moved)
        dr_img_changed(img + i);
}

void md_light(uint32_t rgb, int ramp)
{
    glow_ramp = ramp;
    light_rgb = rgb & 0xffffff;
    for (int i = 0; i < nimg; i++)
        relight(i);
    for (int j = 0; j < nset_img; j++)
        relight(MD_IMAGES + j);
}

/* Each image's mips (draw.h's dr_img), from its colours as they are now:
   a texel of a level the mean of the four under it, each colour by its
   alpha, so a cutout's clear texels lend it none of theirs. Images with
   the same texels and colours share theirs. */
static uint32_t mip_px[MD_MIP_TEXELS];
static int mip_levels, mip_used, mip_models;   /* md_mipmap's levels, the words used, and the models' images' share */

static uint32_t mean4(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    uint32_t q[4] = { a, b, c, d }, al = 0, r = 0, g = 0, bl = 0;

    for (int i = 0; i < 4; i++) {
        uint32_t w = q[i] >> 24;
        al += w, r += (q[i] >> 16 & 255) * w, g += (q[i] >> 8 & 255) * w, bl += (q[i] & 255) * w;
    }
    if (!al)
        return 0;
    return (al + 2) / 4 << 24 | (r + al / 2) / al << 16 | (g + al / 2) / al << 8 | (bl + al / 2) / al;
}

/* the k-th image, the models' first and then the sets' */
static int nth_img(int k)
{
    return k < nimg ? k : MD_IMAGES + (k - nimg);
}

/* the k-th image's mips, md_mipmap's levels, after those before it */
static void mip_one(int k)
{
    int i = nth_img(k);
    struct dr_img *o = img + i;
    int L = mip_levels, w = 1 << o->wlog, h = 1 << o->hlog, need = 0, j, e;

    o->mips = 0, o->mip = 0;
    dr_img_changed(o);
    L = L > o->wlog ? o->wlog : L;
    L = L > o->hlog ? o->hlog : L;
    if (L <= 0)
        return;
    for (e = 0; e < k; e++) {          /* the same texels and colours: its mips */
        int c;
        j = nth_img(e);
        if (img[j].px != o->px || img[j].wlog != o->wlog || img[j].hlog != o->hlog || img_n[j] != img_n[i] || !img[j].mips)
            continue;
        for (c = 0; c < img_n[i] && img[j].pal[c] == o->pal[c]; c++)
            ;
        if (c == img_n[i])
            break;
    }
    if (e < k) {
        o->mip = img[j].mip, o->mips = (uint8_t)(img[j].mips < L ? img[j].mips : L);
        return;
    }
    for (j = 1; j <= L; j++)
        need += (w >> j) * (h >> j);
    if (mip_used + need > MD_MIP_TEXELS)
        return;
    {
        uint32_t *at = mip_px + mip_used, *up = 0;
        for (j = 1; j <= L; j++) {
            int lw = w >> j, lh = h >> j;
            for (int y = 0; y < lh; y++)
                for (int x = 0; x < lw; x++) {
                    uint32_t t[4];
                    for (int q = 0; q < 4; q++) {
                        int xx = 2 * x + (q & 1), yy = 2 * y + (q >> 1);
                        t[q] = j == 1 ? o->pal[o->px[yy * w + xx]] : up[yy * (lw * 2) + xx];
                    }
                    at[y * lw + x] = mean4(t[0], t[1], t[2], t[3]);
                }
            up = at;
            at += lw * lh;
        }
    }
    o->mip = mip_px + mip_used, o->mips = (uint8_t)L;
    mip_used += need;
}

void md_mipmap(int levels)
{
    int k;

    mip_levels = levels, mip_used = 0;
    for (k = 0; k < nimg; k++)
        mip_one(k);
    mip_models = mip_used;
    for (; k < nimg + nset_img; k++)
        mip_one(k);
}

/* ---------------------------------------------------------------- sets of colours (md_recolour) */

void md_recolour_clear(void)
{
    nset = nset_img = nset_col = 0;
    mip_used = mip_models;
}

int md_recolour(const struct md_tint *t, int n)
{
    int was_img = nset_img, was_col = nset_col, i, k, c;
    uint16_t *map;

    if (nset == MD_SETS || n < 0)
        return 0;
    map = set_map[nset];
    for (i = 0; i < nimg; i++) {
        uint32_t want[256];
        uint8_t base[4] = { img_base[i][0], img_base[i][1], img_base[i][2], img_base[i][3] };
        int tx = img_tex[i], j, differ = 0;
        map[i] = (uint16_t)i;
        int whole = -1;
        for (k = 0; k < n; k++)        /* the material's own colour: the last entry that names it */
            if (t[k].from == MD_WHOLE && (!t[k].name || (img_name[i] && same(img_name[i], t[k].name))))
                whole = k;
        for (k = 0; k < n && whole < 0 && tx < 0; k++)   /* a flat one: else the first swap of its colour */
            if (t[k].from == ((uint32_t)base[0] << 16 | (uint32_t)base[1] << 8 | base[2])
                && (!t[k].name || (img_name[i] && same(img_name[i], t[k].name))))
                whole = k;
        if (whole >= 0)
            base[0] = (uint8_t)(t[whole].to >> 16), base[1] = (uint8_t)(t[whole].to >> 8), base[2] = (uint8_t)t[whole].to;
        for (c = 0; c < img_n[i]; c++) {
            uint32_t p = tx < 0 ? 0xffffffffu : txs[tx].pal[c];
            for (k = 0; k < n && tx >= 0; k++)   /* a colour of its texture's: the first entry that names it */
                if (t[k].from != MD_WHOLE && (t[k].from & 0xffffff) == (p & 0xffffff)
                    && (!t[k].name || (img_name[i] && same(img_name[i], t[k].name)))) {
                    p = (p & 0xff000000u) | (t[k].to & 0xffffff);
                    break;
                }
            want[c] = times(p, base, img[i].cutoff == 0);
            differ |= want[c] != img_own[i][c];
        }
        if (!differ)
            continue;                  /* as it is: drawn with its own image */
        if (nset_img == MD_SET_IMAGES || nset_col + img_n[i] > MD_SET_COLOURS) {
            nset_img = was_img, nset_col = was_col;   /* no room: nothing of it kept */
            return 0;
        }
        j = MD_IMAGES + nset_img;
        img[j] = img[i];
        img[j].pal = set_pal + nset_col, img[j].mips = 0, img[j].mip = 0;
        img_n[j] = img_n[i];
        for (c = 0; c < img_n[i]; c++)
            set_own[nset_col + c] = want[c];
        set_src[nset_img++] = (uint16_t)i;
        nset_col += img_n[i];
        relight(j);
        dr_img_changed(img + j);
        map[i] = (uint16_t)j;
    }
    if (mip_levels)
        for (k = nimg + was_img; k < nimg + nset_img; k++)
            mip_one(k);
    return ++nset;
}

/* the images to draw with: md_colours' set's, or 0 for the models' own */
static const uint16_t *colours_now(void)
{
    return md_colours > 0 && md_colours <= nset ? set_map[md_colours - 1] : 0;
}

/* Outward in Q14, by the vertices' normals or by the winding (reversed
   when we turned x round). A triangle with no area has no normal: 0;
   else 1, or 2 if the normal is against (c - a) x (b - a). */
static int face_normal(int16_t out[3], const int32_t *a, const int32_t *b, const int32_t *c, const i64 *hint)
{
    i64 e[2][3], n[3], len;
    int j, turned = 0;

    for (j = 0; j < 3; j++)
        e[0][j] = (i64)b[j] - a[j], e[1][j] = (i64)c[j] - a[j];
    n[0] = e[1][1] * e[0][2] - e[1][2] * e[0][1];
    n[1] = e[1][2] * e[0][0] - e[1][0] * e[0][2];
    n[2] = e[1][0] * e[0][1] - e[1][1] * e[0][0];
    /* Edges below 2^28 (Q16 positions baked to Q12) give a cross
       product below 2^57 per axis. Split off its low byte to multiply
       by three summed Q7 normals in 64 bits. Keep the carry from the
       low bytes for the exact sign even when the terms nearly cancel. */
    if (hint) {
        i64 hi = 0, lo = 0;
        for (j = 0; j < 3; j++)
            hi += (n[j] >> 8) * hint[j], lo += (n[j] & 255) * hint[j];
        if (hi + (lo >> 8) < 0)
            n[0] = -n[0], n[1] = -n[1], n[2] = -n[2], turned = 1;
    }
    /* Leave room for three squares, scaling every axis alike. */
    for (j = 0; j < 3; j++)
        while (n[j] > (1ll << 30) || n[j] < -(1ll << 30))
            n[0] /= 2, n[1] /= 2, n[2] /= 2;
    len = fx_sqrt((uint64_t)(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]));
    if (!len)
        return 0;          /* no area */
    for (j = 0; j < 3; j++)
        out[j] = (int16_t)(n[j] * 16384 / len);
    return 1 + turned;
}

/* (a + b) / 255 rounded, a sum of 255ths, the same either side of 0 */
static i64 by255(i64 a)
{
    return (a + (a < 0 ? -127 : 127)) / 255;
}

/* Model k's meshes, where their nodes stand at rest, into the pool. A
   mesh on a skin stands where its joints put it at rest (glTF's skinning:
   each vertex moved by each of its joints' matrices, after the joint's
   inverse bind matrix, and the moves weighed), not where its node is. */
static int bake(struct md_model *o)
{
    static struct flm_trs pose[MD_NODES];
    static int32_t world[MD_NODES][12];
    static int32_t bind[256][12];      /* a skin's joints at rest, after their inverse bind matrices */
    static int mat_img[256];
#if MD_POSED
    static int16_t skin_j0[256];       /* where each skin's joints start in the model's, or -1 */
#endif
    const struct flm *m = &o->m;
    int i, p, j;

    if (m->nodes > MD_NODES || m->materials > 256 || m->skins > 256)
        return 1;
    o->v0 = nv, o->t0 = nt, o->radius = 0;
    for (j = 0; j < 3; j++)
        o->lo[j] = 0x7fffffff, o->hi[j] = -0x7fffffff;
    for (i = 0; i < m->materials; i++)
        if ((mat_img[i] = image(m, i)) < 0)
            return 1;
    flm_rest(m, pose);
    flm_world(m, pose, world);
#if MD_POSED
    if (nunrest + m->nodes > MD_POSED_NODES)
        return 1;
    o->n0 = nunrest;
    for (i = 0; i < m->nodes; i++)
        flm_invert(world[i], unrest[nunrest++]);
    o->j0 = njoint, o->nj = 0;
    for (i = 0; i < m->skins; i++)
        skin_j0[i] = -1;
#endif
    for (i = 0; i < m->nodes; i++) {
        struct flm_node node;
        struct flm_mesh mesh;
        int base = nv, nj = 0, sj = 0;
        uint32_t k;
        flm_node(m, i, &node);
        if (node.mesh == FLM_NONE || node.collider || same(node.name, "Collision"))
            continue;
        flm_mesh(m, node.mesh, &mesh);
        if (nv + (int)mesh.vertices > MD_VERTS)
            return 1;
        if (node.skin != FLM_NONE && (mesh.has & FLM_HAS_SKIN)) {   /* on a skin: its joints at rest */
            struct flm_skin sk;
            flm_skin(m, node.skin, &sk);
            if ((nj = sk.joints) > 256 || !nj)
                return 1;
#if MD_POSED
            if (skin_j0[node.skin] < 0) {   /* the skin's joints, once a model, for md_draw_posed */
                if (o->nj + nj > 256 || njoint + nj > MD_POSED_JOINTS)
                    return 1;
                skin_j0[node.skin] = (int16_t)o->nj;
                for (k = 0; k < (uint32_t)nj; k++)
                    jnode[njoint + k] = (uint16_t)flm_joint(m, node.skin, (int)k, jbind[njoint + k]);
                njoint += nj, o->nj += nj;
            }
            sj = skin_j0[node.skin];
#endif
            for (k = 0; k < (uint32_t)nj; k++) {
                int32_t ib[12];
                flm_mul(world[flm_joint(m, node.skin, (int)k, ib)], ib, bind[k]);
            }
        }
        (void)sj;
        for (k = 0; k < mesh.vertices; k++) {
            struct flm_vertex v;
            int32_t w[3], r, q[3], len;
            flm_vertex(m, node.mesh, k, &v);
            if (nj) {                  /* weighed by its joints, as at rest */
                i64 sp[3] = { 0, 0, 0 };
                int e, sum = 0;
                for (e = 0; e < 4; e++) {
                    const int32_t *b = bind[v.j[e]];
                    if (!v.w[e])
                        continue;
                    if (v.j[e] >= nj)
                        return 1;
                    sum += v.w[e];
                    for (j = 0; j < 3; j++) {
                        sp[j] += (i64)v.w[e] * ((((i64)b[j * 4] * v.p[0] + (i64)b[j * 4 + 1] * v.p[1] + (i64)b[j * 4 + 2] * v.p[2]) >> 16)
                                                + b[j * 4 + 3]);
                    }
                }
                if (sum != 255)
                    return 1;
                for (j = 0; j < 3; j++)
                    w[j] = (int32_t)by255(sp[j]);
            } else
                flm_apply(world[i], v.p, w);
            mv[nv][0] = -(w[0] >> 4), mv[nv][1] = w[1] >> 4, mv[nv][2] = w[2] >> 4;   /* Q16 to Q12; x turned round */
            for (j = 0; j < 3; j++) {
                o->lo[j] = mv[nv][j] < o->lo[j] ? mv[nv][j] : o->lo[j];
                o->hi[j] = mv[nv][j] > o->hi[j] ? mv[nv][j] : o->hi[j];
            }
            r = fx_len(mv[nv][0], mv[nv][1], mv[nv][2]) * 11 / 10;   /* fx_len is within 9% */
            o->radius = r > o->radius ? r : o->radius;
            /* the normal turned as the node is (its rotation: the matrix less its translation), or as its joints are */
            if (nj) {
                i64 sn[3] = { 0, 0, 0 };
                for (int e = 0; e < 4; e++)
                    for (j = 0; j < 3 && v.w[e]; j++) {
                        const int32_t *b = bind[v.j[e]];
                        sn[j] += (i64)v.w[e] * (((i64)b[j * 4] * v.n[0] + (i64)b[j * 4 + 1] * v.n[1] + (i64)b[j * 4 + 2] * v.n[2]) >> 7);
                    }
                q[0] = -(int32_t)by255(sn[0]), q[1] = (int32_t)by255(sn[1]), q[2] = (int32_t)by255(sn[2]);
            } else {
                const int32_t z3[3] = { 0, 0, 0 }, n3[3] = { v.n[0] * 512, v.n[1] * 512, v.n[2] * 512 };   /* Q7 to Q16 */
                int32_t at0[3];
                flm_apply(world[i], z3, at0);
                flm_apply(world[i], n3, q);
                q[0] = -(q[0] - at0[0]), q[1] -= at0[1], q[2] -= at0[2];
            }
            len = fx_len(q[0], q[1], q[2]);
            for (j = 0; j < 3; j++)
                mn[nv][j] = (int8_t)(len ? (i64)q[j] * 127 / len : 0);
            muv[nv][0] = v.t[0], muv[nv][1] = v.t[1];
            /* kept whatever md_colour_light is now: it is read at each draw */
            {
                int has = (mesh.has & FLM_HAS_COLOURS) != 0;
#if RD_TINT
                mocc[nv] = has ? v.c[3] : 255;
                for (int c = 0; c < 3; c++) bounce[nv][c] = has ? v.c[c] : 0;
#endif
                mlit[nv] = (uint8_t)(has ? (v.c[0] * 77 + v.c[1] * 150 + v.c[2] * 29 + 128) >> 8 : 255);
            }
#if MD_POSED
            vnode[nv] = nj ? SKINNED : (uint16_t)i;
            if (nj) {                  /* where its mesh has it, for md_draw_posed */
                skp[nv][0] = -(v.p[0] >> 4), skp[nv][1] = v.p[1] >> 4, skp[nv][2] = v.p[2] >> 4;
                skn[nv][0] = (int8_t)(v.n[0] < -127 ? 127 : -v.n[0]), skn[nv][1] = v.n[1], skn[nv][2] = v.n[2];
                for (j = 0; j < 4; j++)
                    skj[nv][j] = (uint8_t)(sj + (v.w[j] ? v.j[j] : 0)), skw[nv][j] = v.w[j];
            }
#endif
            nv++;
        }
        for (p = mesh.first_part; p < mesh.first_part + mesh.parts; p++) {
            struct flm_part part;
            struct flm_material mat;
            struct flm_walk wk;
            uint32_t t[3];
            flm_part(m, p, &part);
            if (part.material == FLM_NONE)
                continue;
            flm_material(m, part.material, &mat);
            flm_walk(m, p, &wk);
            while (flm_next(&wk, t)) {
                struct tri *q = mt + nt;
                i64 hint[3] = { 0, 0, 0 };
                int e;
                if (nt >= MD_TRIS)
                    return 1;
                for (j = 0; j < 3; j++) {
                    q->v[j] = (uint16_t)(base + (int)t[j] - o->v0);
                    hint[0] += mn[base + t[j]][0], hint[1] += mn[base + t[j]][1], hint[2] += mn[base + t[j]][2];
                }
                if (!(e = face_normal(q->n, mv[base + t[0]], mv[base + t[1]], mv[base + t[2]],
                                      mesh.has & FLM_HAS_NORMALS ? hint : 0)))
                    continue;
                q->skin = (uint8_t)(nj ? (e == 2 ? 3 : 1) : 0);
                q->img = (uint16_t)mat_img[part.material];
                q->two = (mat.flags & FLM_DOUBLE_SIDED) && mat.alpha != FLM_OPAQUE;
                q->glow = (mat.flags & FLM_UNLIT) || img_glow[q->img]
                       || glows(q->img, base + (int)t[0], base + (int)t[1], base + (int)t[2]);
                {              /* its patch of the image, in texels: a mip a texel of which is half of it at most */
                    int32_t u0 = muv[base + t[0]][0], u1 = u0, v0 = muv[base + t[0]][1], v1 = v0, lod = 0;
                    for (j = 1; j < 3; j++) {
                        int32_t uu = muv[base + t[j]][0], vv = muv[base + t[j]][1];
                        u0 = uu < u0 ? uu : u0, u1 = uu > u1 ? uu : u1, v0 = vv < v0 ? vv : v0, v1 = vv > v1 ? vv : v1;
                    }
                    e = (int32_t)(((i64)(u1 - u0) << img[q->img].wlog) >> 16);
                    j = (int32_t)(((i64)(v1 - v0) << img[q->img].hlog) >> 16);
                    e = j < e ? j : e;   /* half the shorter side */
                    while (e >= 4 << lod)
                        lod++;
                    q->lod = (uint8_t)lod;
                }
#if MD_POSED
                tnode[nt] = (uint16_t)i;
#endif
                nt++;
            }
        }
    }
    o->nv = nv - o->v0, o->nt = nt - o->t0;
    return pieces(o);
}

/* A file of the blob opened: a version 2 model where it is; a version 3
   or 4 one (glb's) unpacked into version 2 in the room left after *used, with
   its work just past it, which the next model may then take. */
static uint32_t unpacked[MD_UNPACKED / 4];

static int open_file(struct flm *m, const uint8_t *p, uint32_t n, uint32_t *used)
{
    uint32_t words, size, room = (uint32_t)sizeof unpacked - *used, at;
    uint8_t *out = (uint8_t *)unpacked + *used;

    if (n < 6 || (p[4] != 3 && p[4] != 4))
        return flm_open(m, p, n);
    size = flm_unpacked(p, n, &words);
    at = (size + 3) & ~3u;
    if (!size || at > room || words > (room - at) / 4 || flm_unpack(p, n, out, size, unpacked + (*used + at) / 4, words))
        return 1;
    *used += at;
    return flm_open(m, out, size);
}

int md_load(const uint8_t *p, uint32_t size)
{
    uint32_t used = 0;
    const uint8_t *q = p, *end = p + size, *body;
    static char names[MD_MODELS + 1][48];
    uint32_t n, k, sizes[MD_MODELS + 1];

    posed_held = 0;                    /* the models change under the pose kept */
#define U32(at) ((uint32_t)(at)[0] | (uint32_t)(at)[1] << 8 | (uint32_t)(at)[2] << 16 | (uint32_t)(at)[3] << 24)
#if RD_TINT
    __builtin_memset(bounce, 0, sizeof bounce);
#endif
    md_n = 0, nv = 0, nt = 0, nimg = 0, ntex = 0, npx = 0, npiece = 0, glow_ramp = -1;
    light_rgb = 0xffffff, mip_levels = mip_used = mip_models = 0;
    nset = nset_img = nset_col = 0;
#if MD_POSED
    nunrest = 0, njoint = 0;
#endif
    if (size < 4 || (n = U32(q)) > MD_MODELS + 1 || n < 1)
        return 1;
    q += 4;
    for (k = 0; k < n; k++) {
        int c = 0;
        if (end - q < 5)
            return 1;
        sizes[k] = U32(q);
        q += 4;
        while (q < end && *q) {
            if (c < (int)sizeof names[k] - 1)
                names[k][c++] = (char)*q;
            q++;
        }
        names[k][c] = 0;
        if (q++ >= end)
            return 1;
    }
    body = q;
    /* the textures' file first, then the models */
    if (!same(names[0], "atlas") || (uint32_t)(end - body) < sizes[0] || open_file(&shared, body, sizes[0], &used))
        return 1;
    body += sizes[0];
    for (k = 1; k < n; k++) {
        struct md_model *o = md + md_n;
        copy(o->name, names[k], sizeof o->name);
        if ((uint32_t)(end - body) < sizes[k] || open_file(&o->m, body, sizes[k], &used) || flm_share(&o->m, &shared) || bake(o))
            return 1;
        body += sizes[k];
        md_n++;
    }
#undef U32
    return body != end;
}

/* Model k's vertices in the world. */
static int32_t wp[MD_VERTS][3];

/* Narrower than md_far pixels on the picture, at (x, y, z): not drawn. */
static int far_off(const struct md_model *o, const struct view *v, int32_t x, int32_t y, int32_t z, int32_t scale)
{
    struct cam c;
    int32_t r;

    if (!md_far)
        return 0;
    c = vw_cam(v, x, y, z);
    r = (int32_t)((i64)o->radius * scale / 16);
    return c.a > r && (i64)2 * r * VW_F < (i64)md_far * c.a;
}

/* Model o placed so, its box (lo, hi) wholly beyond one of the view's
   five sides, as dr_out's: not drawn, before a vertex is placed. The box
   placed is a box turned, its middle and its three half sides turned to
   the eye by vw_cam (which is affine, so a side's turn is the difference
   of two points'); a side's test is linear, so the box's corner nearest
   inside is its middle's value plus each half side's taken as it helps.
   Exact but for vw_cam's rounding, which the margin covers: a model any
   pixel of which could show is drawn. */
static i64 side(struct cam c, int k)
{
    switch (k) {
    case 0:  return c.a;               /* VW_NEAR is the caller's */
#if RD_BANDS                            /* twice over: a sized picture may be an odd number across; its window's sides */
    case 1:  return (i64)c.a * (FR_W - 2 * fr_wx0) + 2 * (i64)c.r * VW_F;
    case 2:  return (i64)c.a * (2 * fr_wx1 - FR_W) - 2 * (i64)c.r * VW_F;
    case 3:  return (i64)c.a * (FR_H - 2 * fr_wy0) - 2 * (i64)c.u * VW_F;
    default: return (i64)c.a * (2 * fr_wy1 - FR_H) + 2 * (i64)c.u * VW_F;
#else
    case 1:  return (i64)c.a * (FR_W / 2) + (i64)c.r * VW_F;
    case 2:  return (i64)c.a * (FR_W / 2) - (i64)c.r * VW_F;
    case 3:  return (i64)c.a * (FR_H / 2) - (i64)c.u * VW_F;
    default: return (i64)c.a * (FR_H / 2) + (i64)c.u * VW_F;
#endif
    }
}

static int unseen(const struct md_model *o, const struct view *v, int32_t x, int32_t y, int32_t z, const int32_t basis[3][3],
                  int32_t scale, int mirror)
{
    struct cam c[4];
    i64 mid[3], half[3];
    int j, k;

    if (!o->nv)
        return 0;
    for (j = 0; j < 3; j++)
        mid[j] = ((i64)o->lo[j] + o->hi[j]) / 2, half[j] = ((i64)o->hi[j] - o->lo[j]) / 2 + 2;
    if (mirror)
        mid[0] = -mid[0];
    for (k = 0; k < 4; k++) {          /* the middle, and the middle and each half side */
        i64 p[3] = { mid[0], mid[1], mid[2] }, w[3];
        if (k)
            p[k - 1] += half[k - 1];
        for (j = 0; j < 3; j++)
            w[j] = (j == 0 ? x : j == 1 ? y : z) + ((p[0] * basis[j][0] + p[1] * basis[j][1] + p[2] * basis[j][2]) * scale >> 18);
        if (w[0] != (int32_t)w[0] || w[1] != (int32_t)w[1] || w[2] != (int32_t)w[2])
            return 0;                  /* too far for a Q12 world: drawn as ever */
        c[k] = vw_cam(v, (int32_t)w[0], (int32_t)w[1], (int32_t)w[2]);
    }
    for (k = 0; k < 5; k++) {
        i64 at = side(c[0], k), reach = 0, m = side((struct cam){ 4, 4, 4 }, k);
        for (j = 1; j < 4; j++) {
            i64 d = side(c[j], k) - at;
            reach += d < 0 ? -d : d;
        }
        m = k ? (m < 0 ? -m : m) + 8 * (i64)VW_F : 8;   /* a few units' rounding either way */
        if (at + reach + m < (k ? 0 : VW_NEAR))
            return 1;
    }
    return 0;
}

/* With md_cast_sun, a one-sided triangle whose normal n (the world's, any length) turns from the sun is not cast. */
static int32_t sun[3];

static int unlit(const struct tri *q, const i64 *n)
{
    return md_cast_sun && !q->two && n[0] * sun[0] + n[1] * sun[1] + n[2] * sun[2] <= 0;
}

/* md_normals: the face at full light, its share of the sun the most a shadow takes (none if it gives light),
   and its normal n (Q14, the world's), turned to the side seen, in the faces' word (draw.h's dr_nrm) */
/* the triangle's patch of its image, which a slant's taps keep to (draw.h's dr_img_box): its corners' texture
   coordinates' box, in 1/65536 texel; all of the image where they go past its edges (a texture that repeats) */
static void img_box(const struct dv *d, const struct dr_img *im, uint32_t *box)
{
    int32_t lo[2] = { d[0].u, d[0].v }, hi[2] = { d[0].u, d[0].v };

    for (int j = 1; j < 3; j++) {
        lo[0] = d[j].u < lo[0] ? d[j].u : lo[0], hi[0] = d[j].u > hi[0] ? d[j].u : hi[0];
        lo[1] = d[j].v < lo[1] ? d[j].v : lo[1], hi[1] = d[j].v > hi[1] ? d[j].v : hi[1];
    }
    if (lo[0] < 0 || lo[1] < 0 || hi[0] > 65536 || hi[1] > 65536) {
        box[0] = box[1] = 0, box[2] = box[3] = 0xffffffffu;
        return;
    }
    box[0] = (uint32_t)lo[0] << im->wlog, box[1] = (uint32_t)lo[1] << im->hlog;
    box[2] = hi[0] > lo[0] ? ((uint32_t)hi[0] << im->wlog) - 1 : box[0];
    box[3] = hi[1] > lo[1] ? ((uint32_t)hi[1] << im->hlog) - 1 : box[1];
}

/* What lights a model's faces, read at each draw: md_level, md_fill,
   md_normals, md_colour_light, the glow's ramp and sh_on; and what it
   leaves for dr_poly, the share (dr_s) and the faces' word (dr_nrm). */
struct shade {
    int level, normals, colour, glow, on;
    uint32_t fill;
    int32_t s;
    uint32_t nrm;
};

static void shade_now(struct shade *h)
{
    h->level = md_level, h->normals = md_normals, h->colour = md_colour_light, h->glow = glow_ramp, h->on = sh_on;
#if RD_TINT
    h->fill = md_fill;
#else
    h->fill = 0;
#endif
    h->s = dr_s, h->nrm = dr_nrm;
}

/* md_level: each corner's light scaled, to 255 at most */
static void level(struct dv *d, int lv)
{
    for (int j = 0; j < 3; j++) {
        int32_t l = d[j].l * lv >> 8;
        d[j].l = l > 255 ? 255 : l < 0 ? 0 : l;
    }
}

/* a normal's part, Q14, as a byte Q7: held to -127 .. 127, as a node
   scaled over 1 makes it longer than one */
static uint32_t byte7(i64 v)
{
    v = v * 127 >> 14;
    return (uint8_t)(int8_t)(v > 127 ? 127 : v < -127 ? -127 : v);
}

static void lit_after(struct dv *d, const struct tri *q, const i64 *n, i64 seen, struct shade *h)
{
    int32_t k = seen <= 0 ? -1 : 1;

    if (!q->glow || h->glow < 0)
        d[0].l = d[1].l = d[2].l = 255;
    h->s = q->glow ? 0 : MD_SHARE;
    h->nrm = 1u << 24 | byte7(k * n[0]) | byte7(k * n[1]) << 8 | byte7(k * n[2]) << 16;
}

/* md_colour_light: each corner's light scaled by its vertex's grey (v0 the model's first vertex), and the
   share a shadow takes of the face scaled by their mean, so that a shadow leaves what the sky gave it */
static int colour_light(struct dv *d, const struct tri *q, int v0, int32_t share, struct shade *h)
{
    int32_t sum = 0, dark;

#if RD_TINT
    if (h->colour == MD_BOUNCE && !(q->glow && h->glow >= 0)) {
        for (int j = 0; j < 3; j++) {
            int v = v0 + q->v[j], k = mocc[v];
            const uint8_t *rgb = bounce[v];
            int g = rgb[1] + (int)(h->fill >> 8 & 255);
            d[j].l = d[j].l * k / 255 + g;
            d[j].rg = rgb[0] + (int)(h->fill >> 16 & 255) - g;
            d[j].bg = rgb[2] + (int)(h->fill & 255) - g;
            sum += k;
        }
        if (h->level < 256)
            share = h->level > 0 ? share * h->level >> 8 : 0;
        h->s = h->on ? share * sum / (3 * 255) : -1;
        return DR_TINT;
    }
#endif
    if (!h->colour)
        return 0;
    h->s = -1;
    if (q->glow && h->glow >= 0)
        return 0;
    dark = fr_img_dark_now();
    for (int j = 0; j < 3; j++) {
        int32_t g = mlit[v0 + q->v[j]], l = d[j].l < 0 ? 0 : d[j].l > 255 ? 255 : d[j].l;
        sum += g;
        if (g == 255)
            continue;
        if (dark >= 256)
            l = l * g / 255;
        else {
            /* the share of its texel the level shows (frame.h: fr_img_dark / 256 at 0, all at 255), times
               the grey, and back to a level: a sunlit face darkened as much as one in shade, to fr_img_dark */
            int32_t k = (dark + ((256 - dark) * l + 127) / 255) * g / 255 - dark;
            l = k <= 0 ? 0 : (k * 255 + (256 - dark) / 2) / (256 - dark);
        }
        d[j].l = l;
    }
    if (h->on)
        h->s = share * sum / (3 * 255);
    return 0;
}

static void place_at(const struct md_model *o, int32_t x, int32_t y, int32_t z, const int32_t basis[3][3],
                     int32_t scale, int mirror)
{
    int i, j;

    posed_held = 0;
    for (i = 0; i < o->nv; i++) {
        const int32_t *p = mv[o->v0 + i];
        i64 px = mirror ? -p[0] : p[0];
        for (j = 0; j < 3; j++)
            wp[i][j] = (j == 0 ? x : j == 1 ? y : z)
                     + (int32_t)((px * basis[j][0] + (i64)p[1] * basis[j][1] + (i64)p[2] * basis[j][2]) * scale >> 18);
    }
}

int md_draw(int k, const struct view *v, int32_t x, int32_t y, int32_t z, const int32_t basis[3][3],
            int32_t scale, int mirror)
{
    static struct cam cam[MD_VERTS];
    static uint8_t outside[MD_VERTS];
    static int32_t light[MD_VERTS], fog[MD_VERTS];
    const struct md_model *o;
    const uint16_t *map = colours_now();
    int i, j, drawn = 0;

    if (k < 0 || k >= md_n || far_off(md + k, v, x, y, z, scale) || unseen(md + k, v, x, y, z, basis, scale, mirror))
        return 0;
    o = md + k;
#if RD_BANDS
    /* drawn first in its frame: kept as ever, then drawn nearest first */
    uint32_t from = md_near_first && fr_kept() == fr_cleared() ? fr_kept() : ~0u;
#endif
    const int32_t (*points)[3] = wp;
    /* A static mesh exported in world coordinates needs no transform. */
    if (!x && !y && !z && !mirror && scale == 16 &&
        basis[0][0] == 16384 && basis[1][1] == 16384 && basis[2][2] == 16384 &&
        !(basis[0][1] | basis[0][2] | basis[1][0] | basis[1][2] | basis[2][0] | basis[2][1]))
        points = mv + o->v0;
    else
        place_at(o, x, y, z, basis, scale, mirror);
    for (i = 0; i < o->nv; i++) {
        const int8_t *n = mn[o->v0 + i];
        i64 nx = mirror ? -n[0] : n[0], w[3];
        cam[i] = vw_cam(v, points[i][0], points[i][1], points[i][2]);
        outside[i] = (uint8_t)dr_out(cam[i]);
        fog[i] = dr_fog(cam[i]);
        if (!(n[0] | n[1] | n[2])) {
            light[i] = -1;
            continue;
        }
        for (j = 0; j < 3; j++)
            w[j] = (nx * basis[j][0] + (i64)n[1] * basis[j][1] + (i64)n[2] * basis[j][2]) >> 7;
        light[i] = dr_light(w[0], w[1], w[2]);
    }
    for (i = 0; i < o->nt; i++) {
        const struct tri *q = mt + o->t0 + i;
        i64 n[3], s;
        struct dv d[3];
        int32_t nx = mirror ? -q->n[0] : q->n[0], flat = -1, fsun = dr_sun;
        int a = outside[q->v[0]], b = outside[q->v[1]], c = outside[q->v[2]];
        if (a & b & c)
            continue;
        for (j = 0; j < 3; j++)
            n[j] = ((i64)nx * basis[j][0] + (i64)q->n[1] * basis[j][1] + (i64)q->n[2] * basis[j][2]) >> 14;
        s = n[0] * (v->x - points[q->v[0]][0]) + n[1] * (v->y - points[q->v[0]][1]) + n[2] * (v->z - points[q->v[0]][2]);
        if (s <= 0 && !q->two)
            continue;
        for (j = 0; j < 3; j++) {
            int vi = q->v[j];
            d[j].c = cam[vi];
            d[j].f = fog[vi];
            if (q->glow && glow_ramp >= 0)
                d[j].l = 255;          /* it gives light: its full colour (md_light) */
            else if (s <= 0 || light[vi] < 0) {   /* seen from behind, or no normals: the face's, from the side seen */
                if (flat < 0)
                    flat = s <= 0 ? dr_light(-n[0], -n[1], -n[2]) : dr_light(n[0], n[1], n[2]), fsun = dr_sun;
                d[j].l = flat;
            } else
                d[j].l = light[vi];
            d[j].u = muv[o->v0 + vi][0] + (img_paint[q->img] ? md_paint * 8192 : 0), d[j].v = muv[o->v0 + vi][1];
        }
        if (md_level != 256 && !(q->glow && glow_ramp >= 0))
            level(d, md_level);
        int flags = 0;
        struct shade h;
        shade_now(&h);
        if (md_normals)
            lit_after(d, q, n, s, &h);
        else
            flags = colour_light(d, q, o->v0, fsun, &h);
        dr_s = h.s, dr_nrm = h.nrm;
        dr_img = &img[map ? map[q->img] : q->img];
        dr_img_lod = q->lod;
        img_box(d, dr_img, dr_img_box);
        dr_poly_any(d, 3, q->glow && glow_ramp >= 0 ? glow_ramp : 0, flags | DR_FOG, a | b | c);
        drawn++;
    }
    dr_img = 0;
    dr_img_lod = 15;
    dr_img_box[0] = dr_img_box[1] = 0, dr_img_box[2] = dr_img_box[3] = 0xffffffffu;
    if (md_normals || md_colour_light)
        dr_s = -1;
#if RD_BANDS
    if (from != ~0u)
        dr_near_first(from);
#endif
    return drawn;
}

void md_cast(int k, int32_t x, int32_t y, int32_t z, const int32_t basis[3][3], int32_t scale, int mirror)
{
    const struct md_model *o;
    int i, j;

    if (k < 0 || k >= md_n)
        return;
    o = md + k;
    place_at(o, x, y, z, basis, scale, mirror);
    if (md_cast_sun)
        sh_dir(sun);
    for (i = 0; i < o->nt; i++) {
        const struct tri *q = mt + o->t0 + i;
        int32_t w[3][3];
        if (md_cast_sun) {
            i64 n[3];
            int32_t nx = mirror ? -q->n[0] : q->n[0];
            for (j = 0; j < 3; j++)
                n[j] = (i64)nx * basis[j][0] + (i64)q->n[1] * basis[j][1] + (i64)q->n[2] * basis[j][2];
            if (unlit(q, n))
                continue;
        }
        for (j = 0; j < 3; j++)
            w[j][0] = wp[q->v[j]][0], w[j][1] = wp[q->v[j]][1], w[j][2] = wp[q->v[j]][2];
        cs_fill(w, 3);
    }
}

/* a matrix of glTF's frame in the renderer's: x turned round on both sides, its translation Q12 */
static void frame(int32_t *d)
{
    d[1] = -d[1], d[2] = -d[2], d[4] = -d[4], d[8] = -d[8], d[3] = -d[3];
    for (int r = 0; r < 3; r++)
        d[r * 4 + 3] >>= 4;
}

void md_attach(const int32_t world[12], int32_t x, int32_t y, int32_t z, const int32_t basis[3][3], int32_t scale,
               int mirror, int32_t at[3], int32_t turn[3][3])
{
    int32_t d[12];
    int j, l, c;

    __builtin_memcpy(d, world, sizeof d);
    frame(d);                          /* the renderer's frame: x turned round both sides, its translation Q12 */
    for (j = 0; j < 3; j++) {
        i64 t = 0;
        for (l = 0; l < 3; l++)        /* the body's basis, mirrored across first if it is */
            t += (i64)basis[j][l] * (mirror && l == 0 ? -d[l * 4 + 3] : d[l * 4 + 3]);
        at[j] = (j == 0 ? x : j == 1 ? y : z) + (int32_t)(t * scale >> 18);
        for (c = 0; c < 3; c++) {      /* basis after the node's turn, mirrored on both sides, so md_draw's mirror undoes one */
            i64 s = 0;
            for (l = 0; l < 3; l++)
                s += (i64)basis[j][l] * ((mirror && (l == 0) != (c == 0)) ? -d[l * 4 + c] : d[l * 4 + c]);
            turn[j][c] = (int32_t)((s + 32768) >> 16);
        }
    }
}

#if MD_POSED
/* ---------------------------------------------------------------- posed */

/* A body's pose: each node's move from rest to the pose, in the
   renderer's frame, its translation Q12; each joint's, from where its
   skin's mesh has a vertex to the pose; and its corners where they
   stand. The tick's own (here), or an early job's. */
struct posing { int32_t (*move)[12], (*jmove)[12], (*wp)[3]; };
static int32_t move[256][12], jmove[256][12];
static const struct posing here = { move, jmove, wp };

/* a direction (any length) through node i's move */
static void turn(const struct posing *P, int i, i64 x, i64 y, i64 z, i64 out[3])
{
    const int32_t *d = P->move[i];
    int r;

    for (r = 0; r < 3; r++)
        out[r] = (d[r * 4] * x + d[r * 4 + 1] * y + d[r * 4 + 2] * z) >> 16;
}

/* every node's move: world after its rest inverted; every joint's: world after its inverse bind matrix */
static void moves(const struct posing *P, const struct md_model *o, const int32_t (*world)[12])
{
    int i;

    for (i = 0; i < o->m.nodes && i < 256; i++) {
        flm_mul(world[i], unrest[o->n0 + i], P->move[i]);
        frame(P->move[i]);
    }
    for (i = 0; i < o->nj; i++) {
        flm_mul(world[jnode[o->j0 + i]], jbind[o->j0 + i], P->jmove[i]);
        frame(P->jmove[i]);
    }
}

/* skinned vertex vi posed: each of its joints' moves of where its mesh
   has it, weighed (or, with turn, its normal's, Q7) */
static void skin(const struct posing *P, int vi, int turn, i64 out[3])
{
    const int32_t *p = skp[vi];
    const int8_t *n = skn[vi];
    i64 sum[3] = { 0, 0, 0 };

    for (int e = 0; e < 4; e++) {
        const int32_t *d = P->jmove[skj[vi][e]];
        i64 w = skw[vi][e];
        if (!w)
            continue;
        for (int r = 0; r < 3; r++)
            sum[r] += turn ? w * ((d[r * 4] * n[0] + d[r * 4 + 1] * n[1] + d[r * 4 + 2] * n[2]) >> 16)
                           : w * (((d[r * 4] * (i64)p[0] + d[r * 4 + 1] * (i64)p[1] + d[r * 4 + 2] * (i64)p[2]) >> 16) + d[r * 4 + 3]);
    }
    for (int r = 0; r < 3; r++)
        out[r] = by255(sum[r]);
}

/* triangle q's outward normal in the world, posed, any length: a rigid
   node's turned as the node is (Q14 with shift 14, Q28 with 0); a skinned one's from its corners
   where they are now (wp), which a skin bends */
static void posed_normal(const struct posing *P, const struct tri *q, const int32_t basis[3][3], int mirror, int shift, i64 n[3])
{
    i64 t[3];
    int j;

    if (q->skin) {
        const int32_t *a = P->wp[q->v[0]], *b = P->wp[q->v[1]], *c = P->wp[q->v[2]];
        i64 e0[3] = { (i64)b[0] - a[0], (i64)b[1] - a[1], (i64)b[2] - a[2] };
        i64 e1[3] = { (i64)c[0] - a[0], (i64)c[1] - a[1], (i64)c[2] - a[2] };
        int k = ((q->skin >> 1) ^ (mirror != 0)) & 1 ? -1 : 1;   /* against its winding, or mirrored */
        n[0] = k * (e1[1] * e0[2] - e1[2] * e0[1]);
        n[1] = k * (e1[2] * e0[0] - e1[0] * e0[2]);
        n[2] = k * (e1[0] * e0[1] - e1[1] * e0[0]);
        return;
    }
    turn(P, tnode[q - mt], q->n[0], q->n[1], q->n[2], t);
    if (mirror)
        t[0] = -t[0];
    for (j = 0; j < 3; j++)
        n[j] = (t[0] * basis[j][0] + t[1] * basis[j][1] + t[2] * basis[j][2]) >> shift;
}

/* n (any length) as a unit, Q14 */
static void unit14(i64 n[3])
{
    i64 len;

    for (int j = 0; j < 3; j++)
        while (n[j] > (1ll << 30) || n[j] < -(1ll << 30))
            n[0] /= 2, n[1] /= 2, n[2] /= 2;
    len = fx_sqrt((uint64_t)(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]));
    for (int j = 0; j < 3; j++)
        n[j] = len ? n[j] * 16384 / len : 0;
}


static void place_posed(const struct posing *P, const struct md_model *o, int32_t x, int32_t y, int32_t z, const int32_t basis[3][3],
                        int32_t scale, int mirror)
{
    int i, j;

    for (i = 0; i < o->nv; i++) {
        const int32_t *p = mv[o->v0 + i];
        i64 q[3];
        if (vnode[o->v0 + i] == SKINNED)
            skin(P, o->v0 + i, 0, q);
        else {
            const int32_t *d = P->move[vnode[o->v0 + i]];
            for (j = 0; j < 3; j++)
                q[j] = ((d[j * 4] * (i64)p[0] + d[j * 4 + 1] * (i64)p[1] + d[j * 4 + 2] * (i64)p[2]) >> 16) + d[j * 4 + 3];
        }
        if (mirror)
            q[0] = -q[0];
        for (j = 0; j < 3; j++)
            P->wp[i][j] = (j == 0 ? x : j == 1 ? y : z)
                        + (int32_t)((q[0] * basis[j][0] + q[1] * basis[j][1] + q[2] * basis[j][2]) * scale >> 18);
    }
}

/* A body posed: its moves and its corners where they stand (wp). The
   last pose is kept, so the same body cast and then drawn is posed once. */
static struct {
    const struct md_model *o;
    int32_t at[3], basis[3][3], scale, mirror;
    int32_t world[256][12];
} kept_pose;

static void pose_kept(const struct md_model *o, const int32_t (*world)[12], int32_t x, int32_t y, int32_t z,
                      const int32_t basis[3][3], int32_t scale, int mirror)
{
    int n = o->m.nodes < 256 ? o->m.nodes : 256;
    uint32_t bytes = (uint32_t)n * sizeof kept_pose.world[0];

    if (posed_held && kept_pose.o == o && kept_pose.at[0] == x && kept_pose.at[1] == y && kept_pose.at[2] == z
        && kept_pose.scale == scale && kept_pose.mirror == mirror
        && !__builtin_memcmp(kept_pose.basis, basis, sizeof kept_pose.basis) && !__builtin_memcmp(kept_pose.world, world, bytes))
        return;
    moves(&here, o, world);
    place_posed(&here, o, x, y, z, basis, scale, mirror);
    kept_pose.o = o, kept_pose.at[0] = x, kept_pose.at[1] = y, kept_pose.at[2] = z;
    kept_pose.scale = scale, kept_pose.mirror = mirror;
    __builtin_memcpy(kept_pose.basis, basis, sizeof kept_pose.basis);
    __builtin_memcpy(kept_pose.world, world, bytes);
    posed_held = 1;
}

/* A posed body drawn: what md_draw_posed was given and what it reads,
   and where it works. Drawn in the tick (out 0: dr_poly, with the
   globals as ever), or in an early job (its polygons kept in out). */
struct posed_body {
    const struct md_model *o;
    struct view v;
    int32_t basis[3][3];
    int mirror, paint;
    const uint16_t *map;               /* md_colours' set's images, or 0 */
    const uint8_t *hide;
    struct shade h;
    struct dr_state st;                /* dr_poly's, at md_draw_posed */
    struct posing P;
    struct cam *cam;
    int32_t *light, *fog;
    uint8_t *known;                    /* 1 its fog worked out, 2 its light */
#if RD_BANDS
    struct dr_kept *out;
    const int32_t (*world)[12];
    int32_t at[3], scale;
#endif
};

/* a face's light by its normal, and the share it leaves in *sun: through
   dr_light in the tick (its lights kept for the frame), else afresh */
static int32_t lit(const struct posed_body *b, i64 nx, i64 ny, i64 nz, int32_t *sun)
{
#if RD_BANDS
    if (b->out)
        return dr_light_share(nx, ny, nz, sun);
#endif
    (void)b;
    dr_sun = *sun;
    int32_t l = dr_light(nx, ny, nz);
    *sun = dr_sun;
    return l;
}

/* posed vertex i's light, by its normal turned as the pose turns it; -1 without one */
static int32_t posed_light(const struct posed_body *b, int i, int32_t *sun)
{
    const struct md_model *o = b->o;
    const int8_t *n = mn[o->v0 + i];
    i64 t[3], w[3];

    if (!(n[0] | n[1] | n[2]))
        return -1;
    if (vnode[o->v0 + i] == SKINNED)
        skin(&b->P, o->v0 + i, 1, t);
    else
        turn(&b->P, vnode[o->v0 + i], n[0], n[1], n[2], t);
    if (b->mirror)
        t[0] = -t[0];
    for (int j = 0; j < 3; j++)
        w[j] = (t[0] * b->basis[j][0] + t[1] * b->basis[j][1] + t[2] * b->basis[j][2]) >> 7;
    return lit(b, w[0], w[1], w[2], sun);
}

/* The body's faces, its corners placed (wp): each turned to the eye lit,
   fogged and handed on. sun is dr_sun as it goes, which a face's light
   leaves and a polygon kept sets to DR_SOME. */
static int body_faces(struct posed_body *b)
{
    const struct md_model *o = b->o;
    const struct view *v = &b->v;
    int32_t (*wp_)[3] = b->P.wp, *light = b->light, *fog = b->fog, sun = b->st.sun;
    struct cam *cam = b->cam;
    uint8_t *known = b->known;
    int i, j, drawn = 0, last = -1;

    /* Where each corner lands; its fog and light only when a face drawn
       asks. Lighting leaves the light's share in dr_sun, which a face reads
       after: the last corner with a normal is lit here, as when every
       corner was, and a corner lit later keeps dr_sun as it was. */
    for (i = 0; i < o->nv; i++) {
        const int8_t *n = mn[o->v0 + i];
        cam[i] = vw_cam(v, wp_[i][0], wp_[i][1], wp_[i][2]);
        known[i] = 0;
        last = n[0] | n[1] | n[2] ? i : last;
    }
    if (last >= 0)
        light[last] = posed_light(b, last, &sun), known[last] = 2;
    for (i = 0; i < o->nt; i++) {
        const struct tri *q = mt + o->t0 + i;
        i64 n[3], s;
        struct dv d[3];
        int32_t flat = -1, fsun = sun;
        if ((b->hide && b->hide[tnode[o->t0 + i]]) || (dr_out(cam[q->v[0]]) & dr_out(cam[q->v[1]]) & dr_out(cam[q->v[2]])))
            continue;
        posed_normal(&b->P, q, b->basis, b->mirror, 14, n);
        s = n[0] * (v->x - wp_[q->v[0]][0]) + n[1] * (v->y - wp_[q->v[0]][1]) + n[2] * (v->z - wp_[q->v[0]][2]);
        if (s <= 0 && !q->two)
            continue;
        if (q->skin && b->h.normals)
            unit14(n);
        for (j = 0; j < 3; j++) {
            int vi = q->v[j];
            if (!(known[vi] & 1))
                fog[vi] = dr_fog(cam[vi]), known[vi] |= 1;
            d[j].c = cam[vi];
            d[j].f = fog[vi];
            if (q->glow && b->h.glow >= 0)
                d[j].l = 255;          /* it gives light: its full colour (md_light) */
            else {
                if (s > 0 && !(known[vi] & 2)) {
                    int32_t keep = sun;
                    light[vi] = posed_light(b, vi, &keep), known[vi] |= 2;
                }
                if (s <= 0 || light[vi] < 0) {
                    if (flat < 0)
                        flat = s <= 0 ? lit(b, -n[0], -n[1], -n[2], &sun) : lit(b, n[0], n[1], n[2], &sun), fsun = sun;
                    d[j].l = flat;
                } else
                    d[j].l = light[vi];
            }
            d[j].u = muv[o->v0 + vi][0] + (img_paint[q->img] ? b->paint * 8192 : 0), d[j].v = muv[o->v0 + vi][1];
        }
        if (b->h.level != 256 && !(q->glow && b->h.glow >= 0))
            level(d, b->h.level);
        int flags = 0, ramp = q->glow && b->h.glow >= 0 ? b->h.glow : 0;
        if (b->h.normals)
            lit_after(d, q, n, s, &b->h);
        else
            flags = colour_light(d, q, o->v0, fsun, &b->h);
        const struct dr_img *im = &img[b->map ? b->map[q->img] : q->img];
#if RD_BANDS
        if (b->out) {
            b->st.img = im;
            b->st.lod = q->lod;
            img_box(d, im, b->st.box);
            b->st.s = b->h.s, b->st.sun = sun;
            dr_keep(b->out, d, 3, ramp, flags | DR_FOG, &b->st);
            sun = b->st.sun;
            drawn++;
            continue;
        }
#endif
        dr_s = b->h.s, dr_nrm = b->h.nrm, dr_sun = sun;
        dr_img = im;
        dr_img_lod = q->lod;
        img_box(d, im, dr_img_box);
        dr_poly(d, 3, ramp, flags | DR_FOG);
        sun = dr_sun;
        drawn++;
    }
    b->st.sun = sun;
    return drawn;
}

#if RD_BANDS
int md_early = 1;

/* an early job: a body posed, lit, and its polygons set up and kept, for
   the job the tick kept in its place to draw (draw.h's dr_keep) */
static void body_job(const void *arg, uint32_t *px, int y0, int y1)
{
    struct posed_body *b = (struct posed_body *)arg;
    (void)px, (void)y0, (void)y1;
    moves(&b->P, b->o, b->world);
    place_posed(&b->P, b->o, b->at[0], b->at[1], b->at[2], (const int32_t (*)[3])b->basis, b->scale, b->mirror);
    body_faces(b);
}

/* md_draw_posed's body kept for an early job: 1, or 0 if it must be
   drawn now (no room, or what dr_keep cannot do) */
static int body_early(const struct md_model *o, const struct view *v, int32_t x, int32_t y, int32_t z, const int32_t basis[3][3],
                      int32_t scale, int mirror, const int32_t (*world)[12], const uint8_t *hide)
{
    int nodes = o->m.nodes, nv_ = o->nv;
    uint32_t at = ((uint32_t)sizeof(struct posed_body) + 7) & ~7u, w, mo, jm, p, c, l, f, k, h, size;

#ifdef FLOP_DEV
    if (dr_none)
        return 0;
#endif
#if RD_LIST
    if (fr_listing)                    /* in its place in the list */
        return 0;
#endif
    if (!md_early || RD_INDOORS || dr_lamp)
        return 0;
    w = at, at += (uint32_t)nodes * 48;               /* the pose given */
    mo = at, at += (uint32_t)nodes * 48;              /* the moves */
    jm = at, at += (uint32_t)o->nj * 48;
    p = at, at += (uint32_t)nv_ * 12;                 /* the corners */
    c = at, at += (uint32_t)nv_ * (uint32_t)sizeof(struct cam);
    l = at, at += (uint32_t)nv_ * 4;
    f = at, at += (uint32_t)nv_ * 4;
    k = at, at += ((uint32_t)nv_ + 7) & ~7u;
    h = at, at += hide ? ((uint32_t)nodes + 7) & ~7u : 0;
    size = at + (uint32_t)sizeof(struct dr_kept);
    uint8_t *m = fr_early(body_job, size);
    if (!m)
        return 0;
    struct posed_body *b = (struct posed_body *)m;
    struct dr_kept *out = (struct dr_kept *)(m + at);
    __builtin_memcpy(m + w, world, (uint32_t)nodes * 48);
    if (hide)
        __builtin_memcpy(m + h, hide, (uint32_t)nodes);
    *b = (struct posed_body){ .o = o, .v = *v, .mirror = mirror, .paint = md_paint, .map = colours_now(), .hide = hide ? m + h : 0,
                        .P = { (int32_t (*)[12])(m + mo), (int32_t (*)[12])(m + jm), (int32_t (*)[3])(m + p) },
                        .cam = (struct cam *)(m + c), .light = (int32_t *)(m + l), .fog = (int32_t *)(m + f), .known = m + k,
                        .out = out, .world = (const int32_t (*)[12])(m + w), .at = { x, y, z }, .scale = scale };
    __builtin_memcpy(b->basis, basis, sizeof b->basis);
    shade_now(&b->h);
    dr_state_now(&b->st);
    dr_kept_init(out);
    dr_kept_draw(out);
    return 1;
}
#endif

int md_draw_posed(int k, const struct view *v, int32_t x, int32_t y, int32_t z, const int32_t basis[3][3],
                  int32_t scale, int mirror, const int32_t (*world)[12], const uint8_t *hide)
{
    static struct cam cam[MD_VERTS];
    static int32_t light[MD_VERTS], fog[MD_VERTS];
    static uint8_t known[MD_VERTS];
    const struct md_model *o;
    int drawn;

    if (k < 0 || k >= md_n || md[k].m.nodes > 256 || far_off(md + k, v, x, y, z, scale))
        return 0;
    o = md + k;
#if RD_BANDS
    if (body_early(o, v, x, y, z, basis, scale, mirror, world, hide))
        drawn = 1, dr_sun = DR_SOME;   /* as when it draws a face */
    else
#endif
    {
        struct posed_body b = { .o = o, .v = *v, .mirror = mirror, .paint = md_paint, .map = colours_now(), .hide = hide, .P = here,
                          .cam = cam, .light = light, .fog = fog, .known = known };
        __builtin_memcpy(b.basis, basis, sizeof b.basis);
        shade_now(&b.h);
        b.st.sun = dr_sun;
        pose_kept(o, world, x, y, z, basis, scale, mirror);
        drawn = body_faces(&b);
        dr_sun = b.st.sun;
    }
    dr_img = 0;
    dr_img_lod = 15;
    dr_img_box[0] = dr_img_box[1] = 0, dr_img_box[2] = dr_img_box[3] = 0xffffffffu;
    if (md_normals || md_colour_light)
        dr_s = -1;
    return drawn;
}

void md_cast_posed(int k, int32_t x, int32_t y, int32_t z, const int32_t basis[3][3], int32_t scale, int mirror,
                   const int32_t (*world)[12], const uint8_t *hide)
{
    const struct md_model *o;
    int i, j;

    if (k < 0 || k >= md_n || md[k].m.nodes > 256)
        return;
    o = md + k;
    pose_kept(o, world, x, y, z, basis, scale, mirror);
    if (md_cast_sun)
        sh_dir(sun);
    for (i = 0; i < o->nt; i++) {
        const struct tri *q = mt + o->t0 + i;
        int32_t w[3][3];
        if (hide && hide[tnode[o->t0 + i]])
            continue;
        if (md_cast_sun) {
            i64 n[3];
            posed_normal(&here, q, basis, mirror, 0, n);
            if (unlit(q, n))
                continue;
        }
        for (j = 0; j < 3; j++)
            w[j][0] = wp[q->v[j]][0], w[j][1] = wp[q->v[j]][1], w[j][2] = wp[q->v[j]][2];
        cs_fill(w, 3);
    }
}

void md_spin(int16_t q[4], int axis, int32_t a)
{
    int32_t s = fx_sin((uint32_t)(a / 2)), c = fx_cos((uint32_t)(a / 2)), x = q[0], y = q[1], z = q[2], w = q[3];
#define PUT(i, a, b) q[i] = (int16_t)(((i64)(a) * c + (i64)(b) * s) >> 14)
    if (axis == 0)
        PUT(0, x, w), PUT(1, y, z), PUT(2, z, -y), PUT(3, w, -x);
    else if (axis == 1)
        PUT(0, x, -z), PUT(1, y, w), PUT(2, z, x), PUT(3, w, -y);
    else
        PUT(0, x, y), PUT(1, y, -x), PUT(2, z, w), PUT(3, w, -z);
#undef PUT
}

/* a face's name: it begins eyes_, mouth_ or ears_ */
static int a_face(const char *name)
{
    static const char *const kind[3] = { "eyes_", "mouth_", "ears_" };

    for (int i = 0; i < 3; i++) {
        const char *a = name, *b = kind[i];
        while (*b && *a == *b)
            a++, b++;
        if (!*b)
            return 1;
    }
    return 0;
}

int md_wear(int k, struct flm_trs *pose, uint8_t *hide, const char *eyes, const char *mouth)
{
    struct flm_node n;
    int found = 0;

    if (k < 0 || k >= md_n)
        return 0;
    for (int i = 0; i < md[k].m.nodes; i++) {
        flm_node(&md[k].m, i, &n);
        int worn = (eyes && same(n.name, eyes)) || (mouth && same(n.name, mouth));
        hide[i] = a_face(n.name) && !worn;
        if (worn)
            pose[i].s[0] = pose[i].s[1] = pose[i].s[2] = 65536, found++;
    }
    return found;
}
#endif
