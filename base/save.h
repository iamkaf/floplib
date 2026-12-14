/* base/save.h: a game's save in floplib.h's two slots, the same on every
   shell (Linux, Windows and the web page, which keeps the file in the
   browser's storage). The shells move the file's bytes; this says what is
   in a slot and which slot is the save, so a write cut short never costs
   the save before it. Freestanding, header only.

   A slot is FLOP_SLOT bytes: a head, then the game's own bytes (its
   record, at most FLOP_SLOT - 16), then zeros.

       check     FNV-1a of every byte of the slot after this word
       magic     the game's, FLOP_TAG('X','X','X','X')
       version   the game's; another version's slot is refused, not read
       serial    one more at each write: the higher of two is the newer

   The game keeps a struct save, its magic and version set, and its own
   record; it calls these from its floplib.h functions:

     flop_keep:  return save_keep(&sv, file, size, &record, sizeof record, ok);
                 the newest slot whose head holds and which ok (0 for none)
                 says the game can read, copied into record (ok gets the
                 slot's record as bytes, to copy before reading it). 1 taken, -1 a
                 whole slot of another version (or failing ok) and none
                 taken, 0 otherwise, as flop_keep returns. save_keep(...)
                 may be called once a copy, as the shell gives them: the
                 newest of all is kept.
     flop_init:  save_fresh(&sv): the saves written since flop_keep are
                 forgotten, as a fresh start asks; save_have(&sv) says
                 whether flop_keep took one (its record is the game's to
                 have kept).
     flop_save:  when the game wants to write, return save_write(&sv, p,
                 &record, sizeof record): the slot made at p, the head's
                 serial the next, and the slot to write it to (1 or 2),
                 never the one holding the newest save. When it does not
                 want to, return 0, as ever.
     flop_saved: save_saved(&sv, where): a write that went somewhere (where
                 0 or 1) is the newest now, and the next goes to the other
                 slot; one that went nowhere (-1) changes nothing, so the
                 next goes to the same slot again. save_where(&sv) is the
                 last where (2: none yet), for the game to say. */
#ifndef FLOP_SAVE_H
#define FLOP_SAVE_H

#include "../floplib.h"
#include "data.h"                      /* FLOP_TAG */

#define SAVE_HEAD 16u                  /* the head's bytes */

struct save {
    uint32_t magic, version;           /* the game's */
    /* the rest is save.h's: zero them with the struct */
    uint32_t serial, slot;             /* the newest save's serial and slot (0: none) */
    uint32_t kept_serial, kept_slot;   /* what flop_keep found, for save_fresh */
    uint32_t writing;                  /* the slot of the write the shell is making (0: none) */
    int where;                         /* the last flop_saved, or 2 */
    int written;                       /* a write since flop_init that went somewhere */
};

static inline uint32_t save_check(const uint8_t *slot)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 4; i < FLOP_SLOT; i++)
        h = (h ^ slot[i]) * 16777619u;
    return h;
}

static inline uint32_t save_word(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline void save_put(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

static inline int save_keep(struct save *sv, const void *file, uint32_t size, void *record, uint32_t n,
                            int (*ok)(const void *record))
{
    int taken = 0, refused = 0;
    for (uint32_t k = 1; k <= 2 && size >= k * FLOP_SLOT && n <= FLOP_SLOT - SAVE_HEAD; k++) {
        const uint8_t *p = (const uint8_t *)file + (k - 1) * FLOP_SLOT;
        uint32_t serial = save_word(p + 12);
        if (save_word(p + 4) != sv->magic || save_word(p) != save_check(p))
            continue;
        if (save_word(p + 8) != sv->version || (ok && !ok(p + SAVE_HEAD))) {
            refused = 1;
            continue;
        }
        if (sv->kept_slot && (int32_t)(serial - sv->kept_serial) <= 0)
            continue;
        __builtin_memcpy(record, p + SAVE_HEAD, n);
        sv->kept_serial = sv->serial = serial, sv->kept_slot = sv->slot = k, taken = 1;
    }
    sv->where = 2;
    return taken ? 1 : refused && !sv->kept_slot ? -1 : 0;
}

static inline void save_fresh(struct save *sv)
{
    sv->serial = sv->kept_serial, sv->slot = sv->kept_slot;
    sv->writing = 0, sv->written = 0, sv->where = 2;
}

static inline int save_have(const struct save *sv) { return sv->kept_slot != 0; }
static inline int save_where(const struct save *sv) { return sv->where; }

static inline int save_write(struct save *sv, void *p, const void *record, uint32_t n)
{
    uint8_t *b = p;
    if (n > FLOP_SLOT - SAVE_HEAD)
        return 0;
    __builtin_memset(b, 0, FLOP_SLOT);
    save_put(b + 4, sv->magic), save_put(b + 8, sv->version), save_put(b + 12, sv->serial + 1);
    __builtin_memcpy(b + SAVE_HEAD, record, n);
    save_put(b, save_check(b));
    sv->writing = sv->slot == 1 ? 2 : 1;
    return (int)sv->writing;
}

static inline void save_saved(struct save *sv, int where)
{
    sv->where = where;
    if (where < 0 || !sv->writing)
        return;
    sv->serial++, sv->slot = sv->writing, sv->writing = 0, sv->written = 1;
}

#endif
