/* core.c: the example's core (../../example/core.c), timed, for
   tests/clock: it takes flop_time (floplib.h) and folds what it is given
   into its state's hash, so a session that keeps it wrong or loses it
   plays again otherwise. */
#define flop_init example_init
#define flop_hash example_hash
#include "../../example/core.c"
#undef flop_init
#undef flop_hash

static uint32_t times;         /* every flop_time's fields, folded */

static void fold(uint32_t v)
{
    times = (times ^ v) * 0x01000193u;
}

void flop_time(const struct flop_time *t)
{
    fold((uint32_t)t->heard), fold(t->n), fold(t->lost), fold(t->known);
    for (uint32_t i = 0; i < t->n; i++)
        fold(t->s[i].kind), fold(t->s[i].down), fold(t->s[i].code), fold((uint32_t)t->s[i].at);
}

void flop_init(void)
{
    example_init();
    times = 0x811c9dc5u;
}

uint32_t flop_hash(void)
{
    return example_hash() ^ times;
}
