/* check/memo/client.c: check/memo/cc's client. Hands the compile to the
 * server of check/memo/cc.py kept warm for this worktree (serve() there),
 * with this process's standard files, directory and environment, and exits
 * with its status: no interpreter starts for a compile.
 *
 *     client MEMO-DIR [cc's arguments ...]
 *
 * The server is named by what it would run: the real directory, the
 * code's files by their stat, and the store; a change to the code is a new
 * server, and the old one goes when idle. None there: it starts one, in
 * the game's slice ($FLOP_SLICE, by systemd-run) when it names one, else
 * on its own, and waits for it. The server runs at the caller's nice, which
 * systemd-run would drop: passed on when it is above 0, since a user's
 * manager may not be let below it, and part of the server's name, so a
 * build under nice never compiles in a server started without it. Anything
 * that goes wrong on the way: the compile runs here, as the command alone
 * (python3 MEMO-DIR/cc.py). Built by check/memo/cc, into the store. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static char dir[PATH_MAX], code[PATH_MAX + 16];
static char **args;
static int nargs;

static uint64_t h = 1469598103934665603ULL;     /* FNV-1a */
static void mix(const void *p, size_t n) {
    const unsigned char *c = p;
    while (n--) {
        h ^= *c++;
        h *= 1099511628211ULL;
    }
}

static void alone(void) {       /* the compile, here */
    char **v = calloc(nargs + 3, sizeof *v);
    v[0] = "python3";
    v[1] = code;
    memcpy(v + 2, args, nargs * sizeof *v);
    execvp("python3", v);
    perror("check/memo/cc: python3");
    _exit(127);
}

static void stamp(const char *name) {
    char p[PATH_MAX + 32];
    struct stat st;
    if (name[0] == '/')
        snprintf(p, sizeof p, "%s", name);
    else
        snprintf(p, sizeof p, "%s/%s", dir, name);
    if (stat(p, &st) != 0)
        alone();
    mix(&st.st_ino, sizeof st.st_ino);
    mix(&st.st_size, sizeof st.st_size);
    mix(&st.st_mtim, sizeof st.st_mtim);
}

static const char *const ENVS[] = {"FLOP_STORE", "XDG_CACHE_HOME", "HOME", "FLOP_SLICE",
                                   "XDG_CONFIG_HOME", "XDG_RUNTIME_DIR", "FLOP_MANIFEST", "FLOP_SHARE_FILE"};
#define NENVS (int)(sizeof ENVS / sizeof *ENVS)

static int nice_;               /* this process's */

static void start(const char *name) {
    pid_t p = fork();
    if (p != 0) {
        if (p > 0)
            waitpid(p, NULL, 0);
        return;
    }
    if (fork() != 0)            /* the grandchild starts it, nobody's child */
        _exit(0);
    setsid();
    int null = open("/dev/null", O_RDWR);
    dup2(null, 0);
    dup2(null, 1);
    dup2(null, 2);
    char unit[64];
    snprintf(unit, sizeof unit, "--unit=flop-cc-%016llx", (unsigned long long)h);
    const char *slice = getenv("FLOP_SLICE");
    static char sliced[96], niced[32];
    char *v[32];
    int n = 0;
    v[n++] = "systemd-run";
    v[n++] = "--user";
    v[n++] = "--quiet";
    v[n++] = "--collect";
    if (slice && *slice && strlen(slice) < 64) {
        snprintf(sliced, sizeof sliced, "--slice=%s.slice", slice);
        v[n++] = sliced;
    }
    v[n++] = "--property=LimitCORE=1";
    if (nice_ > 0) {
        snprintf(niced, sizeof niced, "--property=Nice=%d", nice_);
        v[n++] = niced;
    }
    v[n++] = unit;
    static char envs[NENVS][PATH_MAX + 32];
    for (int i = 0; i < NENVS; i++) {
        const char *e = getenv(ENVS[i]);
        if (e) {
            snprintf(envs[i], sizeof envs[i], "--setenv=%s=%s", ENVS[i], e);
            v[n++] = envs[i];
        }
    }
    v[n++] = "python3";
    v[n++] = code;
    v[n++] = "--serve";
    v[n++] = (char *)name;
    v[n] = NULL;
    pid_t r = fork();
    if (r == 0) {
        execvp("systemd-run", v);
        _exit(127);
    }
    int st = 0;
    if (r > 0 && waitpid(r, &st, 0) == r && WIFEXITED(st) && WEXITSTATUS(st) != 127)
        _exit(0);               /* started, or another client's start won */
    execvp("python3", v + n - 4);               /* no systemd: on its own */
    _exit(127);
}

static int dial(const struct sockaddr_un *a, socklen_t len) {
    int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0)
        return -1;
    if (connect(s, (const struct sockaddr *)a, len) == 0)
        return s;
    close(s);
    return -1;
}

static int put(int s, const char *p, size_t n) {
    while (n) {
        ssize_t w = write(s, p, n);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            return -1;
        p += w;
        n -= w;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2)
        return 2;
    struct rlimit one = {1, 1};         /* no core, so no crash notice on the desktop (the game's share, check/share.py) */
    setrlimit(RLIMIT_CORE, &one);
    args = argv + 2;
    nargs = argc - 2;
    if (!realpath(argv[1], dir))
        return 127;
    snprintf(code, sizeof code, "%s/cc.py", dir);
    if (getenv("FLOP_TRACED"))
        alone();
    mix(dir, strlen(dir));
    stamp("cc.py");
    stamp("memo.py");
    stamp("ran.py");
    stamp("../share.py");
    stamp("../flopgame.py");
    stamp("../port.py");
    if (getenv("FLOP_SHARE_FILE"))      /* the game's own share, which the server imports */
        stamp(getenv("FLOP_SHARE_FILE"));
    nice_ = getpriority(PRIO_PROCESS, 0);
    if (nice_ > 0)
        mix(&nice_, sizeof nice_);
    for (int i = 0; i < NENVS; i++) {
        const char *e = getenv(ENVS[i]);
        mix(ENVS[i], strlen(ENVS[i]));
        if (e)
            mix(e, strlen(e) + 1);
    }

    struct sockaddr_un a = {.sun_family = AF_UNIX};
    char name[80];
    snprintf(name, sizeof name, "flop-cc-%u-%016llx", (unsigned)getuid(), (unsigned long long)h);
    a.sun_path[0] = 0;
    memcpy(a.sun_path + 1, name, strlen(name));
    socklen_t len = offsetof(struct sockaddr_un, sun_path) + 1 + strlen(name);
    int s = dial(&a, len);
    if (s < 0) {
        start(name);
        struct timespec t = {0, 2000000};
        for (int i = 0; i < 400 && s < 0; i++) {        /* about ten seconds */
            nanosleep(&t, NULL);
            if (t.tv_nsec < 50000000)
                t.tv_nsec += 2000000;
            s = dial(&a, len);
        }
        if (s < 0)
            alone();
    }
    signal(SIGPIPE, SIG_IGN);

    /* The request: its length, then the directory, the count of arguments,
     * the arguments and the environment, each ending in a zero byte. */
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof cwd))
        alone();
    size_t n = strlen(cwd) + 1 + 12;
    for (int i = 0; i < nargs; i++)
        n += strlen(args[i]) + 1;
    for (char **e = environ; *e; e++)
        n += strlen(*e) + 1;
    char *msg = malloc(n + 4), *p = msg + 4;
    p += sprintf(p, "%s", cwd) + 1;
    p += sprintf(p, "%d", nargs) + 1;
    for (int i = 0; i < nargs; i++)
        p += sprintf(p, "%s", args[i]) + 1;
    for (char **e = environ; *e; e++)
        p += sprintf(p, "%s", *e) + 1;
    uint32_t body = p - msg - 4;
    memcpy(msg, &body, 4);

    int fds[3];
    for (int i = 0; i < 3; i++)
        fds[i] = fcntl(i, F_GETFD) == -1 ? open("/dev/null", O_RDWR) : i;
    char ctl[CMSG_SPACE(sizeof fds)] = {0};
    struct iovec iov = {msg, 4};
    struct msghdr m = {.msg_iov = &iov, .msg_iovlen = 1, .msg_control = ctl, .msg_controllen = sizeof ctl};
    struct cmsghdr *c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof fds);
    memcpy(CMSG_DATA(c), fds, sizeof fds);
    if (sendmsg(s, &m, 0) != 4 || put(s, msg + 4, body) != 0)
        alone();

    int32_t status;
    size_t got = 0;
    while (got < 4) {
        ssize_t r = read(s, (char *)&status + got, 4 - got);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0) {
            /* The server went before it answered: the compile, here. Its
             * outputs are written whole or not at all (renames), so it is
             * safe to run again. */
            alone();
        }
        got += r;
    }
    return status;
}
