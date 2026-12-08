/* tests/pack/deep.c: a function whose stack frame is 8 KB, which an image
   must refuse: Windows' stack would not take it from code compiled for
   Linux (pack/image's frames()). */
#include <stdint.h>

uint32_t deep(uint32_t k)
{
    volatile uint8_t room[8192];
    for (uint32_t i = 0; i < sizeof room; i++)
        room[i] = (uint8_t)(i * k);
    return room[k & 8191];
}

/* An entry after floplib's twelve, so the link keeps it. */
__attribute__((used, section(".flop_table"))) const void *const deep_entry = (const void *)deep;
