/* pad.c: the Windows shell's gamepads, through XInput, or winmm for a
   PlayStation pad, with no C runtime. Included by main.c, which has API
   and HANDLE. pad_poll() once a tick fills the input's pads (floplib.h's
   flop_pad), XInput's slot n in slot n, zeros in a slot with none;
   pad_rumble() with the core's motors for each slot (flop_feel) each
   tick, and with 0 as the window goes from the front and as the game
   ends.

   XInput sees Xbox 360, One and Series pads, wired, by Microsoft's wireless
   adapter and by Bluetooth, and the many pads that copy them (8BitDo's in
   their X mode, most PC pads), and every pad at all while Steam runs the
   game, since Steam Input shows each as an Xbox pad. Not a PlayStation or
   Switch pad on its own: for a PlayStation pad, the joystick API of
   winmm.dll, which the shell imports already for its sound (below).

   XInputGetState's state is floplib.h's twelve bytes, after a packet
   number, so this is a copy.

   The DLL: xinput1_4.dll, on every Windows since 8 (the game asks for 10),
   loaded at the first poll, from System32 alone (LOAD_LIBRARY_SEARCH_
   SYSTEM32), so a DLL of the same name beside the game on the floppy is
   never loaded; and were it missing, the game plays without a pad.

   Slots: XInput has four, as floplib does. A slot with no pad is slow to
   ask about (it looks for devices each time; Microsoft's own advice is not
   to ask every frame), so it asks about one empty slot a second, in turn;
   and about each slot with a pad each tick, until it fails.

   A PlayStation pad, since a pad a player owns should work: the first
   joystick winmm knows of that Sony
   made (the maker's id, 054C), looked for one id of sixteen a second, in
   turn, with XInput's slots, and read each tick while there, in the first
   slot XInput leaves empty. Its HID report
   numbers the buttons square, cross, circle, triangle, L1, R1, L2, R2,
   Share (Create), Options, L3, R3, and the PlayStation button; they are
   put in Xbox's places (cross is A). Its axes are as DirectInput reports a
   DualShock 4: the left stick X and Y, the right Z and R, the triggers U
   and V. That is unproven, since no pad has read it yet (lab/gamepad/
   README.md); any other maker's pad has its buttons in no known order,
   and an Xbox pad shows up here too, with its triggers on one axis, so
   neither is taken.

   Rumble: XInputSetState,
   the heavy motor left and the light one right, as the core asks, sent
   when it changes. XInput keeps a pad rumbling until told otherwise, so
   the shell stops it whenever it stops ticking. A PlayStation pad read
   by winmm does not rumble: winmm's joystick API only reads, and its
   motors would need its own HID output report (hid.dll, by maker and
   model), as SDL does. Under Steam it is an XInput pad, and rumbles. */

API HANDLE LoadLibraryExA(const char *, HANDLE, uint32_t);
API void  *GetProcAddress(HANDLE, const char *);

struct xstate { uint32_t packet; uint8_t g[12]; };   /* XINPUT_STATE: floplib.h's pad's first twelve bytes */
typedef struct { uint32_t size, flags, x, y, z, r, u, v, buttons, number, pov, res1, res2; } JOYINFOEX;
API UINT joyGetPosEx(UINT, JOYINFOEX *);
API UINT joyGetDevCapsA(uintptr_t, void *, UINT);

static uint32_t (*xget)(uint32_t, struct xstate *);
static uint32_t (*xset)(uint32_t, uint16_t *);
static uint32_t padrum[FLOP_PADS];               /* each slot's motors as last sent: flop_feel's heavy, light << 8 */
static int xtried, xon[FLOP_PADS];               /* XInput's slot n has a pad */
static int padwait, joyid = -1, joyslot, joykind;
static uint32_t padlook;

/* An axis of the joystick, 0 to 65535, as -32768 to 32767. */
static int16_t joyaxis(uint32_t v) { return (int16_t)(v - 32768); }

static int joyread(struct flop_pad *pad)
{
    static const uint16_t face[12] = { FLOP_PAD_X, FLOP_PAD_A, FLOP_PAD_B, FLOP_PAD_Y, FLOP_PAD_LB, FLOP_PAD_RB, 0, 0,
                                       FLOP_PAD_BACK, FLOP_PAD_START, FLOP_PAD_LS, FLOP_PAD_RS };
    static const uint8_t pov[8] = { 1, 1 | 8, 8, 2 | 8, 2, 2 | 4, 4, 1 | 4 };   /* 45 degrees a step */
    JOYINFOEX j = { sizeof j, 0xff, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };   /* JOY_RETURNALL */
    uint32_t b = 0, k;
    if (joyGetPosEx((UINT)joyid, &j)) return 0;
    for (k = 0; k < 12; k++)
        if (j.buttons >> k & 1) b |= face[k];
    if (j.pov < 36000) b |= pov[j.pov / 4500];
    pad->buttons = (uint16_t)b;
    pad->lx = joyaxis(j.x), pad->ly = (int16_t)~joyaxis(j.y);
    pad->rx = joyaxis(j.z), pad->ry = (int16_t)~joyaxis(j.r);
    pad->lt = (uint8_t)(j.u >> 8), pad->rt = (uint8_t)(j.v >> 8);
    pad->kind = (uint8_t)joykind;
    pad->more = (uint8_t)((j.buttons >> 12 & 1 ? FLOP_MORE_HOME : 0) | (j.buttons >> 13 & 1 ? FLOP_MORE_TOUCHPAD : 0)
                          | (j.buttons >> 14 & 1 ? FLOP_MORE_MUTE : 0));   /* PS, the touchpad, Mute */
    return 1;
}

/* The first slot XInput leaves empty, or -1. */
static int joyfree(void)
{
    for (int n = 0; n < FLOP_PADS; n++)
        if (!xon[n]) return n;
    return -1;
}

static void pad_poll(struct flop_input *in)
{
    struct xstate s;
    uint16_t caps[202];                        /* JOYCAPSA: the maker's id first */
    int n;
    if (!xtried) {
        HANDLE h = LoadLibraryExA("xinput1_4.dll", 0, 0x800);   /* LOAD_LIBRARY_SEARCH_SYSTEM32 */
        xtried = 1;
        if (h) {
            xget = (uint32_t (*)(uint32_t, struct xstate *))GetProcAddress(h, "XInputGetState");
            xset = (uint32_t (*)(uint32_t, uint16_t *))GetProcAddress(h, "XInputSetState");
        }
    }
    in->pads = 0;
    for (n = 0; n < FLOP_PADS; n++) {
        in->pad[n] = (struct flop_pad){ 0 };
        if (!xon[n]) continue;
        if (xget((uint32_t)n, &s) == 0) {
            __builtin_memcpy(&in->pad[n], s.g, sizeof s.g);
            in->pad[n].kind = FLOP_KIND_GENERIC;
            in->pads |= (uint8_t)(1u << n);
        } else
            xon[n] = 0, padrum[n] = 0;         /* gone: ERROR_DEVICE_NOT_CONNECTED */
    }
    if (joyid >= 0) {
        if (xon[joyslot]) joyslot = joyfree();
        if (joyslot >= 0 && joyread(&in->pad[joyslot]))
            in->pads |= (uint8_t)(1u << joyslot);
        else {
            if (joyslot >= 0) in->pad[joyslot] = (struct flop_pad){ 0 };
            joyid = -1;
        }
    }
    if (padwait-- > 0) return;
    padwait = FLOP_HZ - 1;                       /* once a second */
    n = (int)(padlook & 3);
    if (!xon[n] && xget && xget((uint32_t)n, &s) == 0) {
        xon[n] = 1;                            /* a PlayStation pad here moves at the next poll */
        __builtin_memcpy(&in->pad[n], s.g, sizeof s.g);
        in->pad[n].kind = FLOP_KIND_GENERIC;
        in->pads |= (uint8_t)(1u << n);
    } else if (joyid < 0 && (joyslot = joyfree()) >= 0) {
        joyid = (int)(padlook & 15);
        caps[1] = 0;
        int got = joyGetDevCapsA((uintptr_t)joyid, caps, sizeof caps) == 0 && caps[0] == 0x054c;
        joykind = caps[1] == 0x0ce6 || caps[1] == 0x0df2 ? FLOP_KIND_DUALSENSE : FLOP_KIND_GENERIC;   /* by its product */
        if (!got || !joyread(&in->pad[joyslot]))
            joyid = -1, in->pad[joyslot] = (struct flop_pad){ 0 };
        else
            in->pads |= (uint8_t)(1u << joyslot);
    }
    padlook++;
}

/* Slot n's motors, m as flop_feel's heavy, light << 8: XINPUT_VIBRATION, the left (heavy)
   motor's speed and the right (light) one's, 0 to 65535. */
static void pad_rumble(int n, uint32_t m)
{
    uint16_t v[2] = { (uint16_t)((m & 255) * 257), (uint16_t)((m >> 8 & 255) * 257) };
    m &= 0xffff;
    if (!xon[n] || !xset || m == padrum[n]) return;
    padrum[n] = m;
    xset((uint32_t)n, v);
}
