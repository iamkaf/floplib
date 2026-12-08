/* keys.h: a key's place as both shells know it, to its USB HID usage
   (floplib.h's FLOP_KEY_*). Included by each shell.

   flop_hid[c] is the usage of the key Linux's evdev numbers c (X11's keycode
   less 8), 0 for one floplib does not name. The PC's scancodes, which
   Windows gives, are evdev's numbers below 0x59; a scancode with the
   extended bit is flop_ext's evdev number first. */

static const uint8_t flop_hid[128] = {
    0, 41, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 45, 46, 42, 43,             /* Esc, 1 to 0, - =, Backspace, Tab */
    20, 26, 8, 21, 23, 28, 24, 12, 18, 19, 47, 48, 40, 224, 4, 22,             /* Q to P, [ ], Enter, LCtrl, A, S */
    7, 9, 10, 11, 13, 14, 15, 51, 52, 53, 225, 49, 29, 27, 6, 25,              /* D to L, ; ' `, LShift, \, Z to V */
    5, 17, 16, 54, 55, 56, 229, 85, 226, 44, 57, 58, 59, 60, 61, 62,           /* B N M , . /, RShift, KP*, LAlt, Space, Caps, F1 to F5 */
    63, 64, 65, 66, 67, 83, 71, 95, 96, 97, 86, 92, 93, 94, 87, 89,            /* F6 to F10, NumLock, ScrollLock, KP7 to KP1 */
    90, 91, 98, 99, 0, 0, 100, 68, 69, 0, 0, 0, 0, 0, 0, 0,                    /* KP2, KP3, KP0, KP., the ISO key, F11, F12 */
    88, 228, 84, 70, 230, 0, 74, 82, 75, 80, 79, 77, 81, 78, 73, 76,           /* KPEnter, RCtrl, KP/, SysRq, RAlt, Home, Up ... Delete */
    0, 0, 0, 0, 0, 103, 0, 72, 0, 133, 0, 0, 0, 227, 231, 101,                 /* KP=, Pause, KP comma, LSuper, RSuper, Menu */
};

/* An extended scancode (0xE0 before it) to its evdev number, or 0. */
static inline uint8_t flop_ext(uint32_t sc)
{
    static const uint8_t from[] = { 0x1C, 0x1D, 0x35, 0x37, 0x38, 0x45, 0x47, 0x48, 0x49, 0x4B, 0x4D,
                                    0x4F, 0x50, 0x51, 0x52, 0x53, 0x5B, 0x5C, 0x5D };
    static const uint8_t to[] = { 96, 97, 98, 99, 100, 69, 102, 103, 104, 105, 106,
                                  107, 108, 109, 110, 111, 125, 126, 127 };
    for (uint32_t i = 0; i < sizeof from; i++)
        if (from[i] == sc) return to[i];
    return 0;
}
