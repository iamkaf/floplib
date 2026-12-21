/* tests/utf.c: windows/utf.h, run by tests/marks: a path of the dev build's
   comes out as Windows writes it, letter for letter, and back. */
#include <stdio.h>
#include <string.h>
#include "windows/utf.h"

int main(void)
{
    static const char path[] = "C:/Users/Zo\xC3\xAB/{~} \xE2\x82\xAC/\xF0\x9F\x92\xBE/mark-1.png";
    static const uint16_t want[] = u"C:\\Users\\Zo\u00EB\\{~} \u20AC\\\U0001F4BE\\mark-1.png";
    uint16_t w[64];
    char back[128], ascii[128], got[384];
    int n = utf16(path, w, 64), bad = n != (int)(sizeof want / 2 - 1) || memcmp(w, want, sizeof want);

    for (int i = 1; i < 128; i++)                   /* every letter, itself, but the slash */
        ascii[i - 1] = (char)(i == '/' ? '\\' : i);
    ascii[127] = 0;
    uint16_t a[256];
    bad |= utf16(ascii, a, 256) != 127 || strcmp(utf8(a, 127, got, sizeof got), ascii);
    utf8(w, (uint32_t)n, back, sizeof back);
    for (char *c = back; *c; c++)
        if (*c == '\\') *c = '/';
    bad |= strcmp(back, path) != 0 || utf16(path, w, 8) != -1;
    if (bad) puts("FAIL tests/utf.c: a file's name is not Windows' own");
    return bad;
}
