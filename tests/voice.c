/* tests/voice.c: two lines said by a size of Yapper (yapper/), one plain and one
   over the radio, their samples hashed and printed; tests/voice runs it
   built by gcc and by clang and holds the two alike. */
#include <stdint.h>
#include <stdio.h>

#include "yapper.h"

static yapper y;
static int16_t buf[4096];

static uint32_t say(const yap_voice *v, const char *text)
{
    uint32_t h = 0x811c9dc5u, n = 0;

    yap_reset(&y);
    yap_say(&y, v, text, 1024);
    while (yap_busy(&y) && n < YAP_RATE * 20) {
        yap_render(&y, buf, 4096);
        for (int i = 0; i < 4096; i++)
            h = (h ^ (uint16_t)buf[i]) * 0x01000193u;
        n += 4096;
    }
    return h ^ n;
}

int main(void)
{
    yap_voice radio = yap_woman;

    radio.radio = 2;
    printf("%08x %08x\n", say(&yap_man, "Hello there. How are you today?"), say(&radio, "Come in, base. Over."));
    return 0;
}
