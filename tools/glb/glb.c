/* glb.c: a glTF 2.0 binary (.glb) into a floplib model (FORMAT.md).

     cc -O2 -o glb tools/glb/glb.c -lm
     glb [-q] [-2 | -3] [-p BITS] [-u BITS] [-n DEG] [-k BITS] [-t SHARED.flm] IN.glb OUT.flm

   It keeps what a game can use: the node tree with its names, the meshes
   as triangles (positions, normals, texture coordinates, vertex colours,
   joints and weights), the materials' base colour, emission, alpha and
   sides, their base-colour textures decoded to pixels (each image's
   once), the animations by node, the skins, and the colliders
   (OMI_physics_body, OMI_physics_shape). Everything else it names as it
   drops it, and why. It warns on what is large, and never refuses for
   size.

   -p BITS  a position's step is 1 / 2^BITS metre at finest (10: 1 mm)
   -u BITS  a texture coordinate's step is 1 / 2^BITS of the texture (12)
   -t FILE  the textures' pixels go in FILE, each once, however many
            models made with it use them; it is made if not there and
            added to otherwise (one glb at a time)
   -2, -3   version 2 or 3 (FORMAT.md), not version 4, which unpacks to them
   -n DEG   a flat face's normal is worked out within DEG degrees of its
            own (rounds: off unless asked)
   -k BITS  translation keys are kept to 1 / 2^BITS metre (rounds)
   -q       nothing but warnings and errors

   The same input gives the same bytes from any compiler on any system:
   every number is worked out in IEEE doubles by +, -, *, / and sqrt
   alone, each correctly rounded, and rounded to an integer by floor(x +
   0.5) before it is written; the JSON's numbers are read with correct
   rounding. tests/reference.py does the same sums and must agree.

   The system is met only through the six functions under "the platform",
   so a test can put the tool on a system without a C library
   (tests/win/). PNG and JPEG are decoded by stb_image (stb_image.h,
   public domain, vendored as it was at nothings/stb 6b5799b, v2.34). */

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

/* ---------------------------------------------------------------- the platform */

#ifndef GLB_OWN_PLATFORM
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
static void gl_err(const char *s, size_t n) { fwrite(s, 1, n, stderr); }
static void gl_exit(int code) { exit(code); }
static void *gl_alloc(size_t n) { return malloc(n ? n : 1); }
static void *gl_realloc(void *p, size_t n) { return realloc(p, n ? n : 1); }
static void gl_free(void *p) { free(p); }
static double gl_sqrt(double x) { return sqrt(x); }
static uint8_t *gl_read(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    uint8_t *d = 0;
    size_t cap = 0, len = 0, got;

    if (!f)
        return 0;
    do {
        if (len == cap) {
            uint8_t *nd = realloc(d, cap = cap ? cap * 2 : 65536);
            if (!nd) { free(d); fclose(f); return 0; }
            d = nd;
        }
        got = fread(d + len, 1, cap - len, f);
        len += got;
    } while (got);
    fclose(f);
    *n = len;
    return d;
}
static int gl_write(const char *path, const uint8_t *d, size_t n)
{
    FILE *f = fopen(path, "wb");
    int ok = f && fwrite(d, 1, n, f) == n;

    return f && !fclose(f) && ok;
}
#else
/* a platform of its own defines these, and memcpy, memset and memcmp,
   before it includes this file */
#endif

/* ---------------------------------------------------------------- messages */

static int quiet, version2, version3;
static const char *src_name = "";

static void out_str(char *b, int *n, const char *s)
{
    while (*s && *n < 1000)
        b[(*n)++] = *s++;
}

static void out_num(char *b, int *n, uint64_t v, int neg)
{
    char t[24];
    int k = 0;

    if (neg)
        out_str(b, n, "-");
    do t[k++] = (char)('0' + v % 10); while (v /= 10);
    while (k && *n < 1000)
        b[(*n)++] = t[--k];
}

/* %s %d %u (int, unsigned) %z (size_t) and %%: all a message needs */
static void vsay(const char *pre, const char *fmt, va_list ap)
{
    char b[1024];
    int n = 0;

    out_str(b, &n, "glb: ");
    out_str(b, &n, pre);
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            if (n < 1000) b[n++] = *fmt;
            continue;
        }
        switch (*++fmt) {
        case 's': out_str(b, &n, va_arg(ap, const char *)); break;
        case 'd': { int v = va_arg(ap, int); out_num(b, &n, v < 0 ? (uint64_t)-(int64_t)v : (uint64_t)v, v < 0); break; }
        case 'u': out_num(b, &n, va_arg(ap, unsigned), 0); break;
        case 'z': out_num(b, &n, va_arg(ap, size_t), 0); break;
        case '%': out_str(b, &n, "%"); break;
        default: fmt--; break;
        }
    }
    b[n++] = '\n';
    gl_err(b, (size_t)n);
}

static void say(const char *fmt, ...)
{
    va_list ap;

    if (quiet)
        return;
    va_start(ap, fmt);
    vsay("", fmt, ap);
    va_end(ap);
}

static void warn(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vsay("warning: ", fmt, ap);
    va_end(ap);
}

static void drop(const char *fmt, ...)
{
    va_list ap;

    if (quiet)
        return;
    va_start(ap, fmt);
    vsay("dropped: ", fmt, ap);
    va_end(ap);
}

static void die(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vsay(src_name, fmt, ap);
    va_end(ap);
    gl_exit(1);
}

static void *alloc(size_t n)
{
    void *p = gl_alloc(n);

    if (!p)
        die(": out of memory");
    memset(p, 0, n ? n : 1);
    return p;
}

static void *grow(void *p, size_t n)
{
    p = gl_realloc(p, n);
    if (!p)
        die(": out of memory");
    return p;
}

/* ---------------------------------------------------------------- exact sums */

/* floor of a double, by casts alone: exact for every |x| < 2^62 */
static double fl(double x)
{
    double t;

    if (!(x > -4.6e18 && x < 4.6e18))
        return x;
    t = (double)(int64_t)x;
    return t > x ? t - 1.0 : t;
}

static int64_t rnd(double x) { return (int64_t)fl(x + 0.5); }

static int32_t clamp32(int64_t v) { return v > 0x7fffffff ? 0x7fffffff : v < -0x7fffffff - 1 ? -0x7fffffff - 1 : (int32_t)v; }

/* x^(1/5) for 0 < x <= 1, by Newton's method from 1, a fixed number of steps */
static double root5(double x)
{
    double y = 1.0;
    int i;

    for (i = 0; i < 60; i++) {
        double y2 = y * y;
        y = (4.0 * y + x / (y2 * y2)) / 5.0;
    }
    return y;
}

/* sRGB's level c (0 .. 1) in linear light */
static double lin(double c)
{
    double x;

    if (c <= 0.04045)
        return c / 12.92;
    x = (c + 0.055) / 1.055;
    return x * x * root5(x * x);    /* x^2.4 = x^2 * (x^2)^(1/5) */
}

/* linear light 0 .. 1 to an sRGB byte: the number of bytes' midpoints it lies above */
static double srgb_mid[255];

static void srgb_init(void)
{
    int i;

    for (i = 0; i < 255; i++)
        srgb_mid[i] = lin(((double)i + 0.5) / 255.0);
}

static uint8_t srgb(double v)
{
    int lo = 0, hi = 255;

    while (lo < hi) {               /* the first midpoint v is not above */
        int m = (lo + hi) / 2;
        if (v > srgb_mid[m]) lo = m + 1; else hi = m;
    }
    return (uint8_t)lo;
}

static uint8_t unit8(double v) { int64_t q = rnd(v * 255.0); return (uint8_t)(q < 0 ? 0 : q > 255 ? 255 : q); }

/* ---------------------------------------------------------------- numbers from text, correctly rounded */

#define BIGW 300
struct big { int n; uint32_t w[BIGW]; };

static void big_mul(struct big *b, uint32_t m, uint32_t a)
{
    uint64_t c = a;
    int i;

    for (i = 0; i < b->n; i++) {
        c += (uint64_t)b->w[i] * m;
        b->w[i] = (uint32_t)c;
        c >>= 32;
    }
    if (c && b->n < BIGW)
        b->w[b->n++] = (uint32_t)c;
}

static void big_shl(struct big *b, int s)
{
    int q = s / 32, r = s % 32, i;

    if (b->n + q + 1 > BIGW)
        die(": a number too long to read");
    b->w[b->n] = 0;
    for (i = b->n; i >= 0; i--) {
        uint32_t hi = b->w[i] << r | (r && i ? b->w[i - 1] >> (32 - r) : 0);
        b->w[i + q] = hi;
    }
    for (i = 0; i < q; i++)
        b->w[i] = 0;
    b->n += q + 1;
    while (b->n && !b->w[b->n - 1])
        b->n--;
}

static int big_bits(const struct big *b)
{
    int n;
    uint32_t t;

    if (!b->n)
        return 0;
    for (n = 0, t = b->w[b->n - 1]; t; t >>= 1)
        n++;
    return (b->n - 1) * 32 + n;
}

static int big_cmp(const struct big *a, const struct big *b)
{
    int i;

    if (a->n != b->n)
        return a->n < b->n ? -1 : 1;
    for (i = a->n - 1; i >= 0; i--)
        if (a->w[i] != b->w[i])
            return a->w[i] < b->w[i] ? -1 : 1;
    return 0;
}

static void big_sub(struct big *a, const struct big *b)
{
    int64_t c = 0;
    int i;

    for (i = 0; i < a->n; i++) {
        c += (int64_t)a->w[i] - (i < b->n ? b->w[i] : 0);
        a->w[i] = (uint32_t)c;
        c >>= 32;
    }
    while (a->n && !a->w[a->n - 1])
        a->n--;
}

static double bits_dbl(uint64_t u)
{
    double d;

    memcpy(&d, &u, 8);
    return d;
}

/* digits d[0 .. nd - 1] (no leading zero) times 10^e, the double nearest, ties to even */
static double dec(const char *d, int nd, int e, int neg)
{
    static const double p10[] = { 1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
                                  1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22 };
    static struct big N, D, T;
    uint64_t q = 0, mant, sgn = neg ? (uint64_t)1 << 63 : 0;
    int i, s, sticky = 0, be;

    if (!nd)
        return bits_dbl(sgn);
    if (nd <= 15 && e >= -22 && e <= 22) {
        double v = 0;
        for (i = 0; i < nd; i++)
            v = v * 10.0 + (d[i] - '0');
        v = e < 0 ? v / p10[-e] : v * p10[e];
        return neg ? -v : v;
    }
    if (nd + e > 330)
        return bits_dbl(sgn | (uint64_t)0x7ff << 52);
    if (nd + e < -330)
        return bits_dbl(sgn);
    N.n = D.n = 0;
    big_mul(&N, 1, 0), N.w[0] = 0, N.n = 1;
    N.n = 0;
    for (i = 0; i < nd; i++) {
        if (!N.n) { if (d[i] != '0') { N.w[0] = (uint32_t)(d[i] - '0'); N.n = 1; } }
        else big_mul(&N, 10, (uint32_t)(d[i] - '0'));
    }
    D.w[0] = 1, D.n = 1;
    for (i = 0; i < (e < 0 ? -e : e); i++)
        big_mul(e < 0 ? &D : &N, 10, 0);
    s = 56 - (big_bits(&N) - big_bits(&D));         /* N 2^s / D is about 2^56 */
    if (s > 0) big_shl(&N, s); else if (s < 0) big_shl(&D, -s);
    for (i = 57; i >= 0; i--) {                     /* q = floor(N / D), bit by bit */
        T = D;
        big_shl(&T, i);
        if (big_cmp(&N, &T) >= 0) {
            big_sub(&N, &T);
            q |= (uint64_t)1 << i;
        }
    }
    sticky = N.n != 0;
    while (q >= (uint64_t)1 << 54) {                /* to 54 bits: 53 and the rounding bit */
        sticky |= (int)(q & 1);
        q >>= 1;
        s--;
    }
    mant = q >> 1;
    if ((q & 1) && (sticky || (mant & 1)))
        mant++;
    if (mant == (uint64_t)1 << 53) {
        mant >>= 1;
        s--;
    }
    be = 1 - s + 52 + 1023;                         /* value = mant 2^(1 - s) */
    if (be <= 0)
        return bits_dbl(sgn);                       /* below the normal range: none in a model */
    if (be >= 2047)
        return bits_dbl(sgn | (uint64_t)0x7ff << 52);
    return bits_dbl(sgn | (uint64_t)be << 52 | (mant & (((uint64_t)1 << 52) - 1)));
}

/* ---------------------------------------------------------------- JSON */

enum { J_NULL, J_FALSE, J_TRUE, J_NUM, J_STR, J_ARR, J_OBJ };

struct js {
    int t, n;                          /* type; members or characters */
    double num;
    char *s;                           /* a string's characters, NUL-ended */
    char *key;                         /* a member's name in its object */
    struct js **v;                     /* an array's or object's members */
};

static const char *jp, *je;

static void jws(void) { while (jp < je && (*jp == ' ' || *jp == '\t' || *jp == '\n' || *jp == '\r')) jp++; }

static void jbad(void) { die(": its JSON is broken near byte %z", (size_t)(je - jp)); }

static void utf8(char **o, uint32_t c)
{
    char *p = *o;

    if (c < 0x80) *p++ = (char)c;
    else if (c < 0x800) *p++ = (char)(0xc0 | c >> 6), *p++ = (char)(0x80 | (c & 63));
    else if (c < 0x10000) *p++ = (char)(0xe0 | c >> 12), *p++ = (char)(0x80 | (c >> 6 & 63)), *p++ = (char)(0x80 | (c & 63));
    else *p++ = (char)(0xf0 | c >> 18), *p++ = (char)(0x80 | (c >> 12 & 63)), *p++ = (char)(0x80 | (c >> 6 & 63)),
         *p++ = (char)(0x80 | (c & 63));
    *o = p;
}

static uint32_t hex4(void)
{
    uint32_t v = 0;
    int i;

    if (je - jp < 4)
        jbad();
    for (i = 0; i < 4; i++, jp++) {
        int c = *jp;
        v = v << 4 | (uint32_t)(c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 :
                                c >= 'A' && c <= 'F' ? c - 'A' + 10 : (jbad(), 0));
    }
    return v;
}

static char *jstr(int *len)
{
    const char *a = ++jp;
    char *s, *o;

    while (jp < je && *jp != '"')
        jp += *jp == '\\' ? 2 : 1;
    if (jp >= je)
        jbad();
    o = s = alloc((size_t)(jp - a) + 1);
    for (jp = a; *jp != '"'; jp++) {
        if (*jp != '\\') { *o++ = *jp; continue; }
        switch (*++jp) {
        case 'b': *o++ = '\b'; break;
        case 'f': *o++ = '\f'; break;
        case 'n': *o++ = '\n'; break;
        case 'r': *o++ = '\r'; break;
        case 't': *o++ = '\t'; break;
        case 'u': {
            uint32_t c;
            jp++;
            c = hex4();
            if (c >= 0xd800 && c < 0xdc00 && je - jp >= 6 && jp[0] == '\\' && jp[1] == 'u') {
                uint32_t lo;
                jp += 2;
                lo = hex4();
                c = 0x10000 + ((c - 0xd800) << 10) + (lo - 0xdc00);
            }
            utf8(&o, c);
            jp--;
            break;
        }
        default: *o++ = *jp; break;
        }
    }
    jp++;
    *o = 0;
    if (len)
        *len = (int)(o - s);
    return s;
}

static double jnum(void)
{
    static char dig[802];
    int neg = 0, nd = 0, e = 0, ee = 0, eneg = 0, more = 0;

    if (*jp == '-') neg = 1, jp++;
    for (; jp < je && *jp >= '0' && *jp <= '9'; jp++) {
        if (!nd && *jp == '0') continue;
        if (nd < 800) dig[nd++] = *jp; else { e++; more |= *jp != '0'; }
    }
    if (jp < je && *jp == '.')
        for (jp++; jp < je && *jp >= '0' && *jp <= '9'; jp++) {
            if (!nd && *jp == '0') { e--; continue; }
            if (nd < 800) dig[nd++] = *jp, e--; else more |= *jp != '0';
        }
    if (jp < je && (*jp == 'e' || *jp == 'E')) {
        jp++;
        if (*jp == '+' || *jp == '-') eneg = *jp++ == '-';
        for (; jp < je && *jp >= '0' && *jp <= '9'; jp++)
            if (ee < 100000) ee = ee * 10 + (*jp - '0');
    }
    if (more)                          /* past 800 digits, a 1 stands for the rest: it rounds the same */
        dig[nd++] = '1', e--;
    while (nd && dig[nd - 1] == '0')
        nd--, e++;
    return dec(dig, nd, e + (eneg ? -ee : ee), neg);
}

static struct js *jval(int depth)
{
    struct js *j = alloc(sizeof *j);

    if (depth > 64)
        die(": its JSON nests too deep");
    jws();
    if (jp >= je)
        jbad();
    if (*jp == '{' || *jp == '[') {
        int obj = *jp++ == '{', cap = 0;
        j->t = obj ? J_OBJ : J_ARR;
        jws();
        if (jp < je && *jp == (obj ? '}' : ']')) { jp++; return j; }
        for (;;) {
            char *key = 0;
            struct js *v;
            jws();
            if (obj) {
                if (jp >= je || *jp != '"') jbad();
                key = jstr(0);
                jws();
                if (jp >= je || *jp++ != ':') jbad();
            }
            v = jval(depth + 1);
            v->key = key;
            if (j->n == cap)
                j->v = grow(j->v, sizeof *j->v * (size_t)(cap = cap ? cap * 2 : 8));
            j->v[j->n++] = v;
            jws();
            if (jp < je && *jp == ',') { jp++; continue; }
            if (jp < je && *jp++ == (obj ? '}' : ']')) break;
            jbad();
        }
    } else if (*jp == '"') {
        j->t = J_STR;
        j->s = jstr(&j->n);
    } else if (je - jp >= 4 && !memcmp(jp, "true", 4)) j->t = J_TRUE, jp += 4;
    else if (je - jp >= 5 && !memcmp(jp, "false", 5)) j->t = J_FALSE, jp += 5;
    else if (je - jp >= 4 && !memcmp(jp, "null", 4)) j->t = J_NULL, jp += 4;
    else if (*jp == '-' || (*jp >= '0' && *jp <= '9')) j->t = J_NUM, j->num = jnum();
    else jbad();
    return j;
}

static int streq(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }

static struct js *get(const struct js *o, const char *key)
{
    int i;

    if (!o || o->t != J_OBJ)
        return 0;
    for (i = 0; i < o->n; i++)
        if (streq(o->v[i]->key, key))
            return o->v[i];
    return 0;
}

static struct js *at(const struct js *a, int i) { return a && a->t == J_ARR && i >= 0 && i < a->n ? a->v[i] : 0; }
static int len(const struct js *a) { return a && a->t == J_ARR ? a->n : 0; }
static double num(const struct js *j, double d) { return j && j->t == J_NUM ? j->num : d; }
static int inum(const struct js *j, int d) { return j && j->t == J_NUM && j->num >= -2147483648.0 && j->num < 2147483648.0 ? (int)j->num : d; }
static const char *str(const struct js *j, const char *d) { return j && j->t == J_STR ? j->s : d; }
static int truth(const struct js *j) { return j && j->t == J_TRUE; }

/* ---------------------------------------------------------------- the glTF's buffers and accessors */

static struct js *root;
static struct { uint8_t *d; size_t n; } *buffers;
static int nbuffers;

static int b64(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 :
           c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1;
}

static void load_buffers(const uint8_t *bin, size_t binlen)
{
    int i;

    nbuffers = len(get(root, "buffers"));
    buffers = alloc(sizeof *buffers * (size_t)(nbuffers + 1));
    for (i = 0; i < nbuffers; i++) {
        struct js *b = at(get(root, "buffers"), i);
        const char *uri = str(get(b, "uri"), 0);
        size_t want = (size_t)num(get(b, "byteLength"), 0);
        if (!uri) {
            if (i || !bin)
                die(": buffer %d has no data", i);
            buffers[i].d = (uint8_t *)bin, buffers[i].n = binlen < want ? binlen : want;
        } else if (!memcmp(uri, "data:", 5)) {
            const char *p = uri;
            uint8_t *o;
            uint32_t acc = 0;
            int bits = 0;
            while (*p && *p != ',') p++;
            if (!*p) die(": buffer %d's data URI is broken", i);
            o = buffers[i].d = alloc(want + 4);
            for (p++; *p; p++) {
                int v = b64(*p);
                if (v < 0) continue;
                acc = acc << 6 | (uint32_t)v, bits += 6;
                if (bits >= 8 && (size_t)(o - buffers[i].d) < want)
                    *o++ = (uint8_t)(acc >> (bits -= 8));
                else if (bits >= 8)
                    bits -= 8;
            }
            buffers[i].n = (size_t)(o - buffers[i].d);
        } else
            die(": buffer %d is a file beside it (%s): a .glb with everything in it is wanted", i, uri);
    }
}

/* a bufferView's bytes */
static const uint8_t *view(int i, size_t *n, size_t *stride)
{
    struct js *v = at(get(root, "bufferViews"), i);
    int b = inum(get(v, "buffer"), -1);
    size_t off = (size_t)num(get(v, "byteOffset"), 0), l = (size_t)num(get(v, "byteLength"), 0);

    if (!v || b < 0 || b >= nbuffers || off > buffers[b].n || l > buffers[b].n - off)
        die(": bufferView %d is out of its buffer", i);
    *n = l;
    if (stride)
        *stride = (size_t)num(get(v, "byteStride"), 0);
    return buffers[b].d + off;
}

struct acc {
    const uint8_t *p;
    size_t stride;
    int ct, nc, count, norm;           /* componentType, components, elements, normalized */
};

static int csize(int ct) { return ct == 5120 || ct == 5121 ? 1 : ct == 5122 || ct == 5123 ? 2 : 4; }

static int ncomp(const char *t)
{
    return streq(t, "SCALAR") ? 1 : streq(t, "VEC2") ? 2 : streq(t, "VEC3") ? 3 : streq(t, "VEC4") ? 4 :
           streq(t, "MAT2") ? 4 : streq(t, "MAT3") ? 9 : streq(t, "MAT4") ? 16 : 0;
}

static struct acc accessor(int i)
{
    struct js *a = at(get(root, "accessors"), i), *sp;
    struct acc r;
    size_t es, n, need;

    memset(&r, 0, sizeof r);
    if (!a)
        die(": accessor %d is missing", i);
    r.ct = inum(get(a, "componentType"), 0);
    r.nc = ncomp(str(get(a, "type"), ""));
    r.count = inum(get(a, "count"), 0);
    r.norm = truth(get(a, "normalized"));
    if (r.ct < 5120 || r.ct > 5126 || r.ct == 5124 || !r.nc || r.count < 0)
        die(": accessor %d has a type I cannot read", i);
    es = (size_t)csize(r.ct) * (size_t)r.nc;
    if (get(a, "bufferView")) {
        size_t off = (size_t)num(get(a, "byteOffset"), 0);
        r.p = view(inum(get(a, "bufferView"), -1), &n, &r.stride);
        if (!r.stride)
            r.stride = es;
        need = r.count ? off + (size_t)(r.count - 1) * r.stride + es : 0;
        if (off > n || need > n)
            die(": accessor %d runs past its bufferView", i);
        r.p += off;
    }
    if (!r.p || (sp = get(a, "sparse"))) {   /* a copy of its own: zeros, or the view, with the sparse values over it */
        uint8_t *d = alloc(es * (size_t)r.count + 1);
        int k, cnt;
        if (r.p)
            for (k = 0; k < r.count; k++)
                memcpy(d + es * (size_t)k, r.p + r.stride * (size_t)k, es);
        r.p = d, r.stride = es;
        if ((sp = get(a, "sparse")) && (cnt = inum(get(sp, "count"), 0)) > 0) {
            struct js *ix = get(sp, "indices"), *vs = get(sp, "values");
            int ict = inum(get(ix, "componentType"), 5125);
            size_t in, vn;
            const uint8_t *ip = view(inum(get(ix, "bufferView"), -1), &in, 0) + (size_t)num(get(ix, "byteOffset"), 0);
            const uint8_t *vp = view(inum(get(vs, "bufferView"), -1), &vn, 0) + (size_t)num(get(vs, "byteOffset"), 0);
            if ((size_t)cnt * (size_t)csize(ict) > in || (size_t)cnt * es > vn)
                die(": accessor %d's sparse values run past their views", i);
            for (k = 0; k < cnt; k++) {
                uint32_t e = ict == 5121 ? ip[k] : ict == 5123 ? (uint32_t)(ip[2 * k] | ip[2 * k + 1] << 8) :
                             (uint32_t)ip[4 * k] | (uint32_t)ip[4 * k + 1] << 8 | (uint32_t)ip[4 * k + 2] << 16 |
                             (uint32_t)ip[4 * k + 3] << 24;
                if (e >= (uint32_t)r.count)
                    die(": accessor %d's sparse index %u is out of range", i, e);
                memcpy(d + es * e, vp + es * (size_t)k, es);
            }
        }
    }
    return r;
}

static uint32_t acc_u(const struct acc *a, int i, int c)
{
    const uint8_t *p = a->p + a->stride * (size_t)i + (size_t)csize(a->ct) * (size_t)c;

    switch (a->ct) {
    case 5120: case 5121: return p[0];
    case 5122: case 5123: return (uint32_t)(p[0] | p[1] << 8);
    default: return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    }
}

/* a component as glTF means it: a float, or an integer scaled to 0 .. 1 or -1 .. 1 if normalized */
static double acc_f(const struct acc *a, int i, int c)
{
    uint32_t u = acc_u(a, i, c);
    double v;
    float f;

    switch (a->ct) {
    case 5126: memcpy(&f, &u, 4); return f;
    case 5120: v = (int8_t)u; return a->norm ? (v / 127.0 < -1.0 ? -1.0 : v / 127.0) : v;
    case 5121: return a->norm ? u / 255.0 : u;
    case 5122: v = (int16_t)u; return a->norm ? (v / 32767.0 < -1.0 ? -1.0 : v / 32767.0) : v;
    case 5123: return a->norm ? u / 65535.0 : u;
    default: return u;
    }
}

/* ---------------------------------------------------------------- the model being made */

struct buf { uint8_t *d; size_t n, cap; };

static void put(struct buf *b, const void *p, size_t n)
{
    if (!n)
        return;
    if (b->n + n > b->cap) {
        b->cap = (b->n + n) * 2 + 256;
        b->d = grow(b->d, b->cap);
    }
    memcpy(b->d + b->n, p, n);
    b->n += n;
}

static void put8(struct buf *b, uint32_t v) { uint8_t c = (uint8_t)v; put(b, &c, 1); }
static void put16(struct buf *b, uint32_t v) { put8(b, v); put8(b, v >> 8); }
static void put32(struct buf *b, uint32_t v) { put16(b, v); put16(b, v >> 16); }

/* The sections, in the order they are written (FORMAT.md). */
enum { S_STRS, S_NODE, S_MESH, S_PART, S_MATL, S_TEXR, S_ANIM, S_CHAN, S_SKIN, S_JNTS,
       S_POS, S_NRM, S_UV, S_COL, S_SKV, S_IDX, S_KEYT, S_KEYV, S_PIX, S_COUNT };
static const char *const sname[S_COUNT] = { "strings", "nodes", "meshes", "parts", "materials", "textures",
    "animations", "channels", "skins", "joints", "positions", "normals", "texcoords", "colours",
    "skinning", "indices", "key times", "key values", "pixels" };
static struct buf sec[S_COUNT];

static uint32_t string_in(struct buf *b, const char *s)
{
    size_t i, n = 0;

    if (!s || !*s)
        return 0;
    while (s[n]) n++;
    for (i = 1; i + n < b->n; i++)     /* the same name twice is written once */
        if (!memcmp(b->d + i, s, n + 1) && b->d[i - 1] == 0)
            return (uint32_t)i;
    i = b->n;
    put(b, s, n + 1);
    return (uint32_t)i;
}

static uint32_t string(const char *s) { return string_in(&sec[S_STRS], s); }

static int pos_sh = 6, uv_sh = 4;      /* the finest steps: 1 / 1024 m, 1 / 4096 of a texture */

/* ---------------------------------------------------------------- meshes */

/* A vertex once quantized: two are one if every byte is the same. */
struct vtx {
    int32_t p[3];                      /* relative to the mesh's origin, in its steps: 0 .. 65535 */
    int32_t t[2];                      /* the same for texture coordinates */
    int8_t n[3];
    uint8_t c[4], j[4], w[4];
    uint8_t pad;
};

enum { HAS_N = 1, HAS_T = 2, HAS_C = 4, HAS_S = 8 };

struct mesh_out {
    int has, wide;
    uint32_t vfirst, vcount, nfirst, tfirst, cfirst, sfirst;
    int32_t porg[3], torg[2];
    int psh, tsh;
    struct vtx *v;
};

static int nvert, nvn, nvt, nvc, nvs;  /* vertices written so far: all, with normals, texcoords, colours, skinning */
static struct buf idx_vals;            /* every part's coded indices, u32, before the planes */
static int any_wide;
static long tris_total, tris_degenerate;

static uint32_t hash_v(const struct vtx *v)
{
    const uint8_t *p = (const uint8_t *)v;
    uint32_t h = 2166136261u;
    size_t i;

    for (i = 0; i < sizeof *v; i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

/* a quantizer for one axis of a mesh: origin, step, and what a value becomes */
struct quant { int64_t lo, hi; int sh; };

static void q_see(struct quant *q, int64_t v) { if (v < q->lo) q->lo = v; if (v > q->hi) q->hi = v; }

static void q_fix(struct quant *q, int base)
{
    int64_t range;

    if (q->lo > q->hi)
        q->lo = q->hi = 0;
    range = q->hi - q->lo;
    q->sh = base;
    while (((range + ((int64_t)1 << q->sh >> 1)) >> q->sh) > 65535)
        q->sh++;
}

static int32_t q_of(const struct quant *q, int64_t v) { return (int32_t)((v - q->lo + ((int64_t)1 << q->sh >> 1)) >> q->sh); }

/* every quantizer of a mesh's axes shares one step: the coarsest any needs */
static int q_join(struct quant *q, int n)
{
    int i, sh = 0;

    for (i = 0; i < n; i++)
        sh = q[i].sh > sh ? q[i].sh : sh;
    for (i = 0; i < n; i++)
        q[i].sh = sh;
    return sh;
}

static int nmat_in;                    /* the glTF's materials, to check a part's */

/* a part's texture coordinates: the set its material's base-colour texture names, else the first (0: it has none) */
static struct js *uv_of(struct js *pr, const char **set)
{
    static char name[] = "TEXCOORD_0";
    struct js *a = get(pr, "attributes");
    struct js *pbr = get(at(get(root, "materials"), inum(get(pr, "material"), -1)), "pbrMetallicRoughness");
    int n = inum(get(get(pbr, "baseColorTexture"), "texCoord"), 0);

    *set = name, name[9] = (char)('0' + (n > 0 && n < 10 ? n : 0));
    if (!get(a, name)) name[9] = '0';
    return get(a, name);
}

static void do_mesh(int mi, struct mesh_out *mo)
{
    struct js *m = at(get(root, "meshes"), mi), *prims = get(m, "primitives");
    const char *mname = str(get(m, "name"), "");
    int np = len(prims), p, k, c, cap = 0, nv = 0;
    struct quant qp[3], qt[2];
    uint32_t *table, tsize = 1;
    long corners = 0;
    int *keep = alloc(sizeof(int) * (size_t)(np + 1));

    memset(mo, 0, sizeof *mo);
    for (k = 0; k < 3; k++) qp[k].lo = INT64_MAX, qp[k].hi = INT64_MIN;
    for (k = 0; k < 2; k++) qt[k].lo = INT64_MAX, qt[k].hi = INT64_MIN;
    if (get(m, "weights") || len(get(at(prims, 0), "targets")))
        drop("mesh \"%s\": its morph targets (the game moves nodes, not vertices)", mname);

    /* which primitives are kept, what the mesh has, and its bounds */
    for (p = 0; p < np; p++) {
        struct js *pr = at(prims, p), *at_ = get(pr, "attributes");
        int mode = inum(get(pr, "mode"), 4), i;
        const char *set;
        struct js *uv = uv_of(pr, &set);
        struct acc a;
        if (mode < 4 || mode > 6) {
            drop("mesh \"%s\" part %d: its points or lines (mode %d): only triangles are drawn", mname, p, mode);
            continue;
        }
        if (!get(at_, "POSITION")) {
            drop("mesh \"%s\" part %d: it has no positions", mname, p);
            continue;
        }
        keep[p] = 1;
        if (get(at_, "NORMAL")) mo->has |= HAS_N;
        if (uv) mo->has |= HAS_T;
        if (get(at_, "COLOR_0")) mo->has |= HAS_C;
        if (get(at_, "JOINTS_0") && get(at_, "WEIGHTS_0")) mo->has |= HAS_S;
        for (i = 0; i < at_->n; i++) {
            const char *nm = at_->v[i]->key;
            if (!streq(nm, "POSITION") && !streq(nm, "NORMAL") && !streq(nm, set) && !streq(nm, "COLOR_0") &&
                !streq(nm, "JOINTS_0") && !streq(nm, "WEIGHTS_0"))
                drop("mesh \"%s\" part %d: its %s (%s)", mname, p, nm,
                     streq(nm, "TANGENT") ? "tangents serve normal maps, which the game has none of" :
                     "only the first set of colours and joints is kept, and the texture coordinates the base-colour texture uses");
        }
        a = accessor(inum(get(at_, "POSITION"), -1));
        if (a.nc != 3)
            die(": mesh \"%s\": positions are not 3D", mname);
        for (i = 0; i < a.count; i++)
            for (k = 0; k < 3; k++)
                q_see(&qp[k], rnd(acc_f(&a, i, k) * 65536.0));
        if (uv) {
            a = accessor(inum(uv, -1));
            for (i = 0; i < a.count; i++)
                for (k = 0; k < 2; k++)
                    q_see(&qt[k], rnd(acc_f(&a, i, k) * 65536.0));
        }
        if (inum(get(pr, "material"), -1) >= nmat_in)
            die(": mesh \"%s\" part %d: its material is missing", mname, p);
    }
    for (k = 0; k < 3; k++) q_fix(&qp[k], pos_sh);
    for (k = 0; k < 2; k++) q_fix(&qt[k], uv_sh);
    mo->psh = q_join(qp, 3);
    mo->tsh = q_join(qt, 2);
    for (k = 0; k < 3; k++) mo->porg[k] = clamp32(qp[k].lo);
    for (k = 0; k < 2; k++) mo->torg[k] = clamp32(qt[k].lo);
    if ((mo->has & HAS_T) == 0) mo->tsh = 0, mo->torg[0] = mo->torg[1] = 0;

    for (p = 0; p < np; p++)
        if (keep[p]) {
            struct js *pr = at(prims, p);
            struct acc a = accessor(inum(get(get(pr, "attributes"), "POSITION"), -1));
            corners += get(pr, "indices") ? accessor(inum(get(pr, "indices"), -1)).count : a.count;
        }
    while (tsize < (uint32_t)corners * 2 + 16) tsize <<= 1;
    table = alloc(sizeof *table * tsize);           /* vertex number + 1, 0 empty */

    for (p = 0; p < np; p++) {
        struct js *pr, *at_, *uv;
        const char *set;
        struct acc pa, na, ta, ca, ja, wa, ia;
        int hasi, nidx, mode, t, ntri, hw0;
        uint32_t ifirst = (uint32_t)(idx_vals.n / 4), hw;
        if (!keep[p])
            continue;
        pr = at(prims, p), at_ = get(pr, "attributes");
        mode = inum(get(pr, "mode"), 4);
        pa = accessor(inum(get(at_, "POSITION"), -1));
        memset(&na, 0, sizeof na), memset(&ta, 0, sizeof ta), memset(&ca, 0, sizeof ca);
        memset(&ja, 0, sizeof ja), memset(&wa, 0, sizeof wa), memset(&ia, 0, sizeof ia);
        if (get(at_, "NORMAL")) na = accessor(inum(get(at_, "NORMAL"), -1));
        if ((uv = uv_of(pr, &set))) ta = accessor(inum(uv, -1));
        if (get(at_, "COLOR_0")) ca = accessor(inum(get(at_, "COLOR_0"), -1));
        if ((mo->has & HAS_S) && get(at_, "JOINTS_0") && get(at_, "WEIGHTS_0"))
            ja = accessor(inum(get(at_, "JOINTS_0"), -1)), wa = accessor(inum(get(at_, "WEIGHTS_0"), -1));
        if ((na.p && na.count < pa.count) || (ta.p && ta.count < pa.count) || (ca.p && ca.count < pa.count) ||
            (ja.p && (ja.count < pa.count || wa.count < pa.count)))
            die(": mesh \"%s\" part %d: an attribute has fewer values than positions", mname, p);
        if ((hasi = get(pr, "indices") != 0))
            ia = accessor(inum(get(pr, "indices"), -1));
        nidx = hasi ? ia.count : pa.count;
        ntri = mode == 4 ? nidx / 3 : nidx >= 3 ? nidx - 2 : 0;
        hw0 = nv;
        hw = (uint32_t)nv;
        for (t = 0; t < ntri; t++) {
            int corner[3], id[3];
            struct vtx tv[3];
            for (c = 0; c < 3; c++)
                corner[c] = mode == 4 ? 3 * t + c :
                            mode == 5 ? (c == 0 ? t : c == 1 ? t + 1 + t % 2 : t + 2 - t % 2) :
                            (c == 0 ? t + 1 : c == 1 ? t + 2 : 0);
            for (c = 0; c < 3; c++) {
                uint32_t vi = hasi ? acc_u(&ia, corner[c], 0) : (uint32_t)corner[c];
                struct vtx v;
                if (vi >= (uint32_t)pa.count)
                    die(": mesh \"%s\" part %d: index %u is past its %d vertices", mname, p, vi, pa.count);
                memset(&v, 0, sizeof v);
                for (k = 0; k < 3; k++)
                    v.p[k] = q_of(&qp[k], rnd(acc_f(&pa, (int)vi, k) * 65536.0));
                if (na.p) {
                    double x = acc_f(&na, (int)vi, 0), y = acc_f(&na, (int)vi, 1), z = acc_f(&na, (int)vi, 2);
                    double l = gl_sqrt(x * x + y * y + z * z);
                    if (l > 0)
                        for (k = 0; k < 3; k++) {
                            int64_t q = rnd(acc_f(&na, (int)vi, k) / l * 127.0);
                            v.n[k] = (int8_t)(q > 127 ? 127 : q < -127 ? -127 : q);
                        }
                }
                if (ta.p)
                    for (k = 0; k < 2; k++)
                        v.t[k] = q_of(&qt[k], rnd(acc_f(&ta, (int)vi, k) * 65536.0));
                if (mo->has & HAS_C) {
                    if (ca.p) {
                        for (k = 0; k < 3; k++)
                            v.c[k] = srgb(acc_f(&ca, (int)vi, k));
                        v.c[3] = ca.nc == 4 ? unit8(acc_f(&ca, (int)vi, 3)) : 255;
                    } else
                        v.c[0] = v.c[1] = v.c[2] = v.c[3] = 255;
                }
                if (ja.p) {
                    int sum = 0, big = 0;
                    for (k = 0; k < 4; k++) {
                        uint32_t jv = acc_u(&ja, (int)vi, k);
                        if (jv > 255)
                            die(": mesh \"%s\": a vertex is bound to joint %u: at most 256 joints a skin", mname, jv);
                        v.j[k] = (uint8_t)jv;
                        v.w[k] = unit8(acc_f(&wa, (int)vi, k));
                        sum += v.w[k];
                        if (v.w[k] > v.w[big]) big = k;
                    }
                    if (sum)
                        v.w[big] = (uint8_t)(v.w[big] + 255 - sum);
                }
                tv[c] = v;
            }
            tris_total++;
            if (!memcmp(&tv[0], &tv[1], sizeof *tv) || !memcmp(&tv[1], &tv[2], sizeof *tv) || !memcmp(&tv[0], &tv[2], sizeof *tv)) {
                tris_degenerate++;     /* two corners the same once quantized: it covers nothing */
                continue;
            }
            for (c = 0; c < 3; c++) {  /* each corner's number: a vertex seen before, or the next */
                uint32_t h = hash_v(&tv[c]) & (tsize - 1), s;
                while ((s = table[h]) && memcmp(&mo->v[s - 1], &tv[c], sizeof tv[c]))
                    h = (h + 1) & (tsize - 1);
                if (!s) {
                    if (nv == cap)
                        mo->v = grow(mo->v, sizeof *mo->v * (size_t)(cap = cap ? cap * 2 : 256));
                    mo->v[nv] = tv[c];
                    table[h] = s = (uint32_t)++nv;
                }
                id[c] = (int)s - 1;
            }
            for (c = 0; c < 3; c++) {      /* coded against the high-water mark: a new vertex is 0 */
                uint32_t code = hw - (uint32_t)id[c];
                if ((uint32_t)id[c] == hw)
                    hw++;
                put32(&idx_vals, code);
            }
        }
        {
            struct buf *pb = &sec[S_PART];
            int mat = inum(get(pr, "material"), -1);
            put16(pb, mat < 0 ? 0xffff : (uint32_t)mat);
            put16(pb, 0);
            put32(pb, ifirst);
            put32(pb, (uint32_t)(idx_vals.n / 4) - ifirst);
            put32(pb, (uint32_t)hw0);
        }
    }
    mo->vcount = (uint32_t)nv;
    mo->wide = nv > 65536;
    any_wide |= mo->wide;
    gl_free(table);
    gl_free(keep);
}

/* A box collider as a mesh: its 8 corners, size[k] across each axis about
   the node's origin, and 12 triangles facing out, in this order. */
static const uint8_t box_tri[36] = { 4, 6, 2, 4, 2, 0, 1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4,
                                     6, 7, 3, 6, 3, 2, 2, 3, 1, 2, 1, 0, 4, 5, 7, 4, 7, 6 };

static void do_box(const double size[3], struct mesh_out *mo)
{
    struct quant qp[3];
    int k, e, nv = 0, id[8];
    uint32_t ifirst = (uint32_t)(idx_vals.n / 4), hw = 0;

    memset(mo, 0, sizeof *mo);
    for (k = 0; k < 3; k++) {
        qp[k].lo = rnd(-size[k] / 2.0 * 65536.0), qp[k].hi = rnd(size[k] / 2.0 * 65536.0);
        q_fix(&qp[k], pos_sh);
    }
    mo->psh = q_join(qp, 3);
    for (k = 0; k < 3; k++) mo->porg[k] = clamp32(qp[k].lo);
    mo->v = alloc(sizeof *mo->v * 8);
    for (k = 0; k < 8; k++) id[k] = -1;
    for (k = 0; k < 36; k++) {
        int c = box_tri[k];
        if (id[c] < 0) {
            for (e = 0; e < 3; e++)
                mo->v[nv].p[e] = q_of(&qp[e], c >> e & 1 ? qp[e].hi : qp[e].lo);
            id[c] = nv++;
        }
        put32(&idx_vals, hw - (uint32_t)id[c]);
        if ((uint32_t)id[c] == hw)
            hw++;
    }
    put16(&sec[S_PART], 0xffff);
    put16(&sec[S_PART], 0);
    put32(&sec[S_PART], ifirst);
    put32(&sec[S_PART], 36);
    put32(&sec[S_PART], 0);
    mo->vcount = 8;
    tris_total += 12;
}

/* ---------------------------------------------------------------- nodes */

static int nnodes, *order, *newof, *parent_of;
static int nmesh_in, *box_of;          /* the glTF's meshes; a box shape's mesh, after them, or -1 */

/* A node's collider (OMI_physics_body and OMI_physics_shape): its shape's
   kind (1 convex, 2 triangle mesh, 3 box), and how it moves (1 static,
   2 kinematic, 3 dynamic) plus 4 for a trigger, which is not solid. A
   shape is a mesh, which becomes the node's; a box is a mesh of its 8
   corners (do_box). */
static void collider(struct js *n, int *mesh, int *kind, int *motion)
{
    struct js *b = get(get(n, "extensions"), "OMI_physics_body"), *c = get(b, "collider"), *tr = get(b, "trigger");
    struct js *shapes = get(get(get(root, "extensions"), "OMI_physics_shape"), "shapes"), *sh;
    const char *name = str(get(n, "name"), ""), *mt = str(get(get(b, "motion"), "type"), ""), *ty;
    int si;

    *kind = *motion = 0;
    if (!b)
        return;
    *motion = streq(mt, "static") ? 1 : streq(mt, "kinematic") ? 2 : streq(mt, "dynamic") ? 3 : 0;
    if (c && tr)
        drop("node \"%s\": its trigger (it has a collider too, which is kept)", name);
    if (!c && tr)
        c = tr, *motion |= 4;
    if (!c)
        return;
    si = inum(get(c, "shape"), -1);
    if (!(sh = at(shapes, si)))
        die(": node \"%s\": its collider's shape %d is not there", name, si);
    ty = str(get(sh, "type"), "");
    if (*mesh >= 0) {
        drop("node \"%s\": its collider (the node draws a mesh: put the collider on a node of its own)", name);
        *motion = 0;
        return;
    }
    if (streq(ty, "convex") || streq(ty, "trimesh")) {
        *mesh = inum(get(get(sh, ty), "mesh"), -1);
        if (*mesh < 0 || *mesh >= nmesh_in)
            die(": shape %d's mesh is not there", si);
        *kind = ty[0] == 'c' ? 1 : 2;
    } else if (streq(ty, "box"))
        *mesh = box_of[si], *kind = 3;
    else {
        drop("node \"%s\": its collider, a %s (only a box, a convex hull or a triangle mesh is kept)", name, ty);
        *motion = 0;
    }
}

static void visit(int n, int parent, int depth)
{
    struct js *kids = get(at(get(root, "nodes"), n), "children");
    int i;

    if (n < 0 || n >= nnodes || newof[n] >= 0)
        die(": node %d is listed twice or is not there", n);
    if (depth > 1000)
        die(": the node tree is too deep");
    newof[n] = order[0]++;
    order[newof[n] + 1] = n;
    parent_of[newof[n]] = parent;
    for (i = 0; i < len(kids); i++)
        visit(inum(at(kids, i), -1), newof[n], depth + 1);
}

/* a rotation matrix's quaternion (x, y, z, w), the usual way, by its largest diagonal */
static void mat_quat(const double m[3][3], double q[4])
{
    double tr = m[0][0] + m[1][1] + m[2][2], s;

    if (tr > 0) {
        s = gl_sqrt(tr + 1.0) * 2.0;
        q[3] = 0.25 * s, q[0] = (m[2][1] - m[1][2]) / s, q[1] = (m[0][2] - m[2][0]) / s, q[2] = (m[1][0] - m[0][1]) / s;
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        s = gl_sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]) * 2.0;
        q[3] = (m[2][1] - m[1][2]) / s, q[0] = 0.25 * s, q[1] = (m[0][1] + m[1][0]) / s, q[2] = (m[0][2] + m[2][0]) / s;
    } else if (m[1][1] > m[2][2]) {
        s = gl_sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]) * 2.0;
        q[3] = (m[0][2] - m[2][0]) / s, q[0] = (m[0][1] + m[1][0]) / s, q[1] = 0.25 * s, q[2] = (m[1][2] + m[2][1]) / s;
    } else {
        s = gl_sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]) * 2.0;
        q[3] = (m[1][0] - m[0][1]) / s, q[0] = (m[0][2] + m[2][0]) / s, q[1] = (m[1][2] + m[2][1]) / s, q[2] = 0.25 * s;
    }
}

static void do_nodes(void)
{
    struct js *nodes = get(root, "nodes"), *scenes = get(root, "scenes");
    int i, k, sc = inum(get(root, "scene"), 0), *child;

    nnodes = len(nodes);
    order = alloc(sizeof(int) * (size_t)(nnodes + 2));
    newof = alloc(sizeof(int) * (size_t)(nnodes + 1));
    parent_of = alloc(sizeof(int) * (size_t)(nnodes + 1));
    child = alloc(sizeof(int) * (size_t)(nnodes + 1));
    for (i = 0; i < nnodes; i++) {
        struct js *kids = get(at(nodes, i), "children");
        newof[i] = -1;
        for (k = 0; k < len(kids); k++)
            if (inum(at(kids, k), -1) >= 0 && inum(at(kids, k), -1) < nnodes)
                child[inum(at(kids, k), -1)] = 1;
    }
    if (len(scenes) > 1)
        say("%d scenes: the nodes of scene %d first, then the rest", len(scenes), sc);
    for (i = 0; i < len(get(at(scenes, sc), "nodes")); i++)
        visit(inum(at(get(at(scenes, sc), "nodes"), i), -1), -1, 0);
    for (i = 0; i < nnodes; i++)
        if (newof[i] < 0 && !child[i])
            visit(i, -1, 0);
    for (i = 0; i < nnodes; i++)
        if (newof[i] < 0)
            die(": node %d is in a loop", i);
    if (nnodes > 0xfffe)
        die(": %d nodes: at most 65534", nnodes);

    for (k = 0; k < nnodes; k++) {
        struct js *n = at(nodes, order[k + 1]), *mx = get(n, "matrix");
        double t[3] = { 0, 0, 0 }, r[4] = { 0, 0, 0, 1 }, s[3] = { 1, 1, 1 }, l;
        int mesh = inum(get(n, "mesh"), -1), skin = inum(get(n, "skin"), -1), kind, motion;
        struct buf *b = &sec[S_NODE];
        if (len(mx) == 16) {           /* a matrix, taken apart: translation, scale and rotation */
            double m[3][3];
            int c;
            for (c = 0; c < 3; c++) {
                t[c] = num(at(mx, 12 + c), 0);
                s[c] = gl_sqrt(num(at(mx, 4 * c), 0) * num(at(mx, 4 * c), 0) + num(at(mx, 4 * c + 1), 0) * num(at(mx, 4 * c + 1), 0) +
                               num(at(mx, 4 * c + 2), 0) * num(at(mx, 4 * c + 2), 0));
            }
            if (num(at(mx, 0), 0) * (num(at(mx, 5), 0) * num(at(mx, 10), 0) - num(at(mx, 9), 0) * num(at(mx, 6), 0)) -
                num(at(mx, 4), 0) * (num(at(mx, 1), 0) * num(at(mx, 10), 0) - num(at(mx, 9), 0) * num(at(mx, 2), 0)) +
                num(at(mx, 8), 0) * (num(at(mx, 1), 0) * num(at(mx, 6), 0) - num(at(mx, 5), 0) * num(at(mx, 2), 0)) < 0)
                s[0] = -s[0];
            for (c = 0; c < 3; c++)
                for (i = 0; i < 3; i++)
                    m[i][c] = s[c] != 0 ? num(at(mx, 4 * c + i), 0) / s[c] : (i == c);
            mat_quat(m, r);
        } else {
            for (i = 0; i < 3; i++) t[i] = num(at(get(n, "translation"), i), 0);
            for (i = 0; i < 4; i++) r[i] = num(at(get(n, "rotation"), i), i == 3);
            for (i = 0; i < 3; i++) s[i] = num(at(get(n, "scale"), i), 1);
        }
        l = gl_sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2] + r[3] * r[3]);
        if (l > 0)
            for (i = 0; i < 4; i++) r[i] = r[i] / l;
        if (get(n, "weights"))
            drop("node \"%s\": its morph weights", str(get(n, "name"), ""));
        if (get(n, "camera"))
            drop("node \"%s\": its camera (the node is kept, to find it by name)", str(get(n, "name"), ""));
        if (mesh >= len(get(root, "meshes")) || skin >= len(get(root, "skins")))
            die(": node %d names a mesh or skin that is not there", order[k + 1]);
        collider(n, &mesh, &kind, &motion);
        put32(b, string(str(get(n, "name"), "")));
        put16(b, parent_of[k] < 0 ? 0xffff : (uint32_t)parent_of[k]);
        put16(b, mesh < 0 ? 0xffff : (uint32_t)mesh);
        put16(b, skin < 0 ? 0xffff : (uint32_t)skin);
        put8(b, (uint32_t)kind);
        put8(b, (uint32_t)motion);
        for (i = 0; i < 3; i++) put32(b, (uint32_t)clamp32(rnd(t[i] * 65536.0)));
        for (i = 0; i < 4; i++) {
            int64_t q = rnd(r[i] * 16384.0);
            put16(b, (uint32_t)(q > 16384 ? 16384 : q < -16384 ? -16384 : q));
        }
        for (i = 0; i < 3; i++) put32(b, (uint32_t)clamp32(rnd(s[i] * 65536.0)));
    }
    gl_free(child);
}

/* ---------------------------------------------------------------- textures */

#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_FAILURE_STRINGS
#define STBI_ASSERT(x) ((void)0)
#define STBI_MALLOC(n) gl_alloc(n)
#define STBI_REALLOC(p, n) gl_realloc(p, n)
#define STBI_FREE(p) gl_free(p)
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

static int *tex_of;                    /* a glTF texture's number here, -1 not yet, -2 refused */
static int ntex;
static long texels_total;

/* The shared file (-t): its strings, textures and pixels, which every
   model imported with it shares, each texture once. */
static const char *lib_path;
static struct buf lib_str, lib_tex, lib_pix;
static int lib_added, lib_existed;

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | rd16(p + 2) << 16; }

/* a texture record in tex, its pixels in pix, with the same size, kind and
   pixels as these (key: a record's bytes 4 .. 11), or -1 */
static int find_tex(const struct buf *tex, const struct buf *pix, const uint8_t key[8], const struct buf *px)
{
    size_t r;

    for (r = 0; r + 24 <= tex->n; r += 24) {
        const uint8_t *t = tex->d + r;
        if (!t[23] && !memcmp(t + 4, key, 8) && rd32(t + 16) == px->n && rd32(t + 12) <= pix->n &&
            px->n <= pix->n - rd32(t + 12) && !memcmp(pix->d + rd32(t + 12), px->d, px->n))
            return (int)(r / 24);
    }
    return -1;
}

static void lib_load(void)
{
    size_t n, at = 8 + 4 * S_COUNT;
    uint8_t *d = gl_read(lib_path, &n);
    int i;

    put8(&lib_str, 0);
    if (!(lib_existed = d != 0))       /* not there yet: made new */
        return;
    if (n < at || memcmp(d, "FLMD", 4) || rd16(d + 4) != 2)
        die(": %s is not a floplib model of this version", lib_path);
    for (i = 0; i < S_COUNT; i++) {
        uint32_t l = rd32(d + 8 + 4 * i);
        if (l > n - at || (l && i != S_STRS && i != S_TEXR && i != S_PIX))
            die(": %s is not a shared texture file (textures and their names alone)", lib_path);
        if (i == S_STRS) lib_str.n = 0, put(&lib_str, d + at, l);
        if (i == S_TEXR) put(&lib_tex, d + at, l);
        if (i == S_PIX) put(&lib_pix, d + at, l);
        at += l;
    }
    if (lib_tex.n % 24 || !lib_str.n || lib_str.d[0] || lib_str.d[lib_str.n - 1])
        die(": %s is damaged", lib_path);
    gl_free(d);
}

static void lib_save(void)
{
    struct buf f;
    int i;

    if (!lib_added && lib_existed)
        return;
    memset(&f, 0, sizeof f);
    put(&f, "FLMD", 4);
    put16(&f, 2);
    put16(&f, 0);
    for (i = 0; i < S_COUNT; i++)
        put32(&f, i == S_STRS ? (uint32_t)lib_str.n : i == S_TEXR ? (uint32_t)lib_tex.n : i == S_PIX ? (uint32_t)lib_pix.n : 0);
    put(&f, lib_str.d, lib_str.n);
    put(&f, lib_tex.d, lib_tex.n);
    put(&f, lib_pix.d, lib_pix.n);
    if (!gl_write(lib_path, f.d, f.n))
        die(": cannot write %s", lib_path);
    say("%s: %z textures, %z bytes", lib_path, lib_tex.n / 24, f.n);
}

static int texture(int ti, const char *mname)
{
    struct js *t = at(get(root, "textures"), ti), *im, *smp;
    int src, w, h, comp, i, x, y, ncol = 0, alpha = 0, k;
    const uint8_t *data;
    size_t n;
    uint8_t *px, key[8], rec[24];
    uint32_t *pal, off, ht[1024];
    struct buf pxb, rb;
    const char *iname;

    if (!t) {
        drop("material \"%s\": its texture %d, which is not there", mname, ti);
        return -1;
    }
    if (tex_of[ti] != -1)
        return tex_of[ti];
    tex_of[ti] = -2;
    src = inum(get(t, "source"), -1);
    if (src < 0) {
        drop("texture %d: no PNG or JPEG source (%s): its material keeps its colour", ti,
             get(t, "extensions") ? "only an extension's image, which I cannot decode" : "none given");
        return -1;
    }
    im = at(get(root, "images"), src);
    if (!im) die(": texture %d's image %d is not there", ti, src);
    if (!get(im, "bufferView")) {
        drop("image %d: it is a file beside the .glb (%s): its material keeps its colour", src, str(get(im, "uri"), "?"));
        return -1;
    }
    iname = str(get(im, "name"), "");
    data = view(inum(get(im, "bufferView"), -1), &n, 0);
    px = stbi_load_from_memory(data, (int)n, &w, &h, &comp, 4);
    if (!px) {
        drop("image %d (%s): not a PNG or JPEG I can decode: its material keeps its colour", src, str(get(im, "mimeType"), "?"));
        return -1;
    }
    if (w > 65535 || h > 65535) die(": image %d is %d x %d: at most 65535 a side", src, w, h);

    /* its colours, by first appearance, up to 257 */
    pal = alloc(sizeof *pal * 257);
    memset(ht, 0, sizeof ht);
    memset(&pxb, 0, sizeof pxb);
    for (i = 0; i < w * h && ncol <= 256; i++) {
        uint32_t c = (uint32_t)px[4 * i] | (uint32_t)px[4 * i + 1] << 8 | (uint32_t)px[4 * i + 2] << 16 | (uint32_t)px[4 * i + 3] << 24;
        uint32_t hh = (c * 2654435761u) >> 22;
        alpha |= px[4 * i + 3] != 255;
        while (ht[hh] && pal[ht[hh] - 1] != c) hh = (hh + 1) & 1023;
        if (!ht[hh]) { pal[ncol] = c; ht[hh] = (uint32_t)++ncol; }
    }
    for (; i < w * h; i++)
        alpha |= px[4 * i + 3] != 255;
    if (ncol <= 256) {                 /* a palette and a byte a texel: exact */
        for (i = 0; i < ncol; i++) put32(&pxb, pal[i]);
        for (i = 0; i < w * h; i++) {
            uint32_t c = (uint32_t)px[4 * i] | (uint32_t)px[4 * i + 1] << 8 | (uint32_t)px[4 * i + 2] << 16 | (uint32_t)px[4 * i + 3] << 24;
            uint32_t hh = (c * 2654435761u) >> 22;
            while (pal[ht[hh] - 1] != c) hh = (hh + 1) & 1023;
            put8(&pxb, ht[hh] - 1);
        }
    } else                             /* planes of red, green, blue and alpha, each texel less the one left of it */
        for (i = 0; i < (alpha ? 4 : 3); i++)
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++)
                    put8(&pxb, (uint32_t)(px[4 * (y * w + x) + i] - (x ? px[4 * (y * w + x - 1) + i] : 0)));
    gl_free(pal);
    stbi_image_free(px);
    key[0] = (uint8_t)w, key[1] = (uint8_t)(w >> 8), key[2] = (uint8_t)h, key[3] = (uint8_t)(h >> 8);
    key[4] = ncol <= 256 ? 1 : 0, key[5] = (uint8_t)alpha;
    key[6] = ncol <= 256 ? (uint8_t)ncol : 0, key[7] = ncol <= 256 ? (uint8_t)(ncol >> 8) : 0;

    /* its pixels: once in this model, or once in the shared file */
    if (lib_path) {
        if ((k = find_tex(&lib_tex, &lib_pix, key, &pxb)) < 0) {
            k = (int)(lib_tex.n / 24);
            if (k > 0xfffe) die(": %s has too many textures", lib_path);
            put32(&lib_tex, string_in(&lib_str, iname));
            put(&lib_tex, key, 8);
            put32(&lib_tex, (uint32_t)lib_pix.n);
            put32(&lib_tex, (uint32_t)pxb.n);
            put32(&lib_tex, 0);        /* wrap and filter: each model's own record says */
            put(&lib_pix, pxb.d, pxb.n);
            lib_added = 1;
            texels_total += (long)w * h;
            say("texture \"%s\": %d x %d, added to %s", iname, w, h, lib_path);
        }
        off = (uint32_t)k;
    } else if ((k = find_tex(&sec[S_TEXR], &sec[S_PIX], key, &pxb)) >= 0)
        off = rd32(sec[S_TEXR].d + 24 * (size_t)k + 12);
    else {
        off = (uint32_t)sec[S_PIX].n;
        put(&sec[S_PIX], pxb.d, pxb.n);
        texels_total += (long)w * h;
    }
    if ((long)w * h > 256 * 256)
        warn("image \"%s\" is %d x %d, %d texels: over 65536, worth knowing on a floppy", iname, w, h, w * h);

    smp = at(get(root, "samplers"), inum(get(t, "sampler"), -1));
    memset(&rb, 0, sizeof rb);
    put32(&rb, string(iname));
    put(&rb, key, 8);
    put32(&rb, off);
    put32(&rb, (uint32_t)pxb.n);
    {
        int ws = inum(get(smp, "wrapS"), 10497), wt = inum(get(smp, "wrapT"), 10497), mag = inum(get(smp, "magFilter"), 0);
        put8(&rb, ws == 33071 ? 1 : ws == 33648 ? 2 : 0);
        put8(&rb, wt == 33071 ? 1 : wt == 33648 ? 2 : 0);
        put8(&rb, mag == 9728 ? 1 : mag == 9729 ? 2 : 0);
        put8(&rb, lib_path ? 1 : 0);
    }
    memcpy(rec, rb.d, 24);
    gl_free(rb.d);
    gl_free(pxb.d);

    /* a record the same as one before is that one */
    for (k = 0; k < ntex; k++)
        if (!memcmp(sec[S_TEXR].d + 24 * (size_t)k, rec, 24))
            return tex_of[ti] = k;
    put(&sec[S_TEXR], rec, 24);
    say("texture \"%s\": %d x %d, %s%s", iname, w, h,
        ncol <= 256 ? (alpha ? "a palette with alpha" : "a palette") : (alpha ? "RGBA" : "RGB"), lib_path ? ", shared" : "");
    k = ntex++;
    if (ntex > 0xfffe) die(": too many textures");
    return tex_of[ti] = k;
}

/* ---------------------------------------------------------------- materials */

static void do_materials(void)
{
    struct js *ms = get(root, "materials");
    int i, k;

    tex_of = alloc(sizeof(int) * (size_t)(len(get(root, "textures")) + 1));
    for (i = 0; i < len(get(root, "textures")); i++) tex_of[i] = -1;
    for (i = 0; i < len(ms); i++) {
        struct js *m = at(ms, i), *pbr = get(m, "pbrMetallicRoughness"), *bt = get(pbr, "baseColorTexture");
        struct js *ext = get(m, "extensions"), *es = get(ext, "KHR_materials_emissive_strength");
        const char *name = str(get(m, "name"), ""), *am = str(get(m, "alphaMode"), "OPAQUE");
        double base[4], em[3], strength = num(get(es, "emissiveStrength"), 1.0);
        int tex = -1, unlit = get(ext, "KHR_materials_unlit") != 0;
        struct buf *b = &sec[S_MATL];
        for (k = 0; k < 4; k++) base[k] = num(at(get(pbr, "baseColorFactor"), k), 1.0);
        for (k = 0; k < 3; k++) em[k] = num(at(get(m, "emissiveFactor"), k), 0.0) * strength;
        if (bt) {
            if (get(get(bt, "extensions"), "KHR_texture_transform"))
                drop("material \"%s\": its texture's transform (offset, scale, rotation): baked in the coordinates, it would be kept", name);
            tex = texture(inum(get(bt, "index"), -1), name);
        }
        if (get(pbr, "metallicRoughnessTexture"))
            drop("material \"%s\": its metal and roughness map (no shading uses it; its factors are kept)", name);
        if (get(m, "normalTexture"))
            drop("material \"%s\": its normal map (the game's light is per face or per vertex)", name);
        if (get(m, "occlusionTexture"))
            drop("material \"%s\": its occlusion map (bake it into the colours or the texture to keep it)", name);
        if (get(m, "emissiveTexture"))
            drop("material \"%s\": its emission map (its emissive colour is kept)", name);
        for (k = 0; ext && k < ext->n; k++)
            if (!streq(ext->v[k]->key, "KHR_materials_unlit") && !streq(ext->v[k]->key, "KHR_materials_emissive_strength"))
                drop("material \"%s\": %s (nothing in the game draws it)", name, ext->v[k]->key);
        put32(b, string(name));
        for (k = 0; k < 3; k++) put8(b, srgb(base[k]));
        put8(b, unit8(base[3]));
        for (k = 0; k < 3; k++) put8(b, srgb(em[k] > 1.0 ? 1.0 : em[k]));
        put8(b, streq(am, "MASK") ? 1u : streq(am, "BLEND") ? 2u : 0u);
        put8(b, unit8(num(get(m, "alphaCutoff"), 0.5)));
        put8(b, unit8(num(get(pbr, "metallicFactor"), 1.0)));
        put8(b, unit8(num(get(pbr, "roughnessFactor"), 1.0)));
        put8(b, (uint32_t)(truth(get(m, "doubleSided")) | unlit << 1));
        put16(b, tex < 0 ? 0xffff : (uint32_t)tex);
        put16(b, 0);
    }
    if (len(ms) > 0xfffe) die(": too many materials");
}

/* ---------------------------------------------------------------- animations and skins */

static long keys_total, rests_left;

/* the i32 at byte at of b */
static int32_t get32(const struct buf *b, size_t at)
{
    return (int32_t)((uint32_t)b->d[at] | (uint32_t)b->d[at + 1] << 8 | (uint32_t)b->d[at + 2] << 16 | (uint32_t)b->d[at + 3] << 24);
}

/* 1 if the channel whose values start at byte v of the key values holds
   its node's rest value at every key (a cubic key's tangents 0): it moves
   nothing, so it is left out (FORMAT.md) */
static int holds_rest(int node, int pk, int cubic, int count, size_t v)
{
    const struct buf *n = &sec[S_NODE];
    size_t at = (size_t)node * 44 + (pk == 0 ? 12 : pk == 1 ? 24 : 32);
    int nc = pk == 1 ? 4 : 3, k, e, per = cubic ? 3 : 1;

    for (k = 0; k < count * per; k++)
        for (e = 0; e < nc; e++) {
            int32_t want = !cubic || k % 3 == 1
                ? (pk == 1 ? (int16_t)(n->d[at + 2 * e] | n->d[at + 2 * e + 1] << 8) : get32(n, at + 4 * e)) : 0;
            if (get32(&sec[S_KEYV], v + 4 * ((size_t)k * nc + e)) != want)
                return 0;
        }
    return 1;
}

static void do_animations(void)
{
    struct js *as = get(root, "animations");
    int i, c, k, nch = 0;

    for (i = 0; i < len(as); i++) {
        struct js *a = at(as, i), *chs = get(a, "channels"), *sms = get(a, "samplers");
        const char *name = str(get(a, "name"), "");
        uint32_t first = (uint32_t)nch, length = 0;
        for (c = 0; c < len(chs); c++) {
            struct js *ch = at(chs, c), *tg = get(ch, "target"), *sm = at(sms, inum(get(ch, "sampler"), -1));
            const char *path = str(get(tg, "path"), ""), *ip = str(get(sm, "interpolation"), "LINEAR");
            int node = inum(get(tg, "node"), -1), pk, nc, cubic = streq(ip, "CUBICSPLINE");
            struct acc in, out;
            uint32_t kfirst = (uint32_t)(sec[S_KEYT].n / 4), vfirst = (uint32_t)sec[S_KEYV].n;
            if (!sm) die(": animation \"%s\" channel %d has no sampler", name, c);
            if (streq(path, "weights")) { drop("animation \"%s\": its morph weights", name); continue; }
            if (node < 0 || node >= nnodes) { drop("animation \"%s\" channel %d: no node (an extension's target)", name, c); continue; }
            pk = streq(path, "translation") ? 0 : streq(path, "rotation") ? 1 : streq(path, "scale") ? 2 : -1;
            if (pk < 0) { drop("animation \"%s\": a channel of %s", name, path); continue; }
            nc = pk == 1 ? 4 : 3;
            in = accessor(inum(get(sm, "input"), -1));
            out = accessor(inum(get(sm, "output"), -1));
            if (out.nc != nc || out.count < in.count * (cubic ? 3 : 1))
                die(": animation \"%s\" channel %d: its values do not match its keys", name, c);
            for (k = 0; k < in.count; k++) {
                int64_t t = rnd(acc_f(&in, k, 0) * 65536.0);
                uint32_t tu = t < 0 ? 0 : t > 0xffffffff ? 0xffffffff : (uint32_t)t;
                put32(&sec[S_KEYT], tu);
                length = tu > length ? tu : length;
            }
            for (k = 0; k < in.count * (cubic ? 3 : 1); k++) {
                int e;
                for (e = 0; e < nc; e++)
                    put32(&sec[S_KEYV], (uint32_t)clamp32(rnd(acc_f(&out, k, e) * (pk == 1 ? 16384.0 : 65536.0))));
            }
            if (holds_rest(newof[node], pk, cubic, in.count, vfirst)) {   /* nothing moved: its keys taken back */
                sec[S_KEYT].n = (size_t)kfirst * 4, sec[S_KEYV].n = vfirst;
                rests_left++;
                continue;
            }
            keys_total += in.count;
            put16(&sec[S_CHAN], (uint32_t)newof[node]);
            put8(&sec[S_CHAN], (uint32_t)pk);
            put8(&sec[S_CHAN], streq(ip, "STEP") ? 0u : cubic ? 2u : 1u);
            put32(&sec[S_CHAN], kfirst);
            put32(&sec[S_CHAN], (uint32_t)in.count);
            put32(&sec[S_CHAN], vfirst);
            nch++;
        }
        put32(&sec[S_ANIM], string(name));
        put16(&sec[S_ANIM], first);
        put16(&sec[S_ANIM], (uint32_t)nch - first);
        put32(&sec[S_ANIM], length);
        put32(&sec[S_ANIM], truth(get(get(a, "extras"), "loop")) ? 1u : 0u);   /* a clip that loops: extras.loop */
        if (nch > 0xfffe) die(": too many animation channels");
    }
}

static void do_skins(void)
{
    struct js *ss = get(root, "skins");
    int i, k, r, c, nj = 0;

    for (i = 0; i < len(ss); i++) {
        struct js *s = at(ss, i), *js_ = get(s, "joints");
        int sk = inum(get(s, "skeleton"), -1), hasm = get(s, "inverseBindMatrices") != 0;
        struct acc m;
        memset(&m, 0, sizeof m);
        if (hasm) {
            m = accessor(inum(get(s, "inverseBindMatrices"), -1));
            if (m.nc != 16 || m.count < len(js_)) die(": skin %d's matrices do not match its joints", i);
        }
        if (len(js_) > 256) die(": skin %d has %d joints: at most 256", i, len(js_));
        put32(&sec[S_SKIN], string(str(get(s, "name"), "")));
        put16(&sec[S_SKIN], sk >= 0 && sk < nnodes ? (uint32_t)newof[sk] : 0xffff);
        put16(&sec[S_SKIN], (uint32_t)len(js_));
        put32(&sec[S_SKIN], (uint32_t)nj);
        for (k = 0; k < len(js_); k++) {
            int n = inum(at(js_, k), -1);
            if (n < 0 || n >= nnodes) die(": skin %d's joint %d is not a node", i, k);
            put16(&sec[S_JNTS], (uint32_t)newof[n]);
            for (r = 0; r < 3; r++)
                for (c = 0; c < 4; c++)
                    put32(&sec[S_JNTS], (uint32_t)clamp32(hasm ? rnd(acc_f(&m, k, c * 4 + r) * 65536.0) : (r == c) * 65536));
            nj++;
        }
    }
}

/* ---------------------------------------------------------------- the vertex streams */

/* a 16-bit value's planes: all the low bytes, then all the high */
static void planes16(struct buf *b, const uint16_t *v, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) put8(b, v[i]);
    for (i = 0; i < n; i++) put8(b, (uint32_t)v[i] >> 8);
}

static void do_streams(struct mesh_out *mo, int nm)
{
    int m, k;
    uint32_t i;
    size_t n;
    uint16_t *t;
    uint8_t *t8;

    /* positions: x, y and z, as they are (the change from the vertex before packed worse) */
    t = alloc(sizeof *t * (size_t)(nvert + 1));
    for (k = 0; k < 3; k++) {
        for (m = 0, n = 0; m < nm; m++)
            for (i = 0; i < mo[m].vcount; i++)
                t[n++] = (uint16_t)mo[m].v[i].p[k];
        planes16(&sec[S_POS], t, n);
    }
    for (k = 0; k < 2; k++) {
        for (m = 0, n = 0; m < nm; m++)
            if (mo[m].has & HAS_T)
                for (i = 0; i < mo[m].vcount; i++)
                    t[n++] = (uint16_t)mo[m].v[i].t[k];
        planes16(&sec[S_UV], t, n);
    }
    gl_free(t);
    for (k = 0; k < 3; k++)
        for (m = 0; m < nm; m++)
            if (mo[m].has & HAS_N)
                for (i = 0; i < mo[m].vcount; i++)
                    put8(&sec[S_NRM], (uint8_t)mo[m].v[i].n[k]);
    for (k = 0; k < 4; k++)
        for (m = 0; m < nm; m++)
            if (mo[m].has & HAS_C)
                for (i = 0; i < mo[m].vcount; i++)
                    put8(&sec[S_COL], mo[m].v[i].c[k]);
    for (k = 0; k < 8; k++)
        for (m = 0; m < nm; m++)
            if (mo[m].has & HAS_S)
                for (i = 0; i < mo[m].vcount; i++)
                    put8(&sec[S_SKV], k < 4 ? mo[m].v[i].j[k] : mo[m].v[i].w[k - 4]);
    /* indices: as coded, in two planes, or three if a mesh has more than 65536 vertices */
    n = idx_vals.n / 4;
    t8 = idx_vals.d;
    for (k = 0; k < (any_wide ? 3 : 2); k++)
        for (i = 0; i < n; i++)
            put8(&sec[S_IDX], t8[4 * i + (uint32_t)k]);
}

/* ---------------------------------------------------------------- version 3 */

/* Version 3 (FORMAT.md) is version 2 made smaller, here from the version 2
   file just made, as tests/reference.py's pack3 makes it. A flat mesh
   (each face's corners share one normal) keeps each corner once, without
   its normal, which the reader works out from the face's corners, or takes
   from a list of the faces given one; and the keys are kept as steps, the
   times as frames where they are whole ones. Off by default, two
   roundings: -n DEG works a flat face's normal out when it is within DEG
   degrees of its own, and -k BITS keeps translations to 1 / 2^BITS m. */
static int round_deg = -1, round_key = -1;

/* the normal the reader works out for a face from its corners' u16
   positions (FORMAT.md; reference.py's derive) */
static void derive(const uint32_t q[3][3], int n[3])
{
    int64_t e[3], f[3], x[3], big;
    uint64_t s = 0, l, b;
    int k;

    for (k = 0; k < 3; k++) e[k] = (int64_t)q[1][k] - q[0][k], f[k] = (int64_t)q[2][k] - q[0][k];
    x[0] = e[1] * f[2] - e[2] * f[1], x[1] = e[2] * f[0] - e[0] * f[2], x[2] = e[0] * f[1] - e[1] * f[0];
    for (;;) {
        for (big = 0, k = 0; k < 3; k++) big = x[k] < 0 ? (-x[k] > big ? -x[k] : big) : (x[k] > big ? x[k] : big);
        if (big < (int64_t)1 << 30)
            break;
        for (k = 0; k < 3; k++) x[k] >>= 1;
    }
    for (k = 0; k < 3; k++) s += (uint64_t)(x[k] * x[k]);
    for (l = 0, b = (uint64_t)1 << 30; b; b >>= 1)   /* the integer square root, a bit at a time: under 2^31 */
        if ((l + b) * (l + b) <= s) l += b;
    for (k = 0; k < 3; k++) {
        int64_t num = 254 * x[k] + (int64_t)l, d = 2 * (int64_t)l, v;
        if (!l) { n[k] = 0; continue; }
        v = num >= 0 ? num / d : -((-num + d - 1) / d);
        n[k] = v > 127 ? 127 : v < -127 ? -127 : (int)v;
    }
}

/* cos of deg degrees by its series in doubles, + - * / alone */
static double cosine(double deg)
{
    double x = deg * (3.141592653589793 / 180.0), term = 1.0, s = 1.0;
    int n;

    for (n = 1; n < 13; n++) {
        term = term * (-(x * x)) / (double)((2 * n - 1) * (2 * n));
        s = s + term;
    }
    return s;
}

static int near_n(const int a[3], const int b[3], double cos)
{
    int64_t dot = 0, aa = 0, bb = 0;
    int k;

    for (k = 0; k < 3; k++) dot += a[k] * b[k], aa += a[k] * a[k], bb += b[k] * b[k];
    return dot > 0 && (double)dot >= cos * gl_sqrt((double)aa * (double)bb);
}

static void le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24); }

static uint32_t zigzag(uint32_t d) { return d << 1 ^ (uint32_t)-(int32_t)(d >> 31); }

/* n-byte numbers into planes: every one's byte 0, then every byte 1 ... */
static void planes(struct buf *b, const uint32_t *v, size_t n, int bytes)
{
    size_t i;
    int k;

    for (k = 0; k < bytes; k++)
        for (i = 0; i < n; i++)
            put8(b, v[i] >> 8 * k);
}

/* vertex i of a mesh but its normal, as bytes: its corner */
static size_t corner(const uint8_t *const *S, uint32_t NV, uint32_t NT, uint32_t NC, uint32_t NS, int has, uint32_t at,
                     const uint32_t first[4], uint32_t i, uint8_t key[22])
{
    size_t n = 0;
    int k;

    for (k = 0; k < 6; k++) key[n++] = S[S_POS][(uint32_t)k * NV + at];
    if (has & HAS_T) for (k = 0; k < 4; k++) key[n++] = S[S_UV][(uint32_t)k * NT + first[1] + i];
    if (has & HAS_C) for (k = 0; k < 4; k++) key[n++] = S[S_COL][(uint32_t)k * NC + first[2] + i];
    if (has & HAS_S) for (k = 0; k < 8; k++) key[n++] = S[S_SKV][(uint32_t)k * NS + first[3] + i];
    return n;
}

struct u32s { uint32_t *v; size_t n, cap; };

static void add(struct u32s *a, uint32_t v)
{
    if (a->n == a->cap)
        a->v = grow(a->v, sizeof *a->v * (a->cap = a->cap * 2 + 1024));
    a->v[a->n++] = v;
}

static void pack3(const uint8_t *f, struct buf *out)
{
    const uint8_t *S[S_COUNT], *r;
    uint32_t L[S_COUNT], at = 8 + 4 * S_COUNT, NV, NN, NT, NC, NS, NI, mi, nm, i, k;
    int wide2 = f[6] & 1, wide3 = 0;
    double cos = round_deg >= 0 ? cosine(round_deg) : 0;
    struct buf sec3[S_COUNT + 1];
    struct u32s pos = { 0 }, nrm = { 0 }, uv = { 0 }, col = { 0 }, skv = { 0 }, idx = { 0 }, gaps = { 0 }, given = { 0 };
    uint32_t face = 0, after = 0;

    memset(sec3, 0, sizeof sec3);
    for (i = 0; i < S_COUNT; i++)
        S[i] = f + at, L[i] = rd32(f + 8 + 4 * i), at += L[i];
    NV = L[S_POS] / 6, NN = L[S_NRM] / 3, NT = L[S_UV] / 4, NC = L[S_COL] / 4, NS = L[S_SKV] / 8;
    NI = L[S_IDX] / (wide2 ? 3 : 2);
    put(&sec3[S_PART], S[S_PART], L[S_PART]);
    nm = L[S_MESH] / 56;

#define CODE(i) ((uint32_t)S[S_IDX][i] | (uint32_t)S[S_IDX][NI + (i)] << 8 | (wide2 ? (uint32_t)S[S_IDX][2 * NI + (i)] << 16 : 0))
    for (mi = 0; mi < nm; mi++) {
        uint8_t rec[56];
        uint32_t p0, np, vf, vc, first[4], p, nt = 0, *tri;
        int has, flat;
        struct u32s *str[3] = { &uv, &col, &skv };

        r = S[S_MESH] + 56 * mi;
        memcpy(rec, r, 56);
        p0 = rd16(r + 4), np = rd16(r + 6), vf = rd32(r + 8), vc = rd32(r + 12), has = r[54];
        for (k = 0; k < 4; k++) first[k] = rd32(r + 16 + 4 * k);
        for (p = p0; p < p0 + np; p++)
            nt += rd32(S[S_PART] + 16 * p + 8) / 3;
        tri = alloc(sizeof *tri * (3 * (size_t)nt + 1));
        for (nt = 0, p = p0; p < p0 + np; p++) {   /* every face, as its vertices' numbers */
            const uint8_t *pr = S[S_PART] + 16 * p;
            uint32_t hw = rd32(pr + 12), a = rd32(pr + 4), c = rd32(pr + 8), code;
            for (i = a; i < a + c; i++, nt++) {
                code = CODE(i);
                tri[nt] = hw - code;
                hw += code == 0;
            }
        }
        nt /= 3;
        flat = (has & HAS_N) && nt > 0;
        for (i = 0; flat && i < nt; i++)
            for (k = 0; k < 3; k++)
                if (S[S_NRM][k * NN + first[0] + tri[3 * i]] != S[S_NRM][k * NN + first[0] + tri[3 * i + 1]] ||
                    S[S_NRM][k * NN + first[0] + tri[3 * i]] != S[S_NRM][k * NN + first[0] + tri[3 * i + 2]])
                    flat = 0;
        le32(rec + 8, (uint32_t)pos.n);
        for (k = 0; k < 3; k++)
            if (has & 2 << k)
                le32(rec + 20 + 4 * k, (uint32_t)str[k]->n);
        if (flat) {
            /* each corner (a vertex but its normal) numbered as first used:
               a vertex's corner is new where its number is, as vertices are
               numbered as first used too */
            uint32_t *cof = alloc(sizeof *cof * (size_t)(vc + 1)), *head, *next, *made, nc = 0, nmade = 0, tsize = 16;
            uint32_t *table, chw = 0, t;
            while (tsize < vc * 2) tsize <<= 1;
            table = alloc(sizeof *table * tsize);
            for (i = 0; i < vc; i++) {
                uint8_t key[22], o[22];
                uint32_t h = 2166136261u, s;
                size_t n = corner(S, NV, NT, NC, NS, has, vf + i, first, i, key);
                for (k = 0; k < n; k++) h = (h ^ key[k]) * 16777619u;
                for (h &= tsize - 1; (s = table[h]); h = (h + 1) & (tsize - 1))
                    if (corner(S, NV, NT, NC, NS, has, vf + s - 1, first, s - 1, o) == n && !memcmp(o, key, n))
                        break;
                if (s)
                    cof[i] = cof[s - 1];
                else {
                    table[h] = i + 1;
                    cof[i] = nc++;
                    add(&pos, vf + i);
                    if (has & HAS_T) add(&uv, first[1] + i);
                    if (has & HAS_C) add(&col, first[2] + i);
                    if (has & HAS_S) add(&skv, first[3] + i);
                }
            }
            gl_free(table);
            head = alloc(sizeof *head * (size_t)(nc + 1));
            next = alloc(sizeof *next * (3 * (size_t)nt + 1));
            made = alloc(sizeof *made * (3 * (size_t)nt + 1));
            for (i = 0; i < nc; i++) head[i] = 0xffffffff;
            for (t = 0, p = p0; p < p0 + np; p++) {
                uint32_t n3 = rd32(S[S_PART] + 16 * p + 8) / 3, end = t + n3;
                le32(sec3[S_PART].d + 16 * p + 12, chw);
                for (; t < end; t++) {
                    uint32_t q[3][3], c, s;
                    int d[3], st[3], *use;
                    for (c = 0; c < 3; c++) {
                        uint32_t cid = cof[tri[3 * t + c]];
                        add(&idx, cid == chw ? 0 : chw - cid);
                        chw += cid == chw;
                        for (k = 0; k < 3; k++)
                            q[c][k] = (uint32_t)S[S_POS][2 * k * NV + vf + tri[3 * t + c]] |
                                      (uint32_t)S[S_POS][(2 * k + 1) * NV + vf + tri[3 * t + c]] << 8;
                    }
                    for (k = 0; k < 3; k++) st[k] = (int8_t)S[S_NRM][k * NN + first[0] + tri[3 * t]];
                    derive((const uint32_t (*)[3])q, d);
                    if ((round_deg < 0 ? memcmp(d, st, sizeof d) != 0 : !near_n(d, st, cos)) || face - after == 65535) {
                        add(&gaps, face - after);
                        add(&given, (uint32_t)((st[0] - d[0]) & 255) | (uint32_t)((st[1] - d[1]) & 255) << 8 |
                                    (uint32_t)((st[2] - d[2]) & 255) << 16);   /* its step from the normal worked out */
                        after = face + 1, use = st;
                    } else
                        use = d;
                    face++;
                    for (c = 0; c < 3; c++) {      /* the vertices the reader makes: a corner and a normal, once */
                        uint32_t cid = cof[tri[3 * t + c]], un = (uint32_t)(use[0] & 255) | (uint32_t)(use[1] & 255) << 8 | (uint32_t)(use[2] & 255) << 16;
                        for (s = head[cid]; s != 0xffffffff && made[s] != un; s = next[s])
                            ;
                        if (s == 0xffffffff)
                            made[nmade] = un, next[nmade] = head[cid], head[cid] = nmade++;
                    }
                }
            }
            le32(rec + 12, nc), le32(rec + 16, nmade);
            rec[54] = (uint8_t)(has | 16);
            wide3 |= nc > 65536;
            gl_free(cof), gl_free(head), gl_free(next), gl_free(made);
        } else {
            for (i = 0; i < vc; i++) add(&pos, vf + i);
            if (has & HAS_N) {
                le32(rec + 16, (uint32_t)nrm.n);
                for (i = 0; i < vc; i++) add(&nrm, first[0] + i);
            }
            for (k = 0; k < 3; k++)
                if (has & 2 << k)
                    for (i = 0; i < vc; i++) add(str[k], first[k + 1] + i);
            for (p = p0; p < p0 + np; p++) {
                const uint8_t *pr = S[S_PART] + 16 * p;
                for (i = rd32(pr + 4); i < rd32(pr + 4) + rd32(pr + 8); i++) add(&idx, CODE(i));
            }
            wide3 |= vc > 65536;
        }
        put(&sec3[S_MESH], rec, 56);
        gl_free(tri);
    }
#undef CODE

    {   /* the keys: times as frames where they are whole ones, values as steps, translations rounded if asked */
        struct u32s times = { 0 }, values = { 0 };
        uint32_t na = L[S_ANIM] / 16, a, c;
        for (a = 0; a < na; a++) {
            const uint8_t *ar = S[S_ANIM] + 16 * a;
            uint32_t c0 = rd16(ar + 4), nch = rd16(ar + 6), fps = 0, any = 0;
            for (c = c0; c < c0 + nch; c++) any |= rd32(S[S_CHAN] + 16 * c + 8);
            for (fps = any ? 1 : 256; fps < 256; fps++) {   /* the fewest frames a second at which every key is on one */
                int ok = 1;
                for (c = c0; ok && c < c0 + nch; c++) {
                    const uint8_t *cr = S[S_CHAN] + 16 * c;
                    for (k = 0; ok && k < rd32(cr + 8); k++) {
                        uint64_t t = rd32(S[S_KEYT] + 4 * (rd32(cr + 4) + k)), fr = (t * fps + 32768) >> 16;
                        ok = (fr * 131072 + fps) / (2 * fps) == t;
                    }
                }
                if (ok)
                    break;
            }
            fps &= 255;
            put(&sec3[S_ANIM], ar, 12);
            put32(&sec3[S_ANIM], rd32(ar + 12) | fps << 8);
            for (c = c0; c < c0 + nch; c++) {
                const uint8_t *cr = S[S_CHAN] + 16 * c;
                uint32_t nk = rd32(cr + 8), per = (cr[2] == 1 ? 4u : 3u) * (cr[3] == 2 ? 3u : 1u), prev = 0;
                int sh = round_key >= 0 && cr[2] == 0 && round_key < 16 ? 16 - round_key : 0;
                int32_t last[12] = { 0 };
                if (nk >= 1u << 24)
                    die(": a channel of %u keys: at most 16777215", nk);
                put(&sec3[S_CHAN], cr, 4);
                put16(&sec3[S_CHAN], nk), put8(&sec3[S_CHAN], nk >> 16), put8(&sec3[S_CHAN], (uint32_t)sh);
                for (k = 0; k < nk; k++) {
                    uint64_t t = rd32(S[S_KEYT] + 4 * (rd32(cr + 4) + k));
                    uint32_t fr = fps ? (uint32_t)((t * fps + 32768) >> 16) : (uint32_t)t;
                    add(&times, fr - prev);
                    prev = fr;
                }
                for (k = 0; k < nk * per; k++) {
                    int64_t x = (int32_t)rd32(S[S_KEYV] + rd32(cr + 12) + 4 * k);
                    if (sh) {
                        int64_t lo = -((int64_t)1 << 31 >> sh), hi = (((int64_t)1 << 31) - 1) >> sh;
                        x = (x + ((int64_t)1 << sh >> 1)) >> sh;
                        x = x < lo ? lo : x > hi ? hi : x;
                    }
                    add(&values, zigzag((uint32_t)x - (uint32_t)last[k % per]));
                    last[k % per] = (int32_t)x;
                }
            }
        }
        planes(&sec3[S_KEYT], times.v, times.n, 4);
        planes(&sec3[S_KEYV], values.v, values.n, 4);
        gl_free(times.v), gl_free(values.v);
    }

    for (k = 0; k < 6; k++) for (i = 0; i < pos.n; i++) put8(&sec3[S_POS], S[S_POS][k * NV + pos.v[i]]);
    for (k = 0; k < 3; k++) for (i = 0; i < nrm.n; i++) put8(&sec3[S_NRM], S[S_NRM][k * NN + nrm.v[i]]);
    for (k = 0; k < 4; k++) for (i = 0; i < uv.n; i++) put8(&sec3[S_UV], S[S_UV][k * NT + uv.v[i]]);
    for (k = 0; k < 4; k++) for (i = 0; i < col.n; i++) put8(&sec3[S_COL], S[S_COL][k * NC + col.v[i]]);
    for (k = 0; k < 8; k++) for (i = 0; i < skv.n; i++) put8(&sec3[S_SKV], S[S_SKV][k * NS + skv.v[i]]);
    planes(&sec3[S_IDX], idx.v, idx.n, wide3 ? 3 : 2);
    planes(&sec3[S_COUNT], gaps.v, gaps.n, 2);
    planes(&sec3[S_COUNT], given.v, given.n, 3);
    for (i = 0; i < S_COUNT; i++)
        if (i == S_STRS || i == S_NODE || i == S_MATL || i == S_TEXR || i == S_SKIN || i == S_JNTS || i == S_PIX)
            put(&sec3[i], S[i], L[i]);

    put(out, "FLMD", 4);
    put16(out, 3);
    put16(out, (uint32_t)wide3);
    for (i = 0; i <= S_COUNT; i++) put32(out, (uint32_t)sec3[i].n);
    for (i = 0; i <= S_COUNT; i++) {
        if (sec3[i].n) put(out, sec3[i].d, sec3[i].n);
        gl_free(sec3[i].d);
    }
    gl_free(pos.v), gl_free(nrm.v), gl_free(uv.v), gl_free(col.v), gl_free(skv.v), gl_free(idx.v), gl_free(gaps.v), gl_free(given.v);
}

/* ---------------------------------------------------------------- version 4 */

/* Version 4 (FORMAT.md) is version 3 made smaller again, here from the
   version 3 file just made, as tests/reference.py's pack4 makes it. A
   world is built on few values: a wall's corners share their x, a floor's
   their y. So each axis of a mesh's positions that takes at most 256
   values is kept as a table of them, and each vertex as a byte, its
   place in the table less the vertex before's. A mesh whose colours are
   few (a light baked into them) keeps their red, green and blue in a
   palette, and each vertex its place in it. The running counts in the
   meshes' and parts' records are left for the reader to work out. */

/* a sorted, by merging runs of 1, 2, 4 ... between a and t */
static void sort32(uint32_t *a, uint32_t *t, size_t n)
{
    size_t w, i, l, r, e, m, k;
    uint32_t *from = a, *to = t, *s;

    for (w = 1; w < n; w *= 2) {
        for (i = 0; i < n; i += 2 * w) {
            l = i, m = i + w < n ? i + w : n, e = i + 2 * w < n ? i + 2 * w : n, r = m;
            for (k = i; k < e; k++)
                to[k] = l < m && (r >= e || from[l] <= from[r]) ? from[l++] : from[r++];
        }
        s = from, from = to, to = s;
    }
    if (from != a)
        for (i = 0; i < n; i++) a[i] = from[i];
}

/* the values of v once each, sorted, into u: how many */
static size_t distinct(const uint32_t *v, size_t n, uint32_t *u, uint32_t *t)
{
    size_t i, m = 0;

    for (i = 0; i < n; i++) u[i] = v[i];
    sort32(u, t, n);
    for (i = 0; i < n; i++)
        if (!m || u[i] != u[m - 1]) u[m++] = u[i];
    return m;
}

/* x's place in u, sorted, which holds it */
static uint32_t place(const uint32_t *u, size_t m, uint32_t x)
{
    size_t lo = 0, hi = m - 1, mid;

    while (lo < hi) {
        mid = (lo + hi) / 2;
        if (u[mid] < x) lo = mid + 1;
        else hi = mid;
    }
    return (uint32_t)lo;
}

static uint32_t zz8(uint32_t d) { int32_t s = (int32_t)((d + 128) & 255) - 128; return s >= 0 ? 2 * (uint32_t)s : (uint32_t)(-2 * s - 1); }

static void pack4(const uint8_t *f, struct buf *out)
{
    const uint8_t *S[S_COUNT + 1];
    uint32_t L[S_COUNT + 1], at = 8 + 4 * (S_COUNT + 1), NV, NC, nm, mi, i, k, vat = 0, cat = 0, most = 1;
    struct buf meshes, parts, low[3], high[3], counts, first, green, blue, wider, alpha, tab;
    struct u32s steps = { 0 }, sizes = { 0 }, pal = { 0 };
    uint32_t *v, *u, *t;

    memset(&meshes, 0, sizeof meshes), memset(&parts, 0, sizeof parts), memset(low, 0, sizeof low), memset(high, 0, sizeof high);
    memset(&counts, 0, sizeof counts), memset(&first, 0, sizeof first), memset(&green, 0, sizeof green);
    memset(&blue, 0, sizeof blue), memset(&wider, 0, sizeof wider), memset(&alpha, 0, sizeof alpha), memset(&tab, 0, sizeof tab);
    for (i = 0; i <= S_COUNT; i++)
        S[i] = f + at, L[i] = rd32(f + 8 + 4 * i), at += L[i];
    NV = L[S_POS] / 6, NC = L[S_COL] / 4, nm = L[S_MESH] / 56;
    put(&parts, S[S_PART], L[S_PART]);
    for (mi = 0; mi < nm; mi++) {
        uint32_t c = rd32(S[S_MESH] + 56 * mi + 12);
        most = c > most ? c : most;
    }
    v = alloc(sizeof *v * most), u = alloc(sizeof *u * most), t = alloc(sizeof *t * most);
    for (mi = 0; mi < nm; mi++) {
        uint8_t rec[56];
        uint32_t p0, np, vc, has, how = 0, p;
        size_t m;

        memcpy(rec, S[S_MESH] + 56 * mi, 56);
        p0 = rd16(rec + 4), np = rd16(rec + 6), vc = rd32(rec + 12), has = rec[54];
        for (p = p0; p < p0 + np; p++)
            memset(parts.d + 16 * p + 4, 0, 4), memset(parts.d + 16 * p + 12, 0, 4);
        for (k = 0; k < 3; k++) {      /* each axis by a table of its values, if at most 256 */
            for (i = 0; i < vc; i++)
                v[i] = (uint32_t)S[S_POS][2 * k * NV + vat + i] | (uint32_t)S[S_POS][(2 * k + 1) * NV + vat + i] << 8;
            m = distinct(v, vc, u, t);
            if (!vc || m > 256) {
                for (i = 0; i < vc; i++) put8(&low[k], v[i]), put8(&high[k], v[i] >> 8);
                continue;
            }
            how |= 1u << k;
            put8(&counts, (uint32_t)m - 1);
            for (i = 0; i < m; i++) add(&steps, u[i] - (i ? u[i - 1] : 0));
            {
                uint32_t last = 0, j;
                for (i = 0; i < vc; i++) {
                    j = place(u, m, v[i]);
                    put8(&low[k], zz8(j - last));
                    last = j;
                }
            }
        }
        vat += vc;
        if (has & HAS_C) {             /* the colours by a palette, if at most half as many as the vertices */
            for (i = 0; i < vc; i++)
                v[i] = (uint32_t)S[S_COL][cat + i] << 16 | (uint32_t)S[S_COL][NC + cat + i] << 8 | S[S_COL][2 * NC + cat + i];
            m = distinct(v, vc, u, t);
            if (vc && 2 * m <= vc && m <= 65536) {
                how |= 8;
                add(&sizes, (uint32_t)m - 1);
                for (i = 0; i < m; i++) add(&pal, u[i]);
                for (i = 0; i < vc; i++) {
                    uint32_t j = place(u, m, v[i]);
                    put8(&first, j);
                    if (m > 256) put8(&wider, j >> 8);
                }
            } else
                for (i = 0; i < vc; i++) put8(&first, v[i] >> 16), put8(&green, v[i] >> 8), put8(&blue, v[i]);
            for (i = 0; i < vc; i++) put8(&alpha, S[S_COL][3 * NC + cat + i]);
            cat += vc;
        }
        memset(rec + 4, 0, 2), memset(rec + 8, 0, 4), memset(rec + 20, 0, 12);
        if (!(has & 16))
            memset(rec + 16, 0, 4);
        rec[55] = (uint8_t)how;
        put(&meshes, rec, 56);
    }
    gl_free(v), gl_free(u), gl_free(t);
    put(&tab, counts.d, counts.n);
    planes(&tab, steps.v, steps.n, 2);
    planes(&tab, sizes.v, sizes.n, 2);
    for (k = 0; k < 3; k++)
        for (i = 0; i < pal.n; i++) put8(&tab, pal.v[i] >> (16 - 8 * k));

    put(out, "FLMD", 4);
    put16(out, 4);
    put16(out, rd16(f + 6));
    for (i = 0; i <= S_COUNT + 1; i++) {
        size_t n = i == S_MESH ? meshes.n : i == S_PART ? parts.n : i == S_POS ? low[0].n + high[0].n + low[1].n + high[1].n + low[2].n + high[2].n :
                   i == S_COL ? first.n + green.n + blue.n + wider.n + alpha.n : i == S_COUNT + 1 ? tab.n : L[i];
        put32(out, (uint32_t)n);
    }
    for (i = 0; i <= S_COUNT + 1; i++)
        if (i == S_MESH) put(out, meshes.d, meshes.n);
        else if (i == S_PART) put(out, parts.d, parts.n);
        else if (i == S_POS)
            for (k = 0; k < 3; k++) put(out, low[k].d, low[k].n), put(out, high[k].d, high[k].n);
        else if (i == S_COL) {
            put(out, first.d, first.n), put(out, green.d, green.n), put(out, blue.d, blue.n);
            put(out, wider.d, wider.n), put(out, alpha.d, alpha.n);
        } else if (i == S_COUNT + 1)
            put(out, tab.d, tab.n);
        else
            put(out, S[i], L[i]);
    gl_free(meshes.d), gl_free(parts.d), gl_free(counts.d), gl_free(first.d), gl_free(green.d), gl_free(blue.d);
    gl_free(wider.d), gl_free(alpha.d), gl_free(tab.d), gl_free(steps.v), gl_free(sizes.v), gl_free(pal.v);
    for (k = 0; k < 3; k++) gl_free(low[k].d), gl_free(high[k].d);
}

/* ---------------------------------------------------------------- main */

static int glb_main(int argc, char **argv)
{
    const char *in = 0, *outp = 0;
    uint8_t *d, *bin = 0;
    size_t n, binlen = 0, total = 0, made;
    struct mesh_out *mo;
    struct buf file;
    int i, nm, ai;

    for (ai = 1; ai < argc; ai++) {
        if (streq(argv[ai], "-q")) quiet = 1;
        else if (streq(argv[ai], "-2")) version2 = 1;
        else if (streq(argv[ai], "-3")) version3 = 1;
        else if (streq(argv[ai], "-t") && ai + 1 < argc) lib_path = argv[++ai];
        else if ((streq(argv[ai], "-p") || streq(argv[ai], "-u") || streq(argv[ai], "-n") || streq(argv[ai], "-k")) && ai + 1 < argc) {
            const char *a = argv[ai + 1];
            int v = 0;
            while (*a >= '0' && *a <= '9' && v < 100) v = v * 10 + (*a++ - '0');
            if (*a || a == argv[ai + 1]) v = 99;
            if (argv[ai][1] == 'n') round_deg = v > 45 ? -2 : v;
            else if (argv[ai][1] == 'k') round_key = v > 16 ? -2 : v;
            else *(argv[ai][1] == 'p' ? &pos_sh : &uv_sh) = 16 - v;
            ai++;
        }
        else if (!in) in = argv[ai];
        else if (!outp) outp = argv[ai];
        else in = 0, ai = argc;
    }
    if (!in || !outp || pos_sh < 0 || pos_sh > 16 || uv_sh < 0 || uv_sh > 16 || round_deg < -1 || round_key < -1 ||
        (version2 && (round_deg >= 0 || round_key >= 0)) || (version2 && version3)) {
        static const char use[] = "usage: glb [-q] [-2 | -3] [-p BITS] [-u BITS] [-n DEG] [-k BITS] [-t SHARED.flm] IN.glb OUT.flm\n"
                                  "  -p BITS  finest position step 1/2^BITS m (0 .. 16, 10 = 1 mm)\n"
                                  "  -u BITS  finest texcoord step 1/2^BITS (0 .. 16, 12)\n"
                                  "  -t FILE  textures' pixels into FILE, shared by every model made with it, each once\n"
                                  "  -2       version 2, as versions 3 and 4 unpack to (FORMAT.md)\n"
                                  "  -3       version 3, as version 4 unpacks to\n"
                                  "  -n DEG   a flat face's normal worked out within DEG degrees of its own (0 .. 45): rounds\n"
                                  "  -k BITS  translation keys to 1/2^BITS m (0 .. 16, 10 = 1 mm): rounds\n";
        gl_err(use, sizeof use - 1);
        return 2;
    }
    src_name = in;
    srgb_init();
    if (!(d = gl_read(in, &n)))
        die(": cannot read it");
    if (n < 20 || memcmp(d, "glTF", 4) || d[4] != 2)
        die(": not a glTF 2.0 binary (.glb)");
    {
        uint32_t jl = (uint32_t)(d[12] | d[13] << 8 | d[14] << 16) | (uint32_t)d[15] << 24;
        if (memcmp(d + 16, "JSON", 4) || jl > n - 20)
            die(": its JSON chunk is missing");
        jp = (const char *)d + 20, je = jp + jl;
        if (20 + (size_t)jl + 8 <= n && !memcmp(d + 20 + jl + 4, "BIN\0", 4)) {
            uint32_t bl = (uint32_t)(d[20 + jl] | d[21 + jl] << 8 | d[22 + jl] << 16) | (uint32_t)d[23 + jl] << 24;
            bin = d + 28 + jl;
            binlen = bl <= n - 28 - jl ? bl : n - 28 - jl;
        }
    }
    root = jval(0);
    {
        struct js *req = get(root, "extensionsRequired");
        for (i = 0; i < len(req); i++)
            if (!streq(str(at(req, i), ""), "KHR_materials_unlit") && !streq(str(at(req, i), ""), "KHR_materials_emissive_strength"))
                die(": it requires %s, which I cannot read", str(at(req, i), ""));
        req = get(root, "extensionsUsed");
        for (i = 0; i < len(req); i++)
            if (!streq(str(at(req, i), ""), "KHR_materials_unlit") && !streq(str(at(req, i), ""), "KHR_materials_emissive_strength") &&
                !streq(str(at(req, i), ""), "OMI_physics_shape") && !streq(str(at(req, i), ""), "OMI_physics_body"))
                drop("%s, which it uses (what it adds is left out)", str(at(req, i), ""));
        if (get(root, "cameras")) drop("its cameras (their nodes are kept)");
        if (get(get(root, "extensions"), "KHR_lights_punctual")) drop("its lights (their nodes are kept)");
    }
    load_buffers(bin, binlen);
    put8(&sec[S_STRS], 0);

    nmesh_in = len(get(root, "meshes"));
    {   /* each box shape's mesh, after the glTF's */
        struct js *shapes = get(get(get(root, "extensions"), "OMI_physics_shape"), "shapes");
        box_of = alloc(sizeof(int) * (size_t)(len(shapes) + 1));
        for (i = 0, nm = nmesh_in; i < len(shapes); i++)
            box_of[i] = streq(str(get(at(shapes, i), "type"), ""), "box") ? nm++ : -1;
    }
    do_nodes();
    nmat_in = len(get(root, "materials"));
    if (lib_path) lib_load();
    do_materials();
    if (nm > 0xfffe) die(": too many meshes");
    mo = alloc(sizeof *mo * (size_t)(nm + 1));
    for (i = 0; i < nm; i++) {
        uint32_t parts0 = (uint32_t)(sec[S_PART].n / 16);
        struct buf *b = &sec[S_MESH];
        int k;
        if (i < nmesh_in)
            do_mesh(i, &mo[i]);
        else {
            struct js *shapes = get(get(get(root, "extensions"), "OMI_physics_shape"), "shapes"), *sz;
            double size[3];
            for (k = 0; box_of[k] != i; k++)
                ;
            sz = get(get(at(shapes, k), "box"), "size");
            for (k = 0; k < 3; k++) size[k] = num(at(sz, k), 1.0);
            do_box(size, &mo[i]);
        }
        mo[i].vfirst = (uint32_t)nvert;
        mo[i].nfirst = mo[i].has & HAS_N ? (uint32_t)nvn : 0xffffffff;
        mo[i].tfirst = mo[i].has & HAS_T ? (uint32_t)nvt : 0xffffffff;
        mo[i].cfirst = mo[i].has & HAS_C ? (uint32_t)nvc : 0xffffffff;
        mo[i].sfirst = mo[i].has & HAS_S ? (uint32_t)nvs : 0xffffffff;
        nvert += (int)mo[i].vcount;
        if (mo[i].has & HAS_N) nvn += (int)mo[i].vcount;
        if (mo[i].has & HAS_T) nvt += (int)mo[i].vcount;
        if (mo[i].has & HAS_C) nvc += (int)mo[i].vcount;
        if (mo[i].has & HAS_S) nvs += (int)mo[i].vcount;
        put32(b, i < nmesh_in ? string(str(get(at(get(root, "meshes"), i), "name"), "")) : string("box"));
        put16(b, parts0);
        put16(b, (uint32_t)(sec[S_PART].n / 16) - parts0);
        put32(b, mo[i].vfirst);
        put32(b, mo[i].vcount);
        put32(b, mo[i].nfirst);
        put32(b, mo[i].tfirst);
        put32(b, mo[i].cfirst);
        put32(b, mo[i].sfirst);
        for (k = 0; k < 3; k++) put32(b, (uint32_t)mo[i].porg[k]);
        for (k = 0; k < 2; k++) put32(b, (uint32_t)mo[i].torg[k]);
        put8(b, (uint32_t)mo[i].psh);
        put8(b, (uint32_t)mo[i].tsh);
        put8(b, (uint32_t)mo[i].has);
        put8(b, 0);
    }
    if (sec[S_PART].n / 16 > 0xfffe) die(": too many mesh parts");
    do_animations();
    do_skins();
    do_streams(mo, nm);

    memset(&file, 0, sizeof file);
    put(&file, "FLMD", 4);
    put16(&file, 2);
    put16(&file, any_wide ? 1 : 0);
    for (i = 0; i < S_COUNT; i++)
        put32(&file, (uint32_t)sec[i].n);
    for (i = 0; i < S_COUNT; i++)
        if (sec[i].n)
            put(&file, sec[i].d, sec[i].n);
    made = file.n;
    if (!version2) {                   /* version 3, from the version 2 just made */
        struct buf v3;
        memset(&v3, 0, sizeof v3);
        pack3(file.d, &v3);
        gl_free(file.d);
        file = v3;
    }
    if (!version2 && !version3) {      /* and version 4, from that */
        struct buf v4;
        memset(&v4, 0, sizeof v4);
        pack4(file.d, &v4);
        gl_free(file.d);
        file = v4;
    }
    if (!gl_write(outp, file.d, file.n))
        die(": cannot write %s", outp);
    if (lib_path)
        lib_save();

    say("%s: %d nodes, %d meshes, %z parts, %d materials, %d textures, %d animations, %d skins", in, nnodes, nm,
        sec[S_PART].n / 16, len(get(root, "materials")), ntex, len(get(root, "animations")), len(get(root, "skins")));
    say("%d triangles (%d degenerate, left out), %d vertices, %d keys", (int)(tris_total - tris_degenerate),
        (int)tris_degenerate, nvert, (int)keys_total);
    if (rests_left)
        say("%d animation channels held their node's rest value, left out", (int)rests_left);
    for (i = 0; i < S_COUNT; i++) total += sec[i].n;
    if (version2)
        say("%s: %z bytes (%z of streams, %z of header)", outp, made, total, made - total);
    else
        say("%s: %z bytes, from %z of version 2 (%z of streams, %z of header)", outp, file.n, made, total, made - total);
    if (!quiet) {
        char line[512];
        int ln = 0;
        out_str(line, &ln, "  ");
        for (i = 0; i < S_COUNT; i++)
            if (sec[i].n) {
                out_str(line, &ln, sname[i]);
                out_str(line, &ln, " ");
                out_num(line, &ln, sec[i].n, 0);
                out_str(line, &ln, ", ");
            }
        line[ln - 2] = '\n';
        gl_err(line, (size_t)ln - 1);
    }
    if (tris_total - tris_degenerate > 5000)
        warn("%d triangles: over 5000, worth knowing on a floppy", (int)(tris_total - tris_degenerate));
    if (file.n > 128 * 1024)
        warn("%z bytes before packing: over 128 KB, worth knowing on a floppy", file.n);
    return 0;
}

#ifndef GLB_OWN_PLATFORM
int main(int argc, char **argv) { return glb_main(argc, argv); }
#endif
