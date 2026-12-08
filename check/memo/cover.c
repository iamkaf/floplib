/* check/memo/cover.c: which functions of this program ran, for the store.

check/memo/cc links this into every program it links from sources (never
into what ships). Outside a traced step it does nothing. Inside one
(FLOP_READS set), before main it writes an int3 over the first byte of
each function of the program's own objects (PROGRAM.cover, which cc wrote
from the linker's map: never a sanitizer's runtime, which runs with every
signal blocked), and on the trap puts the
byte back, notes the function and goes on: each function stops once, so the
cost is a few microseconds a function, however long the run. What it notes
goes to FLOP_READS/x<pid>, written as it happens, so a run that ends any
way at all has said what it entered:

    X <the program's path>
    <address of a function entered, as the program's symbols have it, hex>
    ...
    *                   (instead of addresses: count every function as entered)

A forked child writes to the same file. check/memo/ran.py says what the
store makes of it. Its own functions are named flop_cover_ and never
stopped, and all it keeps is in a mapping of its own at a fixed address,
outside the program's data: a program that saves and restores its own
memory (a harness that keeps a state and takes it up again) leaves it alone. Such a program
calls flop_cover_save beside the state it keeps, and flop_cover_load when it
takes one up: what made the state counts as entered by the run that
continues from it.

On Windows (a game's harnesses built by MSYS2, on msys-2.0.dll, which is
Cygwin) the same, by Windows' own means: the trap is a
vectored exception handler's, which runs before anything of Cygwin's, the
list (PROGRAM.EXE.cover) and the addresses said are relative to the
image's base, and the report is written by WriteFile. A forked child is
another Windows process, which the tracer sees run the program, and starts
from the program's own code, not the parent's, so after fork it arms
again what nobody had entered yet, and writes its own report,
x<its Windows pid>, as every run of the program does. There constructors
run from main (gcc's call of __main, its first), so main has begun before
any function can stop: it counts as entered. */
#ifdef __CYGWIN__
#include <windows.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

struct flop_cover_fn { uintptr_t at; unsigned char was, hit; };
struct flop_cover {
    struct flop_cover_fn *fns;
    size_t n;
    uintptr_t base;         /* where the image is */
    HANDLE out;             /* FLOP_READS/x<pid>, appended to; 0: no report */
    char exe[4096];         /* the program, as the tracer spells it: C:/... */
    char path[4200];        /* the report */
    char dir[4096];
};
#define FLOP_COVER ((struct flop_cover *)0x5f0000000000ull)

static void flop_cover_put(const char *s, DWORD n)
{
    DWORD did;
    WriteFile(FLOP_COVER->out, s, n, &did, 0);
}

static void flop_cover_hex(uintptr_t a)
{
    char line[24], rev[20];
    int n = 0;
    do {
        rev[n++] = "0123456789abcdef"[a & 15];
        a >>= 4;
    } while (a);
    for (int i = 0; i < n; i++)
        line[i] = rev[n - 1 - i];
    line[n] = '\n';
    flop_cover_put(line, (DWORD)n + 1);
}

static LONG CALLBACK flop_cover_trap(EXCEPTION_POINTERS *e)
{
    struct flop_cover *c = FLOP_COVER;
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_BREAKPOINT)
        return EXCEPTION_CONTINUE_SEARCH;
    uintptr_t ip = (uintptr_t)e->ExceptionRecord->ExceptionAddress;
    size_t lo = 0, hi = c->n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (c->fns[mid].at < ip)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == c->n || c->fns[lo].at != ip || c->fns[lo].hit)
        return EXCEPTION_CONTINUE_SEARCH;      /* not ours */
    *(volatile unsigned char *)ip = c->fns[lo].was;
    c->fns[lo].hit = 1;
    FlushInstructionCache(GetCurrentProcess(), (void *)ip, 1);
    e->ContextRecord->Rip = ip;
    if (c->out)
        flop_cover_hex(ip - c->base);
    return EXCEPTION_CONTINUE_EXECUTION;
}

static int flop_cover_by_at(const void *a, const void *b)
{
    uintptr_t x = ((const struct flop_cover_fn *)a)->at, y = ((const struct flop_cover_fn *)b)->at;
    return x < y ? -1 : x > y;
}

static int flop_cover_mapped(void)
{
    MEMORY_BASIC_INFORMATION m;
    return VirtualQuery(FLOP_COVER, &m, sizeof m) == sizeof m && m.State == MEM_COMMIT;
}

static int flop_cover_on(void)
{
    return getenv("FLOP_READS") && flop_cover_mapped() && FLOP_COVER->out;
}

/* This process's report, begun: x<its Windows pid>, the id the tracer
   gives it, and the program's line. */
static int flop_cover_report(struct flop_cover *c)
{
    WCHAR wpath[4200];
    snprintf(c->path, sizeof c->path, "%s/x%lu", c->dir, (unsigned long)GetCurrentProcessId());
    if (!MultiByteToWideChar(CP_UTF8, 0, c->path, -1, wpath, 4200))
        return 0;
    HANDLE h = CreateFileW(wpath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    c->out = h;
    flop_cover_put("X ", 2);
    flop_cover_put(c->exe, (DWORD)strlen(c->exe));
    flop_cover_put("\n", 1);
    return 1;
}

/* An int3 over the first byte of each function not yet entered. */
static int flop_cover_arm(struct flop_cover *c)
{
    uintptr_t lo = 0, hi = 0;
    DWORD was;
    for (size_t i = 0; i <= c->n; i++) {
        uintptr_t a = i < c->n ? c->fns[i].at & ~(uintptr_t)4095 : 0;
        if (i < c->n && hi && a <= hi) {
            hi = a + 4096;
            continue;
        }
        if (hi && !VirtualProtect((void *)lo, hi - lo, PAGE_EXECUTE_READWRITE, &was))
            return 0;
        lo = a;
        hi = a + 4096;
    }
    for (size_t i = 0; i < c->n; i++) {
        volatile unsigned char *at = (volatile unsigned char *)c->fns[i].at;
        if (c->fns[i].hit)
            continue;
        if (*at != 0xCC)
            c->fns[i].was = *at;
        *at = 0xCC;
    }
    FlushInstructionCache(GetCurrentProcess(), 0, 0);
    return 1;
}

/* After fork: a new process, on the program's own code, with nothing of
   the parent's handler. */
static void flop_cover_child(void)
{
    struct flop_cover *c = FLOP_COVER;
    if (!flop_cover_mapped() || !c->out)
        return;
    c->out = 0;
    if (!flop_cover_report(c))
        return;
    AddVectoredExceptionHandler(1, flop_cover_trap);
    if (!flop_cover_arm(c)) {
        flop_cover_put("*\n", 2);     /* cannot stop it: count everything */
        CloseHandle(c->out);
        c->out = 0;
    }
}

int flop_cover_save(const char *path)
{
    struct flop_cover *c = FLOP_COVER;
    char to[4200], tmp[4300], line[4200];
    int first = 1;
    if (!flop_cover_on())
        return 0;
    snprintf(to, sizeof to, "%s.ran", path);
    snprintf(tmp, sizeof tmp, "%s.%ld", to, (long)GetCurrentProcessId());
    FILE *in = fopen(c->path, "r"), *out = fopen(tmp, "w");
    if (!in || !out) {
        if (in)
            fclose(in);
        if (out)
            fclose(out);
        return 1;
    }
    while (fgets(line, sizeof line, in)) {
        if (!first)
            fputs(line, out);
        first = 0;
    }
    fclose(in);
    if (fclose(out) || rename(tmp, to)) {
        remove(tmp);
        return 1;
    }
    return 0;
}

void flop_cover_load(const char *path)
{
    char from[4200], line[64];
    if (!flop_cover_on())
        return;
    snprintf(from, sizeof from, "%s.ran", path);
    FILE *f = fopen(from, "r");
    if (!f) {
        flop_cover_put("*\n", 2);
        return;
    }
    while (fgets(line, sizeof line, f))
        if (line[0] != '\n')
            flop_cover_put(line, (DWORD)strlen(line));
    fclose(f);
}

__attribute__((constructor(102))) static void flop_cover_start(void)
{
    const char *dir = getenv("FLOP_READS");
    MEMORY_BASIC_INFORMATION m;
    if (!dir || strlen(dir) + 32 > sizeof FLOP_COVER->dir)
        return;
    if (VirtualQuery(FLOP_COVER, &m, sizeof m) != sizeof m || m.State != MEM_FREE)
        return;
    struct flop_cover *c = mmap(FLOP_COVER, sizeof *c, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (c != FLOP_COVER)
        return;
    c->out = 0;
    snprintf(c->dir, sizeof c->dir, "%s", dir);
    WCHAR wexe[4096];
    DWORD len = GetModuleFileNameW(0, wexe, 4096);
    if (!len || len >= 4096 || !WideCharToMultiByte(CP_UTF8, 0, wexe, -1, c->exe, sizeof c->exe, 0, 0))
        return;
    for (char *p = c->exe; *p; p++)
        if (*p == '\\')
            *p = '/';
    if (c->exe[0] >= 'a' && c->exe[0] <= 'z' && c->exe[1] == ':')
        c->exe[0] -= 32;
    char list[4200];
    snprintf(list, sizeof list, "%s.cover", c->exe);
    FILE *f = fopen(list, "r");
    if (!f)
        return;     /* no list: no report, and the store keeps the whole program */
    size_t cap = 0;
    char line[64];
    c->base = (uintptr_t)GetModuleHandleW(0);
    while (fgets(line, sizeof line, f)) {
        if (c->n == cap) {
            size_t more = cap ? cap * 2 : 4096;
            struct flop_cover_fn *to = mmap(0, more * sizeof *to, PROT_READ | PROT_WRITE,
                                          MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (to == MAP_FAILED) {
                fclose(f);
                c->n = 0;
                return;
            }
            if (c->fns) {
                memcpy(to, c->fns, c->n * sizeof *to);
                munmap(c->fns, cap * sizeof *to);
            }
            c->fns = to;
            cap = more;
        }
        c->fns[c->n].hit = 0;
        c->fns[c->n++].at = c->base + (uintptr_t)strtoull(line, 0, 16);
    }
    fclose(f);
    if (!c->n)
        return;
    qsort(c->fns, c->n, sizeof *c->fns, flop_cover_by_at);
    size_t k = 0;   /* aliases: one address, one stop */
    for (size_t i = 0; i < c->n; i++)
        if (!k || c->fns[k - 1].at != c->fns[i].at)
            c->fns[k++] = c->fns[i];
    c->n = k;
    if (!flop_cover_report(c))
        return;
    extern int main();
    for (size_t i = 0; i < c->n; i++)
        if (c->fns[i].at == (uintptr_t)main) {
            c->fns[i].hit = 1;      /* begun already */
            flop_cover_hex(c->fns[i].at - c->base);
        }
    if (pthread_atfork(0, 0, flop_cover_child) || !AddVectoredExceptionHandler(1, flop_cover_trap)
        || !flop_cover_arm(c)) {
        flop_cover_put("*\n", 2);     /* cannot stop it: count everything */
        CloseHandle(c->out);
        c->out = 0;
    }
}
#else
#define _GNU_SOURCE
#include <fcntl.h>
#include <link.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <ucontext.h>
#include <errno.h>
#include <sys/wait.h>

#ifndef FLOP_SLICE_DEFAULT
/* The game's slice, from its share's NAME, which check/memo/cc.py gives
   as its bytes (FLOP_SLICE_CHARS): no quote in the command line. */
#ifdef FLOP_SLICE_CHARS
static const char flop_slice_default[] = { FLOP_SLICE_CHARS, 0 };
#define FLOP_SLICE_DEFAULT flop_slice_default
#else
#define FLOP_SLICE_DEFAULT ""
#endif
#endif
#include <unistd.h>

struct flop_cover_fn { uintptr_t at; unsigned char was; };
struct flop_cover {
    struct flop_cover_fn *fns;
    size_t n;
    uintptr_t bias;
    int fd;
    char path[4096];
};
#define FLOP_COVER ((struct flop_cover *)0x5f0000000000ull)

static int flop_cover_bias_of(struct dl_phdr_info *info, size_t size, void *data)
{
    (void)size;
    *(uintptr_t *)data = info->dlpi_addr;
    return 1;   /* the first is the program itself */
}

/* The trap calls nothing of the program's, which may itself be stopped:
   a sanitizer's runtime is linked into the program, write and sigaction
   among its interceptors. So its system calls are made here, raw. */
static long flop_cover_sys(long n, long a, long b, long c, long d)
{
    long r;
    register long r10 __asm__("r10") = d;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10) : "rcx", "r11", "memory");
    return r;
}

static void flop_cover_hex(int fd, uintptr_t a)
{
    char line[24], rev[20];
    int n = 0;
    do {
        rev[n++] = "0123456789abcdef"[a & 15];
        a >>= 4;
    } while (a);
    for (int i = 0; i < n; i++)
        line[i] = rev[n - 1 - i];
    line[n] = '\n';
    flop_cover_sys(1, fd, (long)line, n + 1, 0);    /* write */
}

static void flop_cover_trap(int sig, siginfo_t *si, void *ctx)
{
    (void)sig;
    (void)si;
    struct flop_cover *c = FLOP_COVER;
    ucontext_t *uc = ctx;
    uintptr_t ip = (uintptr_t)uc->uc_mcontext.gregs[REG_RIP] - 1;
    size_t lo = 0, hi = c->n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (c->fns[mid].at < ip)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == c->n || c->fns[lo].at != ip) {
        long dfl[4] = { 0, 0, 0, 0 };  /* not ours: as if we were not here (rt_sigaction, SIG_DFL) */
        flop_cover_sys(13, SIGTRAP, (long)dfl, 0, 8);
        return;
    }
    *(volatile unsigned char *)ip = c->fns[lo].was;
    uc->uc_mcontext.gregs[REG_RIP] = (greg_t)ip;
    if (c->fd >= 0)
        flop_cover_hex(c->fd, ip - c->bias);
}

static int flop_cover_by_at(const void *a, const void *b)
{
    uintptr_t x = ((const struct flop_cover_fn *)a)->at, y = ((const struct flop_cover_fn *)b)->at;
    return x < y ? -1 : x > y;
}

static int flop_cover_on(void)
{
    /* Its mapping is there (msync fails on memory that is not mapped) and it reports. */
    return getenv("FLOP_READS") && !msync(FLOP_COVER, 4096, MS_ASYNC) && *(volatile int *)&FLOP_COVER->fd >= 0;
}

/* Beside a state a program keeps (path): what this run entered so far. */
int flop_cover_save(const char *path)
{
    struct flop_cover *c = FLOP_COVER;
    char to[4200], tmp[4300], line[4200];
    int first = 1;
    if (!getenv("FLOP_READS"))
        return 0;   /* not watched: no list, and whoever takes the state up counts everything */
    if (!flop_cover_on())
        return 0;
    snprintf(to, sizeof to, "%s.ran", path);
    snprintf(tmp, sizeof tmp, "%s.%ld", to, (long)getpid());
    FILE *in = fopen(c->path, "r"), *out = fopen(tmp, "w");
    if (!in || !out) {
        if (in)
            fclose(in);
        if (out)
            fclose(out);
        return 1;
    }
    while (fgets(line, sizeof line, in)) {
        if (!first)
            fputs(line, out);
        first = 0;
    }
    fclose(in);
    if (fclose(out) || rename(tmp, to)) {
        remove(tmp);
        return 1;
    }
    return 0;
}

/* A state was taken up (path): what made it counts as entered. */
void flop_cover_load(const char *path)
{
    struct flop_cover *c = FLOP_COVER;
    char from[4200], line[64];
    if (!getenv("FLOP_READS") || !flop_cover_on())
        return;
    snprintf(from, sizeof from, "%s.ran", path);
    FILE *f = fopen(from, "r");
    if (!f) {
        if (write(c->fd, "*\n", 2) < 0) {
            /* the report is then short of its last word: the store keeps nothing */
        }
        return;
    }
    while (fgets(line, sizeof line, f))
        if (line[0] != '\n' && write(c->fd, line, strlen(line)) < 0)
            break;
    fclose(f);
}

/* A harness run straight from a shell (by hand, or by a replay)
   would compete with its person's own programs at an app's weight: so,
   outside the game's slice ($FLOP_SLICE, else the share's NAME, which
   check/memo/cc.py compiles this with as FLOP_SLICE_CHARS) and outside any
   check (FLOP_TRACED, FLOP_SLICED), it moves itself there first, a
   scope of its own, as the game's tools do; with no systemd, or if the move
   fails, it runs where it is. Into the work slice inside it
   (NAME-work.slice), never the slice itself, which is main's check's own
   ground: there each stood beside main's check at the weight of the
   whole work slice, and out of reach of what holds that slice back
   while main's check runs (four of them took 2.3 processors). */
__attribute__((constructor(101))) static void flop_into_slice(void)
{
    char cg[512] = "", unit[64], pid[24];
    const char *slice = getenv("FLOP_SLICE");
    if (!slice || !*slice)
        slice = FLOP_SLICE_DEFAULT;
    FILE *f;

    if (!*slice || strlen(slice) > 48 || getenv("FLOP_TRACED") || getenv("FLOP_SLICED") ||
        !(f = fopen("/proc/self/cgroup", "r")))
        return;
    if (!fgets(cg, sizeof cg, f))
        cg[0] = 0;
    fclose(f);
    char want[96];
    snprintf(want, sizeof want, "/%s.slice/", slice);
    if (!cg[0] || strstr(cg, want) || !strstr(cg, "/user@"))
        return;
    snprintf(pid, sizeof pid, "%ld", (long)getpid());
    snprintf(unit, sizeof unit, "%s-%ld.scope", slice, (long)getpid());
    snprintf(want, sizeof want, "/%s-work.slice", slice);
    pid_t child = fork();
    if (child == 0) {
        int null = open("/dev/null", O_WRONLY);
        if (null >= 0) {
            dup2(null, 1);
            dup2(null, 2);
        }
        if (getenv("FLOP_USER_BUS"))     /* the tools give helpers no bus (the game's share): busctl the user's */
            setenv("DBUS_SESSION_BUS_ADDRESS", getenv("FLOP_USER_BUS"), 1);
        execlp("busctl", "busctl", "--user", "call", "org.freedesktop.systemd1", "/org/freedesktop/systemd1",
               "org.freedesktop.systemd1.Manager", "StartTransientUnit", "ssa(sv)a(sa(sv))", unit, "fail", "3",
               "PIDs", "au", "1", pid, "Slice", "s", want + 1, "Description", "s", "a harness run by hand",
               "0", (char *)NULL);
        _exit(127);
    }
    if (child > 0) {
        int st;
        while (waitpid(child, &st, 0) < 0 && errno == EINTR)
            ;
    }
    setenv("FLOP_SLICED", "1", 1);  /* what it starts is there with it */
}

__attribute__((constructor(102))) static void flop_cover_start(void)
{
    const char *dir = getenv("FLOP_READS");
    if (!dir || strlen(dir) + 32 > sizeof FLOP_COVER->path)
        return;
    struct flop_cover *c = mmap(FLOP_COVER, sizeof *c, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (c != FLOP_COVER) {
        if (c != MAP_FAILED)
            munmap(c, sizeof *c);
        return;
    }
    c->fd = -1;
    char exe[4096], list[4200];
    ssize_t len = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (len <= 0)
        return;
    exe[len] = 0;
    snprintf(list, sizeof list, "%s.cover", exe);
    FILE *f = fopen(list, "r");
    if (!f)
        return;     /* no list: no report, and the store keeps the whole program */
    size_t cap = 0;
    char line[64];
    while (fgets(line, sizeof line, f)) {
        if (c->n == cap) {
            size_t more = cap ? cap * 2 : 4096;
            struct flop_cover_fn *to = mmap(0, more * sizeof *to, PROT_READ | PROT_WRITE,
                                          MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (to == MAP_FAILED) {
                fclose(f);
                c->n = 0;
                return;
            }
            if (c->fns) {
                memcpy(to, c->fns, c->n * sizeof *to);
                munmap(c->fns, cap * sizeof *to);
            }
            c->fns = to;
            cap = more;
        }
        c->fns[c->n++].at = (uintptr_t)strtoull(line, 0, 16);
    }
    fclose(f);
    if (!c->n)
        return;
    dl_iterate_phdr(flop_cover_bias_of, &c->bias);
    qsort(c->fns, c->n, sizeof *c->fns, flop_cover_by_at);
    size_t m = 0;   /* aliases: one address, one stop */
    for (size_t i = 0; i < c->n; i++)
        if (!m || c->fns[m - 1].at != c->fns[i].at)
            c->fns[m++] = c->fns[i];
    c->n = m;

    snprintf(c->path, sizeof c->path, "%s/x%ld", dir, (long)getpid());
    int out = open(c->path, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0644);
    if (out < 0)
        return;
    long page = sysconf(_SC_PAGESIZE);
    for (size_t i = 0; i < c->n; i++)
        c->fns[i].at += c->bias;
    /* The code's pages writable, a run of pages at a time. */
    uintptr_t lo = 0, hi = 0;
    for (size_t i = 0; i <= c->n; i++) {
        uintptr_t a = i < c->n ? c->fns[i].at & ~(uintptr_t)(page - 1) : 0;
        if (i < c->n && hi && a <= hi) {
            hi = a + (uintptr_t)page;
            continue;
        }
        if (hi && flop_cover_sys(10, (long)lo, (long)(hi - lo), PROT_READ | PROT_WRITE | PROT_EXEC, 0)) {
            close(out);     /* cannot stop the program: say nothing at all */
            unlink(c->path);
            return;
        }
        lo = a;
        hi = a + (uintptr_t)page;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = flop_cover_trap;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGTRAP, &sa, 0) || dprintf(out, "X %s\n", exe) < 0) {
        close(out);
        unlink(c->path);
        return;
    }
    c->fd = out;
    for (size_t i = 0; i < c->n; i++) {
        volatile unsigned char *at = (volatile unsigned char *)c->fns[i].at;
        c->fns[i].was = *at;
        *at = 0xCC;
    }
}
#endif
