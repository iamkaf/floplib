/* tests/save.c: base/save.h, the save in its two slots, held to what it
   says: a write goes to the slot not holding the newest save, and a
   write cut short (a slot whose check fails) leaves the one before; the
   newer of two is taken, of one copy or of two; another version is
   refused, as is a record the game cannot read; a write that went nowhere
   is made to the same slot again; a fresh start forgets the writes since.
   Built by gcc and clang (tests/save), and freestanding. */
#include "../base/save.h"
#include <stdio.h>
#include <string.h>

static int bad;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL save: %s\n", what); bad = 1; } } while (0)

struct rec { uint32_t score; char name[12]; };
static uint8_t file[2 * FLOP_SLOT], other[2 * FLOP_SLOT], slot[FLOP_SLOT];
static int refuse_high(const void *r) { struct rec x; memcpy(&x, r, sizeof x); return x.score < 1000; }

/* the shell's half: the slot k at (k - 1) * FLOP_SLOT, both made if there were none */
static void write(uint8_t *f, int k, int fresh)
{
    if (fresh) memcpy(f, slot, FLOP_SLOT), memcpy(f + FLOP_SLOT, slot, FLOP_SLOT);
    memcpy(f + (k - 1) * FLOP_SLOT, slot, FLOP_SLOT);
}

int main(void)
{
    struct save sv = { FLOP_TAG('T', 'E', 'S', 'T'), 1, 0, 0, 0, 0, 0, 0, 0 }, blank = sv;
    struct rec r = { 0, "" }, got;

    CHECK(save_keep(&sv, file, sizeof file, &got, sizeof got, 0) == 0 && !save_have(&sv), "an empty file holds no save");
    save_fresh(&sv);
    CHECK(save_where(&sv) == 2, "nothing written yet");
    r.score = 10;
    int k = save_write(&sv, slot, &r, sizeof r);
    CHECK(k == 1, "the first write is to slot 1");
    write(file, k, 1);
    save_saved(&sv, 0);
    r.score = 20;
    k = save_write(&sv, slot, &r, sizeof r);
    CHECK(k == 2, "the next to the other slot");
    write(file, k, 0);
    save_saved(&sv, 0);

    struct save a = blank;
    CHECK(save_keep(&a, file, sizeof file, &got, sizeof got, 0) == 1 && got.score == 20 && a.slot == 2, "the newer of two is taken");
    r.score = 30;
    k = save_write(&a, slot, &r, sizeof r);
    CHECK(k == 1, "a write after it goes to the older slot");
    slot[100] ^= 1;                     /* cut short: its check fails */
    write(file, k, 0);
    struct save b = blank;
    CHECK(save_keep(&b, file, sizeof file, &got, sizeof got, 0) == 1 && got.score == 20, "a write cut short leaves the one before");

    save_saved(&a, -1);
    CHECK(save_write(&a, slot, &r, sizeof r) == 1, "a write that went nowhere is made to the same slot again");
    write(file, 1, 0);
    save_saved(&a, 1);
    CHECK(save_where(&a) == 1, "where it went is said");
    struct save c = blank;
    CHECK(save_keep(&c, file, sizeof file, &got, sizeof got, 0) == 1 && got.score == 30 && c.slot == 1, "then it is the newest");

    /* two copies: the newer of all */
    memcpy(other, file, sizeof file);
    r.score = 40;
    save_write(&a, slot, &r, sizeof r);
    write(other, 2, 0);
    struct save d = blank;
    CHECK(save_keep(&d, file, sizeof file, &got, sizeof got, 0) == 1 && save_keep(&d, other, sizeof other, &got, sizeof got, 0) == 1
          && got.score == 40, "of two copies, the newer is taken");
    struct save e = blank;
    CHECK(save_keep(&e, other, sizeof other, &got, sizeof got, 0) == 1 && save_keep(&e, file, sizeof file, &got, sizeof got, 0) == 0
          && got.score == 40, "the older copy after it takes nothing");

    /* a fresh start forgets the writes since */
    save_fresh(&a);
    k = save_write(&a, slot, &r, sizeof r);
    struct save f = blank;
    save_keep(&f, file, sizeof file, &got, sizeof got, 0);
    save_fresh(&f);
    CHECK(f.slot == 1 && save_write(&f, slot, &r, sizeof r) == 2, "a fresh start writes past what flop_keep found");

    /* another version, and a record the game refuses */
    struct save v = blank;
    v.version = 2;
    CHECK(save_keep(&v, file, sizeof file, &got, sizeof got, 0) == -1 && !save_have(&v), "another version is refused");
    struct save w = blank;
    r.score = 5000;
    memset(other, 0, sizeof other);
    save_write(&w, slot, &r, sizeof r);
    write(other, 1, 1);
    CHECK(save_keep(&w, other, sizeof other, &got, sizeof got, refuse_high) == -1, "a record the game cannot read is refused");
    CHECK(save_keep(&w, other, FLOP_SLOT - 1, &got, sizeof got, 0) == 0, "a short file holds no slot");
    CHECK(save_write(&w, slot, &r, FLOP_SLOT) == 0, "a record larger than a slot is not written");
    printf("%s save: two slots, the newer taken, a write cut short survived, versions refused\n", bad ? "FAIL" : "ok  ");
    return bad;
}
