/* model.h: written by pond/tools/export.py from the voice build.py made.
   Not to be edited by hand. */
#ifndef POND_MODEL_H
#define POND_MODEL_H

#include <stdint.h>

#include "names.h"       /* pond_ before each name */

#define MD_NP    41          /* sounds: FORMAT.md's 40, then silence */
#define MD_PTS   12          /* points a unit: a sound's halves, six each */
#define MD_DIM   31          /* per point: 25 mel-cepstra, 5 aperiodicities, voicing */
#define MD_CB    8192        /* entries a codebook */
#define MD_NCB   1           /* codebooks */
#define MD_ROW   4092
#define MD_ROWS  111
#define MD_BYTES 340198

/* The blob: the codebooks (MD_CB x MD_DIM signed bytes each), then
   each speaker's units: the diphone map (MD_NP x MD_NP u16, 0xffff
   none), diphone units (MD_PTS u16 each), triphone keys (left x MD_NP
   + right, u16, sorted within each centre sound, tri_at says where),
   triphone units, and each sound's halves alone (MD_NP units). */
typedef struct {
    uint32_t cb, dimap, diunit, trikey, triunit, half; /* where each starts in the blob */
    uint16_t tri_at[MD_NP + 1];
    uint16_t hz, tract;         /* their own pitch, and their formants' scale (yap_voice's tract) */
    uint16_t woman, gain;       /* gain: on the voice's volume, /256 */
    uint32_t entries;
    const char (*blob)[MD_ROW + 1];
    const int32_t *off, *scl;   /* a signed byte b means off + b * scl, Q16 */
} md_speaker;

extern const md_speaker md_spk[];
extern const int md_ns;
extern const int16_t md_band[5][31];                  /* Q15 */
extern const int16_t md_rs[256][16];                  /* Q14 */
extern const uint16_t md_alpha[256];                  /* Q15 */

/* Byte i of the blob. */
static inline uint32_t md_byte(const md_speaker *s, uint32_t i)
{
    uint32_t g = i / 3, at = g * 4, v = 0, k;
    const char *c = &s->blob[at / MD_ROW][at % MD_ROW];
    for (k = 0; k < 4; k++) {
        uint32_t ch = (uint8_t)c[k];
        v |= (ch - 35 - (ch > 63) - (ch > 92)) << 6 * k;
    }
    return v >> 8 * (i - g * 3) & 255;
}

static inline uint32_t md_u16(const md_speaker *s, uint32_t i) { return md_byte(s, i) | md_byte(s, i + 1) << 8; }

#endif
