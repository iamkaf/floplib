/* image.c: the core, loaded by a shell built with FLOP_IMAGE from the data
   file, where it is once for both shells: its image in the section CORE.
   Each shell links this in place of the core, and calls floplib.h's
   functions as ever: each here is a call through the table at the image's
   first byte, in floplib.h's order. The first, flop_load, is given the data
   file's bytes, and loads the image from them before it calls the core's
   own. On Windows each call is in the System V convention, the one gcc
   compiled the core in, which clang keeps for a function declared
   sysv_abi: so both systems run the very same instructions.

   The data file: a little-endian u32 FNV-1a hash of everything after it,
   seeded with 0x1d30373c (the format's version); the number of sections n
   (32 at most); n entries of three u32s, a section's tag, its unpacked
   size and its size in the file; then the sections' bytes, in order. CORE,
   which must be stored whole (both sizes equal), holds six u32s: the
   memory the image needs in all, where its code starts (a page boundary),
   where its code ends, its table's entries, the relocations' count and
   their stream's bytes; then that stream, a raw LZMA stream (heddle_unpack)
   of the u32 distances between the image's 64-bit words that need the
   image's address added, each from the one before; then a Heddle member of
   the image, linked at 0 with its table first. Decode the member directly
   from the file into the image, using its zero-filled bss for scratch.
   Reuse that same scratch for relocations, clear it, then protect the
   code and call the entry table. */

#include <stddef.h>
#include <stdint.h>
#include "../floplib.h"
#include "../heddle/heddle.h"

#ifdef _WIN32
#define ABI __attribute__((sysv_abi))
#else
#define ABI
#endif

int  heddle_unpack(const uint8_t *src, uint32_t n, uint8_t *dst, uint32_t size);   /* unpack.c */

#define SEED 0x1d30373cu       /* the data file's version */
#define CORE 0x45524f43u       /* "CORE" */
#define PAGE 4096u
#define ENTRIES FLOP_CORE_ENTRIES

static void *const *core;      /* the image: its table first */
static uint32_t entries;       /* in its table */

static uint32_t le32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* The image from the file's bytes, or 0. */
static void *const *image(const uint8_t *f, uint32_t size)
{
    const uint8_t *s = 0;
    uint8_t *mem, *b;
    const uint8_t *member;
    uint32_t h = SEED, i, n, at, m = 0, u = 0, total, len, code, nrel, ent, room, off, relbytes, k, hi;
    uint64_t v;

    if (!f || size < 8)
        return 0;
    for (i = 4; i < size; i++)
        h = (h ^ f[i]) * 16777619u;
    n = le32(f + 4);
    if (h != le32(f) || n > 32 || 8 + 12 * n > size)
        return 0;
    for (at = 8 + 12 * n, i = 0; i < n && !s; i++, at += m) {
        m = le32(f + 16 + 12 * i);
        if (m > size - at)
            return 0;
        if (le32(f + 8 + 12 * i) == CORE)
            s = f + at, u = le32(f + 12 + 12 * i);
    }
    if (!s || m != u || m < 24 + 16)
        return 0;
    total = le32(s), code = le32(s + 4), hi = le32(s + 8), ent = le32(s + 12);
    nrel = le32(s + 16), relbytes = le32(s + 20);
    if (relbytes > m - 24 - 16)
        return 0;
    member = s + 24 + relbytes;
    len = le32(member + 4);
    room = (len + PAGE - 1) & ~(PAGE - 1);
    if (ent < ENTRIES || len >= 1u << 30 || code % PAGE || ent > code / 8
        || code >= hi || hi > len || room > total || nrel > (total - room) / 4
        || le32(member + 8) > total - room || !(mem = flop_core_alloc(total)))
        return 0;
    b = mem + room;
    if (heddle_decode(member, m - 24 - relbytes, mem, len, b, total - room)
        || heddle_unpack(s + 24, relbytes, b, 4 * nrel))
        return 0;
    for (off = 0, i = 0; i < nrel; i++) {
        k = le32(b + 4 * i);
        if (k > len - 8 - off || (i && !k))
            return 0;
        off += k;
        __builtin_memcpy(&v, mem + off, 8);
        v += (uint64_t)(uintptr_t)mem;
        __builtin_memcpy(mem + off, &v, 8);
    }
    for (i = 0; i < 4 * nrel; i++)
        b[i] = 0;
    for (i = 0; i < ENTRIES; i++) {              /* each entry point in the code */
        __builtin_memcpy(&v, mem + 8 * i, 8);
        if (v < (uint64_t)(uintptr_t)mem + code || v >= (uint64_t)(uintptr_t)mem + hi)
            return 0;
    }
    entries = ent;
    return flop_core_protect(mem + code, room - code) ? 0 : (void *const *)mem;
}

/* The image from a data file of its own, before flop_load, for a harness:
   the table, or 0; *n, its entries. */
void *const *flop_core_image(const void *file, uint32_t size, uint32_t *n)
{
    if (!core)
        core = image(file, size);
    *n = entries;
    return core;
}

#define F(i, ret, args) ((ABI ret (*)args)core[i])

int flop_load(const void *data, uint32_t size)
{
    if (!core && !(core = image(data, size)))
        flop_nocore();
    return F(0, int, (const void *, uint32_t))(data, size);
}

int flop_keep(const void *file, uint32_t size) { return F(1, int, (const void *, uint32_t))(file, size); }
int flop_save(void *p, int quitting) { return F(2, int, (void *, int))(p, quitting); }
void flop_saved(int where) { F(3, void, (int))(where); }
void flop_init(void) { F(4, void, (void))(); }

int flop_tick(const struct flop_input *in, uint32_t *pixels, int16_t *audio)
{
    return F(5, int, (const struct flop_input *, uint32_t *, int16_t *))(in, pixels, audio);
}

uint32_t flop_want(void) { return F(6, uint32_t, (void))(); }
void flop_screen(uint32_t most) { F(7, void, (uint32_t))(most); }
const void *flop_icon(uint32_t side) { return F(8, const void *, (uint32_t))(side); }
uint32_t flop_pointer(uint32_t *px) { return F(9, uint32_t, (uint32_t *))(px); }
uint32_t flop_hash(void) { return F(10, uint32_t, (void))(); }
void flop_feel(uint32_t pad, struct flop_feel *f) { F(11, void, (uint32_t, struct flop_feel *))(pad, f); }
#if FLOP_SIZED
void flop_size(uint32_t w, uint32_t h) { F(12, void, (uint32_t, uint32_t))(w, h); }
void flop_band(uint32_t *pixels, uint32_t band, uint32_t stage) { F(13, void, (uint32_t *, uint32_t, uint32_t))(pixels, band, stage); }
#endif
#if FLOP_TIMED
void flop_time(const struct flop_time *t) { F(12 + 2 * FLOP_SIZED, void, (const struct flop_time *))(t); }
#endif
