/* tests/pack/table.c: the example's core as an image (../../pack/image.ld):
   floplib.h's twelve entry points in a table at its first byte, for
   tests/pack.py to make the section CORE of, by pack/image and pack.c. */
#include "../../floplib.h"

__attribute__((used, section(".flop_table"))) const void *const flop_table[] = {
    (const void *)flop_load, (const void *)flop_keep, (const void *)flop_save, (const void *)flop_saved,
    (const void *)flop_init, (const void *)flop_tick, (const void *)flop_want, (const void *)flop_screen,
    (const void *)flop_icon, (const void *)flop_pointer, (const void *)flop_hash, (const void *)flop_feel,
};
