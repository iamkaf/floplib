/* sse.h: the core's SSE2, on every machine. The core uses 33 SSE2
   intrinsics (render/draw.c, render/shadow.c, and a game's own) and
   includes this in place of <emmintrin.h>: on x86-64 it is the compiler's
   own header, so the shipped core is the very instructions it was; on a
   machine without SSE2 (wasm32 for a web shell; ARM64) the
   same 33, in clang's portable vectors. FLOP_SSE_PORTABLE asks for the
   portable ones on x86-64 too, to compare them there.

   Each portable one gives the bits SSE2 gives, edge cases included, so
   the game is the same picture and hash: min and max are SSE's "a < b ?
   a : b" (the second operand when either is NaN); _mm_cvttss_si32 is
   0x80000000 out of range, where ARM64's own conversion saturates; int to
   float rounds to nearest even everywhere. A study held it to
   gcc's SSE2 on x86-64 over 2,410 hash lines of a whole game's play. */

#ifndef FLOP_SSE_H
#define FLOP_SSE_H

#if defined(__SSE2__) && !defined(FLOP_SSE_PORTABLE)
#include <emmintrin.h>
#else

#include <stdint.h>

typedef long long __m128i __attribute__((vector_size(16), may_alias));
typedef float     __m128  __attribute__((vector_size(16), may_alias));
typedef long long pnx_m128i_u __attribute__((vector_size(16), may_alias, aligned(1)));
typedef int32_t   pnx_i32 __attribute__((vector_size(16)));
typedef uint32_t  pnx_u32 __attribute__((vector_size(16)));
typedef int16_t   pnx_i16 __attribute__((vector_size(16)));
typedef uint8_t   pnx_u8  __attribute__((vector_size(16)));
typedef int8_t    pnx_i8  __attribute__((vector_size(16)));

#define PNX static inline __attribute__((always_inline, unused))

PNX __m128i _mm_loadu_si128(const __m128i *p) { return *(const pnx_m128i_u *)p; }
PNX void _mm_storeu_si128(__m128i *p, __m128i a) { *(pnx_m128i_u *)p = a; }
PNX __m128i _mm_setzero_si128(void) { return (__m128i){ 0, 0 }; }
PNX __m128i _mm_set1_epi32(int a) { return (__m128i)(pnx_i32){ a, a, a, a }; }
PNX __m128i _mm_setr_epi32(int a, int b, int c, int d) { return (__m128i)(pnx_i32){ a, b, c, d }; }

PNX __m128i _mm_and_si128(__m128i a, __m128i b) { return a & b; }
PNX __m128i _mm_or_si128(__m128i a, __m128i b) { return a | b; }
PNX __m128i _mm_andnot_si128(__m128i a, __m128i b) { return ~a & b; }
PNX __m128i _mm_add_epi32(__m128i a, __m128i b) { return (__m128i)((pnx_u32)a + (pnx_u32)b); }
PNX __m128i _mm_cmpeq_epi32(__m128i a, __m128i b) { return (__m128i)((pnx_i32)a == (pnx_i32)b); }
PNX __m128i _mm_cmpgt_epi32(__m128i a, __m128i b) { return (__m128i)((pnx_i32)a > (pnx_i32)b); }
PNX __m128i _mm_srli_epi32(__m128i a, int n)
{
    return n > 31 ? _mm_setzero_si128() : (__m128i)((pnx_u32)a >> (pnx_u32){ n, n, n, n });
}
#define _mm_shuffle_epi32(a, imm) ((__m128i)__builtin_shufflevector((pnx_i32)(a), (pnx_i32)(a), \
    (imm) & 3, ((imm) >> 2) & 3, ((imm) >> 4) & 3, ((imm) >> 6) & 3))

PNX int _mm_movemask_epi8(__m128i a)
{
    pnx_u8 b = (pnx_u8)a >> 7;
    int m = 0, i;

    for (i = 0; i < 16; i++)
        m |= b[i] << i;
    return m;
}

PNX __m128i _mm_packs_epi32(__m128i a, __m128i b)
{
    pnx_i32 x = (pnx_i32)a, y = (pnx_i32)b;
    pnx_i16 r;
    int i;

    for (i = 0; i < 4; i++) {
        r[i] = (int16_t)(x[i] > 32767 ? 32767 : x[i] < -32768 ? -32768 : x[i]);
        r[i + 4] = (int16_t)(y[i] > 32767 ? 32767 : y[i] < -32768 ? -32768 : y[i]);
    }
    return (__m128i)r;
}
PNX __m128i _mm_max_epi16(__m128i a, __m128i b)
{
    pnx_i16 m = (pnx_i16)a > (pnx_i16)b;
    return (__m128i)(((pnx_i16)a & m) | ((pnx_i16)b & ~m));
}
PNX __m128i _mm_min_epi16(__m128i a, __m128i b)
{
    pnx_i16 m = (pnx_i16)a < (pnx_i16)b;
    return (__m128i)(((pnx_i16)a & m) | ((pnx_i16)b & ~m));
}
PNX __m128i _mm_subs_epu8(__m128i a, __m128i b)
{
    pnx_u8 x = (pnx_u8)a, y = (pnx_u8)b;
    pnx_u8 m = (pnx_u8)(x > y);
    return (__m128i)((x - y) & m);
}

/* Floats: only what shadow.c's block() asks. */
PNX __m128 _mm_setzero_ps(void) { return (__m128){ 0, 0, 0, 0 }; }
PNX __m128 _mm_set1_ps(float a) { return (__m128){ a, a, a, a }; }
PNX __m128 _mm_castsi128_ps(__m128i a) { return (__m128)a; }
PNX __m128 _mm_and_ps(__m128 a, __m128 b) { return (__m128)((pnx_u32)a & (pnx_u32)b); }
PNX __m128 _mm_or_ps(__m128 a, __m128 b) { return (__m128)((pnx_u32)a | (pnx_u32)b); }
PNX __m128 _mm_andnot_ps(__m128 a, __m128 b) { return (__m128)(~(pnx_u32)a & (pnx_u32)b); }
PNX __m128 _mm_cvtepi32_ps(__m128i a) { return __builtin_convertvector((pnx_i32)a, __m128); }
PNX __m128 _mm_max_ps(__m128 a, __m128 b)          /* SSE: a > b ? a : b */
{
    pnx_u32 m = (pnx_u32)(a > b);
    return (__m128)(((pnx_u32)a & m) | ((pnx_u32)b & ~m));
}
PNX __m128 _mm_min_ps(__m128 a, __m128 b)          /* SSE: a < b ? a : b */
{
    pnx_u32 m = (pnx_u32)(a < b);
    return (__m128)(((pnx_u32)a & m) | ((pnx_u32)b & ~m));
}
PNX __m128 _mm_max_ss(__m128 a, __m128 b) { a[0] = a[0] > b[0] ? a[0] : b[0]; return a; }
PNX __m128 _mm_min_ss(__m128 a, __m128 b) { a[0] = a[0] < b[0] ? a[0] : b[0]; return a; }
PNX __m128 _mm_movehl_ps(__m128 a, __m128 b) { return __builtin_shufflevector(b, a, 2, 3, 6, 7); }
#define _mm_shuffle_ps(a, b, imm) ((__m128)__builtin_shufflevector((__m128)(a), (__m128)(b), \
    (imm) & 3, ((imm) >> 2) & 3, 4 + (((imm) >> 4) & 3), 4 + (((imm) >> 6) & 3)))
PNX float _mm_cvtss_f32(__m128 a) { return a[0]; }
PNX int _mm_cvttss_si32(__m128 a)                   /* SSE: 0x80000000 out of range or NaN */
{
    float f = a[0];
    return f >= -2147483648.0f && f < 2147483648.0f ? (int)f : (int)0x80000000u;
}

#undef PNX
#endif
#endif
