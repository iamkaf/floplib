/* wave.c: the Windows shell's DualSense haptics over USB
   (../../windows/hap.c) with no controller, against the machine's own sound
   cards and USB devices. A console program, built as the shell is (wave,
   beside this file), which gives hap.c what main.c and pad.c give it, and
   a DualSense on USB in slot 0 made of nothing but its session.

     wave [SECONDS]

   Three parts, a line each:

   1. Each waveOut device: its interface's path, and whether a USB device
      is above it (a sound card on its own has none).
   2. Each HID collection, as pad.c would have it if a DualSense on USB
      were there: hap.c's looks, five, and whether it opened anything:
      only a USB device's own sound card, as a DualSense's, or a headset's.
   3. A stand-in: the first waveOut device is given, as its interface's
      path, the path of the first HID collection under USB, so hap.c takes
      it for that controller's sound card. For SECONDS (3) at the game's
      ticks, ds5_feel and hap_feel as the shell calls them, with silence
      for the waveform, so nothing is heard wherever it plays; then hap_end.
      The device must open at 48 kHz in four channels, take a tick each
      tick (a few may be dropped as it starts, when all four buffers are
      still queued), and close.

   It exits 0 when part 3 opened, played and closed; 1 otherwise; 2 when
   there is no HID collection under USB, or no sound card, for part 3. */

#include "../../floplib.h"

#define API __declspec(dllimport)
typedef void *HANDLE;
typedef uint32_t UINT;
typedef struct __attribute__((packed)) { uint16_t tag, channels;
                 uint32_t rate, bytes_per_sec; uint16_t align, bits, extra; } WAVEFORMATEX;
typedef struct WAVEHDR { void *data; uint32_t len, recorded; uintptr_t user;
                 uint32_t flags, loops; struct WAVEHDR *next; uintptr_t res; } WAVEHDR;

API HANDLE   GetStdHandle(uint32_t);
API int      WriteFile(HANDLE, const void *, uint32_t, uint32_t *, void *);
API void     ExitProcess(UINT);
API void     Sleep(uint32_t);
API int      QueryPerformanceCounter(int64_t *);
API int      QueryPerformanceFrequency(int64_t *);
API HANDLE   LoadLibraryExA(const char *, HANDLE, uint32_t);
API void    *GetProcAddress(HANDLE, const char *);
API UINT     timeBeginPeriod(UINT);
API UINT     waveOutOpen(HANDLE *, UINT, const WAVEFORMATEX *, uintptr_t, uintptr_t, uint32_t);
API UINT     waveOutPrepareHeader(HANDLE, WAVEHDR *, UINT);
API UINT     waveOutReset(HANDLE);
API UINT     waveOutUnprepareHeader(HANDLE, WAVEHDR *, UINT);
API UINT     waveOutClose(HANDLE);
API UINT     waveOutWrite(HANDLE, WAVEHDR *, UINT);
API UINT     waveOutGetNumDevs(void);
API UINT     waveOutMessage(HANDLE, UINT, uintptr_t, uintptr_t);

static HANDLE out;
static void put(const char *s)
{
    uint32_t n = 0, w;
    while (s[n]) n++;
    WriteFile(out, s, n, &w, 0);
}
static void putw(const uint16_t *s)
{
    char b[300];
    int i = 0;
    for (; s[i] && i < 299; i++) b[i] = s[i] < 128 ? (char)s[i] : '?';
    b[i] = 0;
    put(b);
}
static void putn(uint32_t v)
{
    char b[12];
    int i = 11;
    b[i] = 0;
    do b[--i] = (char)('0' + v % 10); while (v /= 10);
    put(b + i);
}

/* hap.c's calls into winmm, through these: part 3's stand-in path for
   device 0, and each write and open counted. */
static const uint16_t *stand;
static uint32_t opens, writes, bytes, closes, fmtrate, fmtchannels;

static UINT msg(HANDLE dev, UINT m, uintptr_t a, uintptr_t b)
{
    if (stand && !dev && (m == 0x80d || m == 0x80c)) {
        uint32_t n = 0;
        while (stand[n]) n++;
        n = 2 * (n + 1);
        if (m == 0x80d) *(uint32_t *)a = n;
        else if (b < n) return 1;
        else __builtin_memcpy((void *)a, stand, n);
        return 0;
    }
    return waveOutMessage(dev, m, a, b);
}
static UINT wopen(HANDLE *wo, UINT dev, const WAVEFORMATEX *f, uintptr_t cb, uintptr_t inst, uint32_t flags)
{
    UINT r = waveOutOpen(wo, dev, f, cb, inst, flags);
    opens += !r, fmtrate = f->rate, fmtchannels = f->channels;
    return r;
}
static UINT wwrite(HANDLE wo, WAVEHDR *h, UINT size)
{
    UINT r = waveOutWrite(wo, h, size);
    if (!r) writes++, bytes += h->len;
    return r;
}
static UINT wclose(HANDLE wo)
{
    UINT r = waveOutClose(wo);
    closes += !r;
    return r;
}
#define waveOutMessage msg
#define waveOutOpen wopen
#define waveOutWrite wwrite
#define waveOutClose wclose

#define INQUEUE 0x10u          /* WHDR_INQUEUE */

#include "../../base/ds5.c"

static struct hid { struct ds5 ds; } hids[FLOP_PADS];   /* pad.c's: here only the session */

#include "../../windows/hap.c"

static void nothing(void *to, const uint8_t *r, uint32_t n) { (void)to, (void)r, (void)n; }

static uint32_t seconds(const char *cmd)
{
    const char *p = cmd;
    uint32_t s = 0;
    if (*p == '"') for (p++; *p && *p != '"'; p++) {}
    while (*p && *p != ' ') p++;
    while (*p == ' ') p++;
    while (*p >= '0' && *p <= '9') s = s * 10 + (uint32_t)(*p++ - '0');
    return s ? s : 3;
}

API const char *GetCommandLineA(void);

void start(void)
{
    static const uint32_t guid[4] = { 0x4d1e55b2, 0x11cff16f, 0x1100cb88, 0x30000011 };   /* GUID_DEVINTERFACE_HID */
    static uint64_t det[136];
    static uint16_t first[300], path[1024];
    HANDLE (*didevs)(const void *, const uint16_t *, HANDLE, uint32_t);
    int (*diiface)(HANDLE, void *, const void *, uint32_t, void *);
    int (*didetail)(HANDLE, void *, void *, uint32_t, uint32_t *, void *);
    int (*didone)(HANDLE);
    int bad = 0;
    out = GetStdHandle((uint32_t)-11);
    timeBeginPeriod(1);

    UINT n = waveOutGetNumDevs();
    put("waveOut devices: "), putn(n), put("\n");
    for (UINT i = 0; i < n; i++) {
        uint32_t size = 0;
        put("  "), putn(i), put(" ");
        if (waveOutMessage((HANDLE)(uintptr_t)i, 0x80d, (uintptr_t)&size, 0) || !size || size > sizeof path
            || waveOutMessage((HANDLE)(uintptr_t)i, 0x80c, (uintptr_t)path, size)) {
            put("no interface path\n");
            continue;
        }
        putw(path), put(haptop(path) ? ": under a USB device\n" : ": under no USB device\n");
    }

    HANDLE setup = LoadLibraryExA("setupapi.dll", 0, 0x800);
    didevs = (HANDLE (*)(const void *, const uint16_t *, HANDLE, uint32_t))GetProcAddress(setup, "SetupDiGetClassDevsW");
    diiface = (int (*)(HANDLE, void *, const void *, uint32_t, void *))GetProcAddress(setup, "SetupDiEnumDeviceInterfaces");
    didetail = (int (*)(HANDLE, void *, void *, uint32_t, uint32_t *, void *))GetProcAddress(setup,
                                                                                           "SetupDiGetDeviceInterfaceDetailW");
    didone = (int (*)(HANDLE))GetProcAddress(setup, "SetupDiDestroyDeviceInfoList");
    HANDLE set = didevs ? didevs(guid, 0, 0, 0x12) : (HANDLE)-1;
    uint32_t nhid = 0, nusb = 0;
    for (uint32_t i = 0; set != (HANDLE)-1; i++) {
        uint32_t data[8] = { 32 };
        uint16_t *p = (uint16_t *)((uint8_t *)det + 4);
        if (!diiface(set, 0, guid, i, data)) break;
        *(uint32_t *)det = 8;
        if (!didetail(set, data, det, sizeof det, 0, 0)) continue;
        nhid++;
        hap_begin(0, p);
        int under = haps[0].usb != 0;
        nusb += under;
        if (under && !first[0])
            for (int k = 0; k < 299 && (first[k] = p[k]); k++) {}
        for (int t = 0; t < HAP_TRIES; t++) {           /* its five looks, without the two seconds between */
            haps[0].wait = 0;
            hap_feel(0);
        }
        put("  HID "), putw(p), put(under ? ": under a USB device, " : ": under no USB device, ");
        put(haps[0].wo ? "a sound card opened\n" : "no sound card\n");
        hap_end(0);
    }
    if (set != (HANDLE)-1) didone(set);
    put("HID collections: "), putn(nhid), put(", under USB: "), putn(nusb), put(", sound cards opened: "), putn(opens),
        put("\n");

    if (!first[0] || !n) {
        put("no HID collection under USB, or no sound card: no stand-in\n");
        ExitProcess(2);
    }
    uint32_t ticks = seconds(GetCommandLineA()) * FLOP_HZ, fell = 0, dropped = 0, firstdrop = 0, lastdrop = 0;
    int64_t f, t0, t;
    stand = first, opens = 0;
    ds5_begin(&hids[0].ds, 0, 0, 0, 0, 0, 0);
    hap_begin(0, first);
    QueryPerformanceFrequency(&f), QueryPerformanceCounter(&t0);
    for (uint32_t k = 0; k < ticks; k++) {
        struct flop_feel fe = { 0 };
        int was = haps[0].wo != 0;
        uint32_t w0 = writes;
        ds5_feel(&hids[0].ds, &fe, nothing, 0);
        hap_feel(0);
        if (was && haps[0].wo && writes == w0) {                  /* all four queued: this tick's dropped */
            if (!dropped++) firstdrop = k;
            lastdrop = k;
        }
        fell += was && !haps[0].wo;
        int64_t due = t0 + f * (int64_t)(k + 1) / FLOP_HZ;
        while (QueryPerformanceCounter(&t), t < due) Sleep(1);
    }
    int ext = hids[0].ds.s.external, on = haps[0].wo != 0;
    hap_end(0);
    put("stand-in for "), putn(ticks / FLOP_HZ), put(" s: opened "), putn(opens), put(" at "), putn(fmtrate),
        put(" Hz in "), putn(fmtchannels), put(" channels, external "), putn((uint32_t)ext), put(", "), putn(writes),
        put(" buffers of "), putn(bytes / DS5P_USB_FRAME), put(" frames, dropped "), putn(dropped),
        put(" ticks (the first at "), putn(firstdrop), put(", the last at "), putn(lastdrop), put("), fell back "), putn(fell), put(", closed "),
        putn(closes), put("\n");
    bad |= opens != 1 || !on || !ext || fell || closes != 1 || fmtrate != DS5P_USB_RATE
           || fmtchannels != DS5P_USB_CHANNELS || dropped > 5;
    ExitProcess(bad ? 1 : 0);
}
