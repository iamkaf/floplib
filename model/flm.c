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
