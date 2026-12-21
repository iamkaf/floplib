/* pack/icon.h: a game's icon from its master picture, in C: what icon.c
   (the ICON section) and exe.c (the Windows executable's resources, with
   flop-pack windows --icon) share. icon.py is its reference, byte for
   byte, and says the master, the sums and the bytes: rgba() and
   premultiplied() are icon_master(), reduce() icon_reduce(), and rsrc(),
   with its png() and deflate(), icon_rsrc(). The PNG is decoded by
   stb_image (../tools/glb/stb_image.h). Each function that can refuse
   returns why, or 0. */
#ifndef FLOP_PACK_ICON_H
#define FLOP_PACK_ICON_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_ONLY_PNG
#define STB_IMAGE_IMPLEMENTATION
#include "../tools/glb/stb_image.h"

typedef struct {
    uint8_t *b;
    size_t n, cap;
} icon_buf;

static inline void *icon_alloc(size_t n)
{
    void *p = calloc(n ? n : 1, 1);
    if (!p) {
        fputs("floplib: out of memory\n", stderr);
        exit(1);
    }
    return p;
}

static inline void icon_put(icon_buf *x, const void *p, size_t n)
{
    if (x->n + n > x->cap) {
        size_t cap = x->cap ? x->cap : 4096;
        while (cap < x->n + n)
            cap *= 2;
        uint8_t *b = realloc(x->b, cap);
        if (!b) {
            fputs("floplib: out of memory\n", stderr);
            exit(1);
        }
        x->b = b, x->cap = cap;
    }
    if (n)
        memcpy(x->b + x->n, p, n);
    x->n += n;
}

static inline void icon_le(icon_buf *x, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; i++) {
        uint8_t c = (uint8_t)(v >> 8 * i);
        icon_put(x, &c, 1);
    }
}

static inline void icon_be(icon_buf *x, uint32_t v)
{
    uint8_t c[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };
    icon_put(x, c, 4);
}

static inline uint32_t icon_be4(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* The master, the file's n bytes at d: its side, and its pixels,
   premultiplied, RGBA, into *px (the caller frees them). exact is the one
   side allowed, or 0 for a master's. */
static inline const char *icon_master(const uint8_t *d, size_t n, uint32_t exact, uint32_t *side, uint8_t **px)
{
    if (n < 33 || memcmp(d, "\x89PNG\r\n\x1a\n", 8) || memcmp(d + 12, "IHDR", 4))
        return "not a PNG";
    uint32_t w = icon_be4(d + 16);
    if (w != icon_be4(d + 20) || d[24] != 8 || d[25] != 6 || d[28] || !w || (exact ? w != exact : w % 64) || w > 16384)
        return exact ? "not a square 8-bit RGBA PNG, not interlaced, its side 16"
                     : "not a square 8-bit RGBA PNG, not interlaced, its side a multiple of 64";
    int pw, ph, comp;
    uint8_t *p = n > 0x7fffffff ? 0 : stbi_load_from_memory(d, (int)n, &pw, &ph, &comp, 4);
    if (!p || (uint32_t)pw != w || (uint32_t)ph != w) {
        stbi_image_free(p);
        return "its pixels are damaged";
    }
    for (size_t i = 0; i < (size_t)w * w * 4; i += 4)        /* icon.py's premultiplied() */
        for (int j = 0; j < 3; j++) {
            uint32_t t = (uint32_t)p[i + j] * p[i + 3] + 128;
            p[i + j] = (uint8_t)((t + (t >> 8)) >> 8);
        }
    *side = w, *px = p;
    return 0;
}

/* The premultiplied master px, w by w, reduced to side by side and
   unpremultiplied, into out (side * side * 4 bytes): icon.py's spans()
   and reduce(), the sums in the same integers and doubles, across and
   then down. */
static inline void icon_reduce(const uint8_t *px, uint32_t w, uint32_t side, uint8_t *out)
{
    uint32_t *first = icon_alloc(side * sizeof *first), *count = icon_alloc(side * sizeof *count);
    int64_t *k = icon_alloc(side * sizeof *k), half = 1 << 21, sum;
    double scale = (double)w / side, support = scale * 0.5, ss = 1.0 / scale;
    for (uint32_t xx = 0; xx < side; xx++) {
        double center = (xx + 0.5) * scale;
        int64_t lo = (int64_t)(center - support + 0.5), hi = (int64_t)(center + support + 0.5);
        lo = lo < 0 ? 0 : lo, hi = hi > w ? w : hi;
        for (int64_t x = lo; x < hi; x++) {
            double v = ((double)x - center + 0.5) * ss;
            if (v > -0.5 && v <= 0.5 && !count[xx]++)
                first[xx] = (uint32_t)x;
        }
        k[xx] = (int64_t)(0.5 + 1.0 / count[xx] * (1 << 22));
    }
    uint8_t *across = icon_alloc((size_t)side * w * 4);
    for (uint32_t y = 0; y < w; y++)
        for (uint32_t x = 0; x < side; x++)
            for (int c = 0; c < 4; c++) {
                sum = 0;
                for (uint32_t j = 0; j < count[x]; j++)
                    sum += px[((size_t)y * w + first[x] + j) * 4 + c];
                sum = (half + k[x] * sum) >> 22;
                across[((size_t)y * side + x) * 4 + c] = (uint8_t)(sum > 255 ? 255 : sum);
            }
    for (uint32_t y = 0; y < side; y++)
        for (uint32_t x = 0; x < side; x++)
            for (int c = 0; c < 4; c++) {
                sum = 0;
                for (uint32_t j = 0; j < count[y]; j++)
                    sum += across[(((size_t)first[y] + j) * side + x) * 4 + c];
                sum = (half + k[y] * sum) >> 22;
                out[((size_t)y * side + x) * 4 + c] = (uint8_t)(sum > 255 ? 255 : sum);
            }
    free(across), free(first), free(count), free(k);
    for (size_t i = 0; i < (size_t)side * side * 4; i += 4) {
        uint32_t a = out[i + 3];
        if (a && a < 255)
            for (int j = 0; j < 3; j++) {
                uint32_t v = 255 * out[i + j] / a;
                out[i + j] = (uint8_t)(v > 255 ? 255 : v);
            }
    }
}

/* ---- The executable's icon: icon.py's rsrc(), which says it ---- */

#define ICON_CHAIN 128
static const uint32_t icon_exe_sides[] = { 16, 32, 48, 256 };
#define ICON_EXE_N 4

static const uint16_t icon_lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59,
                                         67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const uint8_t icon_lextra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4,
                                         5, 5, 5, 5, 0 };
static const uint16_t icon_dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385,
                                         513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const uint8_t icon_order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

static inline int icon_code_of(const uint16_t *base, int n, uint32_t v)
{
    int i = 0;
    while (i + 1 < n && base[i + 1] <= v)
        i++;
    return i;
}

static inline int icon_dextra(int c)
{
    return c < 4 ? 0 : c / 2 - 1;
}

/* lz77(): each token a byte (below 256) or length << 16 | distance. */
static inline uint32_t *icon_lz77(const uint8_t *d, size_t n, size_t *ntok)
{
    int64_t *head = icon_alloc(32768 * sizeof *head), *prev = icon_alloc(32768 * sizeof *prev);
    uint32_t *out = icon_alloc((n + 1) * sizeof *out);
    size_t i = 0, t = 0;
    for (int j = 0; j < 32768; j++)
        head[j] = prev[j] = -1;
#define ICON_HASH(p) ((d[p] << 10 ^ d[(p) + 1] << 5 ^ d[(p) + 2]) & 32767)
#define ICON_INSERT(p)                                          \
    if ((p) + 3 <= n) {                                         \
        uint32_t h_ = ICON_HASH(p);                             \
        prev[(p) & 32767] = head[h_], head[h_] = (int64_t)(p);  \
    }
    while (i < n) {
        size_t best = 0, dist = 0;
        if (i + 3 <= n) {
            int64_t cand = head[ICON_HASH(i)];
            int left = ICON_CHAIN;
            size_t most = n - i < 258 ? n - i : 258;
            while (cand >= 0 && i - (size_t)cand <= 32768 && left) {
                if (d[cand + best] == d[i + best]) {
                    size_t k = 0;
                    while (k < most && d[cand + k] == d[i + k])
                        k++;
                    if (k > best) {
                        best = k, dist = i - (size_t)cand;
                        if (k == most)
                            break;
                    }
                }
                cand = prev[cand & 32767], left--;
            }
        }
        if (best >= 3) {
            out[t++] = (uint32_t)(best << 16 | dist);
            for (size_t p = i; p < i + best; p++)
                ICON_INSERT(p);
            i += best;
        } else {
            out[t++] = d[i];
            ICON_INSERT(i);
            i++;
        }
    }
#undef ICON_INSERT
#undef ICON_HASH
    free(head), free(prev);
    *ntok = t;
    return out;
}

/* huffman(): code lengths for freq, n symbols, at most limit bits. */
static inline void icon_huffman(const uint64_t *freq0, int n, int limit, uint8_t *len)
{
    uint64_t freq[286], weight[2 * 286];
    int parent[2 * 286], live[286], nlive, nodes, used = 0;
    memcpy(freq, freq0, n * sizeof *freq);
    for (int s = 0; s < n; s++) {
        used = 0;
        for (int j = 0; j < n; j++)
            used += !!freq[j];
        if (used >= 2)
            break;
        freq[s] = freq[s] ? freq[s] : 1;
    }
    for (;;) {
        nlive = 0, nodes = n;
        for (int s = 0; s < n; s++) {
            weight[s] = freq[s], parent[s] = -1;
            if (freq[s])
                live[nlive++] = s;
        }
        while (nlive > 1) {
            int pick[2];
            for (int r = 0; r < 2; r++) {
                int at = 0;
                for (int j = 1; j < nlive; j++)
                    if (weight[live[j]] < weight[live[at]] ||
                        (weight[live[j]] == weight[live[at]] && live[j] < live[at]))
                        at = j;
                pick[r] = live[at];
                memmove(live + at, live + at + 1, (size_t)(nlive - at - 1) * sizeof *live);
                nlive--;
            }
            weight[nodes] = weight[pick[0]] + weight[pick[1]], parent[nodes] = -1;
            parent[pick[0]] = parent[pick[1]] = nodes;
            live[nlive++] = nodes++;
        }
        int most = 0;
        for (int s = 0; s < n; s++) {
            int k = 0;
            for (int p = s; freq[s] && parent[p] >= 0; p = parent[p])
                k++;
            len[s] = (uint8_t)k, most = k > most ? k : most;
        }
        if (most <= limit)
            return;
        for (int s = 0; s < n; s++)
            freq[s] = (freq[s] + 1) / 2;
    }
}

/* codes(): canonical, each bit-reversed. */
static inline void icon_codes(const uint8_t *len, int n, uint16_t *code)
{
    int count[16] = { 0 }, nxt[16] = { 0 }, c = 0;
    for (int s = 0; s < n; s++)
        count[len[s]]++;
    count[0] = 0;
    for (int k = 1; k < 16; k++)
        nxt[k] = c = (c + count[k - 1]) << 1;
    for (int s = 0; s < n; s++) {
        int v = nxt[len[s]]++, r = 0;
        for (int b = 0; b < len[s]; b++)
            r = r << 1 | (v & 1), v >>= 1;
        code[s] = (uint16_t)r;
    }
}

typedef struct {
    icon_buf *out;
    uint32_t acc;
    int n;
} icon_bits;

static inline void icon_bit(icon_bits *b, uint32_t v, int k)
{
    b->acc |= v << b->n;
    b->n += k;
    while (b->n >= 8) {
        uint8_t c = (uint8_t)b->acc;
        icon_put(b->out, &c, 1);
        b->acc >>= 8, b->n -= 8;
    }
}

/* deflate(): d, n bytes, in one zlib stream, onto out. */
static inline void icon_deflate(icon_buf *out, const uint8_t *d, size_t n)
{
    size_t ntok;
    uint32_t *tok = icon_lz77(d, n, &ntok);
    uint64_t lf[286] = { 0 }, df[30] = { 0 }, cf[19] = { 0 };
    uint8_t ll[286], dl[30], cl[19], both[316];
    uint16_t lc[286], dc[30], cc[19];
    lf[256] = 1;
    for (size_t i = 0; i < ntok; i++)
        if (tok[i] < 256)
            lf[tok[i]]++;
        else
            lf[257 + icon_code_of(icon_lbase, 29, tok[i] >> 16)]++, df[icon_code_of(icon_dbase, 30, tok[i] & 0xffff)]++;
    icon_huffman(lf, 286, 15, ll);
    icon_huffman(df, 30, 15, dl);
    int nl = 257, nd = 1, nb, ns = 0, nc = 19;
    for (int s = 0; s < 286; s++)
        nl = ll[s] && s + 1 > nl ? s + 1 : nl;
    for (int s = 0; s < 30; s++)
        nd = dl[s] && s + 1 > nd ? s + 1 : nd;
    memcpy(both, ll, nl), memcpy(both + nl, dl, nd);
    nb = nl + nd;
    uint8_t seq[316][2];
    for (int i = 0; i < nb;) {
        int v = both[i], run = 1;
        while (i + run < nb && both[i + run] == v)
            run++;
        i += run;
        if (!v) {
            while (run >= 11) {
                int k = run < 138 ? run : 138;
                seq[ns][0] = 18, seq[ns++][1] = (uint8_t)(k - 11), run -= k;
            }
            if (run >= 3)
                seq[ns][0] = 17, seq[ns++][1] = (uint8_t)(run - 3), run = 0;
        } else {
            seq[ns][0] = (uint8_t)v, seq[ns++][1] = 0, run--;
            while (run >= 3) {
                int k = run < 6 ? run : 6;
                seq[ns][0] = 16, seq[ns++][1] = (uint8_t)(k - 3), run -= k;
            }
        }
        while (run-- > 0)
            seq[ns][0] = (uint8_t)v, seq[ns++][1] = 0;
    }
    for (int i = 0; i < ns; i++)
        cf[seq[i][0]]++;
    icon_huffman(cf, 19, 7, cl);
    while (nc > 4 && !cl[icon_order[nc - 1]])
        nc--;
    icon_codes(ll, 286, lc), icon_codes(dl, 30, dc), icon_codes(cl, 19, cc);
    uint8_t zh[2] = { 0x78, 0xda };
    icon_put(out, zh, 2);
    icon_bits b = { out, 0, 0 };
    icon_bit(&b, 1, 1), icon_bit(&b, 2, 2), icon_bit(&b, (uint32_t)(nl - 257), 5);
    icon_bit(&b, (uint32_t)(nd - 1), 5), icon_bit(&b, (uint32_t)(nc - 4), 4);
    for (int i = 0; i < nc; i++)
        icon_bit(&b, cl[icon_order[i]], 3);
    for (int i = 0; i < ns; i++) {
        int s = seq[i][0];
        icon_bit(&b, cc[s], cl[s]);
        if (s >= 16)
            icon_bit(&b, seq[i][1], s == 16 ? 2 : s == 17 ? 3 : 7);
    }
    for (size_t i = 0; i < ntok; i++) {
        if (tok[i] < 256) {
            icon_bit(&b, lc[tok[i]], ll[tok[i]]);
            continue;
        }
        uint32_t len = tok[i] >> 16, dist = tok[i] & 0xffff;
        int c = icon_code_of(icon_lbase, 29, len);
        icon_bit(&b, lc[257 + c], ll[257 + c]);
        icon_bit(&b, len - icon_lbase[c], icon_lextra[c]);
        c = icon_code_of(icon_dbase, 30, dist);
        icon_bit(&b, dc[c], dl[c]);
        icon_bit(&b, dist - icon_dbase[c], icon_dextra(c));
    }
    icon_bit(&b, lc[256], ll[256]);
    icon_bit(&b, 0, 7);                 /* the last byte, whole */
    uint32_t s1 = 1, s2 = 0;            /* Adler-32 */
    for (size_t i = 0; i < n; i++)
        s1 = (s1 + d[i]) % 65521, s2 = (s2 + s1) % 65521;
    icon_be(out, s2 << 16 | s1);
    free(tok);
}

/* filtered(): px's rows, side by side, each after its filter byte, by how. */
static inline void icon_filtered(const uint8_t *px, uint32_t side, int how, uint8_t *raw)
{
    size_t stride = (size_t)side * 4;
    uint8_t *row = icon_alloc(stride), *keep = icon_alloc(stride), *zero = icon_alloc(stride);
    const uint8_t *prev = zero;
    for (uint32_t y = 0; y < side; y++) {
        const uint8_t *line = px + y * stride;
        uint64_t best = UINT64_MAX;
        int bestf = 0;
        for (int f = how == 5 ? 0 : how; f <= (how == 5 ? 4 : how); f++) {
            uint64_t cost = 0;
            for (size_t i = 0; i < stride; i++) {
                int a = i >= 4 ? line[i - 4] : 0, b = prev[i], c = i >= 4 ? prev[i - 4] : 0, pred;
                if (f == 4) {
                    int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
                    a = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
                }
                pred = f == 0 ? 0 : f == 1 ? a : f == 2 ? b : f == 3 ? (a + b) / 2 : a;
                row[i] = (uint8_t)(line[i] - pred);
                cost += row[i] < 128 ? row[i] : 256 - row[i];
            }
            if (cost < best)
                best = cost, bestf = f, memcpy(keep, row, stride);
        }
        raw[y * (stride + 1)] = (uint8_t)bestf;
        memcpy(raw + y * (stride + 1) + 1, keep, stride);
        prev = line;
    }
    free(row), free(keep), free(zero);
}

static inline uint32_t icon_crc(const uint8_t *p, size_t n, uint32_t c)
{
    c = ~c;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}

static inline void icon_chunk(icon_buf *out, const char *tag, const uint8_t *body, size_t n)
{
    icon_be(out, (uint32_t)n);
    icon_put(out, tag, 4);
    icon_put(out, body, n);
    icon_be(out, icon_crc(body, n, icon_crc((const uint8_t *)tag, 4, 0)));
}

/* png(): RGBA px, side by side, as a PNG onto out. */
static inline void icon_png(icon_buf *out, const uint8_t *px, uint32_t side)
{
    size_t rawn = (size_t)side * (side * 4 + 1);
    uint8_t *raw = icon_alloc(rawn);
    icon_buf best = { 0 };
    for (int how = 0; how < 6; how++) {
        icon_buf z = { 0 };
        icon_filtered(px, side, how, raw);
        icon_deflate(&z, raw, rawn);
        if (!best.b || z.n < best.n) {
            free(best.b);
            best = z;
        } else
            free(z.b);
    }
    free(raw);
    uint8_t ihdr[13] = { 0, 0, 0, 0, 0, 0, 0, 0, 8, 6, 0, 0, 0 };
    for (int i = 0; i < 4; i++)
        ihdr[i] = ihdr[4 + i] = (uint8_t)(side >> (24 - 8 * i));
    icon_put(out, "\x89PNG\r\n\x1a\n", 8);
    icon_chunk(out, "IHDR", ihdr, 13);
    icon_chunk(out, "IDAT", best.b, best.n);
    icon_chunk(out, "IEND", 0, 0);
    free(best.b);
}

static inline void icon_dir(icon_buf *out, int n, const uint32_t (*entries)[2])
{
    icon_le(out, 0, 4), icon_le(out, 0, 4), icon_le(out, 0, 2), icon_le(out, 0, 2), icon_le(out, 0, 2);
    icon_le(out, (uint32_t)n, 2);
    for (int i = 0; i < n; i++)
        icon_le(out, entries[i][0], 4), icon_le(out, entries[i][1], 4);
}

/* rsrc(): the resources of the premultiplied master px, w by w, laid at
   rva, onto out; drawn, if not 0, the 16 pixel picture drawn by hand,
   premultiplied too. */
static inline const char *icon_rsrc(icon_buf *out, const uint8_t *px, uint32_t w, const uint8_t *drawn, uint32_t rva)
{
    enum { N = ICON_EXE_N, ALL = ICON_EXE_N + 1 };
    if (w < icon_exe_sides[N - 1])
        return "smaller than 256 pixels";
    icon_buf blob[ALL] = { { 0 } };
    uint8_t *scaled = icon_alloc((size_t)256 * 256 * 4);
    icon_le(&blob[N], 0, 2), icon_le(&blob[N], 1, 2), icon_le(&blob[N], N, 2);
    for (int i = 0; i < N; i++) {
        uint32_t s = icon_exe_sides[i];
        int own = s == 16 && drawn;
        icon_reduce(own ? drawn : px, own ? 16 : w, s, scaled);
        icon_png(&blob[i], scaled, s);
        uint8_t e[4] = { (uint8_t)s, (uint8_t)s, 0, 0 };
        icon_put(&blob[N], e, 4);
        icon_le(&blob[N], 1, 2), icon_le(&blob[N], 32, 2), icon_le(&blob[N], (uint32_t)blob[i].n, 4);
        icon_le(&blob[N], (uint32_t)i + 1, 2);
    }
    free(scaled);
    const uint32_t sub = 0x80000000u, langs = 32 + 16 + 8 * N + 24, entries = langs + 24 * ALL,
                   data = entries + 16 * ALL;
    uint32_t e[N][2];
    e[0][0] = 3, e[0][1] = sub | 32, e[1][0] = 14, e[1][1] = sub | (32 + 16 + 8 * N);
    icon_dir(out, 2, (const uint32_t (*)[2])e);
    for (int i = 0; i < N; i++)
        e[i][0] = (uint32_t)i + 1, e[i][1] = sub | (langs + 24 * (uint32_t)i);
    icon_dir(out, N, (const uint32_t (*)[2])e);
    e[0][0] = 1, e[0][1] = sub | (langs + 24 * N);
    icon_dir(out, 1, (const uint32_t (*)[2])e);
    for (int i = 0; i < ALL; i++) {
        e[0][0] = 0, e[0][1] = entries + 16 * (uint32_t)i;
        icon_dir(out, 1, (const uint32_t (*)[2])e);
    }
    uint32_t at = data;
    for (int i = 0; i < ALL; i++) {
        icon_le(out, rva + at, 4), icon_le(out, (uint32_t)blob[i].n, 4), icon_le(out, 0, 4), icon_le(out, 0, 4);
        at += (uint32_t)(blob[i].n + 7) / 8 * 8;
    }
    for (int i = 0; i < ALL; i++) {
        icon_put(out, blob[i].b, blob[i].n);
        for (size_t pad = blob[i].n; pad % 8; pad++)
            icon_le(out, 0, 1);
        free(blob[i].b);
    }
    return 0;
}

#endif
