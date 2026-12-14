/* tests/web/mul.c: a 128-bit product in WebAssembly, which clang makes a
   call to base/rt.c's __multi3, for tests/web/mul.mjs to hold to BigInt's.
   Each number comes as four 32-bit words, high first; word w of the
   product comes back. */
#include <stdint.h>
static __int128 join(uint32_t w3, uint32_t w2, uint32_t w1, uint32_t w0)
{
    return (__int128)((unsigned __int128)w3 << 96 | (unsigned __int128)w2 << 64 | (unsigned __int128)w1 << 32 | w0);
}
uint32_t mul(uint32_t a3, uint32_t a2, uint32_t a1, uint32_t a0, uint32_t b3, uint32_t b2, uint32_t b1, uint32_t b0, uint32_t w)
{
    unsigned __int128 p = (unsigned __int128)(join(a3, a2, a1, a0) * join(b3, b2, b1, b0));
    return (uint32_t)(w == 3 ? p >> 96 : w == 2 ? p >> 64 : w == 1 ? p >> 32 : p);   /* constant shifts, which need no call */
}
