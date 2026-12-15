/* pad.c: the Windows shell's gamepads, through XInput, or winmm for a
   PlayStation pad, with no C runtime. Included by main.c, which has API
   and HANDLE. pad_poll() once a tick fills the input's pads (floplib.h's
   flop_pad), XInput's slot n in slot n, zeros in a slot with none;
   pad_feel() with what the core asks of each slot's pad (flop_feel) each
   tick, and pad_still() as the window goes from the front and as the
   game ends.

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
   model), as SDL does. Under Steam it is an XInput pad, and rumbles.

   A DualSense is read and driven through its own reports instead, by the
   HID class driver (../base/ds5.c), which gives all it has: the motion
   sensors, the touch points, the battery, the motors, the triggers'
   effects, the lights and, by Bluetooth, the haptic waveform. hid.dll and
   setupapi.dll are loaded from System32 at the first look, as xinput is;
   the HID devices are walked at the start and a second after any device
   comes or goes (WM_DEVICECHANGE, which every top-level window is sent),
   and each DualSense's gamepad collection (usage page 1, usage 5) is
   opened for overlapped reads and writes, never waited on: a read is
   always outstanding and taken when done, by its OVERLAPPED's status
   alone; a write goes out from one of four buffers, padded to the
   collection's output length, as Windows asks. Over Bluetooth, reading
   its calibration (feature report 0x05) switches it to full reports. It
   takes the first slot neither XInput nor winmm has, and winmm passes
   over a DualSense while one is open here. Steam, or any program that
   holds the device for itself, leaves it to XInput or winmm as before.
   Over USB, its waveform goes to its sound card, by winmm (hap.c). */

#include "../base/ds5.c"

#if DS5_RATE
static void hap_begin(int k, const uint16_t *path), hap_feel(int k), hap_end(int k);   /* hap.c */
#else
#define hap_begin(k, path) ((void)0)
#define hap_feel(k) ((void)0)
#define hap_end(k) ((void)0)
#endif

API HANDLE LoadLibraryExA(const char *, HANDLE, uint32_t);
API void  *GetProcAddress(HANDLE, const char *);

typedef struct { uintptr_t status, done; uint32_t offset, high; HANDLE event; } OVERLAPPED;
#define PENDING 0x103u                           /* STATUS_PENDING: OVERLAPPED's status while it runs */

static uint8_t  (*hidattr)(HANDLE, uint16_t *);  /* HidD_GetAttributes: size, vendor, product, version */
static uint8_t  (*hidprep)(HANDLE, void **);     /* HidD_GetPreparsedData */
static uint8_t  (*hidfree)(void *);              /* HidD_FreePreparsedData */
static int32_t  (*hidcaps)(void *, uint16_t *);  /* HidP_GetCaps: HIDP_CAPS, 32 u16s */
static uint8_t  (*hidfeat)(HANDLE, void *, uint32_t);   /* HidD_GetFeature */
static HANDLE   (*didevs)(const void *, const uint16_t *, HANDLE, uint32_t);   /* SetupDiGetClassDevsW */
static int      (*diiface)(HANDLE, void *, const void *, uint32_t, void *);    /* SetupDiEnumDeviceInterfaces */
static int      (*didetail)(HANDLE, void *, void *, uint32_t, uint32_t *, void *);   /* SetupDiGetDeviceInterfaceDetailW */
static int      (*didone)(HANDLE);               /* SetupDiDestroyDeviceInfoList */

static struct hid {
    HANDLE h;                                    /* open; 0 none */
    int slot;                                    /* its slot, or -1 while it has none */
    uint32_t path;                               /* its device path's hash: not opened twice */
    uint32_t inlen, outlen;
    OVERLAPPED rov;
    uint8_t rbuf[128];
    struct { OVERLAPPED ov; uint8_t b[548]; } w[4];
    uint32_t wnext;
    struct ds5 ds;
} hids[FLOP_PADS];
static int hidlook = 1, hidtried;                /* walk the HID devices at the next second's look */

static void hidclose(struct hid *p)
{
    hap_end((int)(p - hids));
    CloseHandle(p->h);                           /* its reads and writes end, and say so in their OVERLAPPED */
    p->h = 0, p->slot = -1;
}

/* What it has sent since the last tick; 0 if it is gone. */
static int hidread(struct hid *p)
{
    for (int k = 0; p->rov.status != PENDING && k < 64; k++) {
        if (p->rov.status) return 0;            /* failed: unplugged, or out of range */
        ds5_read(&p->ds, p->rbuf, (uint32_t)p->rov.done);
        p->rov.done = 0;
        if (!ReadFile(p->h, p->rbuf, p->inlen, 0, &p->rov) && GetLastError() != 997) return 0;   /* ERROR_IO_PENDING */
    }
    return 1;
}

static void hidsend(void *to, const uint8_t *r, uint32_t n)
{
    struct hid *p = to;
    uint32_t len = p->outlen > n ? p->outlen : n, t;
    __typeof__(p->w[0]) *w = &p->w[p->wnext];
    for (t = 0; w->ov.status == PENDING && t < 50; t++) Sleep(1);   /* the controller has not taken the last */
    if (w->ov.status == PENDING || len > sizeof w->b) return;
    p->wnext = (p->wnext + 1) & 3;
    __builtin_memcpy(w->b, r, n);
    __builtin_memset(w->b + n, 0, len - n);
    w->ov = (OVERLAPPED){ 0, 0, 0, 0, 0 };
    WriteFile(p->h, w->b, len, 0, &w->ov);
}

/* A slot no XInput pad, winmm pad or other DualSense has, for p; or -1. */
static int hidslot(const struct hid *p);

/* Each DualSense the HID class driver has that is not open here, opened. */
static void hidfind(void)
{
    static const uint8_t guid[16] = { 0xb2, 0x55, 0x1e, 0x4d, 0x6f, 0xf1, 0xcf, 0x11,   /* GUID_DEVINTERFACE_HID */
                                      0x88, 0xcb, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30 };
    static const char *const names[9] = { "HidD_GetAttributes", "HidD_GetPreparsedData", "HidD_FreePreparsedData",
                                          "HidP_GetCaps", "HidD_GetFeature", "SetupDiGetClassDevsW",
                                          "SetupDiEnumDeviceInterfaces", "SetupDiGetDeviceInterfaceDetailW",
                                          "SetupDiDestroyDeviceInfoList" };
    static uint64_t det[136];                    /* SP_DEVICE_INTERFACE_DETAIL_DATA_W: its size, then the path */
    static uint8_t f[600];
    uint8_t cal[DS5P_FEATURE_CALIBRATION_SIZE], fw[DS5P_FEATURE_FIRMWARE_SIZE];
    if (!hidtried) {
        void **to[9] = { (void **)&hidattr, (void **)&hidprep, (void **)&hidfree, (void **)&hidcaps, (void **)&hidfeat,
                         (void **)&didevs, (void **)&diiface, (void **)&didetail, (void **)&didone };
        HANDLE hid = LoadLibraryExA("hid.dll", 0, 0x800), setup = LoadLibraryExA("setupapi.dll", 0, 0x800);
        hidtried = 1;
        for (int i = 0; i < 9; i++) {
            HANDLE m = i < 5 ? hid : setup;
            if (!m || !(*to[i] = GetProcAddress(m, names[i]))) {
                didevs = 0;                      /* without them all, no DualSense here */
                return;
            }
        }
    }
    if (!didevs) return;
    HANDLE set = didevs(guid, 0, 0, 0x12);       /* DIGCF_PRESENT | DIGCF_DEVICEINTERFACE */
    if (set == (HANDLE)-1) return;
    for (uint32_t i = 0;; i++) {
        uint32_t data[8] = { 32 };               /* SP_DEVICE_INTERFACE_DATA */
        uint16_t attr[6] = { 12 }, caps[32] = { 0 }, *path = (uint16_t *)((uint8_t *)det + 4);
        uint32_t hash = 2166136261u, k, bt = 0;
        struct hid *q = 0;
        void *pp;
        if (!diiface(set, 0, guid, i, data)) break;
        *(uint32_t *)det = 8;
        if (!didetail(set, data, det, sizeof det, 0, 0)) continue;
        for (k = 0; path[k]; k++) {
            hash = (hash ^ path[k]) * 16777619u;
            bt |= path[k] == '{' && path[k + 1] == '0' && path[k + 2] == '0' && path[k + 3] == '0'
                  && path[k + 4] == '0' && path[k + 5] == '1' && path[k + 6] == '1' && path[k + 7] == '2'
                  && path[k + 8] == '4';         /* {00001124-...}: the Bluetooth HID profile */
        }
        for (k = 0; k < FLOP_PADS; k++) {
            if (hids[k].h && hids[k].path == hash) break;
            if (!hids[k].h && !q && hids[k].rov.status != PENDING && hids[k].w[0].ov.status != PENDING
                && hids[k].w[1].ov.status != PENDING && hids[k].w[2].ov.status != PENDING
                && hids[k].w[3].ov.status != PENDING)
                q = &hids[k];
        }
        if (k < FLOP_PADS) continue;             /* open already */
        if (!q) break;                           /* no room */
        HANDLE h = CreateFileW(path, 0, 3, 0, 3, 0, 0);   /* to ask, not to read: shared, OPEN_EXISTING */
        if (h == (HANDLE)-1) continue;
        int ours = hidattr(h, attr) && ds5p_is_dualsense(attr[2], attr[3]) && hidprep(h, &pp);
        if (ours) {
            ours = hidcaps(pp, caps) == 0x00110000 && caps[1] == 1 && caps[0] == 5;   /* HIDP_STATUS_SUCCESS; a gamepad */
            hidfree(pp);
        }
        CloseHandle(h);
        if (!ours) continue;
        h = CreateFileW(path, 0xC0000000u, 3, 0, 3, 0x40000000u, 0);   /* to read and write, FILE_FLAG_OVERLAPPED */
        if (h == (HANDLE)-1) continue;           /* another program has it */
        uint32_t flen = caps[4] < 64 ? 64 : caps[4] > sizeof f ? sizeof f : caps[4];
        f[0] = DS5P_FEATURE_CALIBRATION;
        int nc = hidfeat(h, f, flen) != 0;
        __builtin_memcpy(cal, f, sizeof cal);
        f[0] = DS5P_FEATURE_FIRMWARE;
        int nf = hidfeat(h, f, flen) != 0;
        __builtin_memcpy(fw, f, sizeof fw);
        bt = caps[2] == 78 || (caps[2] != 64 && bt);   /* by its input report: 78 bytes by Bluetooth, 64 by USB */
        ds5_begin(&q->ds, (int)bt, attr[3] == DS5P_EDGE, nc ? cal : 0, nc ? sizeof cal : 0, nf ? fw : 0,
                  nf ? sizeof fw : 0);
        q->h = h, q->path = hash, q->slot = -1;
        q->inlen = caps[2] > sizeof q->rbuf ? sizeof q->rbuf : caps[2];
        q->outlen = caps[3];
        q->rov = (OVERLAPPED){ 0, 0, 0, 0, 0 };
        if (!bt) hap_begin((int)(q - hids), path);
        if (!ReadFile(h, q->rbuf, q->inlen, 0, &q->rov) && GetLastError() != 997) hidclose(q);
    }
    didone(set);
}

/* The DualSense in slot n, or 0. */
static struct hid *hidat(int n)
{
    for (int k = 0; k < FLOP_PADS; k++)
        if (hids[k].h && hids[k].slot == n) return &hids[k];
    return 0;
}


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
    pad->vendor = 0x054c;              /* only Sony's are read here (pad_poll) */
    pad->more = (uint8_t)((j.buttons >> 12 & 1 ? FLOP_MORE_HOME : 0) | (j.buttons >> 13 & 1 ? FLOP_MORE_TOUCHPAD : 0)
                          | (j.buttons >> 14 & 1 ? FLOP_MORE_MUTE : 0));   /* PS, the touchpad, Mute */
    return 1;
}

/* The first slot XInput and the DualSenses leave empty, or -1. */
static int joyfree(void)
{
    for (int n = 0; n < FLOP_PADS; n++)
        if (!xon[n] && !hidat(n)) return n;
    return -1;
}

static int hidslot(const struct hid *p)
{
    for (int n = 0; n < FLOP_PADS; n++) {
        const struct hid *o = hidat(n);
        if (!xon[n] && (!o || o == p) && !(joyid >= 0 && joyslot == n)) return n;
    }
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
    for (n = 0; n < FLOP_PADS; n++) {           /* the DualSenses, by their reports */
        struct hid *p = &hids[n];
        if (!p->h) continue;
        if (!hidread(p)) {
            hidclose(p);
            continue;
        }
        if (p->slot < 0 || xon[p->slot] || (joyid >= 0 && joyslot == p->slot)) p->slot = -1, p->slot = hidslot(p);
        if (p->slot < 0) continue;
        ds5_pad(&p->ds, &in->pad[p->slot]);
        in->pads |= (uint8_t)(1u << p->slot);
    }
    if (joyid >= 0) {
        if (xon[joyslot] || hidat(joyslot)) joyslot = joyfree();
        if (joyslot >= 0 && joyread(&in->pad[joyslot]))
            in->pads |= (uint8_t)(1u << joyslot);
        else {
            if (joyslot >= 0) in->pad[joyslot] = (struct flop_pad){ 0 };
            joyid = -1;
        }
    }
    if (padwait-- > 0) return;
    padwait = FLOP_HZ - 1;                       /* once a second */
    if (hidlook) hidlook = 0, hidfind();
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
        for (int k = 0; k < FLOP_PADS; k++)
            got &= joykind != FLOP_KIND_DUALSENSE || !hids[k].h;   /* read here by its reports already */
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

/* What the core asks of slot n's pad (flop_feel): a DualSense's own
   reports, or an XInput pad's motors. */
static void pad_feel(int n, const struct flop_feel *f)
{
    struct hid *p = hidat(n);
    if (p) ds5_feel(&p->ds, f, hidsend, p), hap_feel((int)(p - hids));
    else pad_rumble(n, f->heavy | (uint32_t)f->light << 8);
}

/* Slot n still: its motors, a DualSense's triggers and waveform too, as
   the window goes from the front and as the game ends. */
static void pad_still(int n)
{
    struct hid *p = hidat(n);
    if (p) ds5_still(&p->ds, hidsend, p);
    else pad_rumble(n, 0);
}
