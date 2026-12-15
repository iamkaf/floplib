/* sound/opus.c: Opus's CELT layer decoding for the core, and the streams of
   pack/sounds.c (opus.h says what they are). libopus's own files are
   compiled in here, fixed point, with nothing of the C library but what
   base/rt.c gives (opus/libc.h): no allocation (the game keeps each
   decoder's state), no floating point, no clock. */

#include "opus.h"

/* libopus, as its build makes it fixed point and decode only, and as this
   file's one unit: what its files would see from its config.h */
#define FIXED_POINT 1
#define OPUS_BUILD 1
#define NONTHREADSAFE_PSEUDOSTACK 1    /* its scratch in OP_SCRATCH bytes of its own, never on the stack (a core's
                                          frames are fixed and small) nor allocated: one thread decodes at a time */
#define CELT_C                         /* stack_alloc.h's pointers defined here, by these names */
#define global_stack op_stack
#define scratch_ptr op_stack_base
#define DISABLE_FLOAT_API 1
#define CELT_LOST(data, len) 0         /* no loss concealment (opus/libc.h): op_decode never gives the decoder a
                                          packet Opus takes for lost, a byte or none, but makes it silence */
#define OVERRIDE_OPUS_ALLOC 1
#define OVERRIDE_OPUS_REALLOC 1
#define OVERRIDE_OPUS_FREE 1
#define OVERRIDE_OPUS_ALLOC_SCRATCH 1
#ifndef OP_SCRATCH
#ifndef __SSE__
#define HAVE_LRINTF 1                  /* without SSE (wasm32), float_cast.h's float2int is lrintf, which the fixed
                                          point decoder never calls, and not floor from math.h */
#endif
#define OP_SCRATCH 16384               /* the decoder takes 8.7 KB at most, stereo and damaged packets among them (tests/opus) */
#endif
static char op_scratch[OP_SCRATCH] __attribute__((aligned(16)));
#define opus_alloc_scratch(n) ((void)(n), op_scratch)
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"   /* the pseudo-stack's alignment, by its low bits, on Windows' 32-bit long */
#if !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
#endif
#if defined(__wasm__) && !defined(__LP64__)
#define __LP64__ 1                     /* arch.h multiplies in 64 bits where a long has them, and otherwise in 16-bit halves,
                                          which round the last bit another way: in WebAssembly too, so a game's sound is the
                                          same samples in a browser */
#define OP_LP64
#endif
#include "../opus/celt_decoder.c"
#include "../opus/celt.c"
#include "../opus/bands.c"
#include "../opus/quant_bands.c"
#include "../opus/rate.c"
#include "../opus/cwrs.c"
#include "../opus/entcode.c"
#include "../opus/entdec.c"
#include "../opus/entenc.c"
#include "../opus/laplace.c"
#include "../opus/mdct.c"
#include "../opus/kiss_fft.c"
#include "../opus/pitch.c"
#include "../opus/vq.c"
#include "../opus/modes.c"
#include "../opus/mathops.c"
#include "../opus/celt_lpc.c"
#ifdef OP_LP64
#undef __LP64__
#endif
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

/* what opus_custom_decoder_get_size gives, so a game's struct holds it */
#define REAL(ch) (sizeof(struct OpusCustomDecoder) + ((ch) * (DECODE_BUFFER_SIZE + 120) - 1) * sizeof(celt_sig) \
                  + (ch) * CELT_LPC_ORDER * sizeof(opus_val16) + 4 * 2 * 21 * sizeof(opus_val16))
_Static_assert(sizeof(struct op_dec1) >= REAL(1) && sizeof(struct op_dec2) >= REAL(2), "OP_STATE holds the decoder");
_Static_assert(OP_DELAY == 120 && OP_FRAMES == 960, "CELT's overlap and a 20 ms frame at 48 kHz");

/* a packet's TOC byte, if it is one op_decode takes: CELT, 20 ms, one frame,
   of ch channels; its last band by its bandwidth, or 0 */
static int last_band(uint32_t toc, int ch)
{
    static const uint8_t ends[4] = { 13, 17, 19, 21 };   /* narrow, wide, super-wide and full band */
    if (toc >> 3 < 16 || (toc >> 3 & 3) != 3 || (toc & 3) || (int)(toc >> 2 & 1) + 1 != ch)
        return 0;
    return ends[((toc >> 3) - 16) >> 2];
}

int op_init(void *d, int channels)
{
    CELTDecoder *st = d;
    if ((channels != 1 && channels != 2) || celt_decoder_init(st, 48000, channels) != OPUS_OK)
        return -1;
    st->signalling = 0;
    return 0;
}

int op_decode(void *d, const uint8_t *p, uint32_t n, int16_t *pcm)
{
    CELTDecoder *st = d;
    int end = n >= 3 && n <= OP_MOST + 1 ? last_band(p[0], st->channels) : 0;
    if (end) {
        st->end = end;
        if (celt_decode_with_ec(st, p + 1, (int)n - 1, pcm, OP_FRAMES, 0, 0) == OP_FRAMES)
            return 0;
    }
    for (int i = 0; i < OP_FRAMES * st->channels; i++)
        pcm[i] = 0;
    return -1;
}

/* the length of the packet at p within n bytes, and the bytes its length takes in *k; -1 if none */
static int32_t length(const uint8_t *p, uint32_t n, uint32_t *k)
{
    if (n < 1)
        return -1;
    if (p[0] < 252)
        return *k = 1, p[0];
    if (n < 2)
        return -1;
    return *k = 2, (int32_t)p[0] + 4 * (int32_t)p[1];
}

uint32_t op_check(const uint8_t *p, uint32_t n, uint32_t packets, int channels)
{
    uint32_t at = 0, k;
    for (uint32_t i = 0; i < packets; i++) {
        int32_t len = length(p + at, n - at, &k);
        if (len < 2 || len > OP_MOST + 1 || len > (int64_t)n - at - k || !last_band(p[at + k], channels))
            return 0;
        at += k + (uint32_t)len;
    }
    return at;
}

void op_more(struct op_play *s, void *d, const uint8_t *p, uint32_t packets)
{
    uint32_t k;
    int32_t len;
    s->at = 0;
    if (s->pkt >= packets) {
        for (int i = 0; i < OP_FRAMES * s->ch; i++)
            s->buf[i] = 0;
        return;
    }
    len = length(p + s->off, OP_MOST + 3, &k);   /* op_check has held the stream to its section */
    op_decode(d, p + s->off + k, (uint32_t)len, s->buf);
    s->off += k + (uint32_t)len, s->pkt++;
}

void op_seek(struct op_play *s, void *d, const uint8_t *p, uint32_t packets, int ch, uint32_t f)
{
    uint32_t to = (uint32_t)(((uint64_t)f + OP_DELAY) / OP_FRAMES), from = to > OP_PREROLL ? to - OP_PREROLL : 0, k;
    op_init(d, ch);
    s->ch = (uint16_t)ch, s->off = 0, s->pkt = 0;
    for (; s->pkt < from && s->pkt < packets; s->pkt++) {   /* to the first packet decoded */
        int32_t len = length(p + s->off, OP_MOST + 3, &k);
        s->off += k + (uint32_t)len;
    }
    for (uint32_t i = from; i <= to; i++)
        op_more(s, d, p, packets);
    s->at = (uint16_t)(((uint64_t)f + OP_DELAY) % OP_FRAMES);
}
