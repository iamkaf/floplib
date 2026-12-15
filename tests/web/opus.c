/* tests/web/opus.c: sound/opus.c in WebAssembly, for tests/web/opus.mjs: a
   vector of tests/opus-vectors/ put at file(), decoded by decoded(), its
   hash as tests/opus.c's. */
#include "../../sound/opus.h"

#define WEB __attribute__((visibility("default")))

static uint8_t bytes[1 << 20];
static struct op_dec2 dec;             /* (room for 1 channel's too) */
static int16_t pcm[OP_FRAMES * 2];

WEB uint8_t *file(void) { return bytes; }

/* The hash of what the stream of n bytes decodes to, 0 if a packet is refused. */
WEB uint64_t decoded(uint32_t n, int ch)
{
    uint64_t h = 0xcbf29ce484222325u;

    if (n > sizeof bytes || op_init(&dec, ch))
        return 0;
    for (uint32_t at = 0; at < n;) {
        uint32_t k = bytes[at++];
        if (k >= 252)
            k += 4u * bytes[at++];
        if (op_decode(&dec, bytes + at, k, pcm))
            return 0;
        for (int i = 0; i < OP_FRAMES * ch; i++)
            for (int b = 0; b < 2; b++)
                h = (h ^ ((uint16_t)pcm[i] >> 8 * b & 0xff)) * 0x100000001b3u;
        at += k;
    }
    return h;
}
