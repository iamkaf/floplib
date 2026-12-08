/* check/memo/trace: run a command and write down every file it looks at.

    trace LOG command [args ...]
    trace -c FILE command [args ...]

Runs the command, and every process it starts, under a seccomp filter
that hands the tracer each system call that names a path (and getdents,
which lists a directory) before it runs: seccomp's user notification, not
ptrace, so a program that traces itself (LeakSanitizer does) still can.
For each the tracer writes one line to LOG and lets the call go on, so
what it records is the file as the call found it:

    r PID STAT PATH    opened to read, or run
    s PID STAT PATH    looked at: its kind, size or times asked, or whether it is there
    l PID STAT PATH    the same, without following a last symbolic link
    k PID STAT PATH    opened to write without truncating it: what was there may be kept
    d PID NAMES PATH   a directory listed: its names, sorted, between slashes
    w PID - PATH       created, written, renamed, removed or changed
    x PID PPID PATH    to be run (an execve, before it runs: it may fail)
    f PID PPID -       a process heard from for the first time, and its parent
    n - COUNT -        the last line: the instructions the command and every
                       process it started ran in user space, all told, from
                       one hardware counter they inherit ("-" where there is
                       none): the work itself, which a busy machine does not
                       stretch as it stretches processor seconds

PID is the process that asked, so the store can tell whose look was whose
(check/memo/cc's compilers, a program's runs: check/memo/ran.py); the f
lines make the tree of them.

A change that needs the path to be there (chmod, truncate, rmdir and the
like) is an s line, then a w line.

STAT is "dev:ino:size:mtime_ns:ctime_ns:mode" of the path at that moment,
or "-" when there was nothing there. PATH is absolute, from the process's
directory or the directory a descriptor names, with "." and ".." taken out
by their spelling. check/memo/memo.py turns the lines into a step's inputs
and outputs. With -c it traces nothing and only counts: FILE gets the n
line alone (a check counts its build so), and the command
stays in the tracer's process group. Waits until every process the command started has ended, and
exits as the command did; told to stop (TERM, INT, HUP), it kills them all
and exits 124. x86-64 Linux 5.9 or later; never ships. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/perf_event.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef SYS_openat2
#define SYS_openat2 437
#endif
#ifndef SYS_faccessat2
#define SYS_faccessat2 439
#endif
#ifndef SYS_fchmodat2
#define SYS_fchmodat2 452
#endif

static FILE *log_file;

/* How a call's path is found and what the call does with it. */
enum { READ = 1, LREAD, CONTENT, KEEPS, WRITE, CHANGE, OPEN, LIST };
struct call { long nr; int dirfd, path, how, flags; int dirfd2, path2, how2; };
/* dirfd: the argument holding the directory descriptor, or -1 for the
   process's directory. flags: the argument holding AT_ flags, or -1. */
static const struct call calls[] = {
    { SYS_open, -1, 0, OPEN, 1, 0, 0, 0 },
    { SYS_openat, 0, 1, OPEN, 2, 0, 0, 0 },
    { SYS_openat2, 0, 1, OPEN, -2, 0, 0, 0 },
    { SYS_creat, -1, 0, WRITE, -1, 0, 0, 0 },
    { SYS_stat, -1, 0, READ, -1, 0, 0, 0 },
    { SYS_lstat, -1, 0, LREAD, -1, 0, 0, 0 },
    { SYS_newfstatat, 0, 1, READ, 3, 0, 0, 0 },
    { SYS_statx, 0, 1, READ, 2, 0, 0, 0 },
    { SYS_access, -1, 0, READ, -1, 0, 0, 0 },
    { SYS_faccessat, 0, 1, READ, -1, 0, 0, 0 },
    { SYS_faccessat2, 0, 1, READ, 3, 0, 0, 0 },
    { SYS_readlink, -1, 0, LREAD, -1, 0, 0, 0 },
    { SYS_readlinkat, 0, 1, LREAD, -1, 0, 0, 0 },
    { SYS_execve, -1, 0, CONTENT, -1, 0, 0, 0 },
    { SYS_execveat, 0, 1, CONTENT, 4, 0, 0, 0 },
    { SYS_getdents, 0, -1, LIST, -1, 0, 0, 0 },
    { SYS_getdents64, 0, -1, LIST, -1, 0, 0, 0 },
    { SYS_truncate, -1, 0, CHANGE, -1, 0, 0, 0 },
    { SYS_rename, -1, 0, WRITE, -1, -1, 1, WRITE },
    { SYS_renameat, 0, 1, WRITE, -1, 2, 3, WRITE },
    { SYS_renameat2, 0, 1, WRITE, -1, 2, 3, WRITE },
    { SYS_mkdir, -1, 0, WRITE, -1, 0, 0, 0 },
    { SYS_mkdirat, 0, 1, WRITE, -1, 0, 0, 0 },
    { SYS_rmdir, -1, 0, CHANGE, -1, 0, 0, 0 },
    { SYS_unlink, -1, 0, WRITE, -1, 0, 0, 0 },
    { SYS_unlinkat, 0, 1, WRITE, -1, 0, 0, 0 },
    { SYS_link, -1, 0, READ, -1, -1, 1, WRITE },
    { SYS_linkat, 0, 1, READ, -1, 2, 3, WRITE },
    { SYS_symlink, -1, 1, WRITE, -1, 0, 0, 0 },
    { SYS_symlinkat, 1, 2, WRITE, -1, 0, 0, 0 },
    { SYS_chmod, -1, 0, CHANGE, -1, 0, 0, 0 },
    { SYS_fchmodat, 0, 1, CHANGE, -1, 0, 0, 0 },
    { SYS_fchmodat2, 0, 1, CHANGE, -1, 0, 0, 0 },
    { SYS_chown, -1, 0, CHANGE, -1, 0, 0, 0 },
    { SYS_lchown, -1, 0, CHANGE, -1, 0, 0, 0 },
    { SYS_fchownat, 0, 1, CHANGE, -1, 0, 0, 0 },
    { SYS_mknod, -1, 0, WRITE, -1, 0, 0, 0 },
    { SYS_mknodat, 0, 1, WRITE, -1, 0, 0, 0 },
    { SYS_utime, -1, 0, CHANGE, -1, 0, 0, 0 },
    { SYS_utimes, -1, 0, CHANGE, -1, 0, 0, 0 },
    { SYS_futimesat, 0, 1, CHANGE, -1, 0, 0, 0 },
    { SYS_utimensat, 0, 1, CHANGE, -1, 0, 0, 0 },
};
#define NCALLS (sizeof calls / sizeof calls[0])

static void die(const char *what)
{
    perror(what);
    exit(127);
}

/* The string at addr in pid's memory, at most PATH_MAX bytes. */
static int peek_string(pid_t pid, unsigned long addr, char *out)
{
    size_t got = 0;
    while (got < PATH_MAX - 1) {
        /* Read up to the end of the page, so as not to cross into one that is not mapped. */
        size_t want = 4096 - ((addr + got) & 4095);
        if (want > PATH_MAX - 1 - got)
            want = PATH_MAX - 1 - got;
        struct iovec local = { out + got, want }, remote = { (void *)(addr + got), want };
        ssize_t n = process_vm_readv(pid, &local, 1, &remote, 1, 0);
        if (n <= 0)
            return -1;
        if (memchr(out + got, 0, (size_t)n))
            return 0;
        got += (size_t)n;
    }
    out[PATH_MAX - 1] = 0;
    return 0;
}

static int proc_link(pid_t pid, const char *what, char *out)
{
    char p[64];
    snprintf(p, sizeof p, "/proc/%d/%s", pid, what);
    ssize_t n = readlink(p, out, PATH_MAX - 1);
    if (n < 0)
        return -1;
    out[n] = 0;
    return 0;
}

/* "a/./b/../c" to "a/c", in place; path is absolute. */
static void tidy(char *path)
{
    char *parts[PATH_MAX / 2];
    int n = 0;
    char *save, *t;
    char buf[PATH_MAX * 2];
    strcpy(buf, path);
    for (t = strtok_r(buf, "/", &save); t; t = strtok_r(0, "/", &save)) {
        if (!strcmp(t, "."))
            continue;
        if (!strcmp(t, "..")) {
            if (n)
                n--;
            continue;
        }
        parts[n++] = t;
    }
    char *o = path;
    if (!n)
        *o++ = '/';
    for (int i = 0; i < n; i++) {
        size_t len = strlen(parts[i]);
        *o++ = '/';
        memcpy(o, parts[i], len);
        o += len;
    }
    *o = 0;
}

/* The absolute path of the path argument at addr, from the directory dirfd
   names (AT_FDCWD, or -1 for none: the process's own directory). */
static int resolve(pid_t pid, long dirfd, unsigned long addr, char *out)
{
    char rel[PATH_MAX], base[PATH_MAX];
    if (!addr || peek_string(pid, addr, rel))
        return -1;
    if (rel[0] == '/') {
        strcpy(out, rel);
    } else {
        if (dirfd == AT_FDCWD || dirfd == -1) {
            if (proc_link(pid, "cwd", base))
                return -1;
        } else {
            char what[32];
            snprintf(what, sizeof what, "fd/%d", (int)dirfd);
            if (proc_link(pid, what, base))
                return -1;
        }
        if (!rel[0]) {
            strcpy(out, base);  /* AT_EMPTY_PATH: the descriptor itself */
        } else if (snprintf(out, PATH_MAX * 2, "%s/%s", base, rel) >= PATH_MAX * 2) {
            return -1;
        }
    }
    tidy(out);
    return 0;
}

static void put_stat(pid_t pid, char how, const char *path)
{
    struct stat st;
    int r = how == 'l' ? lstat(path, &st) : stat(path, &st);
    if (r)
        fprintf(log_file, "%c\t%d\t-\t%s\n", how, (int)pid, path);
    else
        fprintf(log_file, "%c\t%d\t%llu:%llu:%lld:%lld%09ld:%lld%09ld:%o\t%s\n", how, (int)pid,
                (unsigned long long)st.st_dev, (unsigned long long)st.st_ino,
                (long long)st.st_size, (long long)st.st_mtim.tv_sec, st.st_mtim.tv_nsec,
                (long long)st.st_ctim.tv_sec, st.st_ctim.tv_nsec, (unsigned)st.st_mode, path);
}

static int by_name(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static void put_listing(pid_t pid, const char *path)
{
    DIR *d = opendir(path);
    if (!d) {
        fprintf(log_file, "d\t%d\t-\t%s\n", (int)pid, path);
        return;
    }
    size_t n = 0, cap = 64;
    char **names = malloc(cap * sizeof *names);
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (n == cap)
            names = realloc(names, (cap *= 2) * sizeof *names);
        names[n++] = strdup(e->d_name);
    }
    closedir(d);
    qsort(names, n, sizeof *names, by_name);
    fprintf(log_file, "d\t%d\t/", (int)pid);
    for (size_t i = 0; i < n; i++) {
        for (const char *c = names[i]; *c; c++)
            fputc(*c == '\t' || *c == '\n' ? '?' : *c, log_file);
        fputc('/', log_file);
        free(names[i]);
    }
    free(names);
    fprintf(log_file, "\t%s\n", path);
}

/* Directories already listed: only the first listing of each is what the
   command found; a later one may show what it made itself. */
static char **listed;
static size_t nlisted, caplisted;

static int seen_listing(const char *path)
{
    for (size_t i = 0; i < nlisted; i++)
        if (!strcmp(listed[i], path))
            return 1;
    if (nlisted == caplisted)
        listed = realloc(listed, (caplisted = caplisted ? caplisted * 2 : 64) * sizeof *listed);
    listed[nlisted++] = strdup(path);
    return 0;
}

static void one(pid_t pid, int how, long dirfd, unsigned long addr, long flags)
{
    char path[PATH_MAX * 2];
    if (resolve(pid, dirfd, addr, path))
        return;
    if (how == READ && flags >= 0 && (flags & AT_SYMLINK_NOFOLLOW))
        how = LREAD;
    if (how == CHANGE)
        put_stat(pid, 'l', path);
    if (how == WRITE || how == CHANGE)
        fprintf(log_file, "w\t%d\t-\t%s\n", (int)pid, path);
    else
        put_stat(pid, how == LREAD ? 'l' : how == CONTENT ? 'r' : how == KEEPS ? 'k' : 's', path);
}

/* A process's parent, from /proc: 0 when it cannot be told. */
static long parent_of(pid_t pid)
{
    char p[64], buf[512];
    snprintf(p, sizeof p, "/proc/%d/stat", (int)pid);
    FILE *f = fopen(p, "r");
    if (!f)
        return 0;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    char *e = strrchr(buf, ')');
    long ppid = 0;
    if (!e || sscanf(e + 1, " %*c %ld", &ppid) != 1)
        return 0;
    return ppid;
}

/* The processes told of (an f line): a set, open addressing. */
static pid_t *told;
static size_t ntold, captold;

static void tell(pid_t pid)
{
    if (ntold * 2 >= captold) {
        size_t cap = captold ? captold * 2 : 1024;
        pid_t *t = calloc(cap, sizeof *t);
        for (size_t i = 0; i < captold; i++)
            if (told[i])
                for (size_t h = (size_t)told[i] * 2654435761u % cap;; h = (h + 1) % cap)
                    if (!t[h]) {
                        t[h] = told[i];
                        break;
                    }
        free(told);
        told = t;
        captold = cap;
    }
    for (size_t h = (size_t)pid * 2654435761u % captold;; h = (h + 1) % captold) {
        if (told[h] == pid)
            return;
        if (!told[h]) {
            told[h] = pid;
            ntold++;
            fprintf(log_file, "f\t%d\t%ld\t-\n", (int)pid, parent_of(pid));
            return;
        }
    }
}

static void on_call(pid_t pid, long nr, const uint64_t *a)
{
    for (size_t i = 0; i < NCALLS; i++) {
        const struct call *c = &calls[i];
        if (c->nr != nr)
            continue;
        long dirfd = c->dirfd < 0 ? -1 : (long)(int)a[c->dirfd];
        if (c->how == LIST) {
            char what[32], path[PATH_MAX];
            snprintf(what, sizeof what, "fd/%d", (int)a[0]);
            if (!proc_link(pid, what, path) && path[0] == '/' && !seen_listing(path))
                put_listing(pid, path);
            return;
        }
        if (c->how == OPEN) {
            long fl;
            if (c->flags == -2) {   /* openat2: struct open_how, flags first */
                uint64_t f64 = 0;
                struct iovec local = { &f64, 8 }, remote = { (void *)a[2], 8 };
                if (process_vm_readv(pid, &local, 1, &remote, 1, 0) != 8)
                    return;
                fl = (long)f64;
            } else {
                fl = (long)a[c->flags];
            }
            /* O_PATH opens nothing to read or write: a look, as stat is
               (cp opens what it replaces so first, to see if it is a
               directory). */
            int look = (fl & O_PATH) ? READ : CONTENT;
            int writes = !(fl & O_PATH) && ((fl & O_ACCMODE) != O_RDONLY || (fl & (O_CREAT | O_TRUNC)) ||
                         (fl & O_TMPFILE) == O_TMPFILE);
            /* A write that keeps what was there reads it too: anything but
               a truncation or a file that must be new. 'k', not 'r': cp, say,
               opens what it replaces so, and truncates it itself. */
            if (writes && !(fl & O_TRUNC) && (fl & (O_CREAT | O_EXCL)) != (O_CREAT | O_EXCL) &&
                (fl & O_TMPFILE) != O_TMPFILE)
                one(pid, KEEPS, dirfd, a[c->path], -1);
            one(pid, writes ? WRITE : look, dirfd, a[c->path], -1);
            return;
        }
        long flags = c->flags < 0 ? -1 : (long)a[c->flags];
        if (c->nr == SYS_statx || c->nr == SYS_newfstatat || c->nr == SYS_execveat) {
            char rel[2];
            if (flags >= 0 && (flags & AT_EMPTY_PATH) &&
                (!a[c->path] || (!peek_string(pid, a[c->path], rel) && !rel[0])))
                return;  /* a descriptor's own: already opened, and recorded then */
        }
        one(pid, c->how, dirfd, a[c->path], flags);
        if (c->nr == SYS_execve || c->nr == SYS_execveat) {
            char path[PATH_MAX * 2];
            if (!resolve(pid, dirfd, a[c->path], path))
                fprintf(log_file, "x\t%d\t%ld\t%s\n", (int)pid, parent_of(pid), path);
        }
        if (c->how2)
            one(pid, c->how2, c->dirfd2 < 0 ? -1 : (long)(int)a[c->dirfd2], a[c->path2], -1);
        return;
    }
}

/* The filter: the calls above go to the tracer, the rest run. Returns the
   descriptor the tracer hears them on. */
static int filter(void)
{
    struct sock_filter f[NCALLS + 6];
    size_t n = 0;
    f[n++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch));
    f[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0);
    f[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    f[n++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr));
    for (size_t i = 0; i < NCALLS; i++)
        f[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (unsigned)calls[i].nr,
                                              (unsigned char)(NCALLS - i), 0);
    f[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    f[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_USER_NOTIF);
    struct sock_fprog prog = { (unsigned short)n, f };
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0))
        die("trace: no_new_privs");
    int fd = (int)syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_NEW_LISTENER, &prog);
    if (fd < 0)
        die("trace: seccomp");
    return fd;
}

static void send_fd(int sock, int fd)
{
    char data = 0, ctl[CMSG_SPACE(sizeof(int))];
    struct iovec io = { &data, 1 };
    struct msghdr m = { .msg_iov = &io, .msg_iovlen = 1, .msg_control = ctl, .msg_controllen = sizeof ctl };
    struct cmsghdr *c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(c), &fd, sizeof fd);
    if (sendmsg(sock, &m, 0) != 1)
        die("trace: sendmsg");
}

static int recv_fd(int sock)
{
    char data, ctl[CMSG_SPACE(sizeof(int))];
    struct iovec io = { &data, 1 };
    struct msghdr m = { .msg_iov = &io, .msg_iovlen = 1, .msg_control = ctl, .msg_controllen = sizeof ctl };
    if (recvmsg(sock, &m, 0) != 1)
        return -1;
    struct cmsghdr *c = CMSG_FIRSTHDR(&m);
    int fd;
    if (!c || c->cmsg_type != SCM_RIGHTS)
        return -1;
    memcpy(&fd, CMSG_DATA(c), sizeof fd);
    return fd;
}

/* Every process heard from, so that a tracer told to stop takes them all
   down with it, wherever they went. */
static pid_t *pids;
static size_t npids, cappids;
static pid_t child;

static void heard(pid_t pid)
{
    for (size_t i = npids; i-- > 0 && i + 64 >= npids;)
        if (pids[i] == pid)
            return;
    if (npids == cappids)
        pids = realloc(pids, (cappids = cappids ? cappids * 2 : 256) * sizeof *pids);
    pids[npids++] = pid;
}

static void stop(int sig)
{
    (void)sig;
    if (child > 0)
        kill(-child, SIGKILL);
    for (size_t i = 0; i < npids; i++)
        kill(pids[i], SIGKILL);
    _exit(124);
}

/* A counter of user-space instructions, opened on the tracer itself but
   off, and turned on by the exec of the child that inherits it (and so for
   every process the child starts): the tracer's own work, every system call
   it is handed, is never counted. Read, it sums the children still running
   and those that have ended. -1 where the machine has none. */
static int counter_open(void)
{
    struct perf_event_attr a;
    memset(&a, 0, sizeof a);
    a.size = sizeof a;
    a.type = PERF_TYPE_HARDWARE;
    a.config = PERF_COUNT_HW_INSTRUCTIONS;
    a.disabled = 1;
    a.enable_on_exec = 1;
    a.inherit = 1;
    a.exclude_kernel = 1;
    a.exclude_hv = 1;
    return (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, PERF_FLAG_FD_CLOEXEC);
}

/* The n line, the counter's last word, to the log. */
static void counted(int counter)
{
    uint64_t done = 0;
    if (counter >= 0 && read(counter, &done, sizeof done) == (ssize_t)sizeof done)
        fprintf(log_file, "n\t-\t%llu\t-\n", (unsigned long long)done);
    else
        fprintf(log_file, "n\t-\t-\t-\n");
}

static int count_only(char **argv)
{
    log_file = fopen(argv[0], "w");
    if (!log_file)
        die(argv[0]);
    int counter = counter_open();
    child = fork();
    if (child < 0)
        die("trace: fork");
    if (!child) {
        execvp(argv[1], argv + 1);
        die(argv[1]);
    }
    int st, status = 127;
    while (waitpid(child, &st, 0) < 0)
        if (errno != EINTR)
            die("trace: waitpid");
    status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
    counted(counter);
    fclose(log_file);
    return status;
}

int main(int argc, char **argv)
{
    if (argc < 3 || (!strcmp(argv[1], "-c") && argc < 4)) {
        fprintf(stderr, "usage: trace LOG command [args ...] | trace -c FILE command [args ...]\n");
        return 127;
    }
    if (!strcmp(argv[1], "-c"))
        return count_only(argv + 2);
    log_file = fopen(argv[1], "w");
    if (!log_file)
        die(argv[1]);
    setvbuf(log_file, 0, _IOFBF, 1 << 16);
    int counter = counter_open();
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv))
        die("trace: socketpair");
    child = fork();
    if (child < 0)
        die("trace: fork");
    if (!child) {
        close(sv[0]);
        setpgid(0, 0);
        int fd = filter();
        send_fd(sv[1], fd);
        close(fd);
        close(sv[1]);
        execvp(argv[2], argv + 2);
        die(argv[2]);
    }
    close(sv[1]);
    signal(SIGTERM, stop);
    signal(SIGINT, stop);
    signal(SIGHUP, stop);
    int listener = recv_fd(sv[0]);
    close(sv[0]);
    if (listener < 0)
        die("trace: no listener");
    int pidfd = (int)syscall(SYS_pidfd_open, child, 0);
    if (pidfd < 0)
        die("trace: pidfd_open");
    struct seccomp_notif_sizes sizes;
    if (syscall(SYS_seccomp, SECCOMP_GET_NOTIF_SIZES, 0, &sizes))
        die("trace: notif sizes");
    struct seccomp_notif *req = calloc(1, sizes.seccomp_notif > sizeof *req ? sizes.seccomp_notif : sizeof *req);
    struct seccomp_notif_resp *resp = calloc(1, sizes.seccomp_notif_resp > sizeof *resp ? sizes.seccomp_notif_resp : sizeof *resp);
    int status = 127, reaped = 0;
    for (;;) {
        struct pollfd p[2] = { { listener, POLLIN, 0 }, { pidfd, POLLIN, 0 } };
        if (poll(p, reaped ? 1 : 2, -1) < 0) {
            if (errno == EINTR)
                continue;
            die("trace: poll");
        }
        if (!reaped && (p[1].revents & POLLIN)) {
            int st;
            if (waitpid(child, &st, 0) == child) {
                status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
                reaped = 1;
            }
        }
        if (p[0].revents & POLLIN) {
            memset(req, 0, sizes.seccomp_notif);
            if (ioctl(listener, SECCOMP_IOCTL_NOTIF_RECV, req) == 0) {
                heard((pid_t)req->pid);
                tell((pid_t)req->pid);
                on_call((pid_t)req->pid, req->data.nr, (const uint64_t *)req->data.args);
                memset(resp, 0, sizes.seccomp_notif_resp);
                resp->id = req->id;
                resp->flags = SECCOMP_USER_NOTIF_FLAG_CONTINUE;
                ioctl(listener, SECCOMP_IOCTL_NOTIF_SEND, resp);   /* gone already: no matter */
            }
        } else if (p[0].revents & (POLLHUP | POLLERR)) {
            if (reaped)
                break;  /* every process with the filter has ended */
            /* Hung up with the command still to be reaped: wait for it. */
            int st;
            if (waitpid(child, &st, 0) == child)
                status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
            break;
        }
    }
    counted(counter);
    fclose(log_file);
    return status;
}
