/* main.c: the Windows shell. No C runtime: the entry point is start(), and
   every Win32 type and call it uses is declared below, because the build runs
   on Linux with no Windows SDK. Only kernel32, user32, gdi32 and winmm, and
   xinput1_4, hid, setupapi and cfgmgr32 loaded at run time for a gamepad
   (pad.c, hap.c).

   The screen: the window opens on the monitor the pointer is on, as a
   borderless window over all of it, or framed at the size the settings ask
   for (floplib.h's flop_want), centred on its work area; Alt+Enter and F11
   switch. The picture fills the window as far as its shape lets it,
   centred on the class's black: at a whole scale, stretched straight;
   between two, first to the whole scale above, pixel for pixel, into a
   bitmap of that size, then down to the window's by GDI's halftone, which
   averages, so that each picture pixel stays a sharp square and only the
   seams between them are blended.

   The mouse: where the core turns the view by it, the pointer is clipped to
   the window and hidden, and raw input gives its motion: fullscreen at
   once; in a window after a click in it, or when the core's pointer gives
   way to the view with the pointer over the window. Where the core wants
   its own pointer, the clip goes, the system's over the window takes the
   core's arrow (flop_pointer) at the picture's scale, so that it moves as
   fast as the desktop's and the core, told (FLOP_MOUSE_SHOWN), draws none;
   and where it is goes to the core. Not active, or minimized: the clip
   goes and the game waits, no tick and no sound, until it is back.

   The keyboard: each key by its place, its scancode, as floplib.h's HID
   usage (../base/keys.h); what it types by the layout, as Windows-1252. */

/* The game's manifest.h comes first, by the build's -include: its names,
   its data's and its save's, and its picture's and sound's sizes. */
#include "../floplib.h"
#include "../base/keys.h"
#include "../base/gain.h"
#include "../base/pointer.h"
#if FLOP_TIMED
#include "../base/clock.h"
#endif

#define API __declspec(dllimport)
typedef void *HANDLE;
typedef uint32_t UINT;
typedef uintptr_t WPARAM;
typedef intptr_t LPARAM, LRESULT;
typedef LRESULT (*WNDPROC)(HANDLE, UINT, WPARAM, LPARAM);

typedef struct { int32_t x, y; } POINT;
typedef struct { int32_t left, top, right, bottom; } RECT;
typedef struct { uint32_t size; RECT monitor, work; uint32_t flags; } MONITORINFO;
typedef struct { HANDLE dc; int erase; RECT r; int restore, update; uint8_t rgb[32]; } PAINTSTRUCT;
typedef struct { HANDLE hwnd; UINT message; WPARAM wParam; LPARAM lParam;
                 uint32_t time; POINT pt; uint32_t priv; } MSG;
typedef struct { UINT style; WNDPROC proc; int32_t cls, wnd; HANDLE inst, icon,
                 cursor, brush; const char *menu, *name; } WNDCLASSA;
typedef struct { uint32_t size; int32_t w, h; uint16_t planes, bits;
                 uint32_t comp, image; int32_t xppm, yppm;
                 uint32_t used, important; } BITMAPINFOHEADER;
typedef struct __attribute__((packed)) { uint16_t tag, channels;
                 uint32_t rate, bytes_per_sec; uint16_t align, bits, extra; } WAVEFORMATEX;
typedef struct WAVEHDR { void *data; uint32_t len, recorded; uintptr_t user;
                 uint32_t flags, loops; struct WAVEHDR *next; uintptr_t res; } WAVEHDR;
typedef struct { uint16_t page, usage; uint32_t flags; HANDLE target; } RAWINPUTDEVICE;
typedef struct { int icon; uint32_t x, y; HANDLE mask, color; } ICONINFO;
typedef struct { uint32_t type, size; HANDLE device; WPARAM wparam;  /* header */
                 uint16_t flags; uint16_t pad; uint32_t buttons, raw;
                 int32_t dx, dy; uint32_t extra; } RAWMOUSEINPUT;

API int      FlushInstructionCache(HANDLE, const void *, uintptr_t);
API int      CloseHandle(HANDLE);
API HANDLE   CreateFileW(const uint16_t *, uint32_t, uint32_t, void *, uint32_t, uint32_t, HANDLE);
API HANDLE   CreateThread(void *, uintptr_t, uint32_t (*)(void *), void *, uint32_t, uint32_t *);
#if FLOP_SIZED
API HANDLE   CreateSemaphoreW(void *, int32_t, int32_t, const uint16_t *);
API int      ReleaseSemaphore(HANDLE, int32_t, int32_t *);
API HANDLE   CreateEventW(void *, int, int, const uint16_t *);
API int      SetEvent(HANDLE);
API uint32_t WaitForSingleObject(HANDLE, uint32_t);
API int      GetProcessAffinityMask(HANDLE, uintptr_t *, uintptr_t *);
#endif
API int      TerminateProcess(HANDLE, UINT);
API uint32_t GetModuleFileNameW(HANDLE, uint16_t *, uint32_t);
API int      ReadFile(HANDLE, void *, uint32_t, uint32_t *, void *);
API int      WriteFile(HANDLE, const void *, uint32_t, uint32_t *, void *);
API int      FlushFileBuffers(HANDLE);
API uint32_t SetFilePointer(HANDLE, int32_t, int32_t *, uint32_t);
API int      SetEndOfFile(HANDLE);
API uint32_t GetLastError(void);
API int      CreateDirectoryW(const uint16_t *, void *);
API uint32_t GetEnvironmentVariableW(const uint16_t *, uint16_t *, uint32_t);
API void     Sleep(uint32_t);
API uint32_t GetFileSize(HANDLE, uint32_t *);
API void    *VirtualAlloc(void *, uintptr_t, uint32_t, uint32_t);
API int      VirtualProtect(void *, uintptr_t, uint32_t, uint32_t *);
API int      MessageBoxA(HANDLE, const char *, const char *, uint32_t);
API int      SetDefaultDllDirectories(uint32_t);
API int      QueryPerformanceCounter(int64_t *);
API int      QueryPerformanceFrequency(int64_t *);
API int      AdjustWindowRect(RECT *, uint32_t, int);
API HANDLE   BeginPaint(HANDLE, PAINTSTRUCT *);
API int      ClipCursor(const RECT *);
API HANDLE   CreateIcon(HANDLE, int, int, uint8_t, uint8_t, const void *, const void *);
API HANDLE   CreateIconIndirect(const ICONINFO *);
API int      DestroyCursor(HANDLE);
API HANDLE   CreateBitmap(int, int, UINT, UINT, const void *);
API HANDLE   CreateCompatibleBitmap(HANDLE, int, int);
API HANDLE   CreateCompatibleDC(HANDLE);
API HANDLE   SelectObject(HANDLE, HANDLE);
API int      SetBrushOrgEx(HANDLE, int, int, POINT *);
API int      SetStretchBltMode(HANDLE, int);
API int      StretchBlt(HANDLE, int, int, int, int, HANDLE, int, int, int, int, uint32_t);
API int      DeleteObject(HANDLE);
API int      EndPaint(HANDLE, const PAINTSTRUCT *);
API int      SetCursorPos(int, int);
API int      GetSystemMetrics(int);
API int      GetCursorPos(POINT *);
API int      GetMonitorInfoA(HANDLE, MONITORINFO *);
API HANDLE   GetStockObject(int);
API HANDLE   MonitorFromWindow(HANDLE, uint32_t);
API HANDLE   MonitorFromPoint(POINT, uint32_t);
API LRESULT  SendMessageA(HANDLE, UINT, WPARAM, LPARAM);
API int32_t  SetWindowLongA(HANDLE, int, int32_t);
API int      SetWindowPos(HANDLE, HANDLE, int, int, int, int, UINT);
API HANDLE   CreateWindowExA(uint32_t, const char *, const char *, uint32_t, int, int,
                             int, int, HANDLE, HANDLE, HANDLE, void *);
API LRESULT  DefWindowProcA(HANDLE, UINT, WPARAM, LPARAM);
API LRESULT  DispatchMessageA(const MSG *);
#if FLOP_SIZED
API int      InvalidateRect(HANDLE, const RECT *, int);
#endif
API int      GetClientRect(HANDLE, RECT *);
API HANDLE   GetDC(HANDLE);
API UINT     GetRawInputData(HANDLE, UINT, void *, UINT *, UINT);
API HANDLE   LoadCursorA(HANDLE, uintptr_t);
API int      MapWindowPoints(HANDLE, HANDLE, POINT *, UINT);
API uint32_t MsgWaitForMultipleObjects(uint32_t, const HANDLE *, int, uint32_t, uint32_t);
API int      PeekMessageA(MSG *, HANDLE, UINT, UINT, UINT);
API int      TranslateMessage(const MSG *);
API uint16_t RegisterClassA(const WNDCLASSA *);
API int      RegisterRawInputDevices(const RAWINPUTDEVICE *, UINT, UINT);
API HANDLE   SetCapture(HANDLE);
API int      ReleaseCapture(void);
API HANDLE   SetCursor(HANDLE);
API int      SetProcessDPIAware(void);
API int      StretchDIBits(HANDLE, int, int, int, int, int, int, int, int,
                           const void *, const void *, UINT, uint32_t);
API UINT     timeBeginPeriod(UINT);
API UINT     waveOutOpen(HANDLE *, UINT, const WAVEFORMATEX *, uintptr_t, uintptr_t, uint32_t);
API UINT     waveOutPrepareHeader(HANDLE, WAVEHDR *, UINT);
API UINT     waveOutReset(HANDLE);
API UINT     waveOutUnprepareHeader(HANDLE, WAVEHDR *, UINT);
API UINT     waveOutClose(HANDLE);
API UINT     waveOutWrite(HANDLE, WAVEHDR *, UINT);
API UINT     waveOutGetNumDevs(void);
API UINT     waveOutMessage(HANDLE, UINT, uintptr_t, uintptr_t);
#if FLOP_TIMED
typedef struct { UINT type; uint32_t u[2]; } MMTIME;
API UINT     waveOutGetPosition(HANDLE, MMTIME *, UINT);
#endif

#include "pad.c"               /* the gamepads, by XInput, winmm and HID */

extern char __ImageBase;       /* the HINSTANCE, from the linker */

#define STYLE  0x10CA0000u     /* visible, caption, system menu, minimize box */
#define BARE   0x90000000u     /* fullscreen: visible, a popup with no frame */
#define NBUF   4               /* sound buffers of one tick each */
#define INQUEUE 0x10u          /* WHDR_INQUEUE */
#include "hap.c"               /* a DualSense's haptics over USB, by winmm */

static uint32_t pixels[FLOP_MAX_W * FLOP_MAX_H];
#define TICK   (FLOP_SAMPLES * FLOP_CHANNELS)   /* samples a tick */
static int16_t  sound[(NBUF + 1) * TICK];   /* buffers; the last is for dropped ticks */
static WAVEHDR  hdr[NBUF];
static struct flop_input in;
static uint8_t  keys[32];      /* bit k: the key of usage k is down */
static uint8_t  tapped[32];    /* the same, pressed since the last tick: a tap
                                  inside one drain still reaches the core */
static uint32_t button, btapped; /* mouse buttons down; pressed since the last tick */
#if FLOP_TIMED
/* The song clock (../base/clock.h), for a timed game (GAME_TIME): on
   QueryPerformanceCounter's clock, in ns from qbase. Each press is
   stamped as its message is handled, which is within a millisecond of
   it, as the loop waits for the tick in MsgWaitForMultipleObjects: never
   by the message's own time, GetTickCount's, which moves in 15.6 ms
   steps. The device's place is waveOutGetPosition's, smooth, but short
   of the system's mixer and the device (FLOP_KNOWN_QUEUE). */
static struct flop_clock ck;
static int64_t qbase;
static double qns;               /* ns a count */
static uint64_t made, sent;      /* the core's frames made (the next tick's first); frames queued to the device, silence too */
static uint32_t heardpos;        /* waveOutGetPosition's last, to unwrap it */
static uint64_t played;          /* frames the device has played, unwrapped */
static int core_sound;           /* the tick's buffer holds the core's sound */
static const struct flop_time *ft;   /* the next tick's, from prepare */
static int64_t clock_ns(void)
{
    int64_t q;
    QueryPerformanceCounter(&q);
    return (int64_t)((double)(q - qbase) * qns);
}
#define STAMP(kind, code, down) (ck.rate ? fc_stamp(&ck, kind, (int)(code), down, clock_ns()) : (void)0)
#else
#define STAMP(kind, code, down) ((void)0)
#endif
static int      captured;
static HANDLE   win, dc;      /* the window and its device context */
static int      scale = 1;     /* the whole scale, 1 to 8, at or above the picture's in the window */
#if FLOP_SIZED
static int      pw = FLOP_W, ph = FLOP_H;   /* the last picture's size */
static int      cw = FLOP_W, ch = FLOP_H;   /* the window's inside: a sized game's picture is the
                                               size of the last drawn, pw by ph, stretched to it */
#else
static int      ox, oy;        /* where the picture starts in the window */
static int      pw = FLOP_W, ph = FLOP_H, two;   /* its size there; 1 between whole scales */
#endif
static int      front = 1, mini; /* active, and minimized: the game runs while front and not mini */
static int      arm;           /* a click in the window asks for the mouse */
static int      wheel;         /* the wheel turned and not yet told, in 120ths of a notch, above 0 away */
static uint32_t want;          /* flop_want after the last tick */
static MONITORINFO mon = { sizeof mon, { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, 0 };
static HANDLE   device;        /* the sound device, once opensound has it ready */
static uint16_t path[32768];   /* the longest path Windows has */

/* The variable name's value, into out (cap characters): its length, or 0. */
static uint32_t envw(const char *name, uint16_t *out, uint32_t cap)
{
    uint16_t w[64];
    uint32_t i = 0, n;
    while (name[i] && i < 63) w[i] = (uint8_t)name[i], i++;
    w[i] = 0;
    n = GetEnvironmentVariableW(w, out, cap);
    return n < cap ? n : 0;
}

#ifndef FLOP_IMAGE
/* The core linked in, compiled by clang for Windows: clang's probe of a
   frame over a page, which no C library gives here, and what its floating
   point asks the C library for. */
__asm__(".text\n.globl __chkstk\n__chkstk:\n"
        "push %rcx\npush %rax\ncmp $0x1000, %rax\nlea 24(%rsp), %rcx\njb 1f\n"
        "2:\nsub $0x1000, %rcx\ntest %rcx, (%rcx)\nsub $0x1000, %rax\ncmp $0x1000, %rax\nja 2b\n"
        "1:\nsub %rax, %rcx\ntest %rcx, (%rcx)\npop %rax\npop %rcx\nret\n");
#endif
#if !defined FLOP_IMAGE || FLOP_TIMED
int _fltused;                  /* and the song clock's (../base/clock.h) */
#endif

#ifdef FLOP_DEV
/* The dev build: the core and the game's dev tools linked in, and what the
   tools ask of a shell (floplib.h). It never ships. */
API uint32_t GetCurrentProcessId(void);
API void     GetSystemTimeAsFileTime(uint64_t *);
API int      VirtualFree(void *, uintptr_t, uint32_t);

static int started;            /* flop_dev_begin has been called */
/* GAME_ENV "_UNSEEN" set: a run nobody sits at, on a desktop of its own,
   on a machine a person is using: no sound device, no gamepad, and the
   system's pointer never clipped or moved, so nothing of it reaches the
   person's speakers, pad or mouse. */
static int unseen;
#define pad_poll(in) (unseen ? (void)((in)->pads = 0) : pad_poll(in))
#define pad_feel(n, f) (unseen ? (void)0 : pad_feel(n, f))
#define pad_still(n) (unseen ? (void)0 : pad_still(n))
static const uint8_t *devdata; /* the data file as the core has it */
static uint32_t devndata;

/* UTF-16 to UTF-8, in out (cap bytes), nul-terminated; out. */
static char *utf8(const uint16_t *w, uint32_t n, char *out, uint32_t cap)
{
    uint32_t o = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t c = w[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && w[i + 1] >= 0xDC00 && w[i + 1] < 0xE000)
            c = 0x10000 + ((c - 0xD800) << 10) + (w[++i] - 0xDC00);
        uint32_t len = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (o + len >= cap) break;
        if (len == 1) out[o++] = (char)c;
        else {
            out[o++] = (char)((0xF00u >> len & 0xF0) | c >> 6 * (len - 1));
            while (--len) out[o++] = (char)(0x80 | (c >> 6 * (len - 1) & 0x3F));
        }
    }
    out[o] = 0;
    return out;
}

/* UTF-8 to UTF-16, in out (cap characters), nul-terminated, '/' as '\':
   its length, or -1 when it does not fit. */
static int utf16(const char *s, uint16_t *out, uint32_t cap)
{
    uint32_t o = 0;
    while (*s) {
        uint32_t c = (uint8_t)*s++, k = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        c &= 0x3Fu >> k;
        while (k-- && (*s & 0xC0) == 0x80) c = c << 6 | (*s++ & 0x3F);
        if (o + 2 >= cap) return -1;
        if (c >= 0x10000) out[o++] = (uint16_t)(0xD800 + ((c - 0x10000) >> 10)), c = 0xDC00 + (c & 0x3FF);
        out[o++] = c == '/' ? '\\' : (uint16_t)c;
    }
    out[o] = 0;
    return (int)o;
}

static char envs[16][4096];    /* each variable asked for, as UTF-8, kept for its caller */
static uint32_t nenv;

const char *flop_dev_env(const char *name)
{
    static uint16_t w[4096];
    uint32_t n = envw(name, w, 4096);
    if (!n) return 0;
    return utf8(w, n, envs[nenv++ % 16], sizeof envs[0]);
}

const char *flop_dev_exe(void)
{
    static uint16_t w[32768];
    static char d[3 * 32768];
    uint32_t k = GetModuleFileNameW(0, w, 32768);
    if (!k || k >= 32768) k = 0;
    while (k && w[k - 1] != '\\') k--;
    utf8(w, k, d, sizeof d);
    for (char *c = d; *c; c++)
        if (*c == '\\') *c = '/';
    return d;
}

static uint16_t devpath[32768 + 512];

uint32_t flop_dev_read(const char *name, void *p, uint32_t cap)
{
    HANDLE f;
    uint32_t n = 0, k;
    if (utf16(name, devpath, 32768) < 0) return 0;
    f = CreateFileW(devpath, 0x80000000, 1, 0, 3, 0, 0);   /* GENERIC_READ, OPEN_EXISTING */
    if (f == (HANDLE)-1) return 0;
    while (n < cap && ReadFile(f, (uint8_t *)p + n, cap - n, &k, 0) && k) n += k;
    CloseHandle(f);
    return n;
}

/* n bytes to name, making the directories on the way. */
int flop_dev_write(const char *name, const void *p, uint32_t n, int append)
{
    uint32_t k;
    if (utf16(name, devpath, sizeof devpath / sizeof devpath[0]) < 0) return -1;
    for (uint16_t *c = devpath + 1; *c; c++)
        if (*c == '\\') {
            *c = 0;
            CreateDirectoryW(devpath, 0);           /* it may be there already */
            *c = '\\';
        }
    /* FILE_APPEND_DATA, OPEN_ALWAYS; or GENERIC_WRITE, CREATE_ALWAYS */
    HANDLE h = CreateFileW(devpath, append ? 4 : 0x40000000, 1, 0, append ? 4 : 2, 0, 0);
    if (h == (HANDLE)-1) return -1;
    while (n > 0 && WriteFile(h, p, n, &k, 0) && k) p = (const uint8_t *)p + k, n -= k;
    CloseHandle(h);
    return n ? -1 : 0;
}

uint64_t flop_dev_wall(void)
{
    uint64_t ft;
    GetSystemTimeAsFileTime(&ft);
    return (ft - 116444736000000000ull) / 10000000;
}

uint32_t flop_dev_pid(void) { return GetCurrentProcessId(); }
const void *flop_dev_data(uint32_t *size) { *size = devndata; return devdata; }

/* The data file read again, as at the start. */
void flop_dev_reload(void)
{
    HANDLE f = CreateFileW(path, 0x80000000, 1, 0, 3, 0x08000000, 0);
    uint32_t size = f != (HANDLE)-1 ? GetFileSize(f, 0) : 0, got = 0, k;
    uint8_t *p = size && size < 0x80000000u ? VirtualAlloc(0, size, 0x3000, 4) : 0;
    while (p && got < size && ReadFile(f, p + got, size - got, &k, 0) && k) got += k;
    if (f != (HANDLE)-1) CloseHandle(f);
    if (p && got != size) VirtualFree(p, 0, 0x8000), p = 0;          /* MEM_RELEASE */
    if (devdata) VirtualFree((void *)devdata, 0, 0x8000);
    devdata = p;
    devndata = p ? size : 0;
    flop_load(devdata, devndata);
}
#endif

/* The core's arrow as the system's pointer (flop_pointer), at the picture's
   scale: a colour cursor with its alpha, its point the hot spot. Made
   again when the arrow or the scale changes; 0 if it could not be. */
static HANDLE   arrow;
static struct pointer mouse;                            /* a pad's: the pointer is hidden (../base/pointer.h) */
static uint32_t arrowkey, arrowpx[FLOP_POINTER_W * 8 * FLOP_POINTER_H * 8];
static uint8_t  arrowmask[(FLOP_POINTER_W * 8 + 15) / 16 * 2 * FLOP_POINTER_H * 8];

static HANDLE pointer(void)
{
    static uint32_t shape[FLOP_POINTER_W * FLOP_POINTER_H];
    uint32_t zoom = scale > 8 ? 8 : (uint32_t)scale;
    uint32_t key = flop_pointer(shape) * 9 + zoom, w = FLOP_POINTER_W * zoom, h = FLOP_POINTER_H * zoom, x, y;
    if (key == arrowkey)
        return arrow;
    arrowkey = key;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            arrowpx[y * w + x] = shape[y / zoom * FLOP_POINTER_W + x / zoom];
    ICONINFO ii = { 0, 0, 0, CreateBitmap((int)w, (int)h, 1, 1, arrowmask), CreateBitmap((int)w, (int)h, 1, 32, arrowpx) };
    HANDLE c = ii.mask && ii.color ? CreateIconIndirect(&ii) : 0;
    DeleteObject(ii.mask);
    DeleteObject(ii.color);
    if (c) {
        if (arrow)
            DestroyCursor(arrow);
        arrow = c;
    }
    return arrow;
}

/* Raw absolute devices report positions across the primary or virtual
   desktop. Without raw input, measure from the centre of the clip. */
static int raw, absolute_seen;
static HANDLE absolute_device;
static POINT anchor, absolute_at;

static void raw_motion(const RAWMOUSEINPUT *r)
{
    if (r->flags & 1) {                      /* MOUSE_MOVE_ABSOLUTE */
        int metric = r->flags & 2 ? 78 : 0;  /* virtual desktop or primary screen dimensions */
        POINT pt = { (int)((int64_t)r->dx * GetSystemMetrics(metric) / 65536),
                     (int)((int64_t)r->dy * GetSystemMetrics(metric + 1) / 65536) };
        if (absolute_seen && absolute_device == r->device) {
            in.dx += pt.x - absolute_at.x;
            in.dy += pt.y - absolute_at.y;
        }
        absolute_device = r->device;
        absolute_at = pt;
        absolute_seen = 1;
        return;
    }
    absolute_seen = 0;
    in.dx += r->dx;
    in.dy += r->dy;
}

/* Keep receiving button releases outside the window through the last
   button up. This is separate from clipping the pointer to turn a view. */
static void drop_buttons(void)
{
    if (button) {
        button = 0;
        ReleaseCapture();
    }
}

static void mouse_button(HANDLE h, uint32_t b, int down)
{
    if (down) {
        if (captured || want & FLOP_WANT_POINTER) {
            if (!button) SetCapture(h);
            button |= b, btapped |= b;
            STAMP(FLOP_STAMP_MOUSE, b, 1);
        } else if (b == FLOP_MOUSE_LEFT)
            arm = 1;
    } else if (button & b) {
        STAMP(FLOP_STAMP_MOUSE, b, 0);
        button &= ~b;
        if (!button) ReleaseCapture();
    }
}

static void capture(int on)
{
    RECT r;
    if (on == captured)
        return;
#ifdef FLOP_DEV
    if (unseen)
        return;
#endif
    absolute_seen = 0;
    drop_buttons();
    arm = 0;
    if (on) {
        if (!GetClientRect(win, &r)) return;
        MapWindowPoints(win, 0, (POINT *)&r, 2);
        if (!raw) {
            anchor.x = r.left + (r.right - r.left) / 2;
            anchor.y = r.top + (r.bottom - r.top) / 2;
            if (!SetCursorPos(anchor.x, anchor.y)) return;
        }
        if (!ClipCursor(&r)) return;
        SetCursor(0);
    } else {
        ClipCursor(0);
    }
    captured = on;
}

static void quit(UINT code);
static void window_failed(void)
{
    MessageBoxA(0, GAME_NAME " could not show its window.", GAME_NAME, 0x10);
    quit(1);
}

/* Fullscreen, or a framed window of the size w asks for (flop_want),
   centred on the monitor's work area. */
static void screen(uint32_t w)
{
    int s = w >> 8 & 255;
    RECT r = { 0, 0, FLOP_W * s, FLOP_H * s }, *m = &mon.monitor;
    uint32_t style = w & 1 ? STYLE : BARE;

    capture(0);
    if (w & 1) {
        AdjustWindowRect(&r, STYLE, 0);
        m = &mon.work;
    } else
        r = mon.monitor;
    if (!SetWindowLongA(win, -16, (int32_t)style)) goto failed;       /* GWL_STYLE */
    if (SetWindowPos(win, 0, m->left + (m->right - m->left - (r.right - r.left)) / 2,
                 m->top + (m->bottom - m->top - (r.bottom - r.top)) / 2,
                 r.right - r.left, r.bottom - r.top, 0x0060)) return;   /* SWP_FRAMECHANGED | SWP_SHOWWINDOW */
failed:
    window_failed();
}

/* Sound: one buffer a tick, with two ticks of silence queued ahead of the
   first. With no device, or a buffer that will not prepare, run silent: an
   unprepared buffer would look free and starve the others. On its own
   thread, because opening the device loads a dozen DLLs and Windows looks
   for some of them in the program's directory whatever we ask: from a
   floppy that takes over a second. The game runs silent until the device
   is ready. */
static int opening;
static HANDLE retired;  /* owned by the sound thread while opening */

static int close_sound(HANDLE wo, int prepared)
{
    waveOutReset(wo);
    while (prepared)
        waveOutUnprepareHeader(wo, &hdr[--prepared], sizeof hdr[0]);
    UINT r = waveOutClose(wo);
    return !r || r == 5;  /* MMSYSERR_INVALHANDLE: the old device is gone */
}

static uint32_t opensound(void *unused)
{
    static const WAVEFORMATEX wf = { 1, FLOP_CHANNELS, FLOP_RATE, FLOP_RATE * 2 * FLOP_CHANNELS, 2 * FLOP_CHANNELS, 16, 0 };
    HANDLE wo;
    int i;
    (void)unused;
    if (retired) {
        if (!close_sound(retired, NBUF)) goto finished;
        retired = 0;
    }
    if (waveOutOpen(&wo, (UINT)-1, &wf, 0, 0, 0)) goto finished;
    for (i = 0; i < NBUF; i++) {
        hdr[i].flags = 0;
        hdr[i].data = sound + i * TICK;
        hdr[i].len = TICK * 2;
        if (waveOutPrepareHeader(wo, &hdr[i], sizeof hdr[i])) {
            if (!close_sound(wo, i)) retired = wo;
            goto finished;
        }
    }
    __atomic_store_n(&device, wo, __ATOMIC_RELEASE);
finished:
    __atomic_store_n(&opening, 0, __ATOMIC_RELEASE);
    return 0;
}

/* Quitting ends the process without the DLL detach step that ExitProcess
   runs: the sound thread may still be inside waveOutOpen holding a loader
   lock that some DLL's detach code needs, and the process would hang. The
   save is forced to storage first (keep), and Windows frees the rest.
   Terminating ourselves does not return. */
static int savefailed;
static void keep(int quitting);

static void quit(UINT code)
{
    keep(1);                                        /* the last save, at rest */
    for (int n = 0; n < FLOP_PADS; n++)
        pad_still(n);                               /* XInput and a DualSense would keep them rumbling */
    if (savefailed) {
        MessageBoxA(0, GAME_NAME " could not save your progress.", GAME_NAME, 0x10);
        code = 1;
    }
#ifdef FLOP_DEV
    if (started) started = 0, flop_dev_end();         /* what the tools keep, written out */
#endif
    TerminateProcess((HANDLE)-1, code);             /* GetCurrentProcess() */
}

#ifdef FLOP_IMAGE
/* The core's image (../base/image.c, in the core's place): its memory,
   its code made read and execute only; and, here or not, the end when the
   data file has no core to give, or is not where it should be. */
void *flop_core_alloc(uint32_t n)
{
    return VirtualAlloc(0, n, 0x3000, 4);           /* MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE */
}

int flop_core_protect(void *p, uint32_t n)
{
    uint32_t was;
    return !VirtualProtect(p, n, 0x20, &was) || !FlushInstructionCache((HANDLE)-1, p, n);       /* PAGE_EXECUTE_READ */
}
#endif

__attribute__((noreturn)) void flop_nocore(void)
{
    MessageBoxA(0, GAME_DATA ", beside " GAME_WINDOWS ", is missing or damaged, or Windows will not "
                "run the game's code from it.", GAME_NAME, 0x10);
    TerminateProcess((HANDLE)-1, 1);
    for (;;) {}
}

/* ---- the save ---- */

/* The save (floplib.h's flop_save) beside the game, or, when the disk
   refuses it (write-protected, full), in %LOCALAPPDATA%\GAME_NAME: written
   by a thread of its own, since a floppy set for quick removal writes
   through to the disk before WriteFile returns, which would hold up a
   tick. While it writes, the game does not ask for the next save, which
   the core keeps till it is asked; quitting waits for it, then writes the
   last itself. Once the disk has refused, the folder is tried first. */
#define SAVE_TAIL sizeof "\\" GAME_NAME "\\" GAME_SAVE   /* after %LOCALAPPDATA%: the game's folder and the save */
static uint16_t savepath[2][32768 + (SAVE_TAIL > 32 ? SAVE_TAIL : 32)];   /* a folder's path, and room for the tail */
_Static_assert(sizeof GAME_SAVE == sizeof GAME_DATA, "the save's path is the data's, its last three letters SAV");
static uint8_t saveslot[FLOP_SLOT];
static int savewhere, savek, begun, writing, wrote = -2;   /* wrote: where the thread's went, -2 not yet */
static int dirty;                                   /* bit w: a save went to place w this session */

/* Slot k of the file at path, the whole file made first if it is not
   there or not a save's size: 0, or -1. */
static int put_slot(uint16_t *path, int k)
{
    HANDLE f = CreateFileW(path, 0x40000000, 1, 0, 3, 0, 0);   /* GENERIC_WRITE, OPEN_EXISTING */
    uint32_t n = 0, e = GetLastError();
    int both = 0, ok;
    uint32_t size;
    if (f == (HANDLE)-1 && (e == 2 || e == 3)) {    /* not there: made, its folder first */
        uint16_t *c = path;
        while (*c) c++;
        while (c > path && *c != '\\') c--;
        *c = 0;
        CreateDirectoryW(path, 0);                  /* it may be there */
        *c = '\\';
        f = CreateFileW(path, 0x40000000, 1, 0, 1, 0, 0);       /* CREATE_NEW */
        both = 1;
    } else if (f != (HANDLE)-1 && (size = GetFileSize(f, 0)) != 2 * FLOP_SLOT) {
        if (size >= FLOP_SLOT && size < 2 * FLOP_SLOT) {
            ok = SetFilePointer(f, FLOP_SLOT, 0, 0) != 0xffffffffu && WriteFile(f, saveslot, FLOP_SLOT, &n, 0)
                 && n == FLOP_SLOT;
            if (!ok || k == 2)
                return CloseHandle(f) && ok ? 0 : -1;
        } else
            both = 1;
    }
    if (f == (HANDLE)-1)
        return -1;
    if (both) {
        ok = WriteFile(f, saveslot, FLOP_SLOT, &n, 0) && n == FLOP_SLOT;
        ok = ok && WriteFile(f, saveslot, FLOP_SLOT, &n, 0) && n == FLOP_SLOT && SetEndOfFile(f);
    } else
        ok = SetFilePointer(f, (k - 1) * FLOP_SLOT, 0, 0) != 0xffffffffu && WriteFile(f, saveslot, FLOP_SLOT, &n, 0)
             && n == FLOP_SLOT;
    return CloseHandle(f) && ok ? 0 : -1;
}

#ifndef FLOP_DEV                  /* the dev build reads no save (start) */
/* The slots have independent checksums. A bad sector in A need not
   prevent reading B, and the extra byte detects oversized files. */
static int read_save(HANDLE sh)
{
    static uint8_t sf[2 * FLOP_SLOT + 1];
    uint32_t got = 0;
    if (!ReadFile(sh, sf, FLOP_SLOT, &got, 0) || got != FLOP_SLOT) {
        __builtin_memset(sf, 0, FLOP_SLOT);
    }
    if (SetFilePointer(sh, FLOP_SLOT, 0, 0) == FLOP_SLOT) {
        uint32_t tail_size = 0;
        if (ReadFile(sh, sf + FLOP_SLOT, FLOP_SLOT + 1, &tail_size, 0) && tail_size)
            got = FLOP_SLOT + tail_size;
    }
    CloseHandle(sh);
    return flop_keep(sf, got);
}
#endif

static int put_save(int k)
{
    for (int w = savewhere; w < 2; w++)
        if (savepath[w][0] && !put_slot(savepath[w], k))
            return w;
    return -1;
}

static void saved(int w)
{
    savefailed = w < 0;
    flop_saved(w);
    if (w == 1)
        savewhere = 1;
    if (w >= 0)
        dirty |= 1 << w;
}

static uint32_t writer(void *a)
{
    (void)a;
    __atomic_store_n(&wrote, put_save(savek), __ATOMIC_RELEASE);
    __atomic_store_n(&writing, 0, __ATOMIC_RELEASE);
    return 0;
}

static void write_save(int quitting)
{
    int r;
    if (!begun)
        return;
    while (quitting && __atomic_load_n(&writing, __ATOMIC_ACQUIRE))
        Sleep(5);
    if (__atomic_load_n(&writing, __ATOMIC_ACQUIRE))
        return;                                     /* still writing: the core keeps its save */
    if ((r = wrote) != -2)
        wrote = -2, saved(r);
    if (!(savek = flop_save(saveslot, quitting)))
        return;
    if (savek < 0) {
        if ((savek = flop_save(saveslot, 0)) > 0)
            saved(put_save(savek));
        savefailed = 1;
        return;
    }
    writing = 1;
    HANDLE t = quitting ? 0 : CreateThread(0, 0, writer, 0, 0, 0);
    if (t)
        CloseHandle(t);
    else
        writing = 0, saved(put_save(savek));
}

/* A checkpoint leaves its save in Windows' cache, so play never waits for
   the drive. Quitting forces every place a save went this session to
   storage: FlushFileBuffers, through a handle that may write, sends the
   file's buffered data and its metadata to the device. A force that fails
   where the newest save is says the save failed; the game quits either way. */
static void keep(int quitting)
{
    write_save(quitting);
    if (quitting)
        for (int w = 0; w < 2; w++)
            if (dirty >> w & 1) {
                HANDLE f = CreateFileW(savepath[w], 0x40000000, 3, 0, 3, 0, 0);   /* GENERIC_WRITE, OPEN_EXISTING */
                int ok = f != (HANDLE)-1 && FlushFileBuffers(f);
                if (f != (HANDLE)-1)
                    CloseHandle(f);
                if (!ok && dirty >> w == 1)
                    savefailed = 1;                 /* the newest save's place */
            }
}

static int display_changed;

/* Not in front: what is down is let go, and the wheel forgotten. */
static void lost(void)
{
    __builtin_memset(keys, 0, sizeof keys);
    __builtin_memset(tapped, 0, sizeof tapped);
    drop_buttons();
    btapped = 0;
    arm = wheel = 0;
    mouse.hidden = 0;                                   /* the desktop's mouse again */
}

/* The picture into the window's device context at its place: straight at
   a whole scale; between two, through the bitmap at the whole scale above
   (made again when that changes), then halftoned down. Without the
   bitmap, straight. */
#if FLOP_SIZED
/* A sized game's picture into the window: the window's own size, straight;
   else (resized since it was drawn, or a window past the game's most)
   stretched to fill it, halftoned. Never a margin. */
static void paint(HANDLE to)
{
    BITMAPINFOHEADER bmi = { sizeof bmi, pw, -ph, 1, 32, 0, 0, 0, 0, 0, 0 };
    if (pw != cw || ph != ch) {
        SetStretchBltMode(to, 4);                   /* HALFTONE, which wants the brush origin set after */
        SetBrushOrgEx(to, 0, 0, 0);
    }
    StretchDIBits(to, 0, 0, cw, ch, 0, 0, pw, ph, pixels, &bmi, 0, 0x00CC0020);   /* DIB_RGB_COLORS, SRCCOPY */
}

/* The size the core draws the next picture at: the window's, up to the
   game's most; past it, the largest of the window's shape within. */
static void fit(int *w, int *h)
{
    int a = cw > 0 ? cw : 1, b = ch > 0 ? ch : 1;
    if (a <= FLOP_MAX_W && b <= FLOP_MAX_H) *w = a, *h = b;
    else if ((int64_t)a * FLOP_MAX_H > (int64_t)b * FLOP_MAX_W) *w = FLOP_MAX_W, *h = (int)((int64_t)b * FLOP_MAX_W / a);
    else *h = FLOP_MAX_H, *w = (int)((int64_t)a * FLOP_MAX_H / b);
    *w = *w < 16 ? 16 : *w, *h = *h < 16 ? 16 : *h;
}

/* Before a tick: the core told the size to draw at, if it changed. */
static void layout(void)
{
    int w, h;
    fit(&w, &h);
    if (w == pw && h == ph) return;
    pw = w, ph = h;
    scale = (ph + FLOP_H / 2) / FLOP_H;             /* the arrow's */
    scale = scale < 1 ? 1 : scale;
    flop_size((uint32_t)w, (uint32_t)h);
}

/* ---- the bands: a sized game's picture drawn on every thread (floplib.h) ----
   As the Linux shell's: each band of a stage taken from the ticket, whose
   top half is the stage's number, set before the workers are let go (a
   semaphore); the thread that does the stage's last band sets an event. */
#define THREADS 32
static uint32_t nbands, band_stage, workers, ticket, wake, finished;
static HANDLE   go, last;

static int64_t last_done;                       /* when the last stage's last band was done */
static uint32_t stage_w;                        /* the stage begun: wake's count */

static void bands_take(uint32_t stage)
{
    uint32_t t = __atomic_load_n(&ticket, __ATOMIC_ACQUIRE);
    for (;;) {                    /* a ticket taken only while it is this stage's: a late thread spends none of the next's */
        uint32_t b = t & 0xffff;
        if (t >> 16 != (stage & 0xffff) || b >= nbands) return;
        if (!__atomic_compare_exchange_n(&ticket, &t, t + 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue;
        t++;
        flop_band(pixels, b, band_stage);
        if (__atomic_add_fetch(&finished, 1, __ATOMIC_ACQ_REL) == nbands) {
            if (band_stage == FLOP_STAGES - 1) QueryPerformanceCounter(&last_done);
            SetEvent(last);
        }
    }
}

static uint32_t worker(void *p)
{
    (void)p;
    for (;;) {
        WaitForSingleObject(go, 0xFFFFFFFF);
        bands_take(__atomic_load_n(&wake, __ATOMIC_ACQUIRE));
    }
}

static void bands_start(void)
{
    uintptr_t mine = 0, all = 0;
    uint32_t cpus = 0;
    go = CreateSemaphoreW(0, 0, 1 << 20, 0);
    last = CreateEventW(0, 0, 0, 0);                /* auto-reset */
    if (!go || !last || !GetProcessAffinityMask((HANDLE)-1, &mine, &all)) return;
    for (; mine; mine &= mine - 1) cpus++;
    cpus = cpus > THREADS ? THREADS : cpus;
    for (uint32_t i = 1; i < cpus; i++) {
        HANDLE t = CreateThread(0, 1 << 20, worker, 0, 0, 0);
        if (!t) break;
        CloseHandle(t);
        workers++;
    }
}

/* A stage begun on the workers; and ended, this thread taking what bands
   are left and waiting for the rest. */
static void stage_begin(uint32_t st)
{
    uint32_t w = __atomic_load_n(&wake, __ATOMIC_RELAXED) + 1;
    band_stage = st;
    stage_w = w;
    __atomic_store_n(&finished, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&ticket, (w & 0xffff) << 16, __ATOMIC_RELEASE);
    __atomic_store_n(&wake, w, __ATOMIC_RELEASE);
    if (workers) ReleaseSemaphore(go, (int32_t)workers, 0);
}

static void stage_end(void)
{
    bands_take(stage_w);
    while (__atomic_load_n(&finished, __ATOMIC_ACQUIRE) < nbands) WaitForSingleObject(last, 0xFFFFFFFF);
}

/* The first n stages of the picture the last tick kept. */
static void stages(uint32_t n)
{
    nbands = FLOP_BANDS((uint32_t)ph);
    for (uint32_t st = 0; st < n; st++) {
        stage_begin(st);
        stage_end();
    }
}

#ifndef FLOP_DEV
static int64_t last_at, last_took;              /* when the last stage began, and how long it took */

/* Its last stage: begun, so that this thread may tick the next meanwhile
   (floplib.h), and ended; or both at once. */
static void last_begin(void)
{
    QueryPerformanceCounter(&last_at);
    stage_begin(FLOP_STAGES - 1);
}

static void last_end(void)
{
    stage_end();
    last_took = last_done - last_at;
}
#endif
#else
static void paint(HANDLE to)
{
    static const BITMAPINFOHEADER bmi = { sizeof bmi, FLOP_W, -FLOP_H, 1, 32, 0, 0, 0, 0, 0, 0 };
    static HANDLE mid, middc;
    static int mids;
    int w = FLOP_W * scale, h = FLOP_H * scale;
    if (two && mids != scale) {
        HANDLE b = middc || (middc = CreateCompatibleDC(to)) ? CreateCompatibleBitmap(to, w, h) : 0;
        if (b) {
            SelectObject(middc, b);
            if (mid) DeleteObject(mid);
            mid = b, mids = scale;
        }
    }
    if (!two || mids != scale) {
        StretchDIBits(to, ox, oy, pw, ph, 0, 0, FLOP_W, FLOP_H, pixels, &bmi, 0, 0x00CC0020);   /* DIB_RGB_COLORS, SRCCOPY */
        return;
    }
    StretchDIBits(middc, 0, 0, w, h, 0, 0, FLOP_W, FLOP_H, pixels, &bmi, 0, 0x00CC0020);
    SetStretchBltMode(to, 4);                       /* HALFTONE, which wants the brush origin set after */
    SetBrushOrgEx(to, 0, 0, 0);
    StretchBlt(to, ox, oy, pw, ph, middc, 0, 0, w, h, 0x00CC0020);
}
#endif

static LRESULT proc(HANDLE h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case 0x0016:                                    /* WM_ENDSESSION: sign-out was confirmed */
        if (w) keep(1);
        return 0;
    case 0x0002:                                    /* WM_DESTROY */
        quit(0);
    case 0x0003:                                    /* WM_MOVE */
        if (!captured)
            break;
        /* The clip is still at the old place: release the pointer. */
    case 0x0008:                                    /* WM_KILLFOCUS */
        lost();
        capture(0);
        break;
    case 0x0005:                                    /* WM_SIZE: the picture's scale and place */
        mini = w == 1;                              /* SIZE_MINIMIZED */
#if FLOP_SIZED
        if (!mini) {
            cw = (int)(l & 0xffff), ch = (int)(l >> 16 & 0xffff);
            InvalidateRect(h, 0, 0);                /* all of it painted again, stretched till the next */
        }
#else
        if (!mini) {
            int cw = (int)(l & 0xffff), ch = (int)(l >> 16 & 0xffff);
            if (cw * FLOP_H <= ch * FLOP_W) pw = cw, ph = cw * FLOP_H / FLOP_W;
            else ph = ch, pw = ch * FLOP_W / FLOP_H;
            if (pw < FLOP_W || ph < FLOP_H) pw = FLOP_W, ph = FLOP_H;   /* smaller: cropped, at 1x */
            scale = (pw + FLOP_W - 1) / FLOP_W;
            scale = scale > 8 ? 8 : scale;
            two = pw != FLOP_W * scale || ph != FLOP_H * scale;
            ox = (cw - pw) / 2;
            oy = (ch - ph) / 2;
        }
#endif
        break;
    case 0x007E:                                    /* WM_DISPLAYCHANGE */
        display_changed = 1;
        return 0;
    case 0x000F: {                                  /* WM_PAINT: the last picture again */
        PAINTSTRUCT ps;
        HANDLE pd = BeginPaint(h, &ps);
        paint(pd);
        EndPaint(h, &ps);
        return 0;
    }
    case 0x001C:                                    /* WM_ACTIVATEAPP */
        front = w != 0;
        lost();
        capture(0);
        break;
    case 0x0020:                                    /* WM_SETCURSOR: none of ours over the picture */
        if ((captured || mouse.hidden || (want & FLOP_WANT_POINTER)) && (l & 0xffff) == 1) {   /* HTCLIENT */
            SetCursor(want & FLOP_WANT_POINTER && !captured && !mouse.hidden ? arrow : 0);
            return 1;
        }
        break;
    case 0x00FF: {                                  /* WM_INPUT */
        RAWMOUSEINPUT r;
        UINT n = sizeof r;
        if (GetRawInputData((HANDLE)l, 0x10000003, &r, &n, 24) != (UINT)-1
            && r.type == 0 && captured) {
            raw_motion(&r);
        }
        break;
    }
    case 0x0100: case 0x0101: case 0x0104: case 0x0105: {   /* WM_(SYS)KEYDOWN/UP */
        uint32_t sc = (uint32_t)(l >> 16) & 0xff, k = flop_hid[l >> 24 & 1 ? flop_ext(sc) : sc < 0x59 ? sc : 0];
        int was = k && keys[k >> 3] >> (k & 7) & 1;
        if (k && m & 1) {
            if (was) STAMP(FLOP_STAMP_KEY, k, 0);
            keys[k >> 3] &= (uint8_t)~(1u << (k & 7));
        } else if (k) {
            if (!was) STAMP(FLOP_STAMP_KEY, k, 1);    /* not autorepeat's */
            keys[k >> 3] |= (uint8_t)(1u << (k & 7)), tapped[k >> 3] |= (uint8_t)(1u << (k & 7));
        }
        if (m & 4 && w != 0x73)                     /* Alt alone opens no menu; Alt+F4 still closes */
            return 0;
        break;
    }
    case 0x0106:                                    /* WM_SYSCHAR: no beep for Alt and a key */
        return 0;
    case 0x0102: {                                  /* WM_CHAR: what is typed (floplib.h), */
        uint32_t c = (uint32_t)w & 0xff;            /* in the ANSI code page, Windows-1252 */
        c = c == 13 ? 10 : c;                       /* in the west; Enter is 10 to the core */
        if ((c == 8 || c == 10 || c == 27 || c >= 32) && c != 127 && in.ntyped < sizeof in.typed)
            in.typed[in.ntyped++] = (char)c;
        return 0;
    }
    case 0x0215:                                    /* WM_CAPTURECHANGED: releases may go elsewhere */
        button = 0;
        return 0;
    case 0x0201: case 0x0202:                       /* WM_LBUTTONDOWN, UP */
        mouse_button(h, FLOP_MOUSE_LEFT, m == 0x0201);
        return 0;
    case 0x0204: case 0x0205:                       /* WM_RBUTTONDOWN, UP */
        mouse_button(h, FLOP_MOUSE_RIGHT, m == 0x0204);
        return 0;
    case 0x0207: case 0x0208:                       /* WM_MBUTTONDOWN, UP */
        mouse_button(h, FLOP_MOUSE_MIDDLE, m == 0x0207);
        return 0;
    case 0x020B: case 0x020C:                       /* WM_XBUTTONDOWN, UP: XBUTTON1 back, 2 forward */
        mouse_button(h, (w >> 16 & 0xffff) == 1 ? FLOP_MOUSE_BACK : FLOP_MOUSE_FORWARD, m == 0x020B);
        return 1;                                   /* TRUE: handled, as WM_XBUTTON* asks */
    case 0x020A:                                    /* WM_MOUSEWHEEL: 120 a notch, away from the player above 0 */
        wheel += (short)(w >> 16);
        return 0;
    case 0x0219:                                    /* WM_DEVICECHANGE: a device came or went */
        hidlook = 1;
        break;
    }
    return DefWindowProcA(h, m, w, l);
}

/* The monitor the pointer is on, and the largest window that fits its
   work area with a frame, for the core (flop_screen). */
static uint32_t most;
static void monitor(void)
{
    POINT p = { 0, 0 };
    RECT f = { 0, 0, 0, 0 };
    int w, h;

    GetCursorPos(&p);
    MONITORINFO next = { .size = sizeof next };
    if (!GetMonitorInfoA(win ? MonitorFromWindow(win, 2) : MonitorFromPoint(p, 2), &next)) {
        if (!win) window_failed();
        return;
    }
    mon = next;
    if (win) return;  /* display change: preserve the selected window scale */
    AdjustWindowRect(&f, STYLE, 0);
    w = (mon.work.right - mon.work.left - (f.right - f.left)) / FLOP_W;
    h = (mon.work.bottom - mon.work.top - (f.bottom - f.top)) / FLOP_H;
    most = (uint32_t)(w < h ? w : h);              /* told to the core once it is read (flop_screen) */
}

/* The window, as the settings ask (screen). */
static void open(void)
{
    static const WNDCLASSA wc = { 0x23, proc, 0, 0, &__ImageBase, 0, 0, 0, 0, GAME_ID };
    WNDCLASSA c = wc;
    RAWINPUTDEVICE mouse = { 1, 2, 0, 0 };          /* generic desktop, mouse */

    c.cursor = LoadCursorA(0, 32512);               /* IDC_ARROW */
    c.brush = GetStockObject(4);                    /* BLACK_BRUSH: around the picture */
    RegisterClassA(&c);
    win = CreateWindowExA(0, GAME_ID, GAME_NAME, BARE & ~0x10000000u, 0, 0, FLOP_W, FLOP_H, 0, 0,
                          &__ImageBase, 0);    /* hidden until screen() places it */
    if (!win) window_failed();
    screen(want & 0xff01);
    raw = RegisterRawInputDevices(&mouse, 1, sizeof mouse);
}

/* The game's icon, once the data file, which holds it, is read. */
static void icons(void)
{
    static const uint8_t and[64 * 64 / 8];          /* the mask: none; the icon's alpha says */
    const void *ic;
    for (int side = 64; side >= 32; side /= 2)      /* ICON_BIG, then ICON_SMALL */
        if ((ic = flop_icon((uint32_t)side)) != 0)
            SendMessageA(win, 0x0080, side == 64,
                         (LPARAM)CreateIcon(&__ImageBase, side, side, 1, 32, and, ic));
}

/* Both the shared data and the disk checkpoint use this directory. */
static int data_path(void)
{
    static const char name[] = GAME_DATA;
    const uint32_t cap = sizeof path / sizeof path[0];
    uint32_t n = GetModuleFileNameW(0, path, cap);
    if (!n || n >= cap) return 0;
    while (n && path[n - 1] != '\\') n--;
    if (!n || n > cap - sizeof name) return 0;
    for (uint32_t i = 0; i < sizeof name; i++)
        path[n + i] = name[i];
    return 1;
}

/* The data file, opened and read as far as the card, or until it is known
   there is none. GAME_ENV "_READ_RATE", bytes a second, reads no faster
   than that, as a floppy would: for checks and clips, which have none (a
   floppy drive reads about 25,600). */
#define PIECE 4096
int flop_card(const uint8_t *f, uint32_t n, uint32_t size, uint32_t *px);   /* ../base/card.c */
static struct { HANDLE fh; uint8_t *p; uint32_t n, size; int64_t t0, freq, rate; } rd;

/* One piece more: 1, or 0 when the file is all read or will read no more. */
static int more(void)
{
    uint32_t got = 0, k = rd.size - rd.n < PIECE ? rd.size - rd.n : PIECE;
    if (!rd.p || !k || !ReadFile(rd.fh, rd.p + rd.n, k, &got, 0) || !got)
        return 0;
    rd.n += got;
    if (rd.rate) {
        int64_t now, due = rd.t0 + rd.n * rd.freq / rd.rate;
        QueryPerformanceCounter(&now);
        if (due > now)
            Sleep((uint32_t)((due - now) * 1000 / rd.freq));
    }
    return 1;
}

static void data_open(void)
{
    uint16_t r[16];
    uint32_t size = envw(GAME_ENV "_READ_RATE", r, 16);
    if (!data_path()) flop_nocore();
    if (size && size < 16)
        for (uint32_t i = 0; i < size && r[i] >= '0' && r[i] <= '9'; i++)
            rd.rate = rd.rate * 10 + r[i] - '0';
    QueryPerformanceFrequency(&rd.freq);
    QueryPerformanceCounter(&rd.t0);
    /* GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN: read ahead */
    rd.fh = CreateFileW(path, 0x80000000, 1, 0, 3, 0x08000000, 0);
    if (rd.fh != (HANDLE)-1) {
        /* Of any size: memory of exactly the file's, under 2 GB. */
        size = GetFileSize(rd.fh, 0);
        if (size && size < 0x80000000u && (rd.p = VirtualAlloc(0, size, 0x3000, 4)))   /* MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE */
            rd.size = size;
    }
    while (!flop_card(rd.p, rd.n, rd.size, pixels) && more()) {}
}

/* The picture as it stands, now. */
static void show(void)
{
    if (!dc) dc = GetDC(win);
    if (dc) paint(dc);
}

/* ---- the loop's steps ---- */

static int64_t freq, t0;          /* the clock's rate; when tick 0 was due */
static uint64_t tick, next_open;  /* ticks done; when to try the sound device again */
static HANDLE wo;                 /* the sound device, for this tick */
static WAVEHDR *th;               /* the tick's sound buffer, or 0 */
static int trefused, tinside;     /* the device refused the silence queued; the pointer is over the window */
static uint32_t shown;            /* the screen asked for */

/* The window's messages, as they are. */
static void messages(void)
{
    MSG msg;
    while (PeekMessageA(&msg, 0, 0, 0, 1)) {        /* PM_REMOVE */
        TranslateMessage(&msg);                     /* a key that types posts WM_CHAR */
        DispatchMessageA(&msg);
    }
}

/* The messages; then 1, having waited, while not in front (until a
   message) or before the tick's time; 0 when it is time to tick. */
static int waiting(void)
{
    int64_t now, due;
    messages();
    if (win && (!front || mini)) {                  /* not in front: wait for a message */
        capture(0);
        for (int i = 0; i < FLOP_PADS; i++)
            pad_still(i);                           /* no ticks now: XInput and a DualSense would keep them going */
        MsgWaitForMultipleObjects(0, 0, 0, 0xFFFFFFFF, 0x04FF);
        return 1;
    }
    QueryPerformanceCounter(&now);
    due = t0 + (int64_t)(tick * (uint64_t)freq / FLOP_HZ);
    if (now < due) {
        MsgWaitForMultipleObjects(0, 0, 0, (uint32_t)((due - now) * 1000 / freq),
                                  0x04FF);          /* QS_ALLINPUT */
        return 1;
    }
    if (now - due > freq / 4)                       /* stalled: drop the backlog */
        t0 += now - due;
    return 0;
}

/* Before a tick: its sound buffer, and what the devices did. */
static int16_t *prepare(void)
{
    /* The core writes into the first free buffer, or into the spare one
       when every buffer is queued. When the queue has run dry, queue
       silence first so the gap closes and the delay stays put. */
    int16_t *out = sound + NBUF * TICK;
    int i;
    WAVEHDR *h = 0;
    int busy = __atomic_load_n(&opening, __ATOMIC_ACQUIRE);
    wo = __atomic_load_n(&device, __ATOMIC_ACQUIRE);
    int refused = 0;
#ifdef FLOP_DEV
    if (unseen)
        busy = 1;                               /* no sound device: silent, as without one */
#endif
    if (!wo && tick >= next_open && !busy) {
        next_open = tick + 2 * FLOP_HZ;
        __atomic_store_n(&opening, 1, __ATOMIC_RELAXED);
        HANDLE thread = CreateThread(0, 0, opensound, 0, 0, 0);
        if (thread) CloseHandle(thread);
        else __atomic_store_n(&opening, 0, __ATOMIC_RELEASE);
    }
    if (wo) {
        int idle = 0;
        for (i = NBUF; i--; )
            if (!(hdr[i].flags & INQUEUE)) {
                idle++;
                h = &hdr[i];
            }
        if (idle == NBUF) {
            for (i = TICK * 2; i--; )
                sound[(NBUF - 2) * TICK + i] = 0;   /* the last two buffers */
            refused = waveOutWrite(wo, &hdr[NBUF - 2], sizeof *h)
                   || waveOutWrite(wo, &hdr[NBUF - 1], sizeof *h);
#if FLOP_TIMED
            sent += 2 * FLOP_SAMPLES;
#endif
        }
        if (h)
            out = h->data;
#if FLOP_TIMED
        /* Where the device is, and the tick steered by the queue's fill
           before this tick's buffer, as Linux's is: a device whose
           crystal is off QueryPerformanceCounter's would else run the
           queue dry (a gap) or full (a tick dropped), a few times an
           hour. Not on a tick that refilled it. */
        MMTIME mt = { 2, { 0, 0 } };                /* TIME_SAMPLES */
        int64_t a = clock_ns();
        if (!waveOutGetPosition(wo, &mt, sizeof mt) && mt.type == 2) {
            int64_t b = clock_ns();
            played += (uint32_t)(mt.u[0] - heardpos), heardpos = mt.u[0];
            if (played > 0) fc_see(&ck, a + (b - a) / 2, (double)played, FLOP_KNOWN_QUEUE);
            int64_t e = (int64_t)(sent - played) - 3 * FLOP_SAMPLES / 2;   /* frames over the fill aimed at */
            e = e > 2048 ? 2048 : e < -2048 ? -2048 : e;
            static double steer;
            if (idle != NBUF) steer += (double)e * 64e-9 * (double)freq;   /* 64 ns a tick for each frame over, Linux's 16 a byte */
            int64_t k = (int64_t)steer;
            t0 += k, steer -= (double)k;
        }
#endif
    }

    for (i = 0; i < 32; i++)
        in.keys[i] = keys[i] | tapped[i], tapped[i] = 0;
    in.mouse = (uint8_t)(button | btapped);
    btapped = 0;
    in.x = in.y = 0;
    /* The system's pointer, in the picture: held to it on the border,
       off it when off the window. */
    RECT cr;
    POINT pt = { 0, 0 };
    int inside = 0, known = 0;
    POINT at = pt;                                  /* on the screen */
    if (win) {
        known = GetCursorPos(&pt);
        at = pt;
        if (captured && !raw) {
            if (known && SetCursorPos(anchor.x, anchor.y)) {
                in.dx += pt.x - anchor.x;
                in.dy += pt.y - anchor.y;
            } else capture(0);
        }
        MapWindowPoints(0, win, &pt, 1);
        inside = known && GetClientRect(win, &cr) && pt.x >= 0 && pt.y >= 0 && pt.x < cr.right && pt.y < cr.bottom;
        if (!captured && want & FLOP_WANT_POINTER) {
            in.mouse |= FLOP_MOUSE_AT | (arrow ? FLOP_MOUSE_SHOWN : 0);
#if FLOP_SIZED                                      /* in the picture the core draws next */
            int fw, fh;
            fit(&fw, &fh);
            in.x = pt.x < 0 ? 0 : (int32_t)((int64_t)pt.x * fw / (cw > 0 ? cw : 1));
            in.y = pt.y < 0 ? 0 : (int32_t)((int64_t)pt.y * fh / (ch > 0 ? ch : 1));
            in.x = !inside ? -1 : in.x >= fw ? fw - 1 : in.x;
            in.y = in.y >= fh ? fh - 1 : in.y;
#else
            in.x = pt.x < ox ? 0 : (pt.x - ox) * FLOP_W / pw;
            in.y = pt.y < oy ? 0 : (pt.y - oy) * FLOP_H / ph;
            in.x = !inside ? -1 : in.x >= FLOP_W ? FLOP_W - 1 : in.x;
            in.y = in.y >= FLOP_H ? FLOP_H - 1 : in.y;
#endif
        }
    }
    in.wheel = (int8_t)(wheel / 120 < -127 ? -127 : wheel / 120 > 127 ? 127 : wheel / 120);   /* whole notches */
    wheel -= in.wheel * 120;
    pad_poll(&in);
    if (pointer_hides(&mouse, &in, !captured && known, at.x, at.y) && in.mouse & FLOP_MOUSE_AT)
        in.x = -1;
#if FLOP_TIMED
    static uint16_t padwas[FLOP_PADS];              /* a pad's presses as they are read: XInput's have no time */
    for (i = 0; i < FLOP_PADS; i++) {
        uint32_t b = in.pads >> i & 1 ? in.pad[i].buttons : 0;
        for (uint32_t c = padwas[i] ^ b, bit; c; c &= c - 1)
            bit = c & -c, STAMP(FLOP_STAMP_PAD + i, bit, !!(b & bit));
        padwas[i] = (uint16_t)b;
    }
    ft = fc_tick(&ck, clock_ns(), (int64_t)made);
    core_sound = 0;
#endif
    th = h, trefused = refused, tinside = inside;
    return out;
}

/* The tick prepared for: a timed core's flop_time, then flop_tick. */
static int tick_core(int16_t *out)
{
#if FLOP_TIMED
    flop_time(ft);
    made += FLOP_SAMPLES;
    core_sound = 1;
#endif
    int done = flop_tick(&in, pixels, out);
    flop_gain(out);               /* the game's gain, GAME_GAIN (base/gain.h) */
    return done;
}

/* After a tick: the save, the sound queued, and what the core asks for. */
static void ticked(void)
{
    WAVEHDR *h = th;
    int refused = trefused, inside = tinside, i;
    keep(0);                                    /* an arrival's save, written as the game goes on */
    in.dx = in.dy = 0;
    in.ntyped = 0;
    if (refused || (h && waveOutWrite(wo, h, sizeof *h))) {
        retired = wo;
        __atomic_store_n(&device, 0, __ATOMIC_RELEASE);
#if FLOP_TIMED
        sent = played = heardpos = 0;               /* a new device: its frames from 0, and no line yet */
        ck.have = 0, ck.nseg = 0;
#endif
    }
#if FLOP_TIMED
    else if (h) {                                   /* where the core's frames are on the device */
        if (core_sound) fc_made(&ck, (double)sent, (double)(made - FLOP_SAMPLES) - (double)sent);
        sent += FLOP_SAMPLES;
    }
    core_sound = 0;
#endif
    /* What the core asks for: the screen, the grab. */
    uint32_t was = want;
    want = flop_want();
    for (i = 0; i < FLOP_PADS; i++)
        if (in.pads >> i & 1) {                 /* what the core asks of each pad */
            struct flop_feel f;
            flop_feel((uint32_t)i, &f);
            pad_feel(i, &f);
        }
    if (display_changed) {
        display_changed = 0;
        monitor();
        if (!(want & 1)) shown = ~0u;
    }
    if ((want & 0xff01) != shown)
        screen(shown = want & 0xff01);
    if (!(want & FLOP_WANT_MOUSE))
        capture(0);
    else if (!captured && (!(want & 1) || arm || (inside && was & FLOP_WANT_POINTER)))
        capture(1);
    /* The arrow, made or remade, and over the picture now: WM_SETCURSOR
       comes only when the pointer moves. */
    if (want & FLOP_WANT_POINTER && !captured) {
        pointer();
        if (inside)
            SetCursor(mouse.hidden ? 0 : arrow);
    } else if (mouse.hidden && inside && !captured)
        SetCursor(0);
}

void start(void)
{
    MSG msg;

    /* DLLs from System32 only, where Windows lets us choose: it otherwise
       looks for each one in the program's directory first, and on a floppy
       every lookup costs about 60 ms. */
    SetDefaultDllDirectories(0x800);                /* LOAD_LIBRARY_SEARCH_SYSTEM32 */
#ifdef FLOP_DEV
    {
        uint16_t u[8];
        unseen = envw(GAME_ENV "_UNSEEN", u, 8) > 0;
    }
#endif
    SetProcessDPIAware();
    timeBeginPeriod(1);

    /* The data file from the executable's directory, read in pieces so the
       window can show the card (../base/card.c) while the rest
       comes off the disk: as far as the card before the window, which
       opens on it, as the core's settings start, fullscreen and as large as
       fits; then the rest. Missing or unreadable, it reads as 0 bytes,
       and the core draws its error picture. Until 25 Nov 2026 the whole
       file was read before the window: once there is a window, Windows has
       a thread of its own in this process read the directory over and
       over, and on a floppy our read waits behind it. How much that slows
       a floppy's read now is untried. */
    {
        uint32_t n;
        monitor();
        data_open();
        want = (most ? most : 1) << 8;
        open();
        show();
        while (more()) {
            while (PeekMessageA(&msg, 0, 0, 0, 1)) {   /* PM_REMOVE: the window answers as it reads */
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
            if (flop_card(rd.p, rd.n, rd.size, pixels) > 0) show();
        }
        CloseHandle(rd.fh);
        uint32_t size = rd.n == rd.size ? rd.n : 0;
        uint8_t *data = size ? rd.p : 0;
        if (flop_card(data, size, size, pixels) > 0) show();   /* the card whole */
        __builtin_memset(tapped, 0, sizeof tapped); /* what was pressed while it read is not the game's */
        btapped = 0;
        in.ntyped = 0;
        flop_load(data, size);
#ifdef FLOP_DEV
        devdata = data;
        devndata = size;
        (void)n;
    }
    {
        /* The dev build neither reads nor writes a save: a session it keeps
           replays from its input alone. */
#else
        /* The save: beside the game, then in the player's own folder. */
        static const uint16_t local[] = { 'L', 'O', 'C', 'A', 'L', 'A', 'P', 'P', 'D', 'A', 'T', 'A', 0 };
        static const char tail[] = "\\" GAME_NAME "\\" GAME_SAVE;
        int i;
        for (i = 0; path[i]; i++)
            savepath[0][i] = path[i];
        savepath[0][i - 1] = 'V', savepath[0][i - 2] = 'A', savepath[0][i - 3] = 'S';
        n = GetEnvironmentVariableW(local, savepath[1], 32768);
        if (n && n < 32768)
            for (i = 0; i < (int)sizeof tail; i++)
                savepath[1][n + i] = (uint8_t)tail[i];
        else
            savepath[1][0] = 0;
        int kept[2] = { 0, 0 };                     /* flop_keep's: 1 the copy continued, -1 one refused */
        for (int k = 0; k < 2; k++) {
            HANDLE sh = savepath[k][0] ? CreateFileW(savepath[k], 0x80000000, 1, 0, 3, 0, 0) : (HANDLE)-1;
            if (sh != (HANDLE)-1) kept[k] = read_save(sh);
        }
        /* The folder's continued beside another version's save: written in
           the folder, never over the other unasked (New game asks). */
        if (kept[0] < 0 && kept[1] > 0)
            savewhere = 1;
        begun = 1;
#endif
    }

    /* The world and its textures, under the finished card. */
    uint32_t opened = want;
    flop_screen(most);
    flop_init();
#if FLOP_SIZED
    bands_start();
#endif
    icons();
#ifdef FLOP_DEV
    /* The tools begin; and whatever they re-enter is ticked through unseen
       under the finished card. */
    flop_dev_begin();
    started = 1;
    while (flop_dev_ahead()) {
#if FLOP_SIZED
        flop_dev_before_sized(&in, pixels, (uint32_t)pw, (uint32_t)ph, 0, 0);
#else
        flop_dev_before(&in, pixels, 0, 0);
#endif
        flop_tick(&in, pixels, sound + NBUF * TICK);
    }
    int64_t second, d0, d1;
    uint32_t frames = 0, ns = 0, fps = 0;
    QueryPerformanceCounter(&second);
#endif
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
#if FLOP_TIMED
    qbase = t0, qns = 1e9 / (double)freq;
    fc_init(&ck, FLOP_RATE);                        /* and stamps from here on */
#endif
    shown = opened & 0xff01;                        /* the settings', if not as it opened */
#if FLOP_SIZED && !defined FLOP_DEV
    for (int ahead = 0, done = 0;;) {
        if (!ahead) {                               /* not ticked already, under the last picture's last stage */
            if (waiting()) continue;
            int16_t *out = prepare();
            layout();                               /* the window's size, for this tick's picture */
            done = tick_core(out);
        }
        ahead = 0;
        stages(FLOP_STAGES - 1);                    /* the picture the tick kept, but its last stage, on every thread */
        ticked();
        tick++;
        /* Behind the clock: the next tick begins on this thread while the
           others draw the last stage (floplib.h), and the picture shows
           when both are done. Never at a new size, which the last stage
           draws at. */
        int fw, fh;
        int64_t now;
        fit(&fw, &fh);
        QueryPerformanceCounter(&now);
        last_begin();
        if (!done && workers && fw == pw && fh == ph && now + last_took >= t0 + (int64_t)(tick * (uint64_t)freq / FLOP_HZ)) {
            messages();
            fit(&fw, &fh);
            if ((!win || (front && !mini)) && fw == pw && fh == ph) {
                int16_t *out = prepare();
                done = tick_core(out), ahead = 1;
            }
        }
        last_end();
        if (done && !ahead)
            quit(0);
        show();
    }
#else
    for (;;) {
        if (waiting()) continue;
        int16_t *out = prepare();
#ifdef FLOP_DEV
#if FLOP_TIMED
        flop_dev_time(ft);                          /* what the tick's flop_time will be, for the session */
#endif
#if FLOP_SIZED
        int hold = flop_dev_before_sized(&in, pixels, (uint32_t)pw, (uint32_t)ph, ns, fps);   /* before the clock starts */
        if (!hold) layout();                        /* held, the bands draw the last tick's picture again */
#else
        int hold = flop_dev_before(&in, pixels, ns, fps);   /* before the clock starts */
#endif
        QueryPerformanceCounter(&d0);
        int done = hold ? 0 : tick_core(out);
        if (hold) __builtin_memset(out, 0, TICK * sizeof *out);   /* held by the tools: silence */
#if FLOP_SIZED
        stages(FLOP_STAGES);                        /* the picture the tick kept, on every thread */
#endif
        QueryPerformanceCounter(&d1);
        ns = (uint32_t)((d1 - d0) * 1000000000 / freq);
        frames++;
        if (d1 - second >= freq) fps = frames, frames = 0, second = d1;
        if (done)
            quit(0);
#else
        if (tick_core(out))
            quit(0);
#endif
        ticked();
#ifdef FLOP_DEV
#if FLOP_SIZED
        flop_dev_after_sized(pixels, (uint32_t)pw, (uint32_t)ph);   /* what the tools draw over it */
#else
        flop_dev_after(pixels);                     /* what the tools draw over it */
#endif
#endif
        show();
        tick++;
    }
#endif
}

