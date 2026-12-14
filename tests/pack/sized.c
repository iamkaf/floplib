/* tests/pack/sized.c: the finish a sized game takes (render/frame.h's
   bands, with the tilt-shift, render/game.h's RD_TILT), kept in the
   example's core as an image, for tests/pack.py to hold every function
   of it to a stack frame Windows' stack takes (pack/image's frames()). */
#include "render/frame.h"

/* An entry after floplib's twelve, so the link keeps them. */
__attribute__((used, section(".flop_table"))) const void *const sized_entry[] = {
    (const void *)fr_size, (const void *)fr_tilt, (const void *)fr_finish, (const void *)fr_band,
};
