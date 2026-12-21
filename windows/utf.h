/* windows/utf.h: the names of files and variables, for a dev build: UTF-8 to
   the dev tools (dev/, floplib.h's flop_dev_*), UTF-16 to Windows. main.c
   includes it; tests/marks holds it on any system. */

#include <stdint.h>

/* UTF-16 to UTF-8, in out (cap bytes), nul-terminated; out. */
static char *utf8(const uint16_t *w, uint32_t n, char *out, uint32_t cap)
{
    uint32_t o = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t c = w[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && w[i + 1] >= 0xDC00 && w[i + 1] < 0xE000)
            c = 0x10000 + ((c - 0xD800) << 10) + (w[++i] - 0xDC00);
        uint32_t len = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (o + len >= cap) break;
        if (len == 1) out[o++] = (char)c;
        else {
            out[o++] = (char)((0xF00u >> len & 0xF0) | c >> 6 * (len - 1));
            while (--len) out[o++] = (char)(0x80 | (c >> 6 * (len - 1) & 0x3F));
        }
    }
    out[o] = 0;
    return out;
}

/* UTF-8 to UTF-16, in out (cap characters), nul-terminated, '/' as '\':
   its length, or -1 when it does not fit. */
static int utf16(const char *s, uint16_t *out, uint32_t cap)
{
    uint32_t o = 0;
    while (*s) {
        uint32_t c = (uint8_t)*s++, k = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        c &= 0x7Fu >> k;
        while (k-- && (*s & 0xC0) == 0x80) c = c << 6 | (*s++ & 0x3F);
        if (o + 2 >= cap) return -1;
        if (c >= 0x10000) out[o++] = (uint16_t)(0xD800 + ((c - 0x10000) >> 10)), c = 0xDC00 + (c & 0x3FF);
        out[o++] = c == '/' ? '\\' : (uint16_t)c;
    }
    out[o] = 0;
    return (int)o;
}
