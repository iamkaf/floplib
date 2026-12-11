/* The example ignores text. For the replay check, make the typed bytes
   themselves the state, with the newest byte in the low end. */
#include "../../floplib.h"

static uint32_t text;

int flop_load(const void *data, uint32_t size) { (void)data; (void)size; return 0; }
void flop_init(void) { text = 0; }
uint32_t flop_hash(void) { return text; }

int flop_tick(const struct flop_input *in, uint32_t *pixels, int16_t *audio)
{
    (void)pixels;
    (void)audio;
    for (int i = 0; i < in->ntyped; i++)
        text = text << 8 | (uint8_t)in->typed[i];
    return 0;
}
