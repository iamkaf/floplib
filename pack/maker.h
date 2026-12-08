/* pack/maker.h: what floplib's makers in C share (tunes.c, words.c): a
   text file's lines as Python reads them, their words and numbers as
   Python takes them, and a section written to standard output as pack.c
   reads a maker's. Each maker is a program of its own, held to its Python
   beside it byte for byte (tests/makers.py), so where Python decides what
   a byte is, this does as Python does:

   - a file is UTF-8, its lines split at "\n", "\r\n" or "\r" (Python's
     universal newlines);
   - white space is what str.isspace() says it is, ASCII's and Unicode's,
     for str.split() and str.strip();
   - a number is what float() and int() take: digits with an underscore
     between two of them, a sign, a point and an exponent; inf and nan;
     no hexadecimal. */
#ifndef MAKER_H
#define MAKER_H

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static const char *mk_who;      /* the maker's name, before what it says */

#ifdef _MSC_VER
#define MK_NORETURN __declspec(noreturn)
#else
#define MK_NORETURN _Noreturn
#endif

MK_NORETURN static inline void mk_die(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "%s: ", mk_who);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(1);
}

static inline void *mk_grow(void *p, size_t size)
{
    if (!(p = realloc(p, size ? size : 1)))
        mk_die("out of memory");
    return p;
}

/* Bytes, as a section is made. */
typedef struct { uint8_t *b; size_t n, cap; } mk_buf;

static inline void mk_put(mk_buf *to, const void *p, size_t n)
{
    if (to->n + n > to->cap)
        to->b = mk_grow(to->b, to->cap = (to->n + n) * 2 + 64);
    memcpy(to->b + to->n, p, n);
    to->n += n;
}

static inline void mk_le(mk_buf *to, uint64_t v, int bytes)     /* struct.pack's "<B", "<H", "<I" */
{
    for (int i = 0; i < bytes; i++) {
        uint8_t b = (uint8_t)(v >> 8 * i);
        mk_put(to, &b, 1);
    }
}

static inline void mk_str(mk_buf *to, const char *s)            /* s.encode() + b"\0" */
{
    mk_put(to, s, strlen(s) + 1);
}

/* The section, as pack.c's makers write theirs: "TAG SIZE", a line, then
   its bytes, to standard output, bytes as they are on Windows too. */
static inline void mk_section(const char *tag, const mk_buf *to)
{
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    printf("%s %lu\n", tag, (unsigned long)to->n);
    if ((to->n && fwrite(to->b, 1, to->n, stdout) != to->n) || fflush(stdout))
        mk_die("cannot write the section");
}

/* The length of the well-formed UTF-8 sequence at s, at most n bytes, and
   its code point in *cp; 0 if there is none. */
static inline int mk_utf8(const char *s_, size_t n, uint32_t *cp)
{
    static const uint32_t least[5] = { 0, 0, 0x80, 0x800, 0x10000 };
    const unsigned char *s = (const unsigned char *)s_;
    int len = s[0] < 0x80 ? 1 : s[0] < 0xC2 ? 0 : s[0] < 0xE0 ? 2 : s[0] < 0xF0 ? 3 : s[0] < 0xF5 ? 4 : 0;
    uint32_t c = len == 1 ? s[0] : s[0] & (0x7Fu >> len);
    if (!len || (size_t)len > n)
        return 0;
    for (int i = 1; i < len; i++) {
        if ((s[i] & 0xC0) != 0x80)
            return 0;
        c = c << 6 | (s[i] & 0x3F);
    }
    if (c < least[len] || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000))
        return 0;
    *cp = c;
    return len;
}

/* The bytes of the white space at s (str.isspace()), or 0. s is a line
   read by mk_lines, so it is UTF-8 and ends in a NUL. */
static inline int mk_space(const char *s)
{
    uint32_t c = 0;
    int len = *s ? mk_utf8(s, strlen(s), &c) : 0;
    return (c >= 9 && c <= 13) || (c >= 0x1C && c <= 0x20) || c == 0x85 || c == 0xA0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F ||
           c == 0x3000 ? len : 0;
}

/* The next character's bytes at s. */
static inline int mk_char(const char *s)
{
    uint32_t c;
    return mk_utf8(s, strlen(s), &c);
}

/* The lines of the file at path, as Python's "for line in open(path,
   encoding='utf-8')" has them, without their ends: *count of them. */
static inline char **mk_lines(const char *path, int *count)
{
    FILE *f = fopen(path, "rb");
    mk_buf t = { 0 };
    char chunk[65536], **lines = 0;
    size_t got, start = 0;
    if (!f)
        mk_die("cannot read %s", path);
    while ((got = fread(chunk, 1, sizeof chunk, f)) > 0)
        mk_put(&t, chunk, got);
    fclose(f);
    *count = 0;
    for (size_t i = 0; i < t.n;) {
        uint32_t c;
        int len = mk_utf8((const char *)t.b + i, t.n - i, &c);
        if (!len || !c)
            mk_die("%s is not UTF-8 text", path);
        i += (size_t)len;
        if (c == '\n' || c == '\r' || i == t.n) {
            size_t end = c == '\n' || c == '\r' ? i - 1 : i;
            if (c == '\r' && i < t.n && t.b[i] == '\n')
                i++;
            lines = mk_grow(lines, sizeof *lines * ((size_t)*count + 1));
            lines[*count] = mk_grow(0, end - start + 1);
            memcpy(lines[*count], t.b + start, end - start);
            lines[(*count)++][end - start] = 0;
            start = i;
        }
    }
    free(t.b);
    return lines;
}

/* s without the white space at its ends, in place. */
static inline char *mk_strip(char *s)
{
    char *end = s;
    int n;
    while ((n = mk_space(s)))
        s += n;
    for (char *p = s; *p; p += n) {
        int space = mk_space(p);
        n = space ? space : mk_char(p);
        if (!n)
            mk_die("a word is not UTF-8");
        if (!space)
            end = p + n;
    }
    *end = 0;
    return s;
}

/* s.split(None, most): its words, ended in place, at most most + 1 of them
   (most < 0: all), the last then holding the rest of s from its first word
   on, white space after it and all. Returns how many. */
static inline int mk_split(char *s, char **w, int room, int most)
{
    int n = 0, k;
    while (n < room) {
        while ((k = mk_space(s)))
            s += k;
        if (!*s)
            break;
        w[n++] = s;
        if (n == most + 1)
            break;
        while (*s && !mk_space(s))
            s += mk_char(s);
        if (*s) {
            k = mk_space(s);
            *s = 0;
            s += k;
        }
    }
    return n;
}

/* Whether s is Python's digits: one or more, an underscore only between
   two. */
static inline int mk_digits(const char *s, size_t n)
{
    if (!n || s[0] == '_' || s[n - 1] == '_')
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!(s[i] >= '0' && s[i] <= '9') && !(s[i] == '_' && s[i + 1] != '_'))
            return 0;
    return 1;
}

/* s, which is digits, without its underscores, into out of room bytes. */
static inline void mk_plain(char *out, size_t room, const char *s, size_t n)
{
    size_t j = 0;
    for (size_t i = 0; i < n && j + 1 < room; i++)
        if (s[i] != '_')
            out[j++] = s[i];
    out[j] = 0;
}

static inline int mk_same(const char *a, const char *b)       /* ASCII, case aside */
{
    for (; *a && *b; a++, b++)
        if ((*a | 32) != (*b | 32))
            return 0;
    return !*a && !*b;
}

/* float(s): 1 and *v, or 0 if Python would not take it. */
static inline int mk_float(const char *s0, double *v)
{
    char t[512], clean[512];
    if (strlen(s0) >= sizeof t)
        return 0;
    strcpy(t, s0);
    const char *s = mk_strip(t), *p = s + (*s == '+' || *s == '-');
    size_t n = strlen(s), at;
    if (!n)
        return 0;
    if (mk_same(p, "inf") || mk_same(p, "infinity") || mk_same(p, "nan")) {
        *v = strtod(s, NULL);           /* C's strtod takes the same words */
        return 1;
    }
    /* [sign] digits [. [digits]] | [sign] . digits, then [e [sign] digits] */
    at = (size_t)(p - s);
    memcpy(clean, s, at);
    size_t q = at, e;
    for (e = q; e < n && s[e] != '.' && s[e] != 'e' && s[e] != 'E'; e++) {
    }
    int whole = e > q;
    if (whole) {
        if (!mk_digits(s + q, e - q))
            return 0;
        mk_plain(clean + at, sizeof clean - at, s + q, e - q);
        at = strlen(clean);
    }
    q = e;
    if (q < n && s[q] == '.') {
        clean[at++] = '.';
        for (e = ++q; e < n && s[e] != 'e' && s[e] != 'E'; e++) {
        }
        if (e > q) {
            if (!mk_digits(s + q, e - q))
                return 0;
            mk_plain(clean + at, sizeof clean - at, s + q, e - q);
            at = strlen(clean);
        } else if (!whole)
            return 0;
        q = e;
    } else if (!whole)
        return 0;
    if (q < n) {                        /* the exponent */
        clean[at++] = 'e';
        q++;
        if (q < n && (s[q] == '+' || s[q] == '-'))
            clean[at++] = s[q++];
        if (!mk_digits(s + q, n - q))
            return 0;
        mk_plain(clean + at, sizeof clean - at, s + q, n - q);
        at = strlen(clean);
    }
    clean[at] = 0;
    *v = strtod(clean, NULL);           /* correctly rounded, as Python's */
    return 1;
}

/* int(s), base 10: 1 and *v, or 0 if Python would not take it or it is
   past a long long. */
static inline int mk_int(const char *s0, long long *v)
{
    char t[64], plain[64];
    if (strlen(s0) >= sizeof t)
        return 0;
    strcpy(t, s0);
    const char *s = mk_strip(t);
    int neg = *s == '-';
    s += *s == '+' || *s == '-';
    if (!mk_digits(s, strlen(s)))
        return 0;
    mk_plain(plain, sizeof plain, s, strlen(s));
    if (strlen(plain) > 18)
        return 0;
    *v = strtoll(plain, NULL, 10) * (neg ? -1 : 1);
    return 1;
}

#endif
