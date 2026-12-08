/* glb-win.c: tools/glb built for Windows by clang, on no C library: the
   platform glb.c asks for (its "the platform"), from kernel32 alone, so
   the test can run Windows' clang's build under Wine and hold its bytes
   to gcc's on Linux. A user on Windows builds glb.c with any C compiler
   and its own library; this is the test's. */

#include <stdint.h>
#include <stddef.h>
#include <string.h>

typedef void *HANDLE;
__declspec(dllimport) HANDLE __stdcall GetStdHandle(unsigned);
__declspec(dllimport) int __stdcall WriteFile(HANDLE, const void *, unsigned, unsigned *, void *);
__declspec(dllimport) int __stdcall ReadFile(HANDLE, void *, unsigned, unsigned *, void *);
__declspec(dllimport) HANDLE __stdcall CreateFileA(const char *, unsigned, unsigned, void *, unsigned, unsigned, HANDLE);
__declspec(dllimport) unsigned __stdcall GetFileSize(HANDLE, unsigned *);
__declspec(dllimport) int __stdcall CloseHandle(HANDLE);
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
__declspec(dllimport) char *__stdcall GetCommandLineA(void);
__declspec(dllimport) void *__stdcall VirtualAlloc(void *, size_t, unsigned, unsigned);

int _fltused;

__attribute__((no_builtin)) void *memcpy(void *d, const void *s, size_t n)
{
    uint8_t *a = d;
    const uint8_t *b = s;
    while (n--) *a++ = *b++;
    return d;
}

__attribute__((no_builtin)) void *memmove(void *d, const void *s, size_t n)
{
    uint8_t *a = d;
    const uint8_t *b = s;
    if (a < b) while (n--) *a++ = *b++;
    else while (n--) a[n] = b[n];
    return d;
}

__attribute__((no_builtin)) void *memset(void *d, int c, size_t n)
{
    uint8_t *a = d;
    while (n--) *a++ = (uint8_t)c;
    return d;
}

__attribute__((no_builtin)) int memcmp(const void *x, const void *y, size_t n)
{
    const uint8_t *a = x, *b = y;
    for (; n; n--, a++, b++)
        if (*a != *b) return *a < *b ? -1 : 1;
    return 0;
}

static void gl_err(const char *s, size_t n)
{
    unsigned w;
    WriteFile(GetStdHandle((unsigned)-12), s, (unsigned)n, &w, 0);
}

static void gl_exit(int code) { ExitProcess((unsigned)code); }

/* memory: one region, handed out in order, never given back; a block keeps its size before it */
static uint8_t *heap, *heap_end;

static void *gl_alloc(size_t n)
{
    uint8_t *p;
    if (!heap) {
        heap = VirtualAlloc(0, (size_t)1 << 31, 0x3000, 4);   /* MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE */
        heap_end = heap ? heap + ((size_t)1 << 31) : 0;
    }
    n = (n + 15) & ~(size_t)15;
    if (!heap || (size_t)(heap_end - heap) < n + 16)
        return 0;
    p = heap + 16;
    ((size_t *)p)[-1] = n;
    heap += n + 16;
    return p;
}

static void *gl_realloc(void *p, size_t n)
{
    void *q = gl_alloc(n);
    if (q && p) {
        size_t had = ((size_t *)p)[-1];
        memcpy(q, p, had < n ? had : n);
    }
    return q;
}

static void gl_free(void *p) { (void)p; }
static double gl_sqrt(double x) { return __builtin_sqrt(x); }

static uint8_t *gl_read(const char *path, size_t *n)
{
    HANDLE f = CreateFileA(path, 0x80000000u, 1, 0, 3, 0x80, 0);
    unsigned got, size;
    uint8_t *d;
    if (f == (HANDLE)(intptr_t)-1) return 0;
    size = GetFileSize(f, 0);
    d = gl_alloc(size);
    if (!d || !ReadFile(f, d, size, &got, 0) || got != size) { CloseHandle(f); return 0; }
    CloseHandle(f);
    *n = size;
    return d;
}

static int gl_write(const char *path, const uint8_t *d, size_t n)
{
    HANDLE f = CreateFileA(path, 0x40000000u, 0, 0, 2, 0x80, 0);
    unsigned w;
    int ok;
    if (f == (HANDLE)(intptr_t)-1) return 0;
    ok = WriteFile(f, d, (unsigned)n, &w, 0) && w == n;
    return CloseHandle(f) && ok;
}

#define GLB_OWN_PLATFORM
#include "../../tools/glb/glb.c"

void start(void)
{
    static char *argv[64];
    char *p = GetCommandLineA();
    int argc = 0;

    while (*p && argc < 63) {      /* words, a quoted one whole */
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '"') {
            argv[argc++] = ++p;
            while (*p && *p != '"') p++;
        } else {
            argv[argc++] = p;
            while (*p && *p != ' ' && *p != '\t') p++;
        }
        if (*p) *p++ = 0;
    }
    ExitProcess((unsigned)glb_main(argc, argv));
}
