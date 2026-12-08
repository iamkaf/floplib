/* render/text.h: words on the picture, in a 5 x 7 font of capitals,
   digits and marks (a small letter is drawn as its capital; anything
   else is a space), each pixel of a letter `scale` pixels square and a
   letter 6 * scale across, with a shadow down and right of it in
   tx_shadow. '*' is drawn as a star, in tx_star when it is set (0: in the
   words' colour). Every x and y is the picture's pixels (FLOP_W by
   FLOP_H); what falls off the picture is left out. */

#ifndef TEXT_H
#define TEXT_H

#include <stdint.h>

extern uint32_t tx_shadow, tx_star;
int  tx_text(uint32_t *px, int x, int y, const char *s, int scale, uint32_t rgb);   /* the x after */
int  tx_width(const char *s, int scale);
void tx_centre(uint32_t *px, int cx, int y, const char *s, int scale, uint32_t rgb);
void tx_right(uint32_t *px, int rx, int y, const char *s, int scale, uint32_t rgb);
const uint8_t *tx_glyph(char c);       /* its 7 rows, each in the 5 low bits, left the highest; 0 a space */

#endif
