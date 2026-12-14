/* tests/pack/small.c: a core with next to no bss, linked as an image with
   table.c, for tests/pack.py: its bss is smaller than the scratch Heddle's
   decoder asks, which the section CORE asks for past it. */
#include "../../floplib.h"

static uint32_t ticks;

int flop_load(const void *data, uint32_t size) { (void)data, (void)size; return 0; }
int flop_keep(const void *file, uint32_t size) { (void)file, (void)size; return 0; }
int flop_save(void *p, int quitting) { (void)p, (void)quitting; return 0; }
void flop_saved(int where) { (void)where; }
void flop_init(void) { ticks = 0; }
int flop_tick(const struct flop_input *in, uint32_t *pixels, int16_t *audio) { (void)in, (void)pixels, (void)audio; return ++ticks, 0; }
uint32_t flop_want(void) { return 0; }
void flop_screen(uint32_t most) { (void)most; }
const void *flop_icon(uint32_t side) { (void)side; return 0; }
uint32_t flop_pointer(uint32_t *px) { (void)px; return 0; }
uint32_t flop_hash(void) { return 0x5ca1ab1eu ^ ticks; }
void flop_feel(uint32_t pad, struct flop_feel *f) { (void)pad, (void)f; }
