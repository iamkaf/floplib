/* locket: the command. make a disk from a folder, list a disk, check a
   disk or a device against its manifest. See README.md and FORMAT.md. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#endif
#include "locket.h"

static const char usage[] =
    "usage: locket make DIR -o DISK [-m MANIFEST] [--bad-track N]... [--label NAME]\n"
    "                       [--serial HEX] [--time UNIX] [--mtools]\n"
    "       locket list DISK [--as-device]\n"
    "       locket check DISK|MOUNTED-FOLDER MANIFEST [--as-device]\n";

_Noreturn static void die(const char *fmt, const char *a, const char *b)
{
    fprintf(stderr, "locket: ");
    fprintf(stderr, fmt, a, b);
    fputc('\n', stderr);
    exit(1);
}

static void *grab(size_t n)
{
    void *p = calloc(1, n ? n : 1);
    if (!p)
        die("out of memory", "", "");
    return p;
}

static const char *comma(unsigned long v)
{
    static char out[4][32];
    static int k;
    char tmp[32], *o = out[k = (k + 1) & 3];
    int n = sprintf(tmp, "%lu", v), i, j = 0;
    for (i = 0; i < n; i++) {
        if (i && (n - i) % 3 == 0)
            o[j++] = ',';
        o[j++] = tmp[i];
    }
    o[j] = 0;
    return o;
}

static void hex(const uint8_t *h, char out[65])
{
    int i;
    for (i = 0; i < 32; i++)
        sprintf(out + 2 * i, "%02x", h[i]);
}

/* ------------------------------------------------------------ a folder */

typedef struct {
    char name[256];
    uint8_t *data;
    uint32_t size;
    int64_t time;
} file;

static int by_name(const void *a, const void *b)
{
    return strcmp(((const file *)a)->name, ((const file *)b)->name);
}

static void take(file *f, const char *dir, const char *name)
{
    char path[4096];
    struct stat st;
    FILE *in;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    snprintf(f->name, sizeof f->name, "%s", name);
#ifdef _WIN32
    if (stat(path, &st) || !(st.st_mode & S_IFREG))
#else
    if (lstat(path, &st) || !S_ISREG(st.st_mode))
#endif
        die("refused: %s is not a plain file", path, "");
    if (st.st_size > (long long)LKT_BYTES)
        die("refused: %s is larger than the disk", path, "");
    f->size = (uint32_t)st.st_size;
    f->time = (int64_t)st.st_mtime;
    f->data = grab(f->size);
    if (!(in = fopen(path, "rb")) || fread(f->data, 1, f->size, in) != f->size || fgetc(in) != EOF)
        die("cannot read %s", path, "");
    fclose(in);
}

/* The plain files in dir, sorted by name. */
static file *folder(const char *dir, int *n)
{
    file *f = grab(sizeof *f * (LKT_ENTRIES + 1));
    *n = 0;
#ifdef _WIN32
    char pattern[4096];
    WIN32_FIND_DATAA d;
    HANDLE h;
    snprintf(pattern, sizeof pattern, "%s\\*", dir);
    if ((h = FindFirstFileA(pattern, &d)) == INVALID_HANDLE_VALUE)
        die("not a folder: %s", dir, "");
    do {
        if (!strcmp(d.cFileName, ".") || !strcmp(d.cFileName, ".."))
            continue;
        if (*n == (int)LKT_ENTRIES)
            die("refused: %s holds more files than the root directory holds", dir, "");
        take(&f[(*n)++], dir, d.cFileName);
    } while (FindNextFileA(h, &d));
    FindClose(h);
#else
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d)
        die("not a folder: %s", dir, "");
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (*n == (int)LKT_ENTRIES)
            die("refused: %s holds more files than the root directory holds", dir, "");
        take(&f[(*n)++], dir, e->d_name);
    }
    closedir(d);
#endif
    qsort(f, (size_t)*n, sizeof *f, by_name);
    return f;
}

/* ------------------------------------------------------------ a disk or a device */

typedef struct {
    uint8_t *bytes;          /* LKT_BYTES; only the sectors read are set */
    int whole;               /* every byte was read */
    lkt_disk d;
} disk;

static void bad_disk(const char *path, lkt_disk *d, int e)
{
    char at[64] = "";
    if (e == LKT_ENTRY || e == LKT_LOST)
        snprintf(at, sizeof at, ", at cluster %lu", (unsigned long)d->at);
    else if (e == LKT_CHAIN || e == LKT_LENGTH)
        snprintf(at, sizeof at, ", at root entry %lu", (unsigned long)d->at);
    fprintf(stderr, "locket: %s: %s%s\n", path, lkt_error(e), at);
    exit(1);
}

static void read_at(FILE *in, const char *path, uint8_t *to, uint32_t at, uint32_t n)
{
    if (fseek(in, (long)at, SEEK_SET) || fread(to, 1, n, in) != n)
        die("cannot read %s", path, "");
}

/* An image file is read whole. A device, or an image read as one, is read
   only where it matters: the system sectors, then the clusters of each
   chain, so a bad track is never touched. */
static void load(disk *k, const char *path, int as_device)
{
    struct stat st;
    FILE *in;
    uint8_t need[LKT_LAST + 1];
    unsigned c, i, run;
    int e;
    /* Windows cannot stat a drive such as \\.\A:, which is not a file anyway. */
    int file = !stat(path, &st) && (st.st_mode & S_IFMT) == S_IFREG;
    k->bytes = grab(LKT_BYTES);
    if (!(in = fopen(path, "rb")))
        die("cannot open %s", path, "");
    if (file && st.st_size != (long long)LKT_BYTES)
        die("%s is not a 1,474,560-byte disk image", path, "");
    k->whole = file && !as_device;
#if defined(POSIX_FADV_DONTNEED)
    /* Drop what the system has cached of a device, so the disk is read. */
    posix_fadvise(fileno(in), 0, 0, POSIX_FADV_DONTNEED);
#endif
    if (k->whole) {
        read_at(in, path, k->bytes, 0, LKT_BYTES);
    } else {
        read_at(in, path, k->bytes, 0, LKT_SYSTEM * LKT_SECTOR);
        if ((e = lkt_read(k->bytes, &k->d)))
            bad_disk(path, &k->d, e);
        memset(need, 0, sizeof need);
        for (i = 0; i < k->d.n; i++)
            for (c = k->d.entry[i].first; c >= 2 && c <= LKT_LAST; c = lkt_next(k->bytes, c))
                need[c] = 1;
        for (c = 2; c <= LKT_LAST; c += run) {
            for (run = 0; c + run <= LKT_LAST && need[c + run]; run++)
                ;
            if (run)
                read_at(in, path, k->bytes + lkt_offset(c), lkt_offset(c), run * LKT_SECTOR);
            else
                run = 1;
        }
    }
    fclose(in);
    if ((e = lkt_read(k->bytes, &k->d)))
        bad_disk(path, &k->d, e);
}

/* "2-4,41-43": a chain as runs. */
static void runs(const uint8_t *bytes, unsigned c, char *out)
{
    unsigned from;
    *out = 0;
    if (!c) {
        strcpy(out, "-");
        return;
    }
    while (c >= 2 && c <= LKT_LAST) {
        from = c;
        while (lkt_next(bytes, c) == c + 1)
            c++;
        out += sprintf(out, "%s%u", *out ? "," : "", from);
        if (c != from)
            out += sprintf(out, "-%u", c);
        c = lkt_next(bytes, c);
        if (c >= 2 && c <= LKT_LAST)
            out += sprintf(out, ",");
    }
}

/* The bytes of an entry's chain, size long, gathered. */
static uint8_t *gather(const uint8_t *bytes, const lkt_entry *f, uint32_t size)
{
    uint8_t *out = grab(size);
    uint32_t done = 0;
    unsigned c;
    for (c = f->first; done < size; c = lkt_next(bytes, c), done += LKT_SECTOR)
        memcpy(out + done, bytes + lkt_offset(c), size - done < LKT_SECTOR ? size - done : LKT_SECTOR);
    return out;
}

/* The manifest, as FORMAT.md describes it. */
static char *manifest(const disk *k)
{
    /* Every cluster in a run of its own would take under 10 bytes each. */
    char *m = grab(LKT_ENTRIES * 200 + 65536), *o = m, sha[65], *chain = grab(32768);
    uint8_t h[32];
    unsigned c, from, i;
    const lkt_disk *d = &k->d;
    o += sprintf(o, "locket 1\n");
    if (k->whole) {
        lkt_sha256(k->bytes, LKT_BYTES, h);
        hex(h, sha);
    } else {
        strcpy(sha, "-");
    }
    o += sprintf(o, "disk %lu %s\n", (unsigned long)LKT_BYTES, sha);
    lkt_sha256(k->bytes, LKT_SYSTEM * LKT_SECTOR, h);
    hex(h, sha);
    o += sprintf(o, "system %s\n", sha);
    o += sprintf(o, "label %s\n", d->label[0] ? d->label : "-");
    o += sprintf(o, "serial %08lX\n", (unsigned long)d->serial);
    *chain = 0;
    for (c = 2, i = 0; c <= LKT_LAST; c++) {
        if (lkt_next(k->bytes, c) != 0xff7)
            continue;
        for (from = c; c < LKT_LAST && lkt_next(k->bytes, c + 1) == 0xff7; c++)
            ;
        i += sprintf(chain + i, i ? ",%u" : "%u", from);
        if (c != from)
            i += sprintf(chain + i, "-%u", c);
    }
    o += sprintf(o, "bad %u %s\n", d->bad, i ? chain : "-");
    for (i = 0; i < d->n; i++) {
        const lkt_entry *f = &d->entry[i];
        uint32_t size = f->attr & 0x10 ? f->clusters * LKT_SECTOR : f->size;
        uint8_t *bytes = gather(k->bytes, f, size);
        lkt_sha256(bytes, size, h);
        free(bytes);
        hex(h, sha);
        runs(k->bytes, f->first, chain);
        o += sprintf(o, "%s %s %lu %u %s %s\n", f->attr & 0x10 ? "dir" : "file", f->name,
                     (unsigned long)size, f->clusters, chain, sha);
    }
    o += sprintf(o, "used %lu %u\n", (unsigned long)d->used * LKT_SECTOR, d->used);
    o += sprintf(o, "free %lu %u\n", (unsigned long)d->free * LKT_SECTOR, d->free);
    free(chain);
    return m;
}

/* ------------------------------------------------------------ the verbs */

static int make(int argc, char **argv)
{
    const char *dir = 0, *out = 0, *mpath = 0, *env = getenv("SOURCE_DATE_EPOCH");
    lkt_options o;
    lkt_file *sf;
    file *f;
    disk k;
    int i, n, e, fixed_serial = 0, fixed_time = 0;
    unsigned long need = 0, room;
    int64_t when = 0;
    uint8_t h[32];
    char *m, *line;
    FILE *w;

    memset(&o, 0, sizeof o);
    if (env && *env)
        when = strtoll(env, 0, 10), fixed_time = 1;
    for (i = 0; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : 0;
        if (!strcmp(a, "--mtools")) {
            o.mtools = 1;
            continue;
        }
        if (a[0] == '-' && !v)
            die("%s needs a value", a, "");
        if (!strcmp(a, "-o"))
            out = v, i++;
        else if (!strcmp(a, "-m"))
            mpath = v, i++;
        else if (!strcmp(a, "--label"))
            o.label = v, i++;
        else if (!strcmp(a, "--serial"))
            o.serial = (uint32_t)strtoul(v, 0, 16), fixed_serial = 1, i++;
        else if (!strcmp(a, "--time"))
            when = strtoll(v, 0, 10), fixed_time = 1, i++;
        else if (!strcmp(a, "--bad-track")) {
            long t = strtol(v, 0, 10);
            if (t < 1 || t >= (long)LKT_TRACKS)
                die("%s", lkt_error(LKT_TRACK), "");
            o.bad[t] = 1, i++;
        } else if (a[0] == '-' || dir)
            die("unknown argument %s\n%s", a, usage);
        else
            dir = a;
    }
    if (!dir || !out)
        die("make needs a folder and -o DISK\n%s", usage, "");

    f = folder(dir, &n);
    sf = grab(sizeof *sf * (size_t)(n + 1));
    for (i = 0; i < n; i++) {
        sf[i] = (lkt_file){f[i].name, f[i].data, f[i].size, fixed_time ? when : f[i].time};
        need += (f[i].size + LKT_SECTOR - 1) / LKT_SECTOR * LKT_SECTOR;
        if (!fixed_time && f[i].time > o.time)
            o.time = f[i].time;
    }
    if (fixed_time)
        o.time = when;
    room = (LKT_LAST - 1) * LKT_SECTOR;
    for (i = 1; i < (int)LKT_TRACKS; i++)
        room -= o.bad[i] ? 36 * LKT_SECTOR : 0;
    k.bytes = grab(LKT_BYTES);
    k.whole = 1;
    if ((e = lkt_make(k.bytes, sf, n, &o))) {
        for (i = 0; e == LKT_NAME && i < n; i++) {
            lkt_file one = sf[i];
            one.size = 0;
            if (lkt_make(k.bytes, &one, 1, &o) == LKT_NAME)
                die("refused: %s is not an upper-case 8.3 name", f[i].name, "");
        }
        if (e == LKT_FULL)
            fprintf(stderr, "locket: refused: needs %s bytes, the disk holds %s: over by %s\n",
                    comma(need), comma(room), comma(need - room)), exit(1);
        die("refused: %s", lkt_error(e), "");
    }
    if (!fixed_serial) {     /* the first four bytes of the disk's hash with serial 0 */
        lkt_sha256(k.bytes, LKT_BYTES, h);
        o.serial = (uint32_t)h[0] << 24 | (uint32_t)h[1] << 16 | (uint32_t)h[2] << 8 | h[3];
        lkt_make(k.bytes, sf, n, &o);
    }

    /* Read it back: every file where it should be, with its own bytes. */
    if ((e = lkt_read(k.bytes, &k.d)))
        bad_disk(out, &k.d, e);
    if (k.d.n != n)
        die("read back the wrong number of files", "", "");
    for (i = 0; i < n; i++) {
        uint8_t *got = gather(k.bytes, &k.d.entry[i], k.d.entry[i].size);
        if (strcmp(k.d.entry[i].name, f[i].name) || k.d.entry[i].size != f[i].size ||
            memcmp(got, f[i].data, f[i].size))
            die("read back %s wrong", f[i].name, "");
        free(got);
    }
    if (k.d.used * LKT_SECTOR != need || k.d.free * LKT_SECTOR != room - need)
        die("read back the wrong count of clusters", "", "");

    if (!(w = fopen(out, "wb")) || fwrite(k.bytes, 1, LKT_BYTES, w) != LKT_BYTES || fclose(w)) {
        remove(out);
        die("cannot write %s", out, "");
    }
    m = manifest(&k);
    if (!mpath) {
        fputs(m, stdout);
        return 0;
    }
    if (!(w = fopen(mpath, "wb")) || fputs(m, w) < 0 || fclose(w))
        die("cannot write %s", mpath, "");
    line = strstr(m, "\ndisk ") + 6 + 8;
    printf("ok: %s, %d files, %s bytes used, %s free, sha256 %.16s\n", out, n,
           comma(need), comma(room - need), line);
    return 0;
}

static int list(int argc, char **argv)
{
    disk k;
    if (argc < 1 || argc > 2 || (argc == 2 && strcmp(argv[1], "--as-device")))
        die("%s", usage, "");
    load(&k, argv[0], argc == 2);
    fputs(manifest(&k), stdout);
    return 0;
}

/* The next line of s, cut at its newline, and s moved past it. */
static char *next_line(char **s)
{
    char *l = *s, *nl;
    if (!*l)
        return 0;
    nl = strchr(l, '\n');
    if (nl)
        *nl = 0, *s = nl + 1;
    else
        *s = l + strlen(l);
    return l;
}

/* A mounted disk: its files' names, sizes and hashes, and nothing else on it. */
static int check_folder(const char *dir, const char *mpath, char *want)
{
    char *l, name[64], sha[65], got[65];
    unsigned long size;
    uint8_t h[32];
    int n, i, files = 0;
    file *f = folder(dir, &n);
    while ((l = next_line(&want))) {
        if (strncmp(l, "file ", 5))
            continue;
        if (sscanf(l, "file %63s %lu %*u %*s %64s", name, &size, sha) != 3)
            die("%s: a file line I cannot read: %s", mpath, l);
        for (i = 0; i < n && strcmp(f[i].name, name); i++)
            ;
        if (i == n)
            die("%s is not on the disk", name, "");
        lkt_sha256(f[i].data, f[i].size, h);
        hex(h, got);
        if (f[i].size != size || strcmp(got, sha))
            die("%s on the disk is not the manifest's", name, "");
        files++;
    }
    if (files != n)
        die("the disk holds files the manifest does not name", "", "");
    printf("ok: %s matches %s: %d files, their bytes only (a mounted disk shows no clusters)\n", dir,
           mpath, files);
    return 0;
}

static int differ(char **argv, const char *want, const char *got)
{
    fprintf(stderr, "locket: %s does not match %s\n  manifest: %s\n  disk:     %s\n", argv[0], argv[1],
            want ? want : "(nothing)", got ? got : "(nothing)");
    return 1;
}

static int check(int argc, char **argv)
{
    disk k;
    struct stat st;
    FILE *in;
    char *want, *got, *w, *g, *wl, *gl, *wdisk = 0, *gdisk = 0;
    size_t n = 0, cap = 65536, r;
    int files = 0;
    if (argc < 2 || argc > 3 || (argc == 3 && strcmp(argv[2], "--as-device")))
        die("%s", usage, "");
    if (!(in = fopen(argv[1], "rb")))
        die("cannot read %s", argv[1], "");
    want = grab(cap + 1);
    while ((r = fread(want + n, 1, cap - n, in)) > 0)
        if ((n += r) == cap && !(want = realloc(want, (cap *= 2) + 1)))
            die("out of memory", "", "");
    want[n] = 0;
    fclose(in);
    if (!stat(argv[0], &st) && (st.st_mode & S_IFMT) == S_IFDIR)
        return check_folder(argv[0], argv[1], want);
    load(&k, argv[0], argc == 3);
    got = manifest(&k);
    /* Line by line, the whole disk's hash last, so a damaged file is named. */
    w = want, g = got;
    for (;;) {
        wl = next_line(&w);
        gl = next_line(&g);
        if (!wl && !gl)
            break;
        if (wl && gl && !strncmp(wl, "disk ", 5) && !strncmp(gl, "disk ", 5)) {
            wdisk = wl, gdisk = gl;
            continue;
        }
        if (!wl || !gl || strcmp(wl, gl))
            return differ(argv, wl, gl);
        files += !strncmp(wl, "file ", 5);
    }
    if (!wdisk || strncmp(wdisk, gdisk, 13))      /* "disk 1474560 " */
        return differ(argv, wdisk, gdisk);
    /* A disk read only where it matters has no hash of the whole. */
    if (strcmp(wdisk, gdisk) && strcmp(wdisk + 13, "-") && strcmp(gdisk + 13, "-"))
        return differ(argv, wdisk, gdisk);
    printf("ok: %s matches %s: %d files, %s\n", argv[0], argv[1], files,
           k.whole ? "every byte" : "the system sectors and every file's clusters");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "make"))
        return make(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "list"))
        return list(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "check"))
        return check(argc - 2, argv + 2);
    fputs(usage, stderr);
    return 2;
}
