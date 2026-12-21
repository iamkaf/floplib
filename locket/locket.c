/* Locket: files in, a 1.44 MB FAT12 floppy image out. See locket.h and
   FORMAT.md. Freestanding: it calls nothing outside itself. */
#include "locket.h"

#define FAT1 1u                     /* each FAT's first sector */
#define FAT2 10u
#define FATSZ 9u                    /* sectors in a FAT */
#define ROOT 19u                    /* the root directory's first sector */
#define TRACK 36u                   /* sectors in a track, both sides */
#define BAD 0xff7u
#define END 0xfffu

/* ------------------------------------------------------------ bytes */

static void fill(uint8_t *p, uint8_t v, uint32_t n)
{
    while (n--)
        *p++ = v;
}

static void copy(uint8_t *d, const uint8_t *s, uint32_t n)
{
    while (n--)
        *d++ = *s++;
}

static int same(const uint8_t *a, const uint8_t *b, uint32_t n)
{
    while (n--)
        if (*a++ != *b++)
            return 0;
    return 1;
}

static void put16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    put16(p, v & 0xffff);
    put16(p + 2, v >> 16);
}

static unsigned get16(const uint8_t *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

static uint32_t get32(const uint8_t *p)
{
    return get16(p) | (uint32_t)get16(p + 2) << 16;
}

/* ------------------------------------------------------------ the FAT */

unsigned lkt_next(const uint8_t *disk, unsigned c)
{
    unsigned w = get16(disk + FAT1 * LKT_SECTOR + c * 3 / 2);
    return (c & 1 ? w >> 4 : w) & 0xfff;
}

static void set_next(uint8_t *disk, unsigned c, unsigned v)
{
    uint8_t *p = disk + FAT1 * LKT_SECTOR + c * 3 / 2;
    unsigned w = get16(p);
    w = c & 1 ? (w & 0x000f) | v << 4 : (w & 0xf000) | v;
    put16(p, w);
}

uint32_t lkt_offset(unsigned c)
{
    return (LKT_SYSTEM + c - 2) * LKT_SECTOR;
}

/* The clusters of track t, which is wholly in the data area for t >= 1. */
static unsigned track_first(unsigned t)
{
    return t * TRACK - LKT_SYSTEM + 2;
}

/* ------------------------------------------------------------ names and times */

static int legal(unsigned ch)
{
    const char *more = "!#$%&()-@^_`{}~";   /* not ', which mtools gives a long name */
    if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'))
        return 1;
    for (; *more; more++)
        if ((unsigned char)*more == ch)
            return 1;
    return 0;
}

/* "NAME.EXT" as the directory's eleven bytes, space-padded; 0 if not 8.3. */
static int name83(const char *s, uint8_t out[11])
{
    unsigned i = 0, n;
    fill(out, ' ', 11);
    for (n = 0; s[i] && s[i] != '.'; i++, n++) {
        if (n == 8 || !legal((unsigned char)s[i]))
            return 0;
        out[n] = (uint8_t)s[i];
    }
    if (!n)
        return 0;
    if (!s[i])
        return 1;
    for (i++, n = 0; s[i]; i++, n++) {
        if (n == 3 || !legal((unsigned char)s[i]))
            return 0;
        out[8 + n] = (uint8_t)s[i];
    }
    return n > 0;
}

static int label11(const char *s, uint8_t out[11])
{
    unsigned n;
    fill(out, ' ', 11);
    for (n = 0; s[n]; n++) {
        if (n == 11 || !(legal((unsigned char)s[n]) || (s[n] == ' ' && n)))
            return 0;
        out[n] = (uint8_t)s[n];
    }
    return n > 0;
}

/* Unix seconds as a FAT date and time, in UTC, held to 1980 to 2107. */
static void dos_time(int64_t t, unsigned *date, unsigned *time)
{
    int64_t days, secs, y, era, doe, yoe, doy, mp, d, m;
    if (t < 315532800)                      /* 1980-01-01 */
        t = 315532800;
    if (t > 4354819199)                     /* 2107-12-31 23:59:59 */
        t = 4354819199;
    days = t / 86400;
    secs = t % 86400;
    /* Days to a civil date, after Howard Hinnant's days_from_civil inverse. */
    days += 719468;
    era = days / 146097;
    doe = days - era * 146097;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
    *date = (unsigned)((y - 1980) << 9 | m << 5 | d);
    *time = (unsigned)((secs / 3600) << 11 | (secs / 60 % 60) << 5 | (secs % 60) / 2);
}

/* A root entry: eleven bytes of name, its attribute, the times and dates
   mtools writes (created, accessed and written, all the same), its first
   cluster and size. */
static void entry(uint8_t *e, const uint8_t name[11], unsigned attr, int64_t t, unsigned first,
                  uint32_t size)
{
    unsigned date, time;
    dos_time(t, &date, &time);
    copy(e, name, 11);
    e[11] = (uint8_t)attr;
    put16(e + 14, time);
    put16(e + 16, date);
    put16(e + 18, date);
    put16(e + 22, time);
    put16(e + 24, date);
    put16(e + 26, first);
    put32(e + 28, size);
}

/* ------------------------------------------------------------ the boot sector */

static const uint8_t bpb[] = {
    0xeb, 0x3c, 0x90,                       /* jmp short 0x3e; nop */
    'L', 'O', 'C', 'K', 'E', 'T', ' ', ' ', /* OEM name */
    0x00, 0x02,                             /* 512 bytes a sector */
    0x01,                                   /* a sector a cluster */
    0x01, 0x00,                             /* one reserved sector: this one */
    0x02,                                   /* two FATs */
    0xe0, 0x00,                             /* 224 root entries */
    0x40, 0x0b,                             /* 2,880 sectors */
    0xf0,                                   /* media: 3.5" 1.44 MB */
    0x09, 0x00,                             /* nine sectors a FAT */
    0x12, 0x00,                             /* 18 sectors a track side */
    0x02, 0x00,                             /* two heads */
    0, 0, 0, 0,                             /* no hidden sectors */
    0, 0, 0, 0,                             /* no 32-bit sector count */
    0x00, 0x00,                             /* drive 0, reserved */
    0x29,                                   /* serial, label and type follow */
};

/* Ours, at 0x3e: says the disk starts nothing, waits for a key, and asks
   the BIOS to try the next device. */
static const uint8_t ours[] = {
    0xfa,                                   /* cli */
    0xfc,                                   /* cld */
    0x31, 0xc0,                             /* xor ax, ax */
    0x8e, 0xd8,                             /* mov ds, ax */
    0x8e, 0xd0,                             /* mov ss, ax */
    0xbc, 0x00, 0x7c,                       /* mov sp, 0x7c00 */
    0xfb,                                   /* sti */
    0xbe, 0x61, 0x7c,                       /* mov si, 0x7c61: the words */
    0xac,                                   /* .next: lodsb */
    0x84, 0xc0,                             /* test al, al */
    0x74, 0x09,                             /* jz .key */
    0xb4, 0x0e,                             /* mov ah, 0x0e: teletype */
    0xbb, 0x07, 0x00,                       /* mov bx, 7 */
    0xcd, 0x10,                             /* int 0x10 */
    0xeb, 0xf2,                             /* jmp .next */
    0x31, 0xc0,                             /* .key: xor ax, ax */
    0xcd, 0x16,                             /* int 0x16: wait for a key */
    0xcd, 0x19,                             /* int 0x19: boot the next device */
};
static const char words[] = "This disk does not start a computer.\r\n"
                            "Take it out and press a key.\r\n";

/* mtools 4.0.49's, at 0x3e: copies itself to 0x8000 and loads the first
   hard disk's boot sector in its place. Then the partition entry mformat
   writes, which points at the floppy itself. */
static const uint8_t mtools[] = {
    0xfa,                                   /* cli */
    0x31, 0xc0,                             /* xor ax, ax */
    0x8e, 0xd8,                             /* mov ds, ax */
    0x8e, 0xc0,                             /* mov es, ax */
    0xfc,                                   /* cld */
    0xb9, 0x00, 0x01,                       /* mov cx, 0x100 */
    0xbe, 0x00, 0x7c,                       /* mov si, 0x7c00 */
    0xbf, 0x00, 0x80,                       /* mov di, 0x8000 */
    0xf3, 0xa5,                             /* rep movsw */
    0xea, 0x56, 0x00, 0x00, 0x08,           /* jmp 0x0800:0x0056 */
    0xb8, 0x01, 0x02,                       /* mov ax, 0x0201: read a sector */
    0xbb, 0x00, 0x7c,                       /* mov bx, 0x7c00 */
    0xba, 0x80, 0x00,                       /* mov dx, 0x0080: the first hard disk */
    0xb9, 0x01, 0x00,                       /* mov cx, 0x0001 */
    0xcd, 0x13,                             /* int 0x13 */
    0x72, 0x05,                             /* jc .fail */
    0xea, 0x00, 0x7c, 0x00, 0x00,           /* jmp 0x0000:0x7c00 */
    0xcd, 0x19,                             /* .fail: int 0x19 */
};
static const uint8_t partition[] = {
    0x80, 0x00, 0x01, 0x00,                 /* active, from head 0 sector 1 cylinder 0 */
    0x01, 0x01, 0x12, 0x4f,                 /* FAT12, to head 1 sector 18 cylinder 79 */
    0x00, 0x00, 0x00, 0x00,                 /* from sector 0 */
    0x40, 0x0b, 0x00, 0x00,                 /* 2,880 sectors */
};

static void boot(uint8_t *b, const lkt_options *o, const uint8_t label[11])
{
    copy(b, bpb, sizeof bpb);
    put32(b + 39, o->serial);
    copy(b + 43, label, 11);
    copy(b + 54, (const uint8_t *)"FAT12   ", 8);
    if (o->mtools) {
        copy(b + 3, (const uint8_t *)"MTOO4049", 8);
        copy(b + 0x3e, mtools, sizeof mtools);
        copy(b + 0x1be, partition, sizeof partition);
    } else {
        copy(b + 0x3e, ours, sizeof ours);
        copy(b + 0x3e + sizeof ours, (const uint8_t *)words, sizeof words);
    }
    b[510] = 0x55;
    b[511] = 0xaa;
}

/* ------------------------------------------------------------ making a disk */

int lkt_make(uint8_t *disk, const lkt_file *files, int n, const lkt_options *o)
{
    uint8_t label[11], names[LKT_ENTRIES][11];
    uint8_t *root = disk + ROOT * LKT_SECTOR;
    unsigned t, c, next = 2, free = LKT_LAST - 1, need = 0;
    int i, j, slot = 0;

    if (o->label && !label11(o->label, label))
        return LKT_LABEL;
    if (n < 0 || n > (int)LKT_ENTRIES - !!o->label)
        return LKT_MANY;
    for (i = 0; i < n; i++) {
        if (!name83(files[i].name, names[i]))
            return LKT_NAME;
        for (j = 0; j < i; j++)
            if (same(names[i], names[j], 11))
                return LKT_SAME;
        if (files[i].size > LKT_BYTES)
            return LKT_FULL;
        need += (files[i].size + LKT_SECTOR - 1) / LKT_SECTOR;
    }
    if (o->bad[0])
        return LKT_TRACK;
    for (t = 1; t < LKT_TRACKS; t++)
        free -= o->bad[t] ? TRACK : 0;
    if (need > free)
        return LKT_FULL;

    fill(disk, 0, LKT_BYTES);
    boot(disk, o, o->label ? label : (const uint8_t *)"NO NAME    ");
    set_next(disk, 0, 0xff0);               /* the media byte, then all ones */
    set_next(disk, 1, END);
    for (t = 1; t < LKT_TRACKS; t++)
        for (c = 0; o->bad[t] && c < TRACK; c++)
            set_next(disk, track_first(t) + c, BAD);

    if (o->label)
        entry(root + 32 * slot++, label, 0x08, o->time, 0, 0);
    for (i = 0; i < n; i++) {
        uint32_t done, left = files[i].size;
        unsigned first = 0, prev = 0;
        for (done = 0; done < files[i].size; done += LKT_SECTOR, left -= LKT_SECTOR) {
            while (lkt_next(disk, next))    /* the first free cluster, past bad ones */
                next++;
            if (prev)
                set_next(disk, prev, next);
            else
                first = next;
            copy(disk + lkt_offset(next), files[i].data + done, left < LKT_SECTOR ? left : LKT_SECTOR);
            set_next(disk, next, END);
            prev = next;
        }
        entry(root + 32 * slot++, names[i], 0x20, files[i].time, first, files[i].size);
    }
    copy(disk + FAT2 * LKT_SECTOR, disk + FAT1 * LKT_SECTOR, FATSZ * LKT_SECTOR);
    return LKT_OK;
}

/* ------------------------------------------------------------ reading a disk */

static void name_of(const uint8_t *e, char *out)
{
    int i, n = 0, ext = 8;
    for (i = 0; i < 8 && e[i] != ' '; i++)
        out[n++] = (char)(i == 0 && e[0] == 0x05 ? 0xe5 : e[i]);
    while (ext < 11 && e[ext] != ' ')
        ext++;
    if (ext > 8)
        out[n++] = '.';
    for (i = 8; i < ext; i++)
        out[n++] = (char)e[i];
    out[n] = 0;
}

static int fail(lkt_disk *d, int code, uint32_t at)
{
    d->at = at;
    return code;
}

int lkt_read(const uint8_t *disk, lkt_disk *d)
{
    uint8_t seen[LKT_LAST + 1];
    const uint8_t *root = disk + ROOT * LKT_SECTOR;
    unsigned c, v, i, k;

    fill((uint8_t *)d, 0, sizeof *d);
    if (!same(disk + 11, bpb + 11, 22) || disk[510] != 0x55 || disk[511] != 0xaa)
        return fail(d, LKT_LAYOUT, 0);
    if (!same(disk + FAT1 * LKT_SECTOR, disk + FAT2 * LKT_SECTOR, FATSZ * LKT_SECTOR))
        return fail(d, LKT_FATS, 0);
    if (lkt_next(disk, 0) != 0xff0)
        return fail(d, LKT_ENTRY, 0);
    if (disk[38] == 0x29)
        d->serial = get32(disk + 39);

    fill(seen, 0, sizeof seen);
    for (c = 2; c <= LKT_LAST; c++) {
        v = lkt_next(disk, c);
        if (v == 0)
            d->free++;
        else if (v == BAD)
            d->bad++;
        else if (v == 1 || (v > LKT_LAST && v < 0xff8))
            return fail(d, LKT_ENTRY, c);
    }

    for (i = 0; i < LKT_ENTRIES && root[32 * i]; i++) {
        const uint8_t *e = root + 32 * i;
        lkt_entry *f;
        if (e[0] == 0xe5 || (e[11] & 0x3f) == 0x0f)   /* deleted, or a long name's part */
            continue;
        if (e[11] & 0x08) {
            if (!d->label[0]) {
                for (k = 0; k < 11; k++)
                    d->label[k] = (char)e[k];
                for (k = 11; k && d->label[k - 1] == ' '; k--)
                    d->label[k - 1] = 0;
            }
            continue;
        }
        f = &d->entry[d->n++];
        name_of(e, f->name);
        f->attr = e[11];
        f->size = f->attr & 0x10 ? 0 : get32(e + 28);
        f->first = (uint16_t)get16(e + 26);
        for (c = f->first; c; f->clusters++) {
            if (c < 2 || c > LKT_LAST || seen[c])
                return fail(d, LKT_CHAIN, i);
            seen[c] = 1;
            v = lkt_next(disk, c);
            if (v == 0 || v == BAD)
                return fail(d, LKT_CHAIN, i);
            c = v >= 0xff8 ? 0 : v;
        }
        if (f->attr & 0x10 ? !f->clusters
                           : f->clusters != (f->size + LKT_SECTOR - 1) / LKT_SECTOR)
            return fail(d, LKT_LENGTH, i);
        d->used = (uint16_t)(d->used + f->clusters);
    }
    for (c = 2; c <= LKT_LAST; c++) {
        v = lkt_next(disk, c);
        if (v && v != BAD && !seen[c])
            return fail(d, LKT_LOST, c);
    }
    return LKT_OK;
}

const char *lkt_error(int code)
{
    static const char *const say[] = {
        "ok",
        "a file name that is not upper-case 8.3",
        "two files with one name",
        "more files than the root directory holds",
        "more than the disk holds",
        "a label that is not 1 to 11 upper-case characters",
        "a bad track outside 1 to 79",
        "not a 1.44 MB FAT12 disk",
        "the two FATs differ",
        "a FAT entry no FAT12 disk holds",
        "a broken, looped or shared cluster chain",
        "a chain the wrong length for its file",
        "a cluster in use by no file",
    };
    return code >= 0 && code < (int)(sizeof say / sizeof *say) ? say[code] : "unknown error";
}

/* ------------------------------------------------------------ SHA-256 (FIPS 180-4) */

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

#define ROR(x, n) ((x) >> (n) | (x) << (32 - (n)))

static void block(uint32_t h[8], const uint8_t *p)
{
    uint32_t w[64], a, b, c, d, e, f, g, k, t1, t2;
    int i;
    for (i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 |
               p[4 * i + 3];
    for (; i < 64; i++)
        w[i] = w[i - 16] + (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] +
               (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ w[i - 2] >> 10);
    a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
    for (i = 0; i < 64; i++) {
        t1 = k + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        k = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += k;
}

void lkt_sha256(const void *data, size_t n, uint8_t out[32])
{
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                     0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const uint8_t *p = data;
    uint8_t tail[128];
    uint64_t bits = (uint64_t)n * 8;
    size_t left, i;
    for (; n >= 64; n -= 64, p += 64)
        block(h, p);
    left = n < 56 ? 64 : 128;
    fill(tail, 0, sizeof tail);
    copy(tail, p, (uint32_t)n);
    tail[n] = 0x80;
    for (i = 0; i < 8; i++)
        tail[left - 1 - i] = (uint8_t)(bits >> (8 * i));
    for (i = 0; i < left; i += 64)
        block(h, tail + i);
    for (i = 0; i < 32; i++)
        out[i] = (uint8_t)(h[i / 4] >> (24 - 8 * (i % 4)));
}
