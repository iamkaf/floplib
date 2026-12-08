/* hap.c: a DualSense's haptics over USB, for the Windows shell, through
   winmm as the game's own sound goes. Over USB the controller is a sound
   card too, its four channels the speaker's two and the actuators' two
   (../ds5/ds5p.h). Included by main.c after pad.c, where the game plays a
   waveform (GAME_HAPTICS); pad.c calls hap_begin as it opens a DualSense
   on USB, hap_feel after each of its ds5_feel, and hap_end as it lets one
   go.

   Found by the controller it belongs to: the waveOut device whose driver's
   interface (DRV_QUERYDEVICEINTERFACE, a path naming its device node, as a
   HID path does) is under the same USB device as the controller's HID
   collection. Each node is walked up by cfgmgr32.dll, loaded from System32
   at the first, to the first that is a USB device and not one of its
   interfaces (no "&MI_"): for the HID collection two steps, for the sound
   card's audio function one. A sound card on its own, with no USB device
   above it, matches nothing.

   Opened as Windows has it, 48 kHz, four channels of 16 bits, front left
   and right then back left and right (0x33), with four buffers of a tick
   each, as the game's own sound. Each tick the core's waveform, or
   silence, goes there, upsampled by ds5_feel: into a free buffer, or
   nowhere when all four are queued; with none queued, two ticks of
   silence go first, as the game's own sound does, so the gap closes and
   the delay stays put. Until it is open,
   and where there is no such device or it will not open or write, the
   waveform plays as rumble (ds5.c); a controller's device is looked for
   five times, two seconds apart, then not until it comes again. The
   opening is on the game's thread, a few milliseconds once each time a
   controller comes. */

#if DS5_RATE

#define HAP_BUFS  4
#define HAP_TRIES 5
#define HAP_TICK  (DS5P_USB_RATE / FLOP_HZ)        /* frames a tick */

static struct hap {
    HANDLE wo;                                     /* open; 0 none */
    uint32_t usb;                                  /* the controller's USB device's node, or 0 */
    int tries, wait;                               /* looks so far; ticks to the next */
    WAVEHDR h[HAP_BUFS];
    int16_t b[HAP_BUFS][DS5_USB_MOST * DS5P_USB_CHANNELS];
} haps[FLOP_PADS];

static uint32_t (*cmlocate)(uint32_t *, const uint16_t *, uint32_t);   /* CM_Locate_DevNodeW */
static uint32_t (*cmparent)(uint32_t *, uint32_t, uint32_t);          /* CM_Get_Parent */
static uint32_t (*cmid)(uint32_t, uint16_t *, uint32_t, uint32_t);     /* CM_Get_Device_IDW */
static int cmtried;

/* The USB device above the node a device path names ("\\?\" then the
   node's id with '#' for '\', then "#{" and its interface's class): its
   node, or 0. */
static uint32_t haptop(const uint16_t *path)
{
    uint16_t id[256];
    uint32_t dn, i, k = 0;
    if (!cmtried) {
        HANDLE m = LoadLibraryExA("cfgmgr32.dll", 0, 0x800);   /* LOAD_LIBRARY_SEARCH_SYSTEM32 */
        cmtried = 1;
        if (m) {
            cmlocate = (uint32_t (*)(uint32_t *, const uint16_t *, uint32_t))GetProcAddress(m, "CM_Locate_DevNodeW");
            cmparent = (uint32_t (*)(uint32_t *, uint32_t, uint32_t))GetProcAddress(m, "CM_Get_Parent");
            cmid = (uint32_t (*)(uint32_t, uint16_t *, uint32_t, uint32_t))GetProcAddress(m, "CM_Get_Device_IDW");
        }
    }
    if (!cmlocate || !cmparent || !cmid) return 0;
    for (i = 4; path[i] && !(path[i] == '#' && path[i + 1] == '{'); i++) {
        if (k == 255) return 0;
        id[k++] = path[i] == '#' ? '\\' : path[i];
    }
    id[k] = 0;
    if (cmlocate(&dn, id, 0)) return 0;
    for (int up = 0; up < 8; up++) {
        if (cmid(dn, id, 256, 0)) return 0;
        int usb = id[0] == 'U' && id[1] == 'S' && id[2] == 'B' && id[3] == '\\', mi = 0;
        for (k = 0; id[k]; k++)
            mi |= id[k] == '&' && id[k + 1] == 'M' && id[k + 2] == 'I' && id[k + 3] == '_';
        if (usb && !mi) return dn;
        if (cmparent(&dn, dn, 0)) return 0;
    }
    return 0;
}

/* The DualSense in hids[k], on USB, just opened, by its HID path. */
static void hap_begin(int k, const uint16_t *path)
{
    haps[k].usb = haptop(path);
    haps[k].tries = haps[k].wait = 0;
}

static void hapclose(struct hap *h)
{
    waveOutReset(h->wo);
    for (int i = 0; i < HAP_BUFS; i++) waveOutUnprepareHeader(h->wo, &h->h[i], sizeof h->h[i]);
    waveOutClose(h->wo);
    h->wo = 0;
}

/* hids[k] let go: its sound card closed. */
static void hap_end(int k)
{
    if (haps[k].wo) hapclose(&haps[k]);
    haps[k].usb = 0;
}

/* The waveOut device of the controller in hids[k], opened: 0 if none. */
static int hapopen(int k)
{
    static const struct { uint16_t tag, channels; uint32_t rate, bytes; uint16_t align, bits, extra, valid;
                          uint32_t mask; uint8_t sub[16]; } fmt = {   /* WAVEFORMATEXTENSIBLE */
        0xfffe, DS5P_USB_CHANNELS, DS5P_USB_RATE, DS5P_USB_RATE * DS5P_USB_FRAME, DS5P_USB_FRAME, 16, 22, 16, 0x33,
        { 1, 0, 0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 },   /* KSDATAFORMAT_SUBTYPE_PCM */
    };
    static uint16_t path[1024];
    struct hap *h = &haps[k];
    UINT n = waveOutGetNumDevs(), i;
    for (i = 0; i < n; i++) {
        uint32_t size = 0;
        if (waveOutMessage((HANDLE)(uintptr_t)i, 0x80d, (uintptr_t)&size, 0) || !size || size > sizeof path
            || waveOutMessage((HANDLE)(uintptr_t)i, 0x80c, (uintptr_t)path, size))   /* DRV_QUERYDEVICEINTERFACE(SIZE) */
            continue;
        if (haptop(path) == h->usb) break;
    }
    if (i == n || waveOutOpen(&h->wo, i, (const WAVEFORMATEX *)&fmt, 0, 0, 0)) {
        h->wo = 0;
        return 0;
    }
    for (int b = 0; b < HAP_BUFS; b++) h->h[b] = (WAVEHDR){ h->b[b], sizeof h->b[b], 0, 0, 0, 0, 0, 0 };
    for (int b = 0; b < HAP_BUFS; b++) {
        if (waveOutPrepareHeader(h->wo, &h->h[b], sizeof h->h[b])) {
            hapclose(h);                           /* unpreparing one never prepared is refused, harmlessly */
            return 0;
        }
    }
    return 1;
}

/* One tick, or a tick of silence, into buffer b. */
static int hapwrite(struct hap *h, int b, const int16_t *s, uint32_t n)
{
    if (s) __builtin_memcpy(h->b[b], s, n * DS5P_USB_FRAME);
    else __builtin_memset(h->b[b], 0, n * DS5P_USB_FRAME);
    h->h[b].len = n * DS5P_USB_FRAME;
    return !waveOutWrite(h->wo, &h->h[b], sizeof h->h[b]);
}

/* The DualSense in hids[k], on USB, after its ds5_feel: its haptics there. */
static void hap_feel(int k)
{
    struct hap *h = &haps[k];
    struct ds5 *d = &hids[k].ds;
    int free[HAP_BUFS], nfree = 0;
    if (!h->wo) {
        if (!h->usb || h->tries >= HAP_TRIES || h->wait-- > 0) return;
        h->tries++, h->wait = 2 * FLOP_HZ;
        if (!hapopen(k)) return;
        ds5_usb(d, DS5P_USB_RATE);
        return;                                    /* its waveform comes from the next ds5_feel */
    }
    for (int b = 0; b < HAP_BUFS; b++)
        if (!(h->h[b].flags & INQUEUE)) free[nfree++] = b;
    if (nfree == HAP_BUFS && (!hapwrite(h, free[3], 0, HAP_TICK) || !hapwrite(h, free[2], 0, HAP_TICK)))
        nfree = -1;                                /* ran dry */
    if (nfree > 0 && d->nusb && !hapwrite(h, free[0], d->usb, d->nusb)) nfree = -1;
    if (nfree < 0) {                               /* refused: gone, or will not play */
        hapclose(h);
        ds5_usb(d, 0);
    }
}

#endif
