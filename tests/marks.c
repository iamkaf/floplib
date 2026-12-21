/* tests/marks.c: a mark made in a dev build (dev/mark.c), with dev/dev.c
   and dev/keep.c, driven as a shell drives them, on the example's core:
   Tab holds the game and draws the words over the picture, Backspace and
   Enter do what they say, Shift and Enter a new line, the keys still down when the mark ends reach
   the game only once let go, Escape drops one, and what is kept is the
   mark's line, its picture as the game drew it, and a session of the
   ticks alone. A pad does the same: both sticks pressed (L3 and R3)
   hold the game, B drops the mark, A keeps it with "(pad mark)" for
   words when none were typed, and the buttons still down reach the game
   only once let go. tests/marks runs it, then replays the session. The
   session goes to $FLOP_SESSIONS; the picture of the marked tick, raw,
   to argv[1]; argv[2] is the data file; to argv[3], where there is one, the
   note over the picture, a PPM. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "floplib.h"

static uint32_t px[FLOP_W * FLOP_H], game[FLOP_W * FLOP_H], clean[FLOP_W * FLOP_H];
static int16_t audio[FLOP_SAMPLES * FLOP_CHANNELS];
static struct flop_input in;
static int fails, ticks, padtick;

const char *flop_dev_env(const char *name) { return getenv(name); }
const char *flop_dev_exe(void) { return "./"; }
uint32_t flop_dev_read(const char *path, void *p, uint32_t cap) { (void)path, (void)p, (void)cap; return 0; }
uint64_t flop_dev_wall(void) { return (uint64_t)time(0); }
uint32_t flop_dev_pid(void) { return (uint32_t)getpid(); }
const void *flop_dev_data(uint32_t *size) { *size = 0; return 0; }
void flop_dev_reload(void) {}

int flop_dev_write(const char *path, const void *p, uint32_t n, int append)
{
    char d[4096];
    FILE *f;
    snprintf(d, sizeof d, "%s", path);
    for (char *s = d + 1; *s; s++)
        if (*s == '/')
            *s = 0, mkdir(d, 0777), *s = '/';
    if (!(f = fopen(path, append ? "ab" : "wb")))
        return -1;
    if (n && fwrite(p, 1, n, f) != n)
        n = 0, append = -1;
    return fclose(f) || append < 0 ? -1 : 0;
}

#define CHECK(c, what) do { if (!(c)) { printf("FAIL tests/marks: %s\n", what); fails++; } } while (0)

static void key(unsigned k, int down)
{
    in.keys[k >> 3] = (uint8_t)(down ? in.keys[k >> 3] | 1u << (k & 7) : in.keys[k >> 3] & ~(1u << (k & 7)));
}

/* One frame as a shell runs it: 1 if the tools held the game. */
static int frame(const char *typed)
{
    int hold;
    in.ntyped = (uint8_t)strlen(typed);
    memcpy(in.typed, typed, in.ntyped);
    hold = flop_dev_before(&in, px, 0, 0);
    if (!hold)
        flop_tick(&in, px, audio), ticks++;
    memcpy(game, px, sizeof px);             /* the picture as the game left it */
    flop_dev_after(px);
    in.ntyped = 0;
    return hold;
}

int main(int argc, char **argv)
{
    FILE *f;
    int i;

    static uint8_t data[1 << 20];
    size_t n = 0;

    if (argc < 3)
        return 2;
    if ((f = fopen(argv[2], "rb")))
        n = fread(data, 1, sizeof data, f), fclose(f);
    CHECK(n && !flop_load(data, (uint32_t)n), "the data file did not load");
    flop_init();
    flop_dev_begin();
    for (i = 0; i < 30; i++)
        CHECK(!frame(""), "a frame with no Tab was held");
    memcpy(clean, game, sizeof px);          /* tick 29's picture, under what the tools drew */
    f = fopen(argv[1], "wb");
    for (i = 0; i < FLOP_W * FLOP_H; i++) {
        uint8_t rgb[3] = { (uint8_t)(clean[i] >> 16), (uint8_t)(clean[i] >> 8), (uint8_t)clean[i] };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    key(0x2b, 1);                            /* Tab */
    CHECK(frame(""), "Tab did not hold the game");
    CHECK(memcmp(px, clean, sizeof px), "nothing was drawn over the held picture");
    key(0x2b, 0);
    CHECK(frame("the squarx"), "typing was not held");
    CHECK(frame("\be"), "typing was not held");
    key(0xe1, 1);                            /* Shift and Enter: a new line */
    CHECK(frame("\n"), "Shift and Enter's frame was not held");
    key(0xe1, 0);
    CHECK(frame("is red"), "Shift and Enter ended the mark");
    key(0x4f, 1);                            /* Right, down while typing */
    key(0x28, 1);                            /* Enter */
    unsigned sides = FLOP_MOUSE_BACK | FLOP_MOUSE_FORWARD;
    in.mouse = sides | FLOP_MOUSE_AT | FLOP_MOUSE_SHOWN;
    CHECK(frame("\n"), "Enter's frame was not held");
    CHECK(!frame(""), "the game was held after Enter");
    CHECK(!(in.keys[0x28 >> 3] & 1u << (0x28 & 7)) && !(in.keys[0x4f >> 3] & 1u << (0x4f & 7)),
          "keys down when the mark ended reached the game");
    CHECK(in.mouse == (FLOP_MOUSE_AT | FLOP_MOUSE_SHOWN), "the mark let side buttons through or hid the pointer");
    in.mouse = 0;
    key(0x28, 0);
    key(0x4f, 0);
    CHECK(!frame(""), "a frame after the mark was held");
    in.mouse = sides;
    key(0x4f, 1);
    CHECK(!frame("") && (in.keys[0x4f >> 3] & 1u << (0x4f & 7)), "Right pressed again did not reach the game");
    CHECK(in.mouse == sides, "side buttons pressed again did not reach the game");
    in.mouse = 0;
    key(0x4f, 0);
    key(0x2b, 1);
    CHECK(frame(""), "a second Tab did not hold the game");
    key(0x2b, 0);
    CHECK(frame("dropped\x1b"), "Escape's frame was not held");
    for (i = 0; i < 20; i++)
        CHECK(!frame(""), "a frame after Escape was held");
    in.pads = 1;
    in.pad[0].kind = FLOP_KIND_GENERIC;
    in.pad[0].buttons = FLOP_PAD_LS;         /* one stick alone: no mark */
    CHECK(!frame(""), "L3 alone held the game");
    in.pad[0].buttons = FLOP_PAD_LS | FLOP_PAD_RS;
    CHECK(frame(""), "L3 and R3 did not hold the game");
    in.pad[0].buttons = 0;
    CHECK(frame(""), "the pad's mark was not held");
    in.pad[0].buttons = FLOP_PAD_B;
    CHECK(frame(""), "B's frame was not held");
    CHECK(!frame("") && !(in.pad[0].buttons & FLOP_PAD_B), "B down when the mark was dropped reached the game");
    in.pad[0].buttons = 0;
    for (i = 0; i < 5; i++)
        CHECK(!frame(""), "a frame after B was held");
    in.pad[0].buttons = FLOP_PAD_RS;
    CHECK(!frame(""), "R3 alone held the game");
    padtick = ticks - 1;                     /* the picture on the screen as the mark opens */
    in.pad[0].buttons = FLOP_PAD_RS | FLOP_PAD_LS;
    CHECK(frame(""), "R3 then L3 did not hold the game");
    CHECK(frame(""), "the pad's mark was not held");
    in.pad[0].buttons = FLOP_PAD_RS | FLOP_PAD_LS | FLOP_PAD_A;
    CHECK(frame(""), "A's frame was not held");
    CHECK(!frame("") && !in.pad[0].buttons, "buttons down when the mark was kept reached the game");
    in.pad[0].buttons = FLOP_PAD_A;          /* the sticks let go, A still down */
    CHECK(!frame("") && !in.pad[0].buttons, "A held from the mark reached the game");
    in.pad[0].buttons = 0;
    CHECK(!frame(""), "a frame after the pad's mark was held");
    in.pad[0].kind = FLOP_KIND_DUALSENSE;    /* a long one, by the keys as a pad lies there */
    key(0x2b, 1);
    CHECK(frame(""), "a third Tab did not hold the game");
    key(0x2b, 0);
    for (i = 0; i < 400; i++)
        CHECK(frame("far words "), "a long mark was not held");
    if (argc > 3) {                          /* the note as it is seen */
        f = fopen(argv[3], "wb");
        fprintf(f, "P6 %d %d 255\n", FLOP_W, FLOP_H);
        for (i = 0; i < FLOP_W * FLOP_H; i++) {
            uint8_t rgb[3] = { (uint8_t)(px[i] >> 16), (uint8_t)(px[i] >> 8), (uint8_t)px[i] };
            fwrite(rgb, 1, 3, f);
        }
        fclose(f);
    }
    CHECK(frame("\n") && !frame(""), "the long mark was not kept");
    in.pad[0].buttons = FLOP_PAD_A;
    CHECK(!frame("") && in.pad[0].buttons == FLOP_PAD_A, "A pressed again did not reach the game");
    in.pad[0].buttons = 0;
    for (i = 0; i < 10; i++)
        CHECK(!frame(""), "a frame after the pad's mark was held");
    flop_dev_end();
    printf("%d ticks %d\n", ticks, padtick);
    return fails != 0;
}
