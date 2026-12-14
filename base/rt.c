/* rt.c: the functions compilers call even in freestanding code: the four
   below, and on a 32-bit target (wasm32) the 128-bit product.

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

#if defined(__SIZEOF_INT128__) && !defined(__x86_64__)
/* __multi3: a product of two 128-bit integers, low 128 bits, which clang
   calls on wasm32 where x86-64 multiplies in place: the low halves' full
   product from 32-bit pieces, and the cross products' low halves on top. */
RT __int128 __multi3(__int128 a, __int128 b)
{
    typedef unsigned long long u64;
    unsigned __int128 ua = (unsigned __int128)a, ub = (unsigned __int128)b;
    u64 al = (u64)ua, ah = (u64)(ua >> 64), bl = (u64)ub, bh = (u64)(ub >> 64);
    u64 a0 = al & 0xffffffffu, a1 = al >> 32, b0 = bl & 0xffffffffu, b1 = bl >> 32;
    u64 p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    u64 mid = (p00 >> 32) + (p01 & 0xffffffffu) + (p10 & 0xffffffffu);
    u64 lo = mid << 32 | (p00 & 0xffffffffu);
    u64 hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32) + al * bh + ah * bl;
    return (__int128)((unsigned __int128)hi << 64 | lo);
}
#endif
