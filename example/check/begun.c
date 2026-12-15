/* A small sized core for the replay check: its state is how it was begun
   (the save, the screen) with every picture's size and the space bar folded in,
   and its picture's pixels are that state, so a session begun or drawn
   otherwise plays otherwise. */
#include "../../floplib.h"

static uint32_t state, save, screen, width, height;

static void fold(uint32_t v) { state = (state ^ v) * 0x01000193u; }

int flop_load(const void *data, uint32_t size) { (void)data; (void)size; return 0; }
void flop_screen(uint32_t most) { screen = most; }
void flop_size(uint32_t w, uint32_t h) { width = w, height = h; }
uint32_t flop_hash(void) { return state; }

int flop_keep(const void *file, uint32_t size)
{
    save = 0;
    for (uint32_t i = 0; i < size; i++)
        save = save << 8 | ((const uint8_t *)file)[i];
    return 1;
}

void flop_init(void)
{
    state = 0x811c9dc5u;
    fold(save), fold(screen);
}

int flop_tick(const struct flop_input *in, uint32_t *pixels, int16_t *audio)
{
    (void)pixels;
    (void)audio;
    fold(width), fold(height), fold(flop_key(in, 44));
    return 0;
}

void flop_band(uint32_t *pixels, uint32_t band, uint32_t stage)
{
    if (stage)
        return;
    for (uint32_t y = band * FLOP_BAND; y < (band + 1) * FLOP_BAND && y < height; y++)
        for (uint32_t x = 0; x < width; x++)
            pixels[y * width + x] = state + y * width + x;
}
