/* ui.h: what example/ui's screen (core.c) and its looks share.

   core.c is how the screen works: what is on it, which of three is chosen,
   what a press does, when the meter moves and when the wipe shuts, all of
   it by render/ux.h. A look (struct skin) is how all of it is seen: where
   each thing stands, its typeface, its panel, its meter, its buttons, its
   wipe, its colours and its pace. A game writes one of these; this example
   has three, so that it can change them (Enter, or a pad's lowest button). */

#ifndef UI_H
#define UI_H

#include "../../floplib.h"
#include "../../base/fix.h"
#include "../../render/ink.h"
#include "../../render/ux.h"

#define F(v) ((int)((v) * INK_F))      /* the picture's pixels as ink's sixteenths */

enum { CHOICES = 3 };
struct screen {
    uint32_t t;                        /* ticks since it opened */
    int at, was, moved;                /* the choice, the one before it, and ticks since it moved */
    int hand;                          /* base/hand.h's */
    struct ux_meter oil;
};
struct skin {
    struct ux_pace pace;               /* the meter's */
    uint8_t shut, hold, open;          /* the wipe's ticks */
    struct ux_look asks;               /* the prompts' */
    void (*ground)(uint32_t *px, const struct screen *s);
    void (*title)(const struct screen *s, const char *a, const char *b);
    void (*choice)(const struct screen *s, int k, const char *words);
    void (*panel)(uint32_t *px, const struct screen *s, const char *head, const char *words);
    void (*meter)(const struct screen *s, const char *name);
    void (*prompts)(const struct screen *s, const struct ux_ask *a, int n);
    void (*wipe)(uint32_t *px, int32_t shut, int opening);   /* shut of UX_FULL */
};
extern const struct skin skin_paper, skin_gauge, skin_book;
extern const uint8_t *frame_px;        /* the data file's painted frame, 96 by 96 (frame.c); 0 without it */

static inline int32_t turn_sin(int32_t a) { return fx_sin((uint32_t)a & 0xffff); }   /* Q14, 65536 a turn */
static inline int32_t turn_cos(int32_t a) { return fx_cos((uint32_t)a & 0xffff); }
static inline uint32_t mixed(uint32_t a, uint32_t b, int k)   /* k of 256 of the way from a to b */
{
    uint32_t c = 0;
    for (int s = 0; s < 24; s += 8)
        c |= (uint32_t)((int)(a >> s & 255) + ((int)(b >> s & 255) - (int)(a >> s & 255)) * k / 256) << s;
    return c;
}

#endif
