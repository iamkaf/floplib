/* rt.c: the four functions compilers call even in freestanding code.

   GCC can turn the loops below back into calls to the very function they are
   in; the attribute stops that whatever flags a shell builds with. Clang
   never does it inside a function of the same name. */

#include <stddef.h>

#if defined(__GNUC__) && !defined(__clang__)
#define RT __attribute__((optimize("no-tree-loop-distribute-patterns")))
#else
#define RT
#endif

/* On x86-64, the string instructions: a byte a cycle was the loops' pace,
   and a frame's depth cleared at 1920 x 1080 is 8 MB; rep stosb and rep
   movsb go many times faster on any processor since 2013 (ERMSB), in
   fewer bytes than the loops. */
RT void *memset(void *d, int c, size_t n)
{
#if defined(__x86_64__)
    void *p = d;
    __asm__ volatile("rep stosb" : "+D"(p), "+c"(n) : "a"(c) : "memory");
#else
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
#endif
    return d;
}

RT void *memcpy(void *restrict d, const void *restrict s, size_t n)
{
#if defined(__x86_64__)
    void *p = d;
    const void *q = s;
    __asm__ volatile("rep movsb" : "+D"(p), "+S"(q), "+c"(n) : : "memory");
#else
    unsigned char *p = d;
    const unsigned char *q = s;
    while (n--)
        *p++ = *q++;
#endif
    return d;
}

RT void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *p = d;
    const unsigned char *q = s;
    if (p < q) {
        while (n--)
            *p++ = *q++;
    } else {
        while (n--)
            p[n] = q[n];
    }
    return d;
}

RT int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = a, *q = b;
    for (; n; n--, p++, q++)
        if (*p != *q)
            return *p - *q;
    return 0;
}
