/* data.h: a core's sections of the game's data file (data.c).

   The data file holds named sections, each a raw LZMA stream but for the
   shells' own, CORE and CARD (pack/datafile.py says the format). A core
   gives flop_load's bytes to flop_data_load, which checks the file whole
   and unpacks each of its sections into the core's own memory; the core
   then finds a section by its tag. A tag the core does not know is
   ignored, so the file can gain sections without the core changing. Every
   pointer stays good until the next flop_data_load. */

#ifndef FLOP_DATA_H
#define FLOP_DATA_H

#include <stdint.h>

#define FLOP_TAG(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
#define FLOP_DATA_SEED  0x1d30373cu     /* the format's version: pack/datafile.py's SEED */
#define FLOP_SECTIONS   32              /* sections in a file, at most */

/* A section unpacked, before it is kept: may rework the size bytes at p in
   place, with room bytes from p to use, and sets *size to what it keeps.
   Non-zero when the section is damaged. */
typedef int flop_settle(uint32_t tag, uint8_t *p, uint32_t *size, uint32_t room);

/* Checks the data file's size bytes and unpacks each of its sections into
   copy, room bytes, back to back, each passed to settle (if not NULL).
   CORE and CARD are left out, kept as empty: the shells'. Returns 0 and
   *used, the bytes of copy used; or non-zero, keeping no section, when
   the file is missing, damaged or larger than room. Called with no file,
   it forgets the last. */
int flop_data_load(const void *file, uint32_t size, uint8_t *copy, uint32_t room,
                   flop_settle *settle, uint32_t *used);

/* The section with this tag and its size, or NULL and 0 when the loaded
   file has none, or no file was taken. */
const uint8_t *flop_data_section(uint32_t tag, uint32_t *size);

#endif
