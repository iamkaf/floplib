/* flm.c: a floplib model, read (flm.h, FORMAT.md). */

#include "flm.h"

enum { S_STRS, S_NODE, S_MESH, S_PART, S_MATL, S_TEXR, S_ANIM, S_CHAN, S_SKIN, S_JNTS,
       S_POS, S_NRM, S_UV, S_COL, S_SKV, S_IDX, S_KEYT, S_KEYV, S_PIX };
#define HEAD (8 + 4 * FLM_SECTIONS)
#define NONE16 0xffff
#define NONE32 0xffffffffu

static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | u16(p + 2) << 16; }
static int none16(uint32_t v) { return v == NONE16 ? FLM_NONE : (int)v; }

static const uint8_t *rec(const struct flm *m, int s, int size, int i) { return m->s[s] + (uint32_t)size * (uint32_t)i; }
static const char *name(const struct flm *m, const uint8_t *p) { return (const char *)m->s[S_STRS] + u32(p); }

/* ---------------------------------------------------------------- checking */

static int ok_name(const struct flm *m, const uint8_t *p) { return u32(p) < m->len[S_STRS]; }

/* first + n within total, without overflow */
static int fits(uint32_t first, uint32_t n, uint32_t total) { return first <= total && n <= total - first; }

static int check_mesh(const struct flm *m, int i)
{
    const uint8_t *r = rec(m, S_MESH, 56, i);
    uint32_t cnt = u32(r + 12);
    int has = r[54], k;
    const uint32_t first[4] = { u32(r + 16), u32(r + 20), u32(r + 24), u32(r + 28) };
    const uint32_t total[4] = { m->len[S_NRM] / 3, m->len[S_UV] / 4, m->len[S_COL] / 4, m->len[S_SKV] / 8 };

    if (!ok_name(m, r) || !fits(u16(r + 4), u16(r + 6), (uint32_t)m->parts) || !fits(u32(r + 8), cnt, m->vertices) ||
        r[52] > 31 || r[53] > 31 || (has & ~15))
        return 0;
    for (k = 0; k < 4; k++)
        if ((has >> k & 1) ? !fits(first[k], cnt, total[k]) : first[k] != NONE32)
            return 0;
    for (k = u16(r + 4); k < (int)(u16(r + 4) + u16(r + 6)); k++) {   /* each part's indices name its mesh's vertices */
        const uint8_t *p = rec(m, S_PART, 16, k);
        struct flm_walk w;
        if (u32(p + 12) > cnt || (u32(p + 8) % 3) || !fits(u32(p + 4), u32(p + 8), m->indices) ||
            (u16(p) != NONE16 && (int)u16(p) >= m->materials))
            return 0;
        w.lo = m->s[S_IDX], w.hi = w.lo + m->indices, w.top = m->wide ? w.hi + m->indices : 0;
        w.at = u32(p + 4), w.end = w.at + u32(p + 8), w.hw = u32(p + 12);
        while (w.at < w.end) {
            int c;
            for (c = 0; c < 3; c++, w.at++) {
                uint32_t code = (uint32_t)w.lo[w.at] | (uint32_t)w.hi[w.at] << 8 | (w.top ? (uint32_t)w.top[w.at] << 16 : 0);
                if (code > w.hw || (code == 0 && w.hw >= cnt))
                    return 0;
                if (!code) w.hw++;
            }
        }
    }
    return 1;
}

int flm_open(struct flm *m, const void *data, uint32_t size)
{
    const uint8_t *b = data;
    uint32_t at = HEAD;
    int i;

    m->shared = 0;
    if (size < HEAD || b[0] != 'F' || b[1] != 'L' || b[2] != 'M' || b[3] != 'D' || u16(b + 4) != 2 || u16(b + 6) > 1)
        return -1;
    m->wide = u16(b + 6) & 1;
    for (i = 0; i < FLM_SECTIONS; i++) {
        uint32_t l = u32(b + 8 + 4 * i);
        if (l > size - at)
            return -2;
        m->s[i] = b + at, m->len[i] = l;
        at += l;
    }
    if (at != size || !m->len[S_STRS] || m->s[S_STRS][0] || m->s[S_STRS][m->len[S_STRS] - 1])
        return -2;
    if (m->len[S_NODE] % 44 || m->len[S_MESH] % 56 || m->len[S_PART] % 16 || m->len[S_MATL] % 20 || m->len[S_TEXR] % 24 ||
        m->len[S_ANIM] % 16 || m->len[S_CHAN] % 16 || m->len[S_SKIN] % 12 || m->len[S_JNTS] % 50 || m->len[S_POS] % 6 ||
        m->len[S_NRM] % 3 || m->len[S_UV] % 4 || m->len[S_COL] % 4 || m->len[S_SKV] % 8 || m->len[S_IDX] % (m->wide ? 3 : 2) ||
        m->len[S_KEYT] % 4 || m->len[S_KEYV] % 4)
        return -2;
    m->nodes = (int)(m->len[S_NODE] / 44), m->meshes = (int)(m->len[S_MESH] / 56), m->parts = (int)(m->len[S_PART] / 16);
    m->materials = (int)(m->len[S_MATL] / 20), m->textures = (int)(m->len[S_TEXR] / 24);
    m->animations = (int)(m->len[S_ANIM] / 16), m->channels = (int)(m->len[S_CHAN] / 16), m->skins = (int)(m->len[S_SKIN] / 12);
    m->vertices = m->len[S_POS] / 6, m->indices = m->len[S_IDX] / (m->wide ? 3u : 2u), m->keys = m->len[S_KEYT] / 4;
    if (m->nodes > 0xfffe || m->meshes > 0xfffe || m->parts > 0xfffe || m->materials > 0xfffe || m->textures > 0xfffe ||
        m->channels > 0xfffe || m->skins > 0xfffe)
        return -2;

    for (i = 0; i < m->nodes; i++) {
        const uint8_t *r = rec(m, S_NODE, 44, i);
        uint32_t p = u16(r + 4), me = u16(r + 6), sk = u16(r + 8);
        if (!ok_name(m, r) || (p != NONE16 && (int)p >= i) || (me != NONE16 && (int)me >= m->meshes) ||
            (sk != NONE16 && (int)sk >= m->skins) || r[10] > FLM_BOX || r[11] > 7 || (r[10] && me == NONE16))
            return -3;
    }
    for (i = 0; i < m->meshes; i++)
        if (!check_mesh(m, i))
            return -4;
    for (i = 0; i < m->materials; i++) {
        const uint8_t *r = rec(m, S_MATL, 20, i);
        if (!ok_name(m, r) || r[11] > 2 || (u16(r + 16) != NONE16 && (int)u16(r + 16) >= m->textures))
            return -5;
    }
    for (i = 0; i < m->textures; i++) {
        const uint8_t *r = rec(m, S_TEXR, 24, i);
        uint32_t w = u16(r + 4), h = u16(r + 6), pal = u16(r + 10), want;
        want = r[8] == 1 ? pal * 4 + w * h : w * h * (r[9] ? 4u : 3u);
        if (!ok_name(m, r) || r[8] > 1 || (r[8] == 1 && (pal < 1 || pal > 256)) || u32(r + 16) != want || r[23] > 1 ||
            (!r[23] && !fits(u32(r + 12), want, m->len[S_PIX])))
            return -6;
        if (r[8] == 1 && !r[23]) {     /* every texel names a colour of the palette (a shared texture's: in its file) */
            const uint8_t *px = m->s[S_PIX] + u32(r + 12) + pal * 4;
            uint32_t k;
            for (k = 0; k < w * h; k++)
                if (px[k] >= pal)
                    return -6;
        }
    }
    for (i = 0; i < m->channels; i++) {
        const uint8_t *r = rec(m, S_CHAN, 16, i);
        uint32_t k, n = u32(r + 8), nc = r[2] == FLM_ROTATION ? 4 : 3, per = nc * 4 * (r[3] == FLM_CUBIC ? 3u : 1u);
        if ((int)u16(r) >= m->nodes || r[2] > 2 || r[3] > 2 || !n || !fits(u32(r + 4), n, m->keys) ||
            n > m->len[S_KEYV] / per || !fits(u32(r + 12), n * per, m->len[S_KEYV]))
            return -7;
        for (k = 1; k < n; k++)        /* times never go back */
            if (u32(m->s[S_KEYT] + 4 * (u32(r + 4) + k)) < u32(m->s[S_KEYT] + 4 * (u32(r + 4) + k - 1)))
                return -7;
    }
    for (i = 0; i < m->animations; i++) {
        const uint8_t *r = rec(m, S_ANIM, 16, i);
        if (!ok_name(m, r) || !fits(u16(r + 4), u16(r + 6), (uint32_t)m->channels) || u32(r + 12) > 1)
            return -8;
    }
    for (i = 0; i < m->skins; i++) {
        const uint8_t *r = rec(m, S_SKIN, 12, i);
        uint32_t k, n = u16(r + 6), f = u32(r + 8);
        if (!ok_name(m, r) || (u16(r + 4) != NONE16 && (int)u16(r + 4) >= m->nodes) || !fits(f, n, m->len[S_JNTS] / 50))
            return -9;
        for (k = 0; k < n; k++)
            if ((int)u16(m->s[S_JNTS] + 50 * (f + k)) >= m->nodes)
                return -9;
    }
    return 0;
}

/* ---------------------------------------------------------------- the records */

void flm_node(const struct flm *m, int i, struct flm_node *n)
{
    const uint8_t *r = rec(m, S_NODE, 44, i);
    int k;

    n->name = name(m, r);
    n->parent = none16(u16(r + 4)), n->mesh = none16(u16(r + 6)), n->skin = none16(u16(r + 8));
    n->collider = r[10], n->motion = r[11];
    for (k = 0; k < 3; k++) n->rest.t[k] = (int32_t)u32(r + 12 + 4 * k);
    for (k = 0; k < 4; k++) n->rest.r[k] = (int16_t)u16(r + 24 + 2 * k);
    for (k = 0; k < 3; k++) n->rest.s[k] = (int32_t)u32(r + 32 + 4 * k);
}

int flm_find(const struct flm *m, const char *want)
{
    int i;

    for (i = 0; i < m->nodes; i++) {
        const char *a = name(m, rec(m, S_NODE, 44, i)), *b = want;
        while (*a && *a == *b) a++, b++;
        if (*a == *b)
            return i;
    }
    return FLM_NONE;
}

void flm_mesh(const struct flm *m, int i, struct flm_mesh *o)
{
    const uint8_t *r = rec(m, S_MESH, 56, i);

    o->name = name(m, r);
    o->first_part = (int)u16(r + 4), o->parts = (int)u16(r + 6);
    o->vertices = u32(r + 12);
    o->has = r[54];
}

void flm_part(const struct flm *m, int i, struct flm_part *o)
{
    const uint8_t *r = rec(m, S_PART, 16, i);
    int k;

    o->material = none16(u16(r));
    o->triangles = u32(r + 8) / 3;
    o->mesh = 0;
    for (k = 0; k < m->meshes; k++) {
        const uint8_t *me = rec(m, S_MESH, 56, k);
        if (i >= (int)u16(me + 4) && i < (int)(u16(me + 4) + u16(me + 6)))
            o->mesh = k;
    }
}

void flm_material(const struct flm *m, int i, struct flm_material *o)
{
    const uint8_t *r = rec(m, S_MATL, 20, i);
    int k;

    o->name = name(m, r);
    for (k = 0; k < 4; k++) o->base[k] = r[4 + k];
    for (k = 0; k < 3; k++) o->emissive[k] = r[8 + k];
    o->alpha = r[11], o->cutoff = r[12], o->metallic = r[13], o->roughness = r[14], o->flags = r[15];
    o->texture = none16(u16(r + 16));
}

void flm_texture(const struct flm *m, int i, struct flm_texture *o)
{
    const uint8_t *r = rec(m, S_TEXR, 24, i);

    o->name = name(m, r);
    o->w = (int)u16(r + 4), o->h = (int)u16(r + 6);
    o->palette = r[8] == 1 ? (int)u16(r + 10) : 0;
    o->alpha = r[9];
    o->wrap_s = r[20], o->wrap_t = r[21], o->filter = r[22];
    o->shared = r[23];
}

void flm_anim(const struct flm *m, int i, struct flm_anim *o)
{
    const uint8_t *r = rec(m, S_ANIM, 16, i);

    o->name = name(m, r);
    o->first = (int)u16(r + 4), o->channels = (int)u16(r + 6);
    o->length = u32(r + 8);
    o->loop = (int)u32(r + 12);
}

void flm_channel(const struct flm *m, int i, struct flm_channel *o)
{
    const uint8_t *r = rec(m, S_CHAN, 16, i);

    o->node = (int)u16(r), o->path = r[2], o->interp = r[3];
    o->keys = u32(r + 8);
}

void flm_skin(const struct flm *m, int i, struct flm_skin *o)
{
    const uint8_t *r = rec(m, S_SKIN, 12, i);

    o->name = name(m, r);
    o->skeleton = none16(u16(r + 4));
    o->joints = (int)u16(r + 6);
}

int flm_joint(const struct flm *m, int s, int k, int32_t ib[12])
{
    const uint8_t *j = m->s[S_JNTS] + 50 * (u32(rec(m, S_SKIN, 12, s) + 8) + (uint32_t)k);
    int e;

    for (e = 0; e < 12; e++)
        ib[e] = (int32_t)u32(j + 2 + 4 * e);
    return (int)u16(j);
}

/* ---------------------------------------------------------------- vertices and triangles */

void flm_vertex(const struct flm *m, int mesh, uint32_t i, struct flm_vertex *v)
{
    const uint8_t *r = rec(m, S_MESH, 56, mesh), *s;
    uint32_t n, at;
    int k, has = r[54];

    n = m->vertices, at = u32(r + 8) + i, s = m->s[S_POS];
    for (k = 0; k < 3; k++) {
        uint32_t q = (uint32_t)s[2 * k * n + at] | (uint32_t)s[2 * k * n + n + at] << 8;
        v->p[k] = (int32_t)((int64_t)(int32_t)u32(r + 32 + 4 * k) + ((int64_t)q << r[52]));
    }
    for (k = 0; k < 3; k++) v->n[k] = 0;
    for (k = 0; k < 2; k++) v->t[k] = 0;
    for (k = 0; k < 4; k++) v->c[k] = 255, v->j[k] = 0, v->w[k] = 0;
    if (has & FLM_HAS_NORMALS)
        for (n = m->len[S_NRM] / 3, at = u32(r + 16) + i, k = 0; k < 3; k++)
            v->n[k] = (int8_t)m->s[S_NRM][k * n + at];
    if (has & FLM_HAS_TEXCOORDS)
        for (n = m->len[S_UV] / 4, at = u32(r + 20) + i, s = m->s[S_UV], k = 0; k < 2; k++) {
            uint32_t q = (uint32_t)s[2 * k * n + at] | (uint32_t)s[2 * k * n + n + at] << 8;
            v->t[k] = (int32_t)((int64_t)(int32_t)u32(r + 44 + 4 * k) + ((int64_t)q << r[53]));
        }
    if (has & FLM_HAS_COLOURS)
        for (n = m->len[S_COL] / 4, at = u32(r + 24) + i, k = 0; k < 4; k++)
            v->c[k] = m->s[S_COL][k * n + at];
    if (has & FLM_HAS_SKIN)
        for (n = m->len[S_SKV] / 8, at = u32(r + 28) + i, k = 0; k < 4; k++)
            v->j[k] = m->s[S_SKV][k * n + at], v->w[k] = m->s[S_SKV][(k + 4) * n + at];
}

void flm_walk(const struct flm *m, int part, struct flm_walk *w)
{
    const uint8_t *p = rec(m, S_PART, 16, part);

    w->lo = m->s[S_IDX], w->hi = w->lo + m->indices, w->top = m->wide ? w->hi + m->indices : 0;
    w->at = u32(p + 4), w->end = w->at + u32(p + 8), w->hw = u32(p + 12);
}

/* each index is coded against the vertices seen so far in its mesh, hw:
   hw - index, so a vertex used for the first time is 0 */
int flm_next(struct flm_walk *w, uint32_t v[3])
{
    int c;

    if (w->at >= w->end)
        return 0;
    for (c = 0; c < 3; c++, w->at++) {
        uint32_t code = (uint32_t)w->lo[w->at] | (uint32_t)w->hi[w->at] << 8 | (w->top ? (uint32_t)w->top[w->at] << 16 : 0);
        v[c] = w->hw - code;
        if (!code)
            w->hw++;
    }
    return 1;
}

/* ---------------------------------------------------------------- textures */

/* a texture's pixels: its model's, or the shared file's texture its record
   names; 0 while no shared file is given */
static const uint8_t *pixels(const struct flm *m, const uint8_t *r)
{
    if (!r[23])
        return m->s[S_PIX] + u32(r + 12);
    if (!m->shared)
        return 0;
    return m->shared->s[S_PIX] + u32(rec(m->shared, S_TEXR, 24, (int)u32(r + 12)) + 12);
}

int flm_share(struct flm *m, const struct flm *shared)
{
    int i;

    for (i = 0; i < m->textures; i++) {
        const uint8_t *r = rec(m, S_TEXR, 24, i), *t;
        if (!r[23])
            continue;
        if (u32(r + 12) >= (uint32_t)shared->textures)
            return -1;
        t = rec(shared, S_TEXR, 24, (int)u32(r + 12));
        if (t[23] || u32(t + 4) != u32(r + 4) || u32(t + 8) != u32(r + 8))   /* its size, kind and colours */
            return -1;
    }
    m->shared = shared;
    return 0;
}

uint32_t flm_texel(const struct flm *m, int tex, int x, int y)
{
    const uint8_t *r = rec(m, S_TEXR, 24, tex), *px = pixels(m, r);
    uint32_t w = u16(r + 4), h = u16(r + 6), pal = u16(r + 10), c, k;
    uint8_t ch[4] = { 0, 0, 0, 255 };
    int i;

    if (!px)
        return 0;
    if (r[8] == 1) {
        c = u32(px + 4 * px[pal * 4 + (uint32_t)y * w + (uint32_t)x]);   /* R, G, B, A in its bytes */
        return (c & 0xff00ff00) | (c & 0xff) << 16 | (c >> 16 & 0xff);
    }
    for (i = 0; i < (r[9] ? 4 : 3); i++) {
        const uint8_t *row = px + (uint32_t)i * w * h + (uint32_t)y * w;
        uint8_t s = 0;
        for (k = 0; k <= (uint32_t)x; k++)
            s = (uint8_t)(s + row[k]);
        ch[i] = s;
    }
    return (uint32_t)ch[3] << 24 | (uint32_t)ch[0] << 16 | (uint32_t)ch[1] << 8 | ch[2];
}

void flm_pixels(const struct flm *m, int tex, uint32_t *out)
{
    const uint8_t *r = rec(m, S_TEXR, 24, tex), *px = pixels(m, r);
    uint32_t w = u16(r + 4), h = u16(r + 6), x, y;
    int i;

    if (r[8] == 1 || !px) {
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++)
                out[y * w + x] = flm_texel(m, tex, (int)x, (int)y);
        return;
    }
    for (x = 0; x < w * h; x++)
        out[x] = r[9] ? 0 : 0xff000000u;
    for (i = 0; i < (r[9] ? 4 : 3); i++)
        for (y = 0; y < h; y++) {
            const uint8_t *row = px + (uint32_t)i * w * h + y * w;
            uint8_t s = 0;
            int sh = i == 3 ? 24 : 16 - 8 * i;
            for (x = 0; x < w; x++) {
                s = (uint8_t)(s + row[x]);
                out[y * w + x] |= (uint32_t)s << sh;
            }
        }
}

/* ---------------------------------------------------------------- animation */

static int nc_of(int path) { return path == FLM_ROTATION ? 4 : 3; }

uint32_t flm_key(const struct flm *m, int c, uint32_t k, int32_t *value)
{
    const uint8_t *r = rec(m, S_CHAN, 16, c);
    uint32_t per = (uint32_t)nc_of(r[2]) * (r[3] == FLM_CUBIC ? 3u : 1u), e;

    for (e = 0; e < per; e++)
        value[e] = (int32_t)u32(m->s[S_KEYV] + u32(r + 12) + 4 * (k * per + e));
    return u32(m->s[S_KEYT] + 4 * (u32(r + 4) + k));
}

static uint32_t isqrt(uint64_t x)
{
    uint64_t r = 0, b = (uint64_t)1 << 62;

    while (b > x) b >>= 2;
    while (b) {
        if (x >= r + b) { x -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
        b >>= 2;
    }
    return (uint32_t)r;
}

/* a quaternion of any length, to Q14 and unit length; none at all is no turn */
static void unit(const int64_t q[4], int16_t out[4])
{
    int64_t s = 0, l, h;
    int k, sh = 0;

    for (k = 0; k < 4; k++) {
        int64_t a = q[k] < 0 ? -q[k] : q[k];
        while ((a >> sh) > 0x3fffffff) sh++;
    }
    for (k = 0; k < 4; k++) s += (q[k] >> sh) * (q[k] >> sh);
    l = isqrt((uint64_t)s);
    if (!l) {
        out[0] = out[1] = out[2] = 0, out[3] = 16384;
        return;
    }
    for (k = 0; k < 4; k++) {
        h = (q[k] >> sh) * 16384;
        h = (h + (h < 0 ? -l / 2 : l / 2)) / l;
        out[k] = (int16_t)(h > 16384 ? 16384 : h < -16384 ? -16384 : h);
    }
}

void flm_rest(const struct flm *m, struct flm_trs *pose)
{
    struct flm_node n;
    int i;

    for (i = 0; i < m->nodes; i++) {
        flm_node(m, i, &n);
        pose[i] = n.rest;
    }
}

static int64_t lerp(int64_t a, int64_t b, int64_t f) { return a + (((b - a) * f + 32768) >> 16); }

void flm_pose(const struct flm *m, int anim, uint32_t t, struct flm_trs *pose)
{
    const uint8_t *a = rec(m, S_ANIM, 16, anim);
    int c, e;

    for (c = u16(a + 4); c < (int)(u16(a + 4) + u16(a + 6)); c++) {
        const uint8_t *r = rec(m, S_CHAN, 16, c);
        int path = r[2], interp = r[3], nc = nc_of(path);
        uint32_t n = u32(r + 8), k = 0, lo = 0, hi = n - 1;
        int32_t v0[12], v1[12];
        int64_t out[4];
        struct flm_trs *p = pose + u16(r);
        uint32_t t0, t1;

        while (lo < hi) {              /* the last key at or before t */
            uint32_t mid = (lo + hi + 1) / 2;
            if (flm_key(m, c, mid, v0) <= t) lo = mid; else hi = mid - 1;
        }
        k = lo;
        t0 = flm_key(m, c, k, v0);
        if (interp == FLM_CUBIC)       /* the value sits between its tangents */
            for (e = 0; e < nc; e++) v0[e] = v0[nc + e];
        if (t <= t0 || k + 1 >= n || interp == FLM_STEP) {
            for (e = 0; e < nc; e++) out[e] = v0[e];
        } else {
            int64_t f, d;
            t1 = flm_key(m, c, k + 1, v1);
            d = (int64_t)t1 - t0;
            f = d ? ((int64_t)(t - t0) << 16) / d : 0;
            if (interp == FLM_LINEAR) {
                int64_t dot = 0;
                for (e = 0; e < nc; e++) dot += (int64_t)v0[e] * v1[e];
                for (e = 0; e < nc; e++)   /* the nearer way round */
                    out[e] = lerp(v0[e], path == FLM_ROTATION && dot < 0 ? -(int64_t)v1[e] : v1[e], f);
            } else {                   /* Hermite: v0's out-tangent, v1's in-tangent, each times the gap */
                int32_t w0[12];
                int64_t f2 = (f * f) >> 16, f3 = (f2 * f) >> 16;
                int64_t h00 = 2 * f3 - 3 * f2 + 65536, h10 = f3 - 2 * f2 + f, h01 = -2 * f3 + 3 * f2, h11 = f3 - f2;
                flm_key(m, c, k, w0);
                d = d > 0x7fffffff ? 0x7fffffff : d;
                for (e = 0; e < nc; e++) {   /* tangents past 2^40 are no model's: held there, not overflowed */
                    int64_t m0 = ((int64_t)w0[2 * nc + e] * d) >> 16, m1 = ((int64_t)v1[e] * d) >> 16;
                    m0 = m0 > ((int64_t)1 << 40) ? (int64_t)1 << 40 : m0 < -((int64_t)1 << 40) ? -((int64_t)1 << 40) : m0;
                    m1 = m1 > ((int64_t)1 << 40) ? (int64_t)1 << 40 : m1 < -((int64_t)1 << 40) ? -((int64_t)1 << 40) : m1;
                    out[e] = (h00 * w0[nc + e] + h10 * m0 + h01 * v1[nc + e] + h11 * m1 + 32768) >> 16;
                }
            }
        }
        if (path == FLM_ROTATION)
            unit(out, p->r);
        else
            for (e = 0; e < 3; e++) {
                int64_t v = out[e] > 0x7fffffff ? 0x7fffffff : out[e] < -0x7fffffff ? -0x7fffffff : out[e];
                if (path == FLM_TRANSLATION) p->t[e] = (int32_t)v; else p->s[e] = (int32_t)v;
            }
    }
}

void flm_mix(const struct flm *m, struct flm_trs *pose, const struct flm_trs *to, uint32_t f)
{
    int i, e;

    if (!f)                            /* none of to: pose as it is, not normalized again */
        return;
    for (i = 0; i < m->nodes; i++) {
        if (f >= 65536) {              /* all of it: to as it is */
            pose[i] = to[i];
            continue;
        }
        struct flm_trs *a = pose + i;
        const struct flm_trs *b = to + i;
        int64_t q[4], dot = 0;
        for (e = 0; e < 3; e++) {
            a->t[e] = (int32_t)lerp(a->t[e], b->t[e], f);
            a->s[e] = (int32_t)lerp(a->s[e], b->s[e], f);
        }
        for (e = 0; e < 4; e++)
            dot += (int64_t)a->r[e] * b->r[e];
        for (e = 0; e < 4; e++)        /* the nearer way round */
            q[e] = lerp(a->r[e], dot < 0 ? -(int64_t)b->r[e] : b->r[e], f);
        unit(q, a->r);
    }
}

/* ---------------------------------------------------------------- matrices */

static int32_t q16(int64_t v) { return (int32_t)((v + 32768) >> 16); }

/* a row of a times a column, to Q16, plus add: wrapping, not overflowing,
   where a damaged or absurd model's numbers pass 2^31 */
static int32_t row(const int32_t *a, int32_t x, int32_t y, int32_t z, int32_t add)
{
    uint64_t s = (uint64_t)((int64_t)a[0] * x) + (uint64_t)((int64_t)a[1] * y) + (uint64_t)((int64_t)a[2] * z) + 32768;
    return (int32_t)(uint32_t)((uint64_t)((int64_t)s >> 16) + (uint32_t)add);
}

void flm_matrix(const struct flm_trs *a, int32_t o[12])
{
    int64_t x = a->r[0], y = a->r[1], z = a->r[2], w = a->r[3];   /* Q14: products Q28, to Q16 by 12 */
    int64_t R[9];
    int r, c;

    R[0] = 65536 - ((2 * (y * y + z * z) + 2048) >> 12), R[1] = (2 * (x * y - z * w) + 2048) >> 12, R[2] = (2 * (x * z + y * w) + 2048) >> 12;
    R[3] = (2 * (x * y + z * w) + 2048) >> 12, R[4] = 65536 - ((2 * (x * x + z * z) + 2048) >> 12), R[5] = (2 * (y * z - x * w) + 2048) >> 12;
    R[6] = (2 * (x * z - y * w) + 2048) >> 12, R[7] = (2 * (y * z + x * w) + 2048) >> 12, R[8] = 65536 - ((2 * (x * x + y * y) + 2048) >> 12);
    for (r = 0; r < 3; r++) {
        for (c = 0; c < 3; c++)
            o[r * 4 + c] = q16(R[r * 3 + c] * a->s[c]);
        o[r * 4 + 3] = a->t[r];
    }
}

void flm_mul(const int32_t a[12], const int32_t b[12], int32_t o[12])
{
    int32_t t[12];
    int r, c;

    for (r = 0; r < 3; r++)
        for (c = 0; c < 4; c++)
            t[r * 4 + c] = row(a + r * 4, b[c], b[4 + c], b[8 + c], c == 3 ? a[r * 4 + 3] : 0);
    for (r = 0; r < 12; r++)
        o[r] = t[r];
}

void flm_world(const struct flm *m, const struct flm_trs *pose, int32_t (*out)[12])
{
    int i;

    for (i = 0; i < m->nodes; i++) {
        uint32_t p = u16(rec(m, S_NODE, 44, i) + 4);
        flm_matrix(pose + i, out[i]);
        if (p != NONE16)
            flm_mul(out[p], out[i], out[i]);
    }
}

void flm_invert(const int32_t a[12], int32_t out[12])
{
    int64_t c[9], det;
    int32_t o[12];
    int r, k;

    c[0] = (int64_t)a[5] * a[10] - (int64_t)a[6] * a[9], c[1] = (int64_t)a[6] * a[8] - (int64_t)a[4] * a[10];
    c[2] = (int64_t)a[4] * a[9] - (int64_t)a[5] * a[8], c[3] = (int64_t)a[2] * a[9] - (int64_t)a[1] * a[10];
    c[4] = (int64_t)a[0] * a[10] - (int64_t)a[2] * a[8], c[5] = (int64_t)a[1] * a[8] - (int64_t)a[0] * a[9];
    c[6] = (int64_t)a[1] * a[6] - (int64_t)a[2] * a[5], c[7] = (int64_t)a[2] * a[4] - (int64_t)a[0] * a[6];
    c[8] = (int64_t)a[0] * a[5] - (int64_t)a[1] * a[4];
    det = (a[0] * c[0] + a[1] * c[1] + a[2] * c[2]) >> 16;   /* Q32 */
    for (r = 0; r < 12; r++)
        o[r] = r % 5 == 0 ? 65536 : 0;
    if (det)
        for (r = 0; r < 3; r++) {
            for (k = 0; k < 3; k++)
                o[r * 4 + k] = (int32_t)(c[k * 3 + r] * 65536 / det);
            o[r * 4 + 3] = (int32_t)(-((int64_t)o[r * 4] * a[3] + (int64_t)o[r * 4 + 1] * a[7] + (int64_t)o[r * 4 + 2] * a[11]) >> 16);
        }
    for (r = 0; r < 12; r++)
        out[r] = o[r];
}

void flm_apply(const int32_t a[12], const int32_t p[3], int32_t o[3])
{
    int32_t t[3];
    int r;

    for (r = 0; r < 3; r++)
        t[r] = row(a + r * 4, p[0], p[1], p[2], a[r * 4 + 3]);
    for (r = 0; r < 3; r++)
        o[r] = t[r];
}

/* ---------------------------------------------------------------- versions 3 and 4 */

/* Version 3, and version 4, unpacked into version 2 (FORMAT.md;
   tests/reference.py's unpack3 and unpack4). It reads nothing outside the
   bytes given and writes nothing outside the room; what it makes,
   flm_open then checks as any model. */

#define S_GIVEN FLM_SECTIONS
#define S_TABLE (FLM_SECTIONS + 1)

struct v3 { const uint8_t *s[FLM_SECTIONS + 2]; uint32_t len[FLM_SECTIONS + 2]; int wide, four; };

static int open3(struct v3 *f, const uint8_t *b, uint32_t size)
{
    uint32_t n, at, i;

    if (size < 8 || b[0] != 'F' || b[1] != 'L' || b[2] != 'M' || b[3] != 'D' || (u16(b + 4) != 3 && u16(b + 4) != 4) || u16(b + 6) > 1)
        return 0;
    f->four = u16(b + 4) == 4, f->wide = b[6] & 1;
    n = FLM_SECTIONS + 1 + (uint32_t)f->four, at = 8 + 4 * n;
    if (size < at)
        return 0;
    f->s[S_TABLE] = b + size, f->len[S_TABLE] = 0;
    for (i = 0; i < n; i++) {
        uint32_t l = u32(b + 8 + 4 * i);
        if (l > size - at)
            return 0;
        f->s[i] = b + at, f->len[i] = l;
        at += l;
    }
    return at == size && !(f->len[S_MESH] % 56) && !(f->len[S_PART] % 16) && !(f->len[S_ANIM] % 16) && !(f->len[S_CHAN] % 8) &&
           (f->four || (!(f->len[S_POS] % 6) && !(f->len[S_COL] % 4))) && !(f->len[S_NRM] % 3) && !(f->len[S_UV] % 4) &&
           !(f->len[S_SKV] % 8) && !(f->len[S_IDX] % (f->wide ? 3u : 2u)) && !(f->len[S_KEYT] % 4) && !(f->len[S_KEYV] % 4) &&
           !(f->len[S_GIVEN] % 5);
}

/* the work a flat mesh of vc corners and v2 vertices needs: a word a
   corner and a vertex, and in version 4 its corners' positions (6 bytes
   each) and colours (4) as they are */
static uint64_t flat_words(const struct v3 *f, const uint8_t *r, uint32_t vc, uint32_t v2)
{
    return (uint64_t)vc + v2 + (f->four ? ((uint64_t)6 * vc + 3) / 4 + (r[54] & 4 ? vc : 0) : 0);
}

/* the version 2 file's vertices in each stream (positions, normals,
   texcoords, colours, skinning), its bytes, and the work its largest flat
   mesh needs: 0 if damaged or too big */
static uint32_t sizes2(const struct v3 *f, uint32_t nv[5], int *wide, uint32_t *words)
{
    uint64_t total = HEAD, w;
    uint32_t i, k;

    for (k = 0; k < 5; k++) nv[k] = 0;
    *wide = 0, *words = 0;
    for (i = 0; i < f->len[S_MESH] / 56; i++) {
        const uint8_t *r = f->s[S_MESH] + 56 * i;
        uint32_t n = r[54] & 16 ? u32(r + 16) : u32(r + 12);
        if (r[54] & 16) {
            w = flat_words(f, r, u32(r + 12), n);
            if (w > 0x3fffffff) return 0;
            *words = (uint32_t)w > *words ? (uint32_t)w : *words;
        }
        for (k = 0; k < 5; k++)
            if (k == 0 || r[54] >> (k - 1) & 1) {
                if (n > 0xffffffffu - nv[k]) return 0;
                nv[k] += n;
            }
        *wide |= n > 65536;
    }
    for (k = 0; k < FLM_SECTIONS; k++)
        total += k == S_CHAN ? 2 * (uint64_t)f->len[k] : k < S_POS || k > S_IDX ? f->len[k] : 0;
    total += 6 * (uint64_t)nv[0] + 3 * (uint64_t)nv[1] + 4 * (uint64_t)nv[2] + 4 * (uint64_t)nv[3] + 8 * (uint64_t)nv[4];
    total += (uint64_t)(f->len[S_IDX] / (f->wide ? 3 : 2)) * (*wide ? 3 : 2);
    return total > 0x7fffffff ? 0 : (uint32_t)total;
}

uint32_t flm_unpacked(const void *data, uint32_t size, uint32_t *words)
{
    struct v3 f;
    uint32_t nv[5];
    int wide;

    *words = 0;
    return open3(&f, data, size) ? sizes2(&f, nv, &wide, words) : 0;
}

/* Version 4's positions and colours (FORMAT.md): where each plane starts,
   and how far each has been read. */
struct v4 {
    const uint8_t *low[3], *high[3], *count, *step[2], *size[2], *pal[3], *col[5];
    uint32_t nt, ne, np, nq, hat[3], ti, ei, raw, wat, pi, qe;
};

static uint32_t zz8(uint32_t z) { return z >> 1 ^ (uint32_t)-(int32_t)(z & 1); }

/* where version 4's planes start, each checked to fit its section, with
   ns vertices in the positions and nc in the colours: 0 if damaged */
static int open4(const struct v3 *f, struct v4 *c, uint32_t ns, uint32_t nc)
{
    uint64_t nh[3] = { 0, 0, 0 }, raw = 0, wide = 0, at;
    uint32_t mi, k, nm = f->len[S_MESH] / 56, pi = 0;
    const uint8_t *tb = f->s[S_TABLE];

    for (k = 0; k < sizeof *c; k++) ((uint8_t *)c)[k] = 0;
    for (mi = 0; mi < nm; mi++) {
        const uint8_t *r = f->s[S_MESH] + 56 * mi;
        if (r[55] > 15 || (r[55] & 8 && !(r[54] & 4)))
            return 0;
        for (k = 0; k < 3; k++)
            c->nt += r[55] >> k & 1, nh[k] += r[55] >> k & 1 ? 0 : u32(r + 12);
        c->np += r[55] >> 3 & 1;
        raw += r[54] & 4 && !(r[55] & 8) ? u32(r + 12) : 0;
    }
    if (c->nt > f->len[S_TABLE])
        return 0;
    for (k = 0; k < c->nt; k++) c->ne += tb[k] + 1u;
    at = c->nt + 2 * (uint64_t)c->ne;
    if (at + 2 * (uint64_t)c->np > f->len[S_TABLE])
        return 0;
    c->count = tb, c->step[0] = tb + c->nt, c->step[1] = c->step[0] + c->ne;
    c->size[0] = tb + at, c->size[1] = c->size[0] + c->np;
    for (mi = 0; mi < nm; mi++) {
        const uint8_t *r = f->s[S_MESH] + 56 * mi;
        if (r[55] & 8) {
            uint32_t n = (c->size[0][pi] | (uint32_t)c->size[1][pi] << 8) + 1;
            c->nq += n, pi++;
            wide += n > 256 ? u32(r + 12) : 0;
        }
    }
    at += 2 * (uint64_t)c->np;
    if (at + 3 * (uint64_t)c->nq != f->len[S_TABLE] || 3 * (uint64_t)ns + nh[0] + nh[1] + nh[2] != f->len[S_POS] ||
        2 * (uint64_t)nc + 2 * raw + wide != f->len[S_COL])
        return 0;
    for (k = 0; k < 3; k++) c->pal[k] = tb + at + (uint64_t)k * c->nq;
    for (at = 0, k = 0; k < 3; k++)
        c->low[k] = f->s[S_POS] + at, c->high[k] = c->low[k] + ns, at += ns + nh[k];
    c->col[0] = f->s[S_COL], c->col[1] = c->col[0] + nc, c->col[2] = c->col[1] + raw, c->col[3] = c->col[2] + raw;
    c->col[4] = c->col[3] + wide;
    return 1;
}

/* a mesh's vc positions on axis k, from vertex at of the stream, version
   4's into version 2's bytes: lo and hi, each its own plane. 0, or -2 if
   damaged */
static int axis4(struct v4 *c, int tabled, int k, uint32_t at, uint32_t vc, uint8_t *lo, uint8_t *hi)
{
    uint16_t table[256];
    uint32_t i, n, j = 0, v = 0;

    if (!tabled) {
        for (i = 0; i < vc; i++) lo[i] = c->low[k][at + i], hi[i] = c->high[k][c->hat[k] + i];
        c->hat[k] += vc;
        return 0;
    }
    if (c->ti >= c->nt)
        return -2;
    n = c->count[c->ti++] + 1u;
    for (i = 0; i < n; i++, c->ei++)
        table[i] = (uint16_t)(v = (v + (c->step[0][c->ei] | (uint32_t)c->step[1][c->ei] << 8)) & 0xffff);
    for (i = 0; i < vc; i++) {
        j = (j + zz8(c->low[k][at + i])) & 255;
        if (j >= n)
            return -2;
        lo[i] = (uint8_t)table[j], hi[i] = (uint8_t)(table[j] >> 8);
    }
    return 0;
}

/* a mesh's vc colours, from vertex at of the stream, version 4's into
   version 2's four planes, n bytes apart from out: 0, or -2 if damaged */
static int colour4(struct v4 *c, int paletted, uint32_t at, uint32_t vc, uint8_t *out, uint32_t n)
{
    uint32_t i, k, size, j;

    if (!paletted) {
        for (i = 0; i < vc; i++)
            out[i] = c->col[0][at + i], out[n + i] = c->col[1][c->raw + i], out[2 * n + i] = c->col[2][c->raw + i];
        c->raw += vc;
    } else {
        if (c->pi >= c->np)
            return -2;
        size = (c->size[0][c->pi] | (uint32_t)c->size[1][c->pi] << 8) + 1;
        for (i = 0; i < vc; i++) {
            j = c->col[0][at + i] | (size > 256 ? (uint32_t)c->col[3][c->wat + i] << 8 : 0);
            if (j >= size)
                return -2;
            for (k = 0; k < 3; k++) out[k * n + i] = c->pal[k][c->qe + j];
        }
        c->wat += size > 256 ? vc : 0, c->qe += size, c->pi++;
    }
    for (i = 0; i < vc; i++) out[3 * n + i] = c->col[4][at + i];
    return 0;
}

/* a face's normal, worked out from its corners' u16 positions: the cross
   product, made small enough to square in 64 bits, each axis over its
   length, rounded to Q7 (floor((254 x + l) / 2l)) */
static void derive(const uint32_t q[3][3], int8_t n[3])
{
    int64_t e[3], g[3], x[3], big;
    uint64_t s = 0, l;
    int k;

    for (k = 0; k < 3; k++) e[k] = (int64_t)q[1][k] - q[0][k], g[k] = (int64_t)q[2][k] - q[0][k];
    x[0] = e[1] * g[2] - e[2] * g[1], x[1] = e[2] * g[0] - e[0] * g[2], x[2] = e[0] * g[1] - e[1] * g[0];
    for (;;) {
        for (big = 0, k = 0; k < 3; k++) big |= x[k] < 0 ? -x[k] : x[k];
        if (big < (int64_t)1 << 30)
            break;
        for (k = 0; k < 3; k++) x[k] >>= 1;
    }
    for (k = 0; k < 3; k++) s += (uint64_t)(x[k] * x[k]);
    l = isqrt(s);
    for (k = 0; k < 3; k++) {
        int64_t num = 254 * x[k] + (int64_t)l, d = 2 * (int64_t)l, v;
        v = !l ? 0 : num >= 0 ? num / d : -((-num + d - 1) / d);
        n[k] = (int8_t)(v > 127 ? 127 : v < -127 ? -127 : v);
    }
}

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24); }
static uint32_t plane32(const uint8_t *s, uint32_t n, uint32_t i) { return s[i] | (uint32_t)s[n + i] << 8 | (uint32_t)s[2 * n + i] << 16 | (uint32_t)s[3 * n + i] << 24; }

int flm_unpack(const void *data, uint32_t size, void *room, uint32_t cap, uint32_t *work, uint32_t words)
{
    struct v3 f;
    struct v4 c;
    uint8_t *o = room, *at, *s2[FLM_SECTIONS];
    uint32_t nv[5], n3[5], want, need, i, k, ci, mi, ni3, ni2, nm, run3[5] = { 0 }, run2[5] = { 0 };
    uint32_t ng, g = 0, face = 0, nextface, nk3, nval3, kat = 0, vat = 0, ca = 0, pat = 0, iat = 0;
    int wide;
    static const uint8_t bytes[5] = { 6, 3, 4, 4, 8 };
    static const int sec[5] = { S_POS, S_NRM, S_UV, S_COL, S_SKV };

    if (!open3(&f, data, size) || !(want = sizes2(&f, nv, &wide, &need)) || want > cap || need > words)
        return -1;
    for (k = 0; k < 5; k++) n3[k] = f.len[sec[k]] / bytes[k];
    nm = f.len[S_MESH] / 56;
    if (f.four) {                      /* version 4's positions and colours: each mesh's vertices, counted */
        uint64_t ns = 0, nc = 0;
        for (mi = 0; mi < nm; mi++) {
            const uint8_t *r = f.s[S_MESH] + 56 * mi;
            ns += u32(r + 12), nc += r[54] & 4 ? u32(r + 12) : 0;
        }
        if (ns > 0xffffffff || !open4(&f, &c, (uint32_t)ns, (uint32_t)nc))
            return -2;
        n3[0] = (uint32_t)ns, n3[3] = (uint32_t)nc;
    }
    ni3 = f.len[S_IDX] / (f.wide ? 3 : 2), ni2 = wide ? 3 : 2;
    ng = f.len[S_GIVEN] / 5, nextface = ng ? f.s[S_GIVEN][0] | (uint32_t)f.s[S_GIVEN][ng] << 8 : 0xffffffff;
    nk3 = f.len[S_KEYT] / 4, nval3 = f.len[S_KEYV] / 4;

    /* the header, then every section where it goes, those that do not change copied */
    o[0] = 'F', o[1] = 'L', o[2] = 'M', o[3] = 'D', o[4] = 2, o[5] = 0, o[6] = (uint8_t)(wide != 0), o[7] = 0;
    for (at = o + HEAD, k = 0; k < FLM_SECTIONS; k++) {
        uint32_t l = k == S_CHAN ? 2 * f.len[k] : k == S_IDX ? ni3 * ni2 : k >= S_POS && k < S_IDX ? nv[k - S_POS] * bytes[k - S_POS] : f.len[k];
        put32(o + 8 + 4 * k, l);
        s2[k] = at;
        if (k != S_CHAN && k != S_KEYT && k != S_KEYV && (k < S_POS || k > S_IDX))
            for (i = 0; i < l; i++) at[i] = f.s[k][i];
        at += l;
    }
    for (i = 0; i < ni3; i++) {        /* the indices as they are, a flat mesh's then made again */
        uint32_t code = f.s[S_IDX][i] | (uint32_t)f.s[S_IDX][ni3 + i] << 8 | (f.wide ? (uint32_t)f.s[S_IDX][2 * ni3 + i] << 16 : 0);
        for (k = 0; k < ni2; k++) s2[S_IDX][k * ni3 + i] = (uint8_t)(code >> 8 * k);
    }

    for (mi = 0; mi < nm; mi++) {
        const uint8_t *r = f.s[S_MESH] + 56 * mi;
        uint8_t *r2 = s2[S_MESH] + 56 * mi;
        uint32_t has = r[54], how = f.four ? r[55] : 0, vc = u32(r + 12), v2 = has & 16 ? u32(r + 16) : vc;
        uint32_t p0 = f.four ? pat : u16(r + 4), np = u16(r + 6), seen = 0, p;
        const uint8_t *src[5];
        uint32_t sn[5], sa[5];
        r2[4] = (uint8_t)p0, r2[5] = (uint8_t)(p0 >> 8);
        put32(r2 + 8, run2[0]), put32(r2 + 12, v2);
        for (k = 1; k < 5; k++)
            if (has >> (k - 1) & 1) put32(r2 + 12 + 4 * k, run2[k]);
            else if (f.four) put32(r2 + 12 + 4 * k, NONE32);
        r2[54] = (uint8_t)(has & 15);
        if (f.four)
            r2[55] = 0;
        for (k = 0; k < 5; k++) {      /* its vertices are where version 3 has them */
            if ((k == 0 || has >> (k - 1) & 1) && (k != 1 || !(has & 16)) && vc > n3[k] - run3[k])
                return -2;
            src[k] = f.s[sec[k]], sn[k] = n3[k], sa[k] = run3[k];
        }
        if (p0 + np > f.len[S_PART] / 16)
            return -2;
        pat = p0 + np;
        if (!(has & 16)) {
            for (k = 0; k < 5; k++)
                if (k == 0 || has >> (k - 1) & 1) {
                    uint32_t e;
                    if (f.four && k == 0) {
                        for (e = 0; e < 3; e++)
                            if (axis4(&c, how >> e & 1, (int)e, run3[0], vc, s2[S_POS] + 2 * e * nv[0] + run2[0],
                                      s2[S_POS] + (2 * e + 1) * nv[0] + run2[0]))
                                return -2;
                    } else if (f.four && k == 3) {
                        if (colour4(&c, how >> 3 & 1, run3[3], vc, s2[S_COL] + run2[3], nv[3]))
                            return -2;
                    } else
                        for (e = 0; e < bytes[k]; e++)
                            for (i = 0; i < vc; i++)
                                s2[sec[k]][e * nv[k] + run2[k] + i] = f.s[sec[k]][e * n3[k] + run3[k] + i];
                    run3[k] += vc, run2[k] += vc;
                }
            for (p = p0; f.four && p < p0 + np; p++) {   /* version 4's parts: where their indices start, and the vertices before */
                uint32_t n = u32(f.s[S_PART] + 16 * p + 8);
                if (n > ni3 - iat)
                    return -2;
                put32(s2[S_PART] + 16 * p + 4, iat), put32(s2[S_PART] + 16 * p + 12, seen);
                for (i = iat; i < iat + n; i++)
                    seen += !(s2[S_IDX][i] | s2[S_IDX][ni3 + i] | (ni2 > 2 ? s2[S_IDX][2 * ni3 + i] : 0));
                iat += n;
            }
            continue;
        }
        {   /* flat: each face's corners, its normal worked out or given, a vertex for each corner and normal, once */
            uint32_t *head = work, *next = work + vc, made = 0, e, v;
            if (f.four) {              /* its corners' positions and colours, as version 3 has them, in the work */
                uint8_t *pq = (uint8_t *)(work + vc + v2), *cq = (uint8_t *)(work + vc + v2 + ((uint64_t)6 * vc + 3) / 4);
                for (e = 0; e < 3; e++)
                    if (axis4(&c, how >> e & 1, (int)e, run3[0], vc, pq + 2 * e * vc, pq + (2 * e + 1) * vc))
                        return -2;
                src[0] = pq, sn[0] = vc, sa[0] = 0;
                if (has & 4) {
                    if (colour4(&c, how >> 3 & 1, run3[3], vc, cq, vc))
                        return -2;
                    src[3] = cq, sn[3] = vc, sa[3] = 0;
                }
            }
            for (i = 0; i < vc; i++) head[i] = 0xffffffff;
            for (p = p0; p < p0 + np; p++) {
                const uint8_t *pr = f.s[S_PART] + 16 * p;
                uint32_t chw = f.four ? seen : u32(pr + 12), a = f.four ? iat : u32(pr + 4), n = u32(pr + 8);
                put32(s2[S_PART] + 16 * p + 4, a), put32(s2[S_PART] + 16 * p + 12, made);
                if (n % 3 || a > ni3 || n > ni3 - a)
                    return -2;
                for (i = a; i < a + n; i += 3) {
                    uint32_t t[3], q[3][3];
                    int8_t nr[3];
                    for (ci = 0; ci < 3; ci++) {
                        uint32_t code = f.s[S_IDX][i + ci] | (uint32_t)f.s[S_IDX][ni3 + i + ci] << 8 |
                                        (f.wide ? (uint32_t)f.s[S_IDX][2 * ni3 + i + ci] << 16 : 0);
                        if (code > chw || chw - code >= vc)   /* a corner of this mesh, even if a part's record is damaged */
                            return -2;
                        t[ci] = chw - code, chw += !code;
                        for (k = 0; k < 3; k++)
                            q[ci][k] = src[0][2 * k * sn[0] + sa[0] + t[ci]] | (uint32_t)src[0][(2 * k + 1) * sn[0] + sa[0] + t[ci]] << 8;
                    }
                    derive((const uint32_t (*)[3])q, nr);
                    if (face++ == nextface) {      /* given: its step from the normal worked out */
                        for (k = 0; k < 3; k++) nr[k] = (int8_t)(uint8_t)(nr[k] + f.s[S_GIVEN][2 * ng + k * ng + g]);
                        g++;
                        nextface = g < ng ? face + (f.s[S_GIVEN][g] | (uint32_t)f.s[S_GIVEN][ng + g] << 8) : 0xffffffff;
                    }
                    for (ci = 0; ci < 3; ci++) {
                        uint8_t *nn = s2[S_NRM] + run2[1];
                        uint32_t code = 0;
                        for (v = head[t[ci]]; v != 0xffffffff; v = next[v])
                            if ((int8_t)nn[v] == nr[0] && (int8_t)nn[nv[1] + v] == nr[1] && (int8_t)nn[2 * nv[1] + v] == nr[2])
                                break;
                        if (v != 0xffffffff)
                            code = made - v;       /* coded against the vertices made so far, as version 2's */
                        else {                     /* a new vertex: the corner's streams and this normal */
                            if (made >= v2)
                                return -2;
                            v = made++, next[v] = head[t[ci]], head[t[ci]] = v;
                            for (k = 0; k < 3; k++) nn[k * nv[1] + v] = (uint8_t)nr[k];
                            for (k = 0; k < 5; k++)
                                if (k != 1 && (k == 0 || has >> (k - 1) & 1))
                                    for (e = 0; e < bytes[k]; e++)
                                        s2[sec[k]][e * nv[k] + run2[k] + v] = src[k][e * sn[k] + sa[k] + t[ci]];
                        }
                        for (k = 0; k < ni2; k++)
                            s2[S_IDX][k * ni3 + i + ci] = (uint8_t)(code >> 8 * k);
                    }
                }
                seen = chw, iat = a + n;
            }
            if (made != v2)
                return -2;
            for (k = 0; k < 5; k++)
                if (k == 0 || has >> (k - 1) & 1) run3[k] += k == 1 ? 0 : vc, run2[k] += v2;
        }
    }
    if (g != ng)
        return -2;

    for (mi = 0; mi < f.len[S_ANIM] / 16; mi++) {   /* the keys: times from frames or steps, values from steps */
        const uint8_t *ar = f.s[S_ANIM] + 16 * mi;
        uint32_t fps = ar[13], c0 = u16(ar + 4), n = u16(ar + 6);
        put32(s2[S_ANIM] + 16 * mi + 12, ar[12] & 1u);
        if (c0 != ca || n > f.len[S_CHAN] / 8 - ca)
            return -2;
        for (ci = c0; ci < c0 + n; ci++, ca++) {
            const uint8_t *cr = f.s[S_CHAN] + 8 * ci;
            uint8_t *c2 = s2[S_CHAN] + 16 * ci;
            uint32_t nk = cr[4] | (uint32_t)cr[5] << 8 | (uint32_t)cr[6] << 16, sh = cr[7], fr = 0, last[12] = { 0 }, e;
            uint32_t per = (cr[2] == FLM_ROTATION ? 4u : 3u) * (cr[3] == FLM_CUBIC ? 3u : 1u);
            if (nk > nk3 - kat || nk * per > nval3 - vat || sh > 31)
                return -2;
            for (k = 0; k < 4; k++) c2[k] = cr[k];
            put32(c2 + 4, kat), put32(c2 + 8, nk), put32(c2 + 12, 4 * vat);
            for (k = 0; k < nk; k++, kat++) {
                fr += plane32(f.s[S_KEYT], nk3, kat);
                put32(s2[S_KEYT] + 4 * kat, fps ? (uint32_t)(((uint64_t)fr * 131072 + fps) / (2 * fps)) : fr);
            }
            for (k = 0; k < nk; k++)
                for (e = 0; e < per; e++, vat++) {
                    uint32_t z = plane32(f.s[S_KEYV], nval3, vat);
                    last[e] += z >> 1 ^ (uint32_t)-(int32_t)(z & 1);
                    put32(s2[S_KEYV] + 4 * vat, last[e] << sh);
                }
        }
    }
    return ca == f.len[S_CHAN] / 8 && kat == nk3 && vat == nval3 ? 0 : -2;
}
