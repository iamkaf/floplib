/* particle.c: particles (render/particle.h), for tests/particle: holds
   each piece to what particle.h says, and prints a trace of the pool and
   of the pictures, which must be the same built by gcc and by clang.

   - pt_add: a kind the table has not is refused; one it has is alive.
   - a rise lifts and a fall drops; drag slows; the pool's wind carries
     only the kinds that take it.
   - a kind with `next` becomes it at its end, where it is; one with a
     `trail` leaves one every `every` ticks; one with neither ends.
   - a full pool gives the particle furthest through its life, and never
     holds more than it has room for.
   - pt_burst puts n; pt_line puts a ribbon from a to b; pt_clear ends
     every one.
   - drawing changes nothing a digest sees.
   - drawn, a ball ahead covers the picture's middle and one behind the
     eye covers nothing; past `far` nothing is drawn; a ribbon, a spark and
     a shard each draw; the sun shades a ball and not a glow.

   It prints what fails, and "particle: all held" with the hash. Hosted;
   particle.c is compiled as a game's core would. */

#include <stdio.h>
#include <string.h>
#include "render/draw.h"
#include "render/frame.h"
#include "picture.h"
#include "render/place.h"
#include "render/particle.h"

struct rd_place pl;
const struct rd_place *place = &pl;
int sh_on;
void sh_dir(int32_t d[3]) { d[0] = 0, d[1] = 16384, d[2] = 0; }
void sh_dark(uint32_t *g) { (void)g; }
void cs_fill(int32_t (*w)[3], int n) { (void)w, (void)n; }

enum { K_SMOKE, K_FIRE, K_SPARK, K_SHARD, K_TRAIL, K_STILL, K_COUNT };

static const struct pt_kind kinds[K_COUNT] = {
    /*            shape     ramp l0   l1   life vary fade r0         r1         bloom wind next     trail    every spare drag   rise */
    [K_SMOKE] = { PT_BALL,  1,   200, 120, 60,  0,   192, FX_M,      FX_M * 3,  0,    1,   -1,      -1,      0,    0,    65536, 1000 },
    [K_FIRE]  = { PT_GLOW,  2,   255, 160, 20,  0,   0,   FX_M * 2,  FX_M * 3,  1,    0,   K_SMOKE, -1,      0,    0,    60000, 0 },
    [K_SPARK] = { PT_SPARK, 2,   255, 200, 40,  0,   0,   FX_M / 8,  FX_M / 8,  0,    0,   -1,      -1,      0,    0,    65536, -10000 },
    [K_SHARD] = { PT_SHARD, 1,   120, 120, 50,  0,   0,   FX_M / 2,  FX_M / 2,  0,    0,   -1,      K_TRAIL, 5,    0,    65536, -8000 },
    [K_TRAIL] = { PT_RIBBON, 1,  180, 100, 30,  0,   128, FX_M / 2,  FX_M,      0,    1,   -1,      -1,      0,    0,    65536, 0 },
    [K_STILL] = { PT_BALL,  1,   200, 200, 1000, 0,  0,   FX_M * 2,  FX_M * 2,  0,    0,   -1,      -1,      0,    0,    65536, 0 },
};

#define N 64
static struct pt_bit bits[N];
static struct pt_pool pool;
static uint32_t px[FR_W * FR_H];
static int fails;

static void check(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        fails++;
    }
}

static void at(int32_t p[3], double x, double y, double z) { p[0] = (int32_t)(x * FX_M), p[1] = (int32_t)(y * FX_M), p[2] = (int32_t)(z * FX_M); }

/* the pool drawn from an eye at the origin facing +z, far `far` m: the pixels covered */
static int drawn(double far)
{
    struct view vw;
    int n = 0;

    vw_set(&vw, 0, 0, 0, 0, 0);
    fr_clear();
    dr_begin();
    pt_draw(&pool, &vw, (int32_t)(far * FX_M));
    fr_finish(px);
    remember(px);
    for (int i = 0; i < FR_W * FR_H; i++)
        n += fr_z[i] != 0;
    return n;
}

static int middle(void)                /* covered within a tenth of the picture of its middle */
{
    int n = 0;

    for (int y = FR_H / 2 - FR_H / 10; y < FR_H / 2 + FR_H / 10; y++)
        for (int x = FR_W / 2 - FR_H / 10; x < FR_W / 2 + FR_H / 10; x++)
            n += fr_z[y * FR_W + x] != 0;
    return n;
}

static int alive(int k)                /* how many of kind k */
{
    int n = 0;

    for (int i = 0; i < N; i++)
        n += bits[i].life && bits[i].kind == k;
    return n;
}

static int first(int k)
{
    for (int i = 0; i < N; i++)
        if (bits[i].life && bits[i].kind == k)
            return i;
    return -1;
}

static void ticks(int n)
{
    while (n--) {
        pt_tick(&pool);
        printf("%08x\n", pt_digest(&pool, 0x811c9dc5u));
    }
}

int main(void)
{
    int32_t p[3], q[3], v[3], y0;
    uint32_t glow, ball, h;
    int i, k;

    for (k = 0; k < 16; k++)           /* greys; ramp 1 four of them, ramp 2 one that gives light */
        pl.look.pal[k] = (uint32_t)k * 0x111111u;
    for (k = 0; k < FR_RAMPS; k++)
        pl.look.ramp[k].n = 1;
    pl.look.ramp[1].n = 4, pl.look.ramp[1].e[0] = 2, pl.look.ramp[1].e[1] = 5, pl.look.ramp[1].e[2] = 8, pl.look.ramp[1].e[3] = 11;
    pl.look.ramp[2].e[0] = 14;
    pl.glow = 1 << 2;
    pl.sun_up = 0x2000, pl.shade = 128, pl.far = 4000 * FX_M;
    fr_look(&pl.look);
    pt_init(&pool, bits, N, kinds, K_COUNT, 12345);

    /* pt_add */
    at(p, 0, 0, 20);
    check(pt_add(&pool, K_COUNT, p, 0, 256) == -1 && pt_add(&pool, -1, p, 0, 256) == -1 && pt_live(&pool) == 0,
          "pt_add took a kind the table has not");
    check(pt_add(&pool, K_STILL, p, 0, 256) >= 0 && pt_live(&pool) == 1, "pt_add: one put, one alive");

    /* drawn: ahead, the middle covered; behind the eye, nothing; past far, nothing */
    check(middle() == 0 && drawn(4000) > 0 && middle() > 0, "a ball 20 m ahead does not cover the picture's middle");
    check(drawn(10) == 0, "a ball past far is drawn");
    pt_clear(&pool);
    at(p, 0, 0, -20);
    pt_add(&pool, K_STILL, p, 0, 256);
    check(drawn(4000) == 0, "a ball behind the eye is drawn");
    pt_clear(&pool);
    check(pt_live(&pool) == 0, "pt_clear left one alive");

    /* a rise lifts, a fall drops, drag slows, the wind carries only what takes it */
    pool.wind[0] = 65536 * 4;
    at(p, 0, 0, 30);
    v[0] = v[1] = v[2] = 0;
    pt_add(&pool, K_SMOKE, p, v, 256);
    v[0] = 65536 * 10;
    pt_add(&pool, K_FIRE, p, v, 256);
    v[0] = 0;
    pt_add(&pool, K_SPARK, p, v, 256);
    pt_add(&pool, K_STILL, p, v, 256);
    ticks(10);
    i = first(K_SMOKE);
    check(i >= 0 && bits[i].p[1] > p[1] && bits[i].p[0] > p[0], "the smoke did not rise and drift with the wind");
    i = first(K_SPARK);
    check(i >= 0 && bits[i].p[1] < p[1] && bits[i].p[0] == p[0], "the spark did not fall, or the wind took it");
    i = first(K_FIRE);
    check(i >= 0 && bits[i].v[0] < 65536 * 10 && bits[i].v[0] > 0, "the fire's drag did not slow it");
    i = first(K_STILL);
    check(i >= 0 && !memcmp(bits[i].p, p, sizeof p), "a kind with no rise, drag or wind moved");
    check(drawn(4000) > 0, "smoke, fire and a spark drew nothing");

    /* fire becomes smoke at its end, where it is */
    i = first(K_FIRE);
    q[0] = bits[i].p[0], q[1] = bits[i].p[1], q[2] = bits[i].p[2];
    ticks(10);
    check(alive(K_FIRE) == 0 && alive(K_SMOKE) == 2 && bits[i].kind == K_SMOKE && bits[i].age == 0 && bits[i].p[0] >= q[0],
          "the fire did not become smoke at its end");
    check(alive(K_SPARK) == 1, "the spark ended early");
    ticks(30);
    check(alive(K_SPARK) == 0, "the spark outlived its life");

    /* a shard leaves its trail every 5 ticks; the trail is a ribbon that draws */
    pt_clear(&pool);
    at(p, 0, 0, 25);
    v[0] = 65536 * 3, v[1] = 65536 * 6, v[2] = 0;
    pt_add(&pool, K_SHARD, p, v, 256);
    ticks(21);
    check(alive(K_SHARD) == 1 && alive(K_TRAIL) == 5, "the shard did not leave its trail every 5 ticks");
    h = pt_digest(&pool, 0);
    check(drawn(4000) > 0, "a shard and its trail drew nothing");
    check(pt_digest(&pool, 0) == h, "drawing changed the pool");
    pt_clear(&pool);
    at(p, -3, 0, 25), at(q, 3, 1, 25);
    check(pt_line(&pool, K_TRAIL, p, q, 0, 256) >= 0 && drawn(4000) > 0 && middle() > 0, "a ribbon across the middle drew nothing there");

    /* a glow is not shaded by the sun, and a ball is */
    pt_clear(&pool);
    at(p, 0, 0, 30);
    pt_add(&pool, K_FIRE, p, 0, 256);
    at(q, 0, 4.5, 30);
    pt_add(&pool, K_STILL, q, 0, 256);
    k = FR_H / 2 * FR_W + FR_W / 2;
    drawn(4000);
    glow = px[k], ball = px[(FR_H / 2 - FR_H / 6) * FR_W + FR_W / 2];
    pl.sun_yaw = 0x8000;               /* the sun from behind the eye, not behind the ball */
    drawn(4000);
    check(fr_z[k] && px[k] == glow, "the sun shaded a glow");
    check(px[(FR_H / 2 - FR_H / 6) * FR_W + FR_W / 2] != ball, "the sun did not shade a ball");
    pl.sun_yaw = 0;

    /* pt_burst puts n; a full pool keeps its n, giving the oldest */
    pt_clear(&pool);
    v[0] = v[1] = v[2] = 0;
    pt_burst(&pool, K_STILL, p, v, 40, 65536 * 5, FX_M * 2, 256);
    check(pt_live(&pool) == 40, "pt_burst did not put 40");
    for (int i = 0; i < N; i++) {      /* each at half of `spread` or more, up to all of it, any way */
        if (!bits[i].life) continue;
        double x = bits[i].v[0] / 65536.0, y = bits[i].v[1] / 65536.0, z = bits[i].v[2] / 65536.0, s = x * x + y * y + z * z;
        check(s > 2.45 * 2.45 && s < 5.05 * 5.05, "pt_burst: a speed outside half of spread to all of it");
    }
    ticks(5);
    pt_burst(&pool, K_SMOKE, p, v, 40, 65536 * 5, FX_M * 2, 256);
    check(pt_live(&pool) == N && alive(K_STILL) == 24 && alive(K_SMOKE) == 40, "a full pool did not give its oldest");
    y0 = drawn(4000);
    printf("%d covered\n", y0);
    ticks(1000);
    check(pt_live(&pool) == 0, "a particle outlived its life");

    fails += changed(0xb41fb143u);
    printf("%08x pictures\n", pictures);
    if (fails)
        return 1;
    printf("particle: all held, %08x\n", pt_digest(&pool, pictures));
    return 0;
}
