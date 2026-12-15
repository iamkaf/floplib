/* fx.c: the effects player (render/fx.h), for tests/fx: what the format
   says that can be counted or measured, on tests/effects/ as tools/fx
   compiles it (names.h its numbers), alike built by gcc, by clang and for
   the web.

   - births: on their ticks, as many as said, at every amount; lives as
     long as said, every length of a range among them; a stop ends births
     and no life.
   - the pulse and the motion, tick by tick: where each must be.
   - becoming and leaving, riding a mount, out of it into the world.
   - births along the way of a mount that moves: the format's table, its
     turns, what breaks them, and whose do not spread.
   - the play's number, its size, its tint as it was at each birth.
   - the largest numbers a file may have, at the largest size.
   - chance: ranges reach both ends, a cone is filled evenly.
   - strips: what joins, what breaks, knots that die in the middle.
   - a long fall against doubles.
   - a pool far too small, every effect at once, its links whole all along.
   - a streak's line, in the world and of its own: the format's example, what
     a kind became and what rides its mount.
   - how little a glow's rim and a streak's tail darken.
   - drawn: the colours, the widths, how far a streak goes back, and how
     wide a streak, a ribbon and a ball are by the eye.

   It says what fails. fx_test gives the hash of every particle and picture
   it made. Hosted, it has a main; for the web, tests/fx.mjs is it. */

#include "render/fx.h"
#include "render/frame.h"
#include "render/place.h"
#include "dev/fnv.h"
#include "build/fx/names.h"

struct rd_place pl;
const struct rd_place *place = &pl;
int sh_on;
void sh_dir(int32_t d[3]) { d[0] = 0, d[1] = 16384, d[2] = 0; }
void sh_dark(uint32_t *g) { (void)g; }
void cs_fill(int32_t (*w)[3], int n) { (void)w, (void)n; }

#ifdef __wasm__
__attribute__((import_module("env"), import_name("fail"))) void tell(const char *what, double a, double b);
#else
#include <stdio.h>
static void tell(const char *what, double a, double b) { printf("FAIL tests/fx.c: %s: %g, %g\n", what, a, b); }
#endif

/* the kinds, as the files have them */
enum { SEVEN, RANGE, FIRST, SECOND, STRIP, PARENT, FREE, KNOT, CRUMB, MOTE, DISC, EVEN, SOON, THEN, DASH, DOT, DUST, DRIFT, SPECK, VAST, SHARD, BEAM, SASH, LINE, LINE_OWN, SEED };
#define N 2048
static struct fx_table t;
static struct fx_bit bits[N];
static struct fx_pool pool;
static struct fx_mount o;              /* standing still, as each part begins */
static uint32_t px[FR_W * FR_H];
static int fails;
static uint32_t trace = FLOP_FNV;
uint8_t fx_rows[65536];

static void check(int ok, const char *what, double a, double b)
{
    if (!ok && fails++ < 20)
        tell(what, a, b);
}

static double gap(double a, double b) { return a > b ? a - b : b - a; }

static int play(int e, uint32_t number, int size)
{
    fx_init(&pool, &t, bits, N);
    return fx_start(&pool, e, &o, number, size);
}

static int go(int e, int amount)
{
    static const struct fx_mount still = FX_STILL;
    o = still, o.amount = amount;
    return play(e, 0, 1000);
}

static int alive(int k)
{
    int n = 0;
    for (int i = 0; i < N; i++)
        n += bits[i].life && (k < 0 || bits[i].kind == k);
    return n;
}

static int one(int k)
{
    for (int i = 0; i < N; i++)
        if (bits[i].life && bits[i].kind == k)
            return i;
    return -1;
}

static uint32_t tick(void)             /* the births it gave */
{
    uint32_t was = pool.born;

    fx_tick(&pool);
    for (int i = 0; i < pool.n; i++)
        if (bits[i].life) {
            for (int c = 0; c < 3; c++)
                trace = flop_fnv(trace, (uint32_t)(bits[i].p[c] >> 8), 4);
            trace = flop_fnv(flop_fnv(trace, bits[i].size, 4), (uint32_t)bits[i].age << 16 | bits[i].kind, 4);
        }
    check(fx_live(&pool) == alive(-1), "fx_live", fx_live(&pool), alive(-1));
    return pool.born - was;
}

static int fresh(int k)                /* how many of kind k this tick gave */
{
    int n = 0;
    for (int i = 0; i < N; i++)
        n += bits[i].life && bits[i].kind == k && !bits[i].age && bits[i].odd == (pool.tick & 1);
    return n;
}

static double mm(const struct fx_bit *b, int c) { return (double)b->p[c] / FX_FINE; }

static int strips(void)                /* how many strips the living knots make */
{
    int n = 0;
    for (int i = 0; i < N; i++)
        n += bits[i].life && t.kind[bits[i].kind].shape == FX_RIBBON && bits[i].older < 0;
    return n;
}

/* every knot's neighbours are its strip's and know it, and who holds a strip holds its newest */
static void whole(void)
{
    int held = 0, owned = 0;

    for (int i = 0; i < pool.n; i++) {
        const struct fx_bit *b = bits + i;
        if (!b->life)
            continue;
        check(b->older < 0 || (bits[b->older].life && bits[b->older].newer == i), "a knot's older is not its own", i, b->older);
        check(b->newer < 0 || (bits[b->newer].life && bits[b->newer].older == i && b->owner == -1), "a knot's newer is not its own", i, b->newer);
        check(b->tail < 0 || (b->tail != i && bits[b->tail].life && bits[b->tail].owner == i), "a strip's parent holds another's knot", i, b->tail);
        held += b->tail >= 0, owned += b->owner != -1;
    }
    for (int i = 0; i < FX_RUNS; i++)
        for (int k = 0; k < FX_EACH; k++)
            held += pool.run[i].on && pool.run[i].e[k].tail >= 0;
    check(held == owned, "strips held, and knots that say whose", held, owned);
}

static void births(void)
{
    int run, i, a;

    go(EFFECT_SCHEDULE, 1000);         /* at 5, for 10, every 3, count 4, loop 30 */
    for (i = 0; i < 90; i++) {
        int k = i % 30, want = k == 5 || k == 8 || k == 11 || k == 14 ? 4 : 0, got = (int)tick();
        check(got == want, "schedule: births at a tick", i, got);
    }
    go(EFFECT_EDGE, 1000);             /* at 2, for 9, every 3: not at 11, its end */
    for (i = 0; i < 20; i++) {
        int got = (int)tick();
        check(got == (i == 2 || i == 5 || i == 8), "edge: births at a tick", i, got);
    }
    run = go(EFFECT_BURST, 1000);      /* bursts at 3 and 4, lives of 5 .. 9 */
    {
        int ends[16] = { 0 };
        for (i = 0; i < 20; i++) {
            int got = (int)tick();
            check(got == (i == 3 || i == 4 ? 200 : 0), "burst: births at a tick", i, got);
            for (int k = 0; k < N; k++) {
                if (bits[k].life && !bits[k].age)
                    ends[bits[k].life & 15]++;
                check(!bits[k].life || (bits[k].life >= 5 && bits[k].life <= 9 && bits[k].age == i - 3 - (k >= 200)), "burst: a life, at a tick",
                      bits[k].life, i);
            }
            check(fx_on(&pool, run) == (fx_live(&pool) || i < 5), "burst: on at a tick", fx_on(&pool, run), i);
        }
        for (i = 5; i <= 9; i++)
            check(ends[i] > 40, "burst: lives of a length", i, ends[i]);
    }
    for (a = 0; a <= 1000; a += 125) { /* one a tick, at an amount */
        int sum = 0;
        run = go(EFFECT_HALF, a);
        for (i = 0; i < 600; i++) {
            int got = (int)tick();
            sum += got;
            check(a != 500 || got == (i & 1), "half: births at a tick", i, got);
        }
        check(sum == 600 * a / 1000, "births in 600 ticks at an amount", a, sum);
        check(pool.run[0].e[0].births == (uint32_t)sum, "skipped births took a number", a, sum);
    }
    fx_stop(&pool, run);
    for (i = 0; i < 8; i++)
        check(!tick(), "a birth after the stop", i, 0);
    check(!fx_live(&pool) && !fx_on(&pool, run), "stopped, and after the longest life", fx_live(&pool), fx_on(&pool, run));
    a = fx_start(&pool, EFFECT_HALF, &o, 0, 1000);
    fx_stop(&pool, run), fx_move(&pool, run, &o);
    check(a != run && fx_on(&pool, a) && !fx_on(&pool, run), "a name kept too long names another", a, run);
    tick();
    check(fx_live(&pool) == 1, "a name kept too long stopped another", a, run);
    check(fx_start(&pool, t.neffects, &o, 0, 1000) == -1 && fx_start(&pool, -1, &o, 0, 1000) == -1, "an effect not there began", 0, 0);
    for (i = 1; i < FX_RUNS; i++)
        check(fx_start(&pool, EFFECT_HALF, &o, 0, 1000) >= 0, "no room for a play", i, FX_RUNS);
    check(fx_start(&pool, EFFECT_HALF, &o, 0, 1000) == -1, "room for more plays than there is", i, FX_RUNS);
}

/* the pulse's table: new dots and dust, living dots and dust, and their centres' lowest and highest, mm */
static void pulse(void)
{
    static const int want[5][6] = { { 1, 1, 1, 1, 0, 0 }, { 0, 1, 1, 2, 0, 10 }, { 0, 1, 0, 2, 10, 20 }, { 0, 0, 0, 1, 30, 30 }, { 0 } };
    int run, i, size;

    for (size = 1000; size <= 2000; size += 1000) {
        go(EFFECT_PULSE, 1000);
        run = play(EFFECT_PULSE, 0, size);
        for (i = 0; i < 5; i++) {
            double lo = 1e9, hi = -1e9;
            if (i == 2)
                fx_stop(&pool, run);
            tick();
            for (int k = 0; k < N; k++)
                if (bits[k].life) {
                    lo = mm(bits + k, 1) < lo ? mm(bits + k, 1) : lo, hi = mm(bits + k, 1) > hi ? mm(bits + k, 1) : hi;
                    check(!bits[k].p[0] && !bits[k].p[2], "pulse: x and z", mm(bits + k, 0), mm(bits + k, 2));
                }
            check(fresh(DOT) == want[i][0] && fresh(DUST) == want[i][1], "pulse: new dots and dust", fresh(DOT), fresh(DUST));
            check(alive(DOT) == want[i][2] && alive(DUST) == want[i][3], "pulse: living dots and dust", alive(DOT), alive(DUST));
            check(i == 4 || (gap(lo, want[i][4] * size / 1000) < 1e-3 && gap(hi, want[i][5] * size / 1000) < 1e-3), "pulse: lowest and highest", lo, hi);
        }
    }
    for (int a = 500; a <= 1000; a += 500) {
        go(EFFECT_PULSE, a);
        for (i = 0; i < 12; i++) {
            tick();
            check(fresh(DOT) == (a == 1000 ? i % 2 == 0 : i % 4 == 2), "pulse: dots at a tick, at an amount", i, a);
        }
    }
    go(EFFECT_MOTION, 1000);
    o.v[0] = 65536 * 120 / 1000, o.amount = 1000;   /* 120 mm/s, to the 1/65536 m/s */
    play(EFFECT_MOTION, 0, 1000);
    pool.wind[2] = 65536 * 120 / 1000;
    tick(), tick();
    i = one(DRIFT);
    check(gap(mm(bits + i, 0), .5) < 1e-3 && gap(mm(bits + i, 1), 5.5) < 1e-3, "motion: x and y", mm(bits + i, 0), mm(bits + i, 1));
    check(gap(mm(bits + i, 2), 1) < 1e-3, "motion: z", mm(bits + i, 2), 1);
}

/* the births of kind k this tick, in their order: where along c, mm */
static int where(int k, int c, double at[16])
{
    int n = 0;
    for (int i = 0; i < N; i++)
        if (bits[i].life && bits[i].kind == k && !bits[i].age && bits[i].odd == (pool.tick & 1) && n < 16)
            at[n++] = mm(bits + i, c);
    return n;
}

/* a mount going 9 m/s along x, 150 mm a tick, at `amount`, as tick i begins */
static void goes(int run, int i, int amount)
{
    o.at[0] = (i * 150 * FX_M + 500) / 1000, o.v[0] = 9 * 65536, o.amount = amount;
    if (run >= 0)
        fx_move(&pool, run, &o);
}

static int begins_going(int e, int amount)
{
    go(e, amount), goes(-1, 0, amount);
    return play(e, 0, 1000);
}

/* a tick's births of kind k are these, along x from the mount's start, n of them */
static void are(int k, int i, int n, const double *want, const char *what)
{
    double at[16];
    int got = where(k, 0, at);

    check(got == n, what, i, got);
    for (int j = 0; j < n && j < got; j++)
        check(gap(at[j], want[j]) < .2, what, at[j], want[j]);
}

static void paths(void)
{
    /* the format's table: births at an amount of 500, 5 at a time, so 2 and 3 in turn */
    static const struct { int e; struct { int n; double at[3]; } tick[6]; } table[4] = {
        { EFFECT_PATH, { { 2, { 0, 0 } }, { 3, { 50, 100, 150 } }, { 2, { 225, 300 } }, { 3, { 350, 400, 450 } }, { 2, { 525, 600 } }, { 3, { 650, 700, 750 } } } },
        { EFFECT_PATH_EVERY, { { 2, { 0, 0 } }, { 0 }, { 3, { 100, 200, 300 } }, { 0 }, { 2, { 450, 600 } }, { 0 } } },
        { EFFECT_PATH_INHERIT, { { 2, { 0, 0 } }, { 3, { 150, 150, 150 } }, { 2, { 300, 300 } }, { 3, { 450, 450, 450 } }, { 2, { 600, 600 } }, { 3, { 750, 750, 750 } } } },
        { EFFECT_PATH_FOR, { { 2, { 0, 0 } }, { 3, { 50, 100, 150 } }, { 2, { 225, 300 } }, { 0 }, { 3, { 600, 600, 600 } }, { 2, { 675, 750 } } } },
    };
    static const double still[5] = { 0 };
    double at[16], was[2] = { 0 };
    int run, i;

    for (int k = 0; k < 4; k++) {
        run = begins_going(table[k].e, 500);
        for (i = 0; i < 6; i++) {
            goes(run, i, 500), tick();
            are(SPECK, i, table[k].tick[i].n, table[k].tick[i].at, "path: births at a tick of the format's table");
        }
    }

    run = begins_going(EFFECT_PATH, 1000);   /* a first tick on the move gives all five at the mount; each after goes on, round a corner too */
    for (i = 0; i < 12; i++) {
        double x[16], z[16];
        if (i)
            o.at[i < 6 ? 0 : 2] += 600, o.v[0] = i < 6 ? 600 * 960 : 0, o.v[2] = i < 6 ? 0 : 600 * 960;   /* 600/4096 m a tick */
        else
            o.at[0] = 0, o.v[0] = 600 * 960;
        fx_move(&pool, run, &o), tick();
        check(where(SPECK, 0, x) == 5 && where(SPECK, 2, z) == 5, "corner: births at a tick", i, where(SPECK, 0, x));
        for (int j = 0; j < 5; j++) {
            double dx = x[j] - was[0], dz = z[j] - was[1], step = i ? 600 / 4.096 / 5 : 0;
            check(gap(dx, i < 6 ? step : 0) < 1e-2 && gap(dz, i < 6 ? 0 : step) < 1e-2, "corner: a birth, on from the one before it", dx, dz);
            was[0] = x[j], was[1] = z[j];
        }
    }

    run = begins_going(EFFECT_PATH, 1000);   /* an amount of 0 breaks it, as it does a strip */
    for (i = 0; i < 5; i++) {
        static const double broken[5] = { 450, 450, 450, 450, 450 }, on[5] = { 480, 510, 540, 570, 600 };
        goes(run, i, i == 2 ? 0 : 1000), tick();
        if (i > 1)
            are(SPECK, i, i == 2 ? 0 : 5, i == 3 ? broken : on, "path: after an amount of 0, at a tick");
    }
    run = begins_going(EFFECT_PATH_EVERY, 1000);   /* and so between its births */
    for (i = 0; i < 3; i++) {
        static const double broken[5] = { 300, 300, 300, 300, 300 };
        goes(run, i, i == 1 ? 0 : 1000), tick();
        if (i == 2)
            are(SPECK, i, 5, broken, "path: after an amount of 0 between births, at a tick");
    }
    run = begins_going(EFFECT_PATH, 100);    /* half a birth first: none, and the next still go on from there */
    tick();
    are(SPECK, 0, 0, still, "path: half a birth, at a tick");
    goes(run, 1, 1000), tick();
    {
        static const double on[5] = { 30, 60, 90, 120, 150 };
        are(SPECK, 1, 5, on, "path: after half a birth, at a tick");
    }
    run = begins_going(EFFECT_PATH_DOTS, 1000);   /* what one leaves as it is born is where it was born */
    tick(), goes(run, 1, 1000), tick();
    {
        static const double on[5] = { 30, 60, 90, 120, 150 };
        double last = -1;
        are(DOT, 1, 5, on, "path: those that leave others");
        for (i = where(DUST, 0, at); i--;)
            for (int j = 0; j < 5; j++)
                last += gap(at[i], on[j]) < .2;
        check(last == 4, "path: left at births", last, 4);
    }
    run = begins_going(EFFECT_PATH_BURST, 1000);   /* bursts keep together, and what rides its mount rides it */
    for (i = 0; i < 8; i++) {
        double here[5];
        for (int j = 0; j < 5; j++)
            here[j] = i * 150;
        goes(run, i, 1000), tick();
        are(SPECK, i, i & 1 ? 0 : 5, here, "path: a burst, at a tick");
    }
    run = begins_going(EFFECT_PATH_LOCAL, 1000);
    for (i = 0; i < 4; i++)
        goes(run, i, 1000), tick(), are(SPECK, i, 5, still, "path: on its mount, at a tick");
}

static void children(void)
{
    double y = 0, v = 3000, x = 0;
    int run, i, a, b, k;

    go(EFFECT_CHAIN, 1000);            /* 6 ticks, then 4, none between and none twice, its last move made */
    pool.wind[0] = 65536 * 4;
    for (i = 0; i < 12; i++) {
        tick();
        a = one(FIRST), b = one(SECOND);
        check((a >= 0) == (i < 6) && (b >= 0) == (i >= 6 && i < 10), "becomes: which lives", i, b);
        if (i && i <= 6)
            v = (v + 10) * .95, y += v / 60, x += 1000 / 60.;
        else if (i)
            y += v / 60;               /* the second has no rise, drag or wind */
        k = a >= 0 ? a : b;
        if (k >= 0)
            check(gap(mm(bits + k, 1), y) < 1e-3 && gap(mm(bits + k, 0), x) < 1e-3, "becomes: y, and where it should be", mm(bits + k, 1), y);
    }

    /* riding its mount: no wind, no inherit. The file's x is the mount's left. What it becomes is the world's,
       the mount's way added; and turned with it */
    for (int turned = 0; turned < 2; turned++) {
        run = go(EFFECT_RIDER, 1000);
        pool.wind[0] = 65536 * 4;
        if (turned)                    /* on its side: its up along the world's x, its right the world's down */
            o.turn[0][0] = 0, o.turn[0][1] = FX_ONE, o.turn[1][0] = -FX_ONE, o.turn[1][1] = 0;
        for (i = 0, y = 0, v = 3000; i < 8; i++) {
            struct fx_mount m = o;
            double up = turned ? 0 : 10, left = turned ? 10 : 0;
            static double w;           /* along the mount's left, which the world's rise turns to */
            w = i ? w : 0;
            m.at[0] = i * 2 * FX_M, m.v[0] = 120 * 65536;
            if (i && i <= 6)
                v = (v + up) * .95, y += v / 60;
            fx_move(&pool, run, &m);
            tick();
            a = one(FIRST), b = one(SECOND);
            check(i > 5 ? b >= 0 && !bits[b].local : a >= 0 && bits[a].local, "riding: local, at a tick", i, b);
            if (a >= 0)
                check(gap(mm(bits + a, 0), -1000) < (left ? 40 : 1e-3) && gap(mm(bits + a, 1), y) < 1e-3, "riding: in its mount's frame", mm(bits + a, 0), mm(bits + a, 1));
            if (b >= 0 && i == 6 && !turned)
                check(gap(mm(bits + b, 0), 11000) < 1e-2 && gap(mm(bits + b, 1), y) < 1e-2, "riding: it became, at", mm(bits + b, 0), mm(bits + b, 1));
            if (b >= 0 && i == 6 && turned)
                check(gap(mm(bits + b, 0), 12000 + y) < 1 && mm(bits + b, 1) > 1000 && mm(bits + b, 1) < 1010, "riding on its side: it became, at",
                      mm(bits + b, 0), mm(bits + b, 1));
            if (b >= 0 && i == 7)
                check(gap(mm(bits + b, 0), (turned ? 12000 + y + v / 60 : 11000) + 2000) < 1, "riding: what it became goes on as it did", mm(bits + b, 0), turned);
        }
    }

    go(EFFECT_LITTER, 1000);           /* at ages 0, 5 and 10 of 11, each parent a strip of its own */
    for (i = 0; i < 20; i++) {
        tick();
        check(alive(STRIP) == (i < 5 ? 2 : i < 10 ? 4 : 6), "leaves: alive at a tick", i, alive(STRIP));
        check(strips() == 2, "leaves: strips of two parents", i, strips());
        whole();
    }
}

static void plays(void)
{
    static uint32_t key[3][120];
    static int32_t most[4];
    int i, run, same = 0;

    for (int s = 0; s < 3; s++) {      /* a number gives a play, and a loop's births are none of the last one's */
        go(EFFECT_HALF, 1000);
        play(EFFECT_HALF, s == 2 ? 7 : 0, 1000);
        for (i = 0; i < 120; i++) {
            tick();
            for (int k = 0; k < N; k++)
                if (bits[k].life && !bits[k].age)
                    key[s][i] = bits[k].key;
        }
    }
    for (i = 0; i < 120; i++) {
        same += (i < 60 && key[0][i] == key[0][i + 60]) || key[0][i] == key[2][i];
        check(key[0][i] == key[1][i], "the same play gave another birth", i, 0);
    }
    check(!same, "births alike that should not be", same, 0);

    for (int s = 0; s < 4; s++) {      /* a size scales where, how fast, the rise and the width, once, a child's too */
        static const int size[4] = { 1000, 250, 10000, 100000 };
        go(EFFECT_RIDER, 1000);
        play(EFFECT_RIDER, 0, size[s]);
        for (i = 0; i < 9; i++)
            tick();
        i = one(SECOND);
        check(gap(mm(bits + i, 0), -size[s]) < 1e-2, "size: the offset", mm(bits + i, 0), size[s]);
        most[s] = (int32_t)(bits[i].p[1] / size[s]);
    }
    check(gap(most[0], most[1]) <= most[0] / 1e5 && gap(most[0], most[2]) <= most[0] / 1e5 && gap(most[0], most[3]) <= most[0] / 1e5,
          "size: the way gone", most[1], most[2]);
    go(EFFECT_FALL, 1000);             /* what the mount gives is not scaled, nor the wind */
    o.v[0] = 10 * 65536;
    play(EFFECT_FALL, 0, 0);
    pool.wind[2] = 65536 * 5;
    tick(), tick();
    i = one(FREE);
    check(gap(mm(bits + i, 0), 3000 * .985 / 60) < 1e-2 && gap(mm(bits + i, 2), 50) < 1e-2 && !bits[i].p[1], "size 0: the mount's and the wind's", mm(bits + i, 0),
          mm(bits + i, 2));

    run = go(EFFECT_PULSE, 1000);      /* a birth keeps its tint, a child's as it is then */
    o.tint = 0x112233;
    fx_move(&pool, run, &o);
    tick();
    o.tint = 0x445566;
    fx_move(&pool, run, &o);
    tick();
    for (i = same = 0; i < N; i++)
        if (bits[i].life) {
            same++;
            check(bits[i].tint == (bits[i].age ? 0x112233u : 0x445566u), "tint: of one of an age", bits[i].tint, bits[i].age);
        }
    check(same == 3, "tint: how many", same, 3);
}

/* a radius's chance: evenly up to its `vary` either way, both ends met, times its parent's; and a child's own chance */
static void widths(void)
{
    int least = 1 << 20, most = 0, below = 0, n = 0, children = 0, same = 0;

    go(EFFECT_PATCHY, 1000);
    for (int s = 0; s < 3000; s++) {
        tick();
        for (int i = 0; i < N; i++) {
            int size = (int)((bits[i].size * 1000ll + 32768) >> 16);
            if (!bits[i].life || bits[i].age || bits[i].odd != (pool.tick & 1))
                continue;
            if (bits[i].kind == KNOT)
                n++, least = size < least ? size : least, most = size > most ? size : most, below += size < 1000;
            check(bits[i].kind != KNOT || (size >= 800 && size <= 1200), "vary: past its ends", size, 200);
            check(bits[i].kind != CRUMB || (size >= 400 && size <= 1800), "vary: a child's, past its parent's times its own", size, 500);
        }
        for (int i = 0, last = -1; s % 100 == 50 && i < N; i++)   /* the strip one knot leaves: every key its own */
            if (bits[i].life && bits[i].kind == KNOT && bits[i].tail >= 0)
                for (last = bits[i].tail; bits[last].older >= 0; last = bits[last].older)
                    children++, same += bits[last].key == bits[bits[last].older].key;
    }
    check(least == 800 && most == 1200, "vary: its ends", least, most);
    check(gap(2. * below, n) < n * .08, "vary: less, and more", below, n - below);
    check(children > 100 && !same, "one parent's children alike", same, children);
}

static void cones(void)
{
    static const struct { int e, n; double cosine, x, y, z; } cone[2] = {
        { EFFECT_CONE, 1000, .8660254, -.42426407, .56568542, -.70710678 }, { EFFECT_PENCIL, 1000, .99939083, 0, 1, 0 } };

    for (int k = 0; k < 2; k++) {
        double sum = 0, least = 1, across = 0;
        int i, n = 0, far = 0;
        go(cone[k].e, 1000);
        for (i = 0; i < 5; i++)
            tick();
        for (i = 0; i < N; i++)
            if (bits[i].life && !bits[i].age) {   /* the last tick's, as they were born: 1 m/s */
                double c = ((double)bits[i].v[0] * cone[k].x + (double)bits[i].v[1] * cone[k].y + (double)bits[i].v[2] * cone[k].z) / (1000. * FX_FINE / 60);
                double u = (1 - c) / (1 - cone[k].cosine);
                sum += u, least = c < least ? c : least, n++, far += u > .5, across += (double)bits[i].v[2] / (1000. * FX_FINE / 60) - c * cone[k].z;
            }
        check(n == 200 && fails < 20, "cone: births", n, 200);
        check(least > cone[k].cosine - 3e-4, "cone: the widest, past its edge", least, cone[k].cosine);
        check(gap(sum / n, .5) < .08 && gap(far, 100) < 25, "cone: not filled evenly, out from its middle", sum / n, far);
        check(gap(across / n, 0) < .1, "cone: not filled evenly, round", across / n, 0);
    }
    {                                  /* a box: every side reached, and none passed */
        double lo[3] = { 0 }, hi[3] = { 0 };
        for (uint32_t s = 0; s < 300; s++) {
            go(EFFECT_DRIFTING, 1000);
            play(EFFECT_DRIFTING, s, 1000);
            tick();
            for (int c = 0; c < 3; c++)
                lo[c] = mm(bits, c) < lo[c] ? mm(bits, c) : lo[c], hi[c] = mm(bits, c) > hi[c] ? mm(bits, c) : hi[c];
        }
        check(lo[0] >= -500 && lo[0] < -480 && hi[0] <= 500 && hi[0] > 480, "area: x", lo[0], hi[0]);
        check(lo[2] >= -250 && lo[2] < -240 && hi[2] <= 250 && hi[2] > 240, "area: z", lo[2], hi[2]);
        check(gap(hi[1], 500) < 1e-6 && lo[1] == 0, "area: y, its offset alone", lo[1], hi[1]);
    }
}

static void ribbons(void)
{
    int run, i;

    run = go(EFFECT_STRIPS, 500);      /* one strip, across loops and births skipped; an amount of 0 starts another */
    for (i = 0; i < 60; i++)
        tick(), whole();
    check(alive(STRIP) == 15 && strips() == 1, "strips: knots and strips", alive(STRIP), strips());
    o.amount = 0;
    fx_move(&pool, run, &o);
    tick(), whole();
    o.amount = 1000;
    fx_move(&pool, run, &o);
    for (i = 0; i < 9; i++)
        tick(), whole();
    check(strips() == 2, "an amount of 0 did not break the strip", strips(), 2);
    fx_stop(&pool, run);
    for (i = 0; i < 90; i++)
        check(!tick(), "a birth after the stop", i, 0);

    go(EFFECT_SHORT, 1000);            /* one tick short of its loop: a strip a loop */
    for (i = 0; i < 80; i++) {
        tick(), whole();
        check(strips() == i / 20 + 1, "a strip a loop: at a tick", i, strips());
    }

    go(EFFECT_PATCHY, 1000);           /* knots that die between others: one strip still, of every living one in order */
    for (i = 0; i < 200; i++) {
        int n = 0, at = -1;
        tick(), whole();
        for (int k = 0; k < N; k++)
            if (bits[k].life && bits[k].kind == KNOT && bits[k].newer < 0)
                check(at < 0, "patchy: two ends at a tick", i, k), at = k;
        check(at >= 0 && bits[at].owner == -2, "patchy: no end is the emitter's, at a tick", i, at);
        for (int age = -1; at >= 0; at = bits[at].older, n++)
            check(bits[at].age > age, "patchy: out of order, at a tick", i, bits[at].age), age = bits[at].age;
        check(n == alive(KNOT), "patchy: knots in the strip, and alive", n, alive(KNOT));
    }
    check(alive(KNOT) > 10 && alive(CRUMB) && alive(MOTE), "patchy: too few to tell", alive(KNOT), alive(MOTE));
}

static void fall(void)
{
    double p[3] = { 0 }, v[3] = { -12345 + 3000, 0, 0 }, worst = 0;

    go(EFFECT_FALL, 1000);
    o.v[0] = 10 * 65536;
    play(EFFECT_FALL, 0, 1000);
    pool.wind[2] = 65536 * 5;
    tick();
    for (int i = 1; i < 200; i++) {
        tick();
        v[1] -= 9800 / 60.;
        for (int c = 0; c < 3; c++) {
            double d;
            v[c] *= .985, p[c] += (v[c] + (c == 2 ? 3000 : 0)) / 60;
            d = gap(p[c], mm(bits + one(FREE), c));
            worst = d > worst ? d : worst;
        }
    }
    check(worst < .01, "a fall of 200 ticks is off by mm", worst, -p[1]);
}

/* too little room for what is asked, of every effect at once, mounts moving and stopping */
static void crowded(void)
{
    int run[FX_RUNS], i;

    for (int n = 0; n < 48; n += 1 + n / 2) {
        go(0, 1000);
        fx_init(&pool, &t, bits, n);
        for (i = 0; i < FX_RUNS; i++)
            run[i] = -1;
        for (int k = 0; k < 400; k++) {
            i = (int)(fx_hash((uint32_t)n, (uint32_t)k) % FX_RUNS);
            o.at[0] = k * 100, o.amount = k % 7 ? 1000 : 0;
            if (fx_on(&pool, run[i]) && k % 5 == 0)
                fx_stop(&pool, run[i]);
            else if (fx_on(&pool, run[i]))
                fx_move(&pool, run[i], &o);
            else
                run[i] = fx_start(&pool, k % 3 ? k % t.neffects : EFFECT_PATCHY, &o, (uint32_t)k, 1000);
            for (int j = n; j < N; j++)
                bits[j].life = 0;
            tick(), whole();
        }
        check(n == 47 ? pool.lost > 1000 : !n || pool.lost, "crowded: never full", n, pool.lost);
    }
}

/* ---- drawn ---- */

static int low, high, first, last;     /* the rows and columns drawn on, the last time */

static int seen(int32_t far, int32_t zoom)   /* the pixels covered, from so far (Q12 m) back, level with the mount */
{
    struct view vw;
    int n = 0;

    vw_set(&vw, 0, 0, -far, 0, 0);
    vw_zoom(&vw, zoom);
    fr_clear();
    dr_begin();
    fx_draw(&pool, &vw, 100 * FX_M, 0);
    fr_finish(px);
    low = first = 1 << 20, high = last = -1;
    for (int i = 0; i < FR_W * FR_H; i++) {
        trace = flop_fnv(trace, px[i], 4);
        if (!fr_z[i])
            continue;
        n++, low = i / FR_W < low ? i / FR_W : low, high = i / FR_W;
        first = i % FR_W < first ? i % FR_W : first, last = i % FR_W > last ? i % FR_W : last;
    }
    return n;
}

static int drawn(void) { return seen(8 * FX_M, 256); }

static int tall(int x)                 /* the pixels covered in a column */
{
    int n = 0;
    for (int i = 0; i < FR_H; i++)
        n += fr_z[i * FR_W + x] != 0;
    return n;
}

#define MIDDLE (FR_H / 2 * FR_W + FR_W / 2)

static void pictures(void)
{
    static const int grow[3] = { EFFECT_EVEN, EFFECT_SOON, EFFECT_THEN };
    static const double wide[3] = { .5, .25, .75 };   /* its radius half way through its life */
    int i, n, run;
    double r;

    for (i = 0; i < 16; i++)
        pl.look.pal[i] = (uint32_t)i * 0x111111u;
    for (i = 0; i < FR_RAMPS; i++)
        pl.look.ramp[i].n = 1, pl.look.ramp[i].e[0] = 8;
    pl.sun_up = 0x2000, pl.shade = 128, pl.far = 4000 * FX_M;
    fr_look(&pl.look);
    fr_img_dark(255);

    go(EFFECT_DISC, 1000);             /* a colour of the game's, exactly; a size twice as wide */
    o.tint = 0x2080e0;
    play(EFFECT_DISC, 0, 1000);
    tick();
    n = drawn();
    r = last - first + 1;
    check(fr_ic[MIDDLE] == 0x2080e0 && (px[MIDDLE] & 0xffffff) == 0x2080e0, "drawn: the tint", fr_ic[MIDDLE], px[MIDDLE]);
    check(gap(r, 2 * FR_W / 2 / 8) < FR_W / 2 / 8 * .25, "drawn: a disc's width, 1 m at 8 m", r, 2 * FR_W / 2 / 8);
    play(EFFECT_DISC, 0, 2000);
    tick();
    i = drawn();
    check(gap(i, 4 * n) < n * .15, "drawn: at twice the size, the pixels", i, n);
    play(EFFECT_DISC, 0, 0);
    tick();
    check(!drawn(), "drawn: at no size", 0, 0);

    for (int k = 0; k < 3; k++) {      /* half way: the middle colour, and the radius by its curve */
        double all = 0;
        go(grow[k], 1000);
        tick();
        for (i = 0; i < 50; i++) {
            if (!i)
                drawn(), all = high - low + 1;
            tick();
        }
        drawn();
        check(fr_ic[MIDDLE] == 0x00ff00, "drawn: the middle colour", fr_ic[MIDDLE], k);
        check(gap((high - low + 1) / all, wide[k]) < .06, "drawn: half way through, as wide", (high - low + 1) / all, wide[k]);
    }
    go(EFFECT_EVEN, 1000);             /* fading: each of its ticks nearer the fog, and none before */
    for (i = n = 0; i < 100; i++) {
        uint32_t was = px[MIDDLE];
        tick(), drawn();
        n += i > 70 && i < 98 && (px[MIDDLE] & 255) == (was & 255) && (px[MIDDLE] >> 16) == (was >> 16);
        if (i == 59 || i == 97)
            check((i == 59) == (gap(px[MIDDLE] >> 8 & 255, fr_ic[MIDDLE] >> 8 & 255) < 8 && gap(px[MIDDLE] & 255, fr_ic[MIDDLE] & 255) < 8),
                  "drawn: faded at a tick", i, px[MIDDLE]);
    }
    check(n < 4, "drawn: ticks of a fade alike", n, 0);

    for (int k = 0; k < 3; k++) {      /* a streak's length: its way in the world, its mount's too; no wind on a mount */
        run = go(EFFECT_DASH, 1000);
        pool.wind[0] = 65536 * 30;
        o.v[0] = k == 0 ? 0 : k == 1 ? -6 * 65536 : 6 * 65536;   /* the file's x is the mount's left: it goes -6 m/s */
        fx_move(&pool, run, &o);
        tick();
        n = drawn();
        r = last - first + 1;
        check(k == 2 ? n == 0 : gap(r, .6 * (k + 1) * FR_W / 2 / 8) < 2, "drawn: a streak's length", r, .6 * (k + 1) * FR_W / 2 / 8);
        check(k == 2 || (low < FR_H / 2 && high >= FR_H / 2 && first >= FR_W / 2 - 1), "drawn: a streak goes back from where it is", first, low);
    }
    go(EFFECT_DRIFTING, 1000);         /* one at rest in the wind */
    pool.wind[0] = 65536 * 6;
    tick(), drawn();
    check(last > first && gap(last - first + 1, .6 * FR_W / 2 / 8) < 2, "drawn: a streak of wind alone", last - first + 1, .6 * FR_W / 2 / 8);

    run = go(EFFECT_STRIPS, 1000);     /* a strip with no gap along it, as its mount goes by */
    for (i = 0; i < 60; i++) {
        o.at[0] = (i - 30) * FX_M / 10, o.at[1] = fx_sin((uint32_t)i * 2000) / 16;
        fx_move(&pool, run, &o);
        tick();
    }
    n = drawn();
    check(pool.drawn == 29, "drawn: pieces of 30 knots", pool.drawn, 29);
    for (int x = first; x <= last; x++) {
        for (i = 0; i < FR_H && !fr_z[i * FR_W + x]; i++)
            ;
        check(i < FR_H, "drawn: a gap in a strip, at a column", x, n);
    }
    i = (last - first + 1) * 16 * 8 / FR_W;   /* how far it goes, in eighths of a metre: 5.8 m */
    check(gap(i, 46) < 3, "drawn: a strip's length", i, 46);
    for (run = 0; run < 3; run++) {    /* every shape, and nothing drawn changes a thing */
        uint32_t h;
        go(EFFECT_PATCHY, 1000);
        for (i = 0; i < 40 + run; i++)
            tick();
        h = trace;
        check(drawn() > 0, "drawn: nothing", run, 0);
        h = trace, n = drawn();
        check(n > 0 && bits[one(KNOT)].img.pal == &bits[one(KNOT)].rgb, "drawn: again", h, n);
    }
}

/* the line of the one streak there, 30 ticks of its way: what it follows along x and y, mm/s */
static void follows(double x, double y, const char *what)
{
    double up = 0, down = 0, far = y + 50, pixel = far / (FR_W / 2);   /* mm: the eye, far enough to see it all */
    int n[2] = { 0 }, half;

    seen((int32_t)(far * FX_M / 1000), 256), half = (high - low + 1) / 4;
    for (int i = 0; i < FR_W * FR_H; i++)
        if (fr_z[i] && i / FR_W - low < half)
            up += i % FR_W, n[0]++;
        else if (fr_z[i] && high - i / FR_W < half)
            down += i % FR_W, n[1]++;
    check(n[0] && n[1], what, n[0], n[1]);
    if (!n[0] || !n[1])
        return;
    up /= n[0], down /= n[1];          /* the middles of its first and last quarters, three quarters of it apart */
    check(gap((high - low) * pixel * 2, y) < 10 && gap((up - down) * 4 / 3 * pixel * 2, x) < 4, what, (up - down) * 4 / 3 * pixel * 2, (high - low) * pixel * 2);
}

static void lines(void)
{
    static const struct { int e, own; } one_of[2] = { { EFFECT_LINE, 0 }, { EFFECT_LINE_OWN, 1 } }, ride[2] = { { EFFECT_LINE_RIDE, 0 }, { EFFECT_LINE_RIDE_OWN, 1 } };
    int i, run;

    for (int k = 0; k < 2; k++) {      /* the format's: 120 mm/s taken from the mount, half of it left by the first tick's drag */
        go(one_of[k].e, 1000);
        o.v[0] = 65536 * 120 / 1000;
        run = play(one_of[k].e, 0, 1000);
        tick();
        follows(k ? 0 : 120, 600, "a streak's line as it is born");
        o.v[0] = 65536 * -2;           /* what its mount does then is nothing to it */
        fx_move(&pool, run, &o), tick();
        i = one(k ? LINE_OWN : LINE);
        check(gap(mm(bits + i, 0), 1) < 1e-3 && gap(mm(bits + i, 1), 5) < 1e-3 && !bits[i].p[2], "a streak's place, at 1 and 5 mm", mm(bits + i, 0), mm(bits + i, 1));
        follows(k ? 0 : 60, 300, "a streak's line, a tick on");
        pool.wind[0] = 65536;          /* a wind that does not carry it */
        follows(k ? 0 : 60, 300, "a streak's line, in a wind not its own");

        go(ride[k].e, 1000);           /* on its mount: the mount's velocity now, whatever it was */
        o.v[0] = 65536 * 120 / 1000;
        run = play(ride[k].e, 0, 1000);
        tick();
        follows(k ? 0 : 120, 600, "a line on its mount, as it is born");
        o.v[0] = 65536 * 60 / 1000;
        fx_move(&pool, run, &o), tick();
        check(gap(mm(bits, 1), 5) < 1e-3 && !bits[0].p[0], "a place on its mount", mm(bits, 0), mm(bits, 1));
        follows(k ? 0 : 60, 300, "a line on its mount, a tick on");
    }
    for (int k = 0; k < 2; k++) {      /* what it was before was not a streak: that one's share, or all its mount's where it rode it */
        go(k ? EFFECT_SEED_RIDE : EFFECT_SEED, 1000);
        o.v[0] = 65536 * 120 / 1000;
        run = play(k ? EFFECT_SEED_RIDE : EFFECT_SEED, 0, 1000);
        tick(), tick(), tick();
        i = one(LINE_OWN);
        check(i >= 0 && !bits[i].local && gap(bits[i].v[0], (k ? 2 : .5) * FX_FINE) < FX_FINE * 1e-3, "what became a streak goes", (double)bits[i].v[0], k);
        follows(0, 150, "the line of what became a streak");
        o.v[0] = 65536 * 3;
        fx_move(&pool, run, &o), tick();
        follows(0, 75, "the line of what became a streak, a tick on");
    }
    {                                  /* a way of its mount's alone is none of its own */
        go(EFFECT_LINE_OWN, 1000);
        o.v[0] = 65536 * 120 / 1000;
        play(EFFECT_LINE_OWN, 0, 0);
        tick();
        check(gap(bits[0].v[0], 2 * FX_FINE) < FX_FINE * 1e-3 && !bits[0].v[1], "a streak of its mount's way alone", (double)bits[0].v[0], 0);
    }
}

/* a glow and a streak, white: no pixel under nine tenths of it, whatever an image's light at level 0, and the glow's middle all of it */
static void rims(void)
{
    static const int32_t far[4] = { 4 * FX_M, 8 * FX_M, 16 * FX_M, 90 * FX_M };   /* each way particle.c builds it */

    for (int dark = 0; dark < 256; dark += 96)
        for (int k = 0; k < 5; k++) {
            int least = 255, most = 0;
            fr_img_dark(dark);
            go(k < 4 ? EFFECT_DISC : EFFECT_DASH, 1000);
            play(k < 4 ? EFFECT_DISC : EFFECT_DASH, 0, k == 3 ? 500 : 1000);   /* the last a few pixels wide, one face */
            tick();
            check(seen(k < 4 ? far[k] : FX_M, 256) > 0, "rims: nothing drawn", k, dark);
            for (int i = 0; i < FR_W * FR_H; i++)
                if (fr_z[i])
                    for (int c = 0; c < 24; c += 8) {
                        int v = px[i] >> c & 255;
                        least = v < least ? v : least, most = v > most ? v : most;
                    }
            check(least >= 229 && (k == 3 || most >= 253), "rims: the darkest and the lightest of a white one", least, most);
            check(k > 2 || (px[MIDDLE] & 0xffffff) >= 0xfdfdfd, "rims: a glow's middle", px[MIDDLE], k);
        }
    fr_img_dark(255);
}

/* near the eye: each no wider than its share of the picture, FR_H 360, an end of a streak and a knot by itself */
static void close_by(void)
{
    static const int ball[2] = { EFFECT_EDGE, EFFECT_DISC };
    int i, run;

    for (int k = 0; k < 2; k++) {      /* smoke 0.2 m wide and a glow 2 m wide: half the picture, by fx_init */
        static const int32_t far[3] = { FX_M * 3 / 10, FX_M * 15 / 100, FX_M * 12 / 100 };
        go(ball[k], 1000);
        for (i = 0; i < 3; i++)
            tick();
        for (i = 0; i < 3; i++) {      /* the nearest nearer than 3 of the smoke's radii, and with the view narrowed too */
            seen(far[i] * (k ? 10 : 1), i == 1 ? 512 : 256);
            check(gap(high - low + 1, 180) < 24 && gap(last - first + 1, 180) < 24, "by the eye: a ball's height and width, for 180", high - low + 1,
                  last - first + 1);
        }
        seen(far[0] * (k ? 10 : 1) * 4, 256);
        check(gap(high - low + 1, 53) < 9, "by the eye: a ball under its limit, for 53", high - low + 1, k);
        pool.most[FX_MOST_BALL] = 100;
        seen(far[0] * (k ? 10 : 1), 256);
        check(gap(high - low + 1, 36) < 6, "by the eye: a ball, the game's limit, for 36", high - low + 1, k);
    }

    run = go(EFFECT_DASH, 1000);       /* 0.2 m wide, its head 1 m off, its tail 12 m: 25 thousandths, and its own 5 */
    o.at[0] = FX_M * 3 / 10, o.v[2] = -110 * 65536;
    fx_move(&pool, run, &o), tick();
    for (i = 0; i < 2; i++) {          /* and then the game's, 100: 36 */
        seen(FX_M, 256);
        check(gap(tall(last - 3), i ? 36 : 9) < 3 && gap(tall(first + 3), 5.5) < 2, "by the eye: a streak's head and tail", tall(last - 3), tall(first + 3));
        pool.most[FX_MOST_STREAK] = 100;
    }

    run = go(EFFECT_STRIPS, 1000);     /* 0.2 m wide, a knot 0.5 m off and the next at 6 m: 70 thousandths, and its own 10 */
    o.at[0] = -FX_M / 5;
    fx_move(&pool, run, &o), tick(), tick();
    o.at[0] = FX_M * 19 / 10, o.at[2] = FX_M * 11 / 2;
    fx_move(&pool, run, &o), tick();
    for (i = 0; i < 2; i++) {          /* and then the game's, 50: 18 */
        seen(FX_M / 2, 256);
        check(gap(tall(first + 1), i ? 18 : 25) < 3 && gap(tall(last - 1), 10.6) < 3, "by the eye: a ribbon's knots", tall(first + 1), tall(last - 1));
        pool.most[FX_MOST_RIBBON] = 50;
    }
}

/* the most a file may say and a mount may do, at the largest size: nothing past its type (the sanitizers' to say), and
   what falls for a minute where doubles have it */
static void vast(void)
{
    double y, v;
    int i, run;

    go(EFFECT_VAST, 1000);
    run = play(EFFECT_VAST, 0, 100000);
    tick();
    for (i = 0; bits[i].kind != VAST || !bits[i].local; i++)
        ;
    y = mm(bits + i, 1), v = 5e6;
    check(gap(y, 1e6) < 1 && gap(mm(bits + i, 0), -1e6) < 1, "vast: its offset a hundred times over", y, 1e6);
    for (int k = 1; k < 3600; k++) {
        tick(), v += 3e6 / 60, y += v / 60;
        if (k % 100 == 1)
            seen(4000 * FX_M, 256), seen(FX_M, 256);
    }
    check(gap(mm(bits + i, 1), y) < y * 1e-6, "vast: a minute up, at 100 times its size", mm(bits + i, 1), y);
    o.v[0] = o.v[2] = 0x7fffffff, o.v[1] = -0x7fffffff - 1, o.at[0] = -0x7fffffff - 1, o.at[1] = 0x7fffffff;
    run = play(EFFECT_VAST, 0, 100000);
    pool.wind[0] = 0x7fffffff;
    for (int k = 0; k < 3600; k++) {
        tick();
        if (k % 100 == 1)
            seen(4000 * FX_M, 256), seen(FX_M, 256);
    }
    check(fx_live(&pool) > 100, "vast: alive", fx_live(&pool), run);
    {                                  /* and one that becomes another sixty times over, a minute each: held, not wrapped */
        static struct fx_table line;
        line.nkinds = 60, line.neffects = 1, line.effect[0].n = 1, line.emit[0].every = line.emit[0].count = 1;
        for (i = 0; i < 60; i++)
            line.kind[i] = (struct fx_kind){ .shape = FX_GLOW, .ncol = 2, .life = { 3600, 3600 }, .every = 1, .rise = 30000,
                                             .next = (int16_t)(i < 59 ? i + 1 : -1), .child = -1 };
        go(0, 1000);
        fx_init(&pool, &line, bits, 1);
        run = fx_start(&pool, 0, &o, 0, 100000);
        for (i = 0; i < 60 * 3600; i++)
            fx_tick(&pool);
        check(fx_live(&pool) == 1 && bits[0].kind == 59 && bits[0].p[1] == 1ll << 62, "vast: an hour up", bits[0].kind, (double)bits[0].p[1]);
    }
}

/* rows of n bytes at fx_rows: the trace, or 0 and what failed told */
uint32_t fx_test(int n)
{
    for (int i = 0; i < n; i++)
        check(fx_load(&t, fx_rows, i) == -1, "rows cut short were read", i, n);
    check(fx_load(&t, fx_rows, n) == 0, "the rows were not read", n, 0);
    if (fails)
        return 0;
    births(), pulse(), paths(), children(), plays(), widths(), cones(), ribbons(), fall(), crowded(), pictures(), lines(), rims(), close_by(), vast();
    return fails ? 0 : trace;
}

#ifndef __wasm__
int main(int argc, char **argv)
{
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : 0;
    uint32_t h;

    if (!f)
        return 2;
    h = fx_test((int)fread(fx_rows, 1, sizeof fx_rows, f));
    fclose(f);
    printf("%08x\n", h);
    return !h;
}
#endif
