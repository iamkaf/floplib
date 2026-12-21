/* render/sign.c: ux.h's ux_sign, a button's sign drawn plainly in ink. A file
   of its own, so that a game with shapes of its own links no ink.c. */

#include "ux.h"
#include "ink.h"

/* an arrow's head, filled, its point (dx, dy) of r from (x, y) */
static void head(int x, int y, int dx, int dy, int r, uint32_t rgb, int a)
{
    ink_move(x + dx * r, y + dy * r);
    ink_to(x - dx * r / 2 - dy * r, y - dy * r / 2 - dx * r);
    ink_to(x - dx * r / 2 + dy * r, y - dy * r / 2 + dx * r);
    ink_fill(rgb, a);
}

static void corners(int x0, int y0, int x1, int y1)
{
    ink_move(x0, y0), ink_to(x1, y0), ink_to(x1, y1), ink_to(x0, y1), ink_close();
}

void ux_sign(int sign, int x, int y, int r, int width, uint32_t rgb, int a)
{
    const int s = r * 5 / 8, w = r * 3 / 4;   /* a pair of arrows' own reach; half a mouse's width */

    switch (sign) {
    case UX_CROSS: ink_rule(x - r, y - r, x + r, y + r, width, rgb, a), ink_rule(x - r, y + r, x + r, y - r, width, rgb, a); break;
    case UX_CIRCLE: ink_ring(x, y, r, width, rgb, a); break;
    case UX_SQUARE: corners(x - r, y - r, x + r, y + r), ink_stroke(width, rgb, a); break;
    case UX_TRIANGLE:
        ink_move(x, y - r * 6 / 5), ink_to(x + r * 11 / 10, y + r * 4 / 5), ink_to(x - r * 11 / 10, y + r * 4 / 5), ink_close();
        ink_stroke(width, rgb, a);
        break;
    case UX_LINES:
        for (int k = -1; k <= 1; k++)
            ink_rule(x - r, y + k * r * 3 / 4, x + r, y + k * r * 3 / 4, width, rgb, a);
        break;
    case UX_PAGES:                     /* one sheet, and what shows of the one behind it */
        corners(x - r, y - r / 4, x + r / 3, y + r), ink_stroke(width, rgb, a);
        ink_move(x - r / 3, y - r), ink_to(x + r, y - r), ink_to(x + r, y + r / 4), ink_stroke(width, rgb, a);
        break;
    case UX_UP: head(x, y, 0, -1, r, rgb, a); break;
    case UX_DOWN: head(x, y, 0, 1, r, rgb, a); break;
    case UX_LEFT: head(x, y, -1, 0, r, rgb, a); break;
    case UX_RIGHT: head(x, y, 1, 0, r, rgb, a); break;
    case UX_WAYS: case UX_UPDOWN: case UX_SIDES: {
        const int t = sign == UX_WAYS ? r * 3 / 8 : s, out = r - t;
        if (sign != UX_SIDES)
            head(x, y - out, 0, -1, t, rgb, a), head(x, y + out, 0, 1, t, rgb, a);
        if (sign != UX_UPDOWN)
            head(x - out, y, -1, 0, t, rgb, a), head(x + out, y, 1, 0, t, rgb, a);
        break;
    }
    case UX_LMB: case UX_RMB: case UX_WHEEL:   /* a mouse, a line under its buttons, one of them filled */
        if (sign == UX_WHEEL)
            ink_rule(x, y - r * 3 / 4, x, y - r / 3, width * 2, rgb, a);
        else {
            const int d = sign == UX_LMB ? -1 : 1;
            ink_move(x, y - r), ink_quad(x + d * w, y - r, x + d * w, y - r / 5), ink_to(x, y - r / 5);
            ink_fill(rgb, a);
        }
        ink_move(x - w, y - r / 5), ink_quad(x - w, y - r, x, y - r), ink_quad(x + w, y - r, x + w, y - r / 5);
        ink_to(x + w, y + r / 4), ink_quad(x + w, y + r, x, y + r), ink_quad(x - w, y + r, x - w, y + r / 4), ink_close();
        ink_stroke(width, rgb, a);
        ink_rule(x - w, y - r / 5, x + w, y - r / 5, width, rgb, a);
        break;
    default: break;
    }
}
