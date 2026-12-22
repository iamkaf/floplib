/* A core for tests/faults, right as it stands. With -DFAULTY it has one
   fault of each kind, each met only as a player would meet it: words too
   long for their box once the pad's X is pressed (by a subject's script),
   a list read past its end by a drive of tools/check/faults, a sum past an
   int's largest, and, given a save of another size, a copy past the
   record's end. never() is what no drive enters. */
#include "floplib.h"

static struct { int32_t row, sum, x, kept; uint8_t saved[8]; char name[8]; } g;
static uint8_t record[8];
static const uint8_t list[4] = { 3, 1, 4, 1 };

void *memcpy(void *restrict d, const void *restrict s, __SIZE_TYPE__ n);

int flop_load(const void *data, uint32_t size) { (void)data; (void)size; return 0; }

int flop_keep(const void *file, uint32_t size)
{
#ifdef FAULTY
    if (size) memcpy(record, file, size < 64 ? size : 64);
#else
    memcpy(record, file, size < sizeof record ? size : sizeof record);
#endif
    return size > 0;
}

void flop_init(void) { __builtin_memset(&g, 0, sizeof g), g.kept = record[0]; }
uint32_t flop_want(void) { return FLOP_WANT_WINDOW; }
uint32_t flop_hash(void) { return (uint32_t)(g.row * 31 + g.sum + g.x + g.kept); }
void flop_saved(int where) { (void)where; }

int flop_save(void *p, int quitting)
{
    if (!quitting) return 0;
    __builtin_memset(p, 1, FLOP_SLOT);
    return 1;
}

void never(void) { g.row = 0; }

__attribute__((noinline)) static void words(char *to, const char *s) { while ((*to++ = *s++)) {} }

int flop_tick(const struct flop_input *in, uint32_t *pixels, int16_t *audio)
{
    char box[16];
    words(box, "Ready");
    if (in->pad[0].buttons & FLOP_PAD_X) {
#ifdef FAULTY
        words(box, "Too long for a box");
#endif
        g.x = box[2];
    }
    if (flop_key(in, FLOP_KEY_DOWN)) g.row++;
#ifndef FAULTY
    if (g.row > 3) g.row = 0;
#endif
    g.sum += list[g.row & 31];
#ifdef FAULTY
    if (flop_key(in, FLOP_KEY_F(1))) g.sum += 0x7ffffff0;
#endif
    if (in->x < -5) never();
    for (uint32_t i = 0; i < FLOP_W * FLOP_H; i++) pixels[i] = (uint32_t)g.sum + (uint8_t)box[0];
    for (uint32_t i = 0; i < FLOP_SAMPLES * FLOP_CHANNELS; i++) audio[i] = 0;
    return 0;
}
