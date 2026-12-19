/* tools/inkfont/inkfont.c: a TrueType font's outlines made into the table
   render/ink.c draws its words with (render/ink-font.h): the printable
   ASCII letters and a few more (INK_EXTRA in ink.h), each its advance and
   its contours of quadratic curves, as TrueType keeps them.

     cc -O2 -o inkfont tools/inkfont/inkfont.c
     inkfont FONT.ttf > render/ink-font.h

   or a game's own font, which render/game.h's RD_INK_FONT names, its
   header's name given so that the header says whose it is:

     inkfont FONT.ttf NAME.h > NAME.h

   or a face beside the first, which ink.h's ink_use draws in: its tables
   named for FACE, and `const struct ink_face FACE` defined, so that a
   game holds several:

     inkfont FONT.ttf NAME.h FACE > NAME.h

   The table's grid is GRID font units: a point is kept to the grid, as
   a delta from the point before in a signed byte, and a step longer than
   a byte holds is split with points on the curve between. Each glyph is

     advance (16 bits, low byte first), contours (a byte), then for
     each contour: points (a byte), their flags (a bit each, on the curve
     set, the low bit first, eight to a byte), and their deltas (x, y,
     signed bytes, from the point before; the first, from the glyph's
     origin, in two of 16 bits each, low byte first). The step back to the
     first point closes the contour; it begins on the curve.

   Only simple glyphs and composites of whole components moved by x and
   y are read; a glyph needing more is refused. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GRID 2
#define MAXP 4096

static unsigned char *f;
static long flen;

static unsigned u8(long o) { if (o < 0 || o >= flen) { fprintf(stderr, "inkfont: read past the end\n"); exit(1); } return f[o]; }
static unsigned u16(long o) { return u8(o) << 8 | u8(o + 1); }
static int s16(long o) { return (short)u16(o); }
static unsigned long u32(long o) { return (unsigned long)u16(o) << 16 | u16(o + 2); }

static long table(const char *tag)
{
    unsigned n = u16(4);
    for (unsigned i = 0; i < n; i++)
        if (!memcmp(f + 12 + 16 * i, tag, 4))
            return (long)u32(12 + 16 * i + 8);
    fprintf(stderr, "inkfont: no %s table\n", tag);
    exit(1);
}

static long glyf, loca;
static int long_loca, nglyphs, nmetrics;
static long hmtx;

static long glyph_at(int g, long *len)
{
    long a, b;
    if (g < 0 || g >= nglyphs) { fprintf(stderr, "inkfont: glyph %d out of range\n", g); exit(1); }
    a = long_loca ? (long)u32(loca + 4 * g) : 2L * u16(loca + 2 * g);
    b = long_loca ? (long)u32(loca + 4 * g + 4) : 2L * u16(loca + 2 * g + 2);
    *len = b - a;
    return glyf + a;
}

static int upem = 1000;

/* font units to the table's, 1000 to the em, rounded half away from 0: the same for a font of 1000 */
static int em(int v) { return upem == 1000 ? v : (v * 1000 + (v < 0 ? -upem / 2 : upem / 2)) / upem; }

static int advance(int g) { return em((int)u16(hmtx + 4 * (g < nmetrics ? g : nmetrics - 1))); }

/* a glyph's points, flattened: contour ends, x, y, on the curve */
struct pts { int n, nc, end[256], x[MAXP], y[MAXP]; unsigned char on[MAXP]; };

static void points(int g, int dx, int dy, struct pts *p, int depth)
{
    long len, o = glyph_at(g, &len);
    int nc;
    if (!len)
        return;
    nc = s16(o);
    if (nc >= 0) {
        long fl = o + 10 + 2 * nc;
        int n = nc ? (int)u16(o + 10 + 2 * (nc - 1)) + 1 : 0, base = p->n;
        unsigned char flags[MAXP];
        long at;
        int k = 0, v = 0;
        if (base + n > MAXP || p->nc + nc > 256) { fprintf(stderr, "inkfont: glyph %d too large\n", g); exit(1); }
        for (int c = 0; c < nc; c++)
            p->end[p->nc++] = base + (int)u16(o + 10 + 2 * c);
        at = fl + 2 + u16(fl);         /* past the instructions */
        while (k < n) {
            unsigned fg = u8(at++), rep = fg & 8 ? u8(at++) : 0;
            for (unsigned r = 0; r <= rep && k < n; r++)
                flags[k++] = (unsigned char)fg;
        }
        for (k = 0; k < n; k++) {      /* x */
            unsigned fg = flags[k];
            if (fg & 2)
                v += fg & 16 ? (int)u8(at) : -(int)u8(at), at++;
            else if (!(fg & 16))
                v += s16(at), at += 2;
            p->x[base + k] = em(v + dx);
        }
        v = 0;
        for (k = 0; k < n; k++) {      /* y */
            unsigned fg = flags[k];
            if (fg & 4)
                v += fg & 32 ? (int)u8(at) : -(int)u8(at), at++;
            else if (!(fg & 32))
                v += s16(at), at += 2;
            p->y[base + k] = em(v + dy);
            p->on[base + k] = flags[k] & 1;
        }
        p->n += n;
        return;
    }
    if (depth > 4) { fprintf(stderr, "inkfont: glyph %d nests too deep\n", g); exit(1); }
    for (o += 10;;) {                  /* a composite */
        unsigned fg = u16(o), sub = u16(o + 2);
        int a, b;
        o += 4;
        if (fg & 1)
            a = s16(o), b = s16(o + 2), o += 4;
        else
            a = (signed char)u8(o), b = (signed char)u8(o + 1), o += 2;
        if (!(fg & 2) || fg & (8 | 64 | 128)) {
            fprintf(stderr, "inkfont: glyph %d has a component placed by points or scaled\n", g);
            exit(1);
        }
        points((int)sub, dx + a, dy + b, p, depth + 1);
        if (!(fg & 32))
            break;
    }
}

static int glyph_of(unsigned code)
{
    long cm = table("cmap"), sub = 0;
    unsigned n = u16(cm + 2);
    for (unsigned i = 0; i < n; i++) {
        unsigned pl = u16(cm + 4 + 8 * i), en = u16(cm + 6 + 8 * i);
        long o = cm + (long)u32(cm + 8 + 8 * i);
        if (u16(o) == 4 && ((pl == 3 && en == 1) || pl == 0))
            sub = o;
    }
    if (!sub) { fprintf(stderr, "inkfont: no format 4 cmap\n"); exit(1); }
    unsigned segs = u16(sub + 6) / 2;
    long ends = sub + 14, starts = ends + 2 * segs + 2, deltas = starts + 2 * segs, ranges = deltas + 2 * segs;
    for (unsigned s = 0; s < segs; s++) {
        unsigned e = u16(ends + 2 * s), st = u16(starts + 2 * s);
        if (code > e || code < st)
            continue;
        unsigned d = u16(deltas + 2 * s), r = u16(ranges + 2 * s);
        if (!r)
            return (int)((code + d) & 0xffff);
        unsigned gi = u16(ranges + 2 * s + r + 2 * (code - st));
        return gi ? (int)((gi + d) & 0xffff) : 0;
    }
    return 0;
}

static int round_grid(int v) { return v >= 0 ? (v + GRID / 2) / GRID : -((-v + GRID / 2) / GRID); }

static unsigned char out[1 << 20];
static long nout;
static void emit(int b) { out[nout++] = (unsigned char)b; }

/* the extra letters, after ASCII's 95, in ink.h's INK_EXTRA order */
static const unsigned extra[] = { 0xb7, 0x2014, 0x2013, 0x2019, 0xd7, 0x2026 };

int main(int argc, char **argv)
{
    FILE *in;
    static struct pts p;
    static long at[128];
    int codes[128], ncodes = 0, cap;

    if (argc < 2 || argc > 4) { fprintf(stderr, "usage: inkfont FONT.ttf [NAME.h [FACE]] > render/ink-font.h, or NAME.h\n"); return 2; }
    in = fopen(argv[1], "rb");
    if (!in) { perror(argv[1]); return 1; }
    f = malloc(1 << 24);
    flen = (long)fread(f, 1, 1 << 24, in);
    fclose(in);
    long head = table("head"), maxp = table("maxp"), hhea = table("hhea"), os2 = table("OS/2");
    upem = (int)u16(head + 18);
    long_loca = s16(head + 50);
    nglyphs = (int)u16(maxp + 4);
    nmetrics = (int)u16(hhea + 34);
    hmtx = table("hmtx"), loca = table("loca"), glyf = table("glyf");
    if (upem < 16 || upem > 16384) { fprintf(stderr, "inkfont: %d units to the em\n", upem); return 1; }
    cap = em(s16(os2 + 88));           /* sCapHeight, OS/2 version 2 on */
    for (unsigned c = 32; c < 127; c++) codes[ncodes++] = (int)c;
    for (unsigned i = 0; i < sizeof extra / sizeof *extra; i++) codes[ncodes++] = (int)extra[i];

    for (int k = 0; k < ncodes; k++) {
        int g = glyph_of((unsigned)codes[k]), adv;
        if (!g && codes[k] != 32) { fprintf(stderr, "inkfont: no glyph for U+%04X\n", codes[k]); return 1; }
        memset(&p, 0, sizeof p);
        points(g, 0, 0, &p, 0);
        adv = round_grid(advance(g));
        at[k] = nout;
        emit(adv & 255), emit(adv >> 8 & 255);
        emit(p.nc);
        int from = 0;
        for (int c = 0; c < p.nc; c++) {
            static int ex[MAXP], ey[MAXP], qx[MAXP], qy[MAXP];
            static unsigned char eo[MAXP], qo[MAXP];
            int n = 0, m = 0, to = p.end[c] + 1, first = from;
            /* begin at a point on the curve; with none, at the middle of the first two */
            for (int i = from; i < to; i++)
                if (p.on[i]) { first = i; break; }
            for (int j = 0; j < to - from; j++) {   /* on the grid, every implied point made a point */
                int i = from + (first - from + j) % (to - from);
                int x = round_grid(p.x[i]), y = round_grid(p.y[i]);
                if (n && !eo[n - 1] && !p.on[i])
                    ex[n] = (ex[n - 1] + x) / 2, ey[n] = (ey[n - 1] + y) / 2, eo[n++] = 1;
                if (!n && !p.on[i]) {          /* none on the curve at all */
                    int k = from + (first - from + 1) % (to - from);
                    ex[n] = (x + round_grid(p.x[k])) / 2, ey[n] = (y + round_grid(p.y[k])) / 2, eo[n++] = 1;
                }
                ex[n] = x, ey[n] = y, eo[n++] = p.on[i];
                if (n > MAXP - 8) { fprintf(stderr, "inkfont: U+%04X too long\n", codes[k]); return 1; }
            }
            if (!eo[n - 1])                    /* the curve back to the first point */
                ex[n] = ex[0], ey[n] = ey[0], eo[n++] = 1;
            else
                ex[n] = ex[0], ey[n] = ey[0], eo[n++] = 1;   /* the line back, made a point to split */
            /* every step a byte holds: a line split at its middle, a curve at its middle by de Casteljau */
            m = 0;
            qx[m] = ex[0], qy[m] = ey[0], qo[m++] = 1;
            for (int i = 1; i < n;) {
                int on = eo[i], ax = qx[m - 1], ay = qy[m - 1];
                int bx = ex[i], by = ey[i], cx = on ? bx : ex[i + 1], cy = on ? by : ey[i + 1];
                int far = abs(bx - ax) > 127 || abs(by - ay) > 127 || abs(cx - bx) > 127 || abs(cy - by) > 127;
                if (!far) {
                    if (!on)
                        qx[m] = bx, qy[m] = by, qo[m++] = 0;
                    qx[m] = cx, qy[m] = cy, qo[m++] = 1;
                    i += on ? 1 : 2;
                    continue;
                }
                if (on) {                      /* a line: a point at its middle, then go on */
                    int mx = (ax + bx) / 2, my = (ay + by) / 2;
                    for (int j = n; j > i; j--) ex[j] = ex[j - 1], ey[j] = ey[j - 1], eo[j] = eo[j - 1];
                    ex[i] = mx, ey[i] = my, eo[i] = 1, n++;
                } else {                       /* a curve a, b, c: a, (a+b)/2, M, (b+c)/2, c */
                    int l1x = (ax + bx) / 2, l1y = (ay + by) / 2, r1x = (bx + cx) / 2, r1y = (by + cy) / 2;
                    int mx = (ax + 2 * bx + cx) / 4, my = (ay + 2 * by + cy) / 4;
                    for (int j = n + 1; j > i + 1; j--) ex[j] = ex[j - 2], ey[j] = ey[j - 2], eo[j] = eo[j - 2];
                    ex[i] = l1x, ey[i] = l1y, eo[i] = 0;
                    ex[i + 1] = mx, ey[i + 1] = my, eo[i + 1] = 1;
                    ex[i + 2] = r1x, ey[i + 2] = r1y, eo[i + 2] = 0;
                    ex[i + 3] = cx, ey[i + 3] = cy, eo[i + 3] = 1;
                    n += 2;
                }
                if (n > MAXP - 8) { fprintf(stderr, "inkfont: U+%04X too long\n", codes[k]); return 1; }
            }
            m--;                               /* the last is the first again: the close is implied */
            /* a point on the curve exactly between two off it is implied: left out */
            n = 0;
            for (int i = 0; i < m; i++) {
                int a = (i + m - 1) % m, b = (i + 1) % m;
                if (i && qo[i] && !qo[a] && !qo[b] && 2 * qx[i] == qx[a] + qx[b] && 2 * qy[i] == qy[a] + qy[b]
                    && abs(qx[b] - qx[a]) <= 127 && abs(qy[b] - qy[a]) <= 127)
                    continue;
                ex[n] = qx[i], ey[n] = qy[i], eo[n++] = qo[i];
            }
            if (n > 255) { fprintf(stderr, "inkfont: U+%04X has a contour of %d points\n", codes[k], n); return 1; }
            emit(n);
            for (int i = 0; i < n; i += 8) {
                int b = 0;
                for (int j = 0; j < 8 && i + j < n; j++)
                    b |= eo[i + j] << j;
                emit(b);
            }
            emit(ex[0] & 255), emit(ex[0] >> 8 & 255), emit(ey[0] & 255), emit(ey[0] >> 8 & 255);
            for (int i = 1; i < n; i++) {
                int dx = ex[i] - ex[i - 1], dy = ey[i] - ey[i - 1];
                if (dx < -127 || dx > 127 || dy < -127 || dy > 127) {
                    fprintf(stderr, "inkfont: U+%04X: a step of %d, %d\n", codes[k], dx, dy);
                    return 1;
                }
                emit(dx), emit(dy);
            }
            from = to;
        }
    }

    if (argc == 2)
        printf("/* render/ink-font.h: made by tools/inkfont from a TrueType font; do not edit.\n"
               "   The outlines are the font's, under its licence (render/ink-font.txt). */\n\n");
    else                               /* a game's own (render/game.h's RD_INK_FONT) */
        printf("/* %s: made by tools/inkfont from a TrueType font; do not edit.\n"
               "   The outlines are the font's, under its licence, which the game's credits carry. */\n\n", argv[2]);
    if (argc == 4) {                   /* a face of its own, beside the first (ink.h's ink_use) */
        const char *n = argv[3];
        printf("static const uint16_t %s_at[%d] = {", n, ncodes + 1);
        for (int k = 0; k < ncodes; k++)
            printf("%s%ld,", k % 12 ? " " : "\n    ", at[k]);
        printf("\n    %ld,\n};\n\n", nout);
        printf("static const signed char %s_glyph[%ld] = {", n, nout);
        for (long i = 0; i < nout; i++)
            printf("%s%d,", i % 20 ? " " : "\n    ", (signed char)out[i]);
        printf("\n};\n\nconst struct ink_face %s = { %d, %d, %s_at, %s_glyph };\n", n, GRID, cap, n, n);
        fprintf(stderr, "inkfont: %d glyphs, %ld bytes\n", ncodes, nout);
        return 0;
    }
    printf("#define INK_GRID %d          /* font units to a step of the grid, 1000 to the em */\n", GRID);
    printf("#define INK_CAP %d           /* the capitals' height, in font units */\n", cap);
    printf("#define INK_GLYPHS %d\n\n", ncodes);
    printf("static const uint16_t ink_glyph_at[INK_GLYPHS + 1] = {");
    for (int k = 0; k < ncodes; k++)
        printf("%s%ld,", k % 12 ? " " : "\n    ", at[k]);
    printf("\n    %ld,\n};\n\n", nout);
    printf("static const signed char ink_glyph[%ld] = {", nout);
    for (long i = 0; i < nout; i++)
        printf("%s%d,", i % 20 ? " " : "\n    ", (signed char)out[i]);
    printf("\n};\n");
    fprintf(stderr, "inkfont: %d glyphs, %ld bytes\n", ncodes, nout);
    return 0;
}
