/* shadow.c: every shadow cast on what stands in place, in every world
   (shadow.h's rule). Once a city's alone (the architecture study,
   round three); now the light is the place's, from at least SH_UP up,
   and the casters the game's (game.h's RD_CASTERS).

   Round three: not one grid over the whole city but three, each laid
   along the sun and centred on the player: fine near, coarse far.

       level  cell     along x across    cells
       0      0.25 m   160 m x 96 m      640 x 384
       1      1 m      448 m x 384 m     448 x 384
       2      4 m      1600 m x 1536 m   400 x 384

   Each level reaches 64 m further towards the sun than the player
   needs, so that the tallest thing (the tower, 74 m) has room to cast
   into it. When the eye has gone an eighth of a level's width from where
   it was made, that level is made again round it, a slice each frame,
   into a second copy, which takes the first's place when it is whole: so
   no frame pays for a whole level. Only if the eye goes a quarter of the
   width before that (a jump) is the level made at once.

   Making a level, as round two made its one grid:
   - The ground goes in 3 m low, and every solid of every caster that
     the level reaches (the game's CASTER rows), as the height of its top. A cell
     just beyond a solid takes the height its ray towards the sun meets,
     less how far it climbs to get there, so a solid's edge is where it
     truly is. A solid whose foot stands on what is under it joins the
     ground's column; one that floats is kept apart, as a band.
   - Round three: the pictures that face the camera cast too. A tree or a
     person is stamped as a slab square to the sun, its picture's
     silhouette column by column: a column that reaches the ground joins
     it, one that does not (a crown's edge) floats.
   - One sweep away from the sun turns heights into shadow heights,
         S(i) = max(H(i), S(i - 1) - cell tan(elevation)), along a row.
   Each frame, one pass over the pixels a polygon lit with sun (bits 24
   to 31 of the word, frame.h):
   where the pixel is, from its depth; the finest level that holds it;
   a step towards the sun of two cells (half a metre near), so that a face
   does not shadow itself; the shadow height there, interpolated, so that
   edges run straight between cells; and if the pixel is below it, it is
   asked again from four cells out from its own face (dark_off): a face
   the sun grazes is not cleared by the step, and its building's own
   staircase of cells shades it in streaks that crawl as the eye moves.
   Dark still, the light's share of its level is taken away (sh_dark). A
   card's pixel (255) is shaded by its picture's own shaded entries
   instead, and water (254) is handed to the game (game.h's RD_WATER). Every pixel's bits
   24 to 31 are 0 after it. */

#include "game.h"
#include "../base/sse.h"
#include "shadow.h"
#include "draw.h"
#include "frame.h"
#include "list.h"
#include "place.h"
#include RD_CASTERS                    /* what casts, its declarations (game.h) */

#define UNIT  128                      /* heights in 1/32 m: Q12 >> 7 */
#define NONE  (-32768)
#define LEVELS 3
#define NJ    384                      /* cells across, every level */
#define MARGIN (64 * FX_M)             /* how far beyond the player towards the sun a level reaches */

struct level {
    int csh;                           /* log2 of a cell, Q12: 10, 12, 14 */
    int ni;                            /* cells along */
    int32_t u0, v0;                    /* its corner, along and across, Q12 m */
    int32_t cu, cv;                    /* where it was centred */
    int32_t step;                      /* how far a ray climbs over a cell, 1/32 m */
    int ok;
    int16_t *S, *B, *T;                /* [across][along] */
    int16_t *HI, *LO, *GR;             /* each block of 8 x 8 cells, [across / 8][along / 8]: the most a pixel
                                          there can be shaded to (S or a band's top), the least S, and the
                                          lowest ground (sure()) */
};

#define BKS 3                          /* a block, log2 of its cells a side: 8 */
static int16_t s0[2][NJ * 640], b0[2][NJ * 640], t0[2][NJ * 640], h0[2][NJ * 640 >> 2 * BKS], m0[2][NJ * 640 >> 2 * BKS],
               g0[2][NJ * 640 >> 2 * BKS];
static int16_t s1[2][NJ * 448], b1[2][NJ * 448], t1[2][NJ * 448], h1[2][NJ * 448 >> 2 * BKS], m1[2][NJ * 448 >> 2 * BKS],
               g1[2][NJ * 448 >> 2 * BKS];
static int16_t s2[2][NJ * 400], b2[2][NJ * 400], t2[2][NJ * 400], h2[2][NJ * 400 >> 2 * BKS], m2[2][NJ * 400 >> 2 * BKS],
               g2[2][NJ * 400 >> 2 * BKS];
static struct level lv[LEVELS] = {     /* the levels drawn with, */
    { 10, 640, 0, 0, 0, 0, 0, 0, s0[0], b0[0], t0[0], h0[0], m0[0], g0[0] },
    { 12, 448, 0, 0, 0, 0, 0, 0, s1[0], b1[0], t1[0], h1[0], m1[0], g1[0] },
    { 14, 400, 0, 0, 0, 0, 0, 0, s2[0], b2[0], t2[0], h2[0], m2[0], g2[0] },
};
static struct level nx[LEVELS] = {     /* and the copies the next of each is made in */
    { 10, 640, 0, 0, 0, 0, 0, 0, s0[1], b0[1], t0[1], h0[1], m0[1], g0[1] },
    { 12, 448, 0, 0, 0, 0, 0, 0, s1[1], b1[1], t1[1], h1[1], m1[1], g1[1] },
    { 14, 400, 0, 0, 0, 0, 0, 0, s2[1], b2[1], t2[1], h2[1], m2[1], g2[1] },
};
static struct level *L;                /* the level being made */
static i64 work;                      /* cells written, for a frame's share of making one */

static int32_t sun[3];                 /* towards the sun, Q14 */
#define RS (15 + VW_FINE)              /* the point at depth a on a pixel's ray: the eye and a times the ray, over 2^RS (rays_in) */
static int32_t ux, uz, vx, vz;         /* along the rows (away from the sun) and across, Q14 */
static int32_t hl;                     /* the sun's horizontal part, Q14 */


static int16_t q(int32_t y)
{
    y /= UNIT;
    return (int16_t)(y < -32000 ? -32000 : y > 32000 ? 32000 : y);
}

/* A world point's place along and across the rows, Q12 metres, from the
   world's origin. */
static int32_t along(int32_t x, int32_t z)
{
    return (int32_t)(((i64)x * ux + (i64)z * uz) >> 14);
}

static int32_t across(int32_t x, int32_t z)
{
    return (int32_t)(((i64)x * vx + (i64)z * vz) >> 14);
}

/* How much of a frustum's height stands at (lx, lz), |each|, Q12 of 4096. */
static int32_t part(int32_t lx, int32_t lz, int32_t bx, int32_t bz, int32_t tx, int32_t tz)
{
    int32_t fx = lx <= tx || bx <= tx ? 4096 : (int32_t)((i64)(bx - lx) * 4096 / (bx - tx));
    int32_t fz = lz <= tz || bz <= tz ? 4096 : (int32_t)((i64)(bz - lz) * 4096 / (bz - tz));

    fx = fx < 0 ? 0 : fx;
    fz = fz < 0 ? 0 : fz;
    return fx < fz ? fx : fz;
}

/* Where a ray from (lx, lz) along (dx, dz) (Q14) enters the box +-ex,
   +-ez, Q12 metres along it; -1 if it does not. */
static int32_t enter(int32_t lx, int32_t lz, int32_t dx, int32_t dz, int32_t ex, int32_t ez)
{
    i64 a0 = -((i64)1 << 40), a1 = (i64)1 << 40, a, b, c;

    if (dx) {
        a = ((i64)(-ex - lx) * 16384) / dx;
        b = ((i64)(ex - lx) * 16384) / dx;
        if (a > b) { c = a; a = b; b = c; }
        a0 = a > a0 ? a : a0;
        a1 = b < a1 ? b : a1;
    } else if (lx < -ex || lx > ex)
        return -1;
    if (dz) {
        a = ((i64)(-ez - lz) * 16384) / dz;
        b = ((i64)(ez - lz) * 16384) / dz;
        if (a > b) { c = a; a = b; b = c; }
        a0 = a > a0 ? a : a0;
        a1 = b < a1 ? b : a1;
    } else if (lz < -ez || lz > ez)
        return -1;
    return a0 <= a1 && a0 >= 0 && a0 < (i64)1 << 30 ? (int32_t)a0 : -1;
}

static void put(int j, int i, int32_t y0, int32_t top)
{
    int16_t lo = q(y0), hi = q(top);
    int o = j * L->ni + i;

    work++;
    if (lo <= L->S[o] + FX_M * 9 / 2 / UNIT) {
        if (hi > L->S[o])
            L->S[o] = hi;
    } else {
        if (L->B[o] == NONE || lo < L->B[o])
            L->B[o] = lo;
        if (hi > L->T[o])
            L->T[o] = hi;
    }
}

/* A frustum from a caster: centre o, its local x and z axes in the world
   (Q14), half sizes bx, bz at its foot y0 and tx, tz at y0 + h. */
static void shape(const int32_t o[3], const int32_t ax[3], const int32_t az[3], int32_t bx, int32_t bz,
                  int32_t tx, int32_t tz, int32_t y0, int32_t h)
{
    int32_t ex = bx > tx ? bx : tx, ez = bz > tz ? bz : tz, i, j, i0 = L->ni, i1 = -1, j0 = NJ, j1 = -1, k;
    int32_t cell = 1 << L->csh, oa = along(o[0], o[2]) - L->u0, oc = across(o[0], o[2]) - L->v0;
    /* Towards the sun, in the frustum's own frame. */
    int32_t dx = (int32_t)(-((i64)ux * ax[0] + (i64)uz * ax[2]) >> 14);
    int32_t dz = (int32_t)(-((i64)ux * az[0] + (i64)uz * az[2]) >> 14);

    if (h <= 0)
        return;
    /* What is far thinner than a cell casts nothing a cell could show;
       what is thinner than one is widened by half a cell, so that the
       blend between rows does not halve its shadow. */
    if (ex < cell / 4 && ez < cell / 4)
        return;
    if (ex < cell)
        ex += cell / 2, bx += cell / 2, tx += cell / 2;
    if (ez < cell)
        ez += cell / 2, bz += cell / 2, tz += cell / 2;
    for (k = 0; k < 4; k++) {
        int32_t lx = k & 1 ? ex : -ex, lz = k & 2 ? ez : -ez;
        int32_t wx = (int32_t)(((i64)lx * ax[0] + (i64)lz * az[0]) >> 14);
        int32_t wz = (int32_t)(((i64)lx * ax[2] + (i64)lz * az[2]) >> 14);
        int32_t a = (oa + along(wx, wz)) >> L->csh, c = (oc + across(wx, wz)) >> L->csh;
        i0 = a < i0 ? a : i0; i1 = a > i1 ? a : i1;
        j0 = c < j0 ? c : j0; j1 = c > j1 ? c : j1;
    }
    if (i1 < 0 || j1 < 0 || i0 >= L->ni || j0 >= NJ)
        return;
    i0 = i0 - 1 < 0 ? 0 : i0 - 1; i1 = i1 + 2 >= L->ni ? L->ni - 1 : i1 + 2;
    j0 = j0 - 1 < 0 ? 0 : j0 - 1; j1 = j1 + 1 >= NJ ? NJ - 1 : j1 + 1;
    /* the cells looked at, a long thin solid across the rows (a balustrade
       along a street) a big box of them, each about a sixth of one written:
       counted, a share of an avenue's was 12 M instructions a tick */
    work += (i64)(i1 - i0 + 1) * (j1 - j0 + 1) / 6;
    for (j = j0; j <= j1; j++)
        for (i = i0; i <= i1; i++) {
            /* The cell's centre, from the frustum's centre. */
            i64 cu = (i64)i * cell + cell / 2 - oa, cv = (i64)j * cell + cell / 2 - oc;
            int32_t wx = (int32_t)((cu * ux + cv * vx) >> 14), wz = (int32_t)((cu * uz + cv * vz) >> 14);
            int32_t lx = (int32_t)(((i64)wx * ax[0] + (i64)wz * ax[2]) >> 14);
            int32_t lz = (int32_t)(((i64)wx * az[0] + (i64)wz * az[2]) >> 14), t;
            if (lx >= -ex && lx <= ex && lz >= -ez && lz <= ez) {
                put(j, i, y0, y0 + (int32_t)((i64)h * part(lx < 0 ? -lx : lx, lz < 0 ? -lz : lz, bx, bz, tx, tz) >> 12));
                continue;
            }
            /* Just beyond it: where the ray towards the sun meets it. */
            if (lx > ex + cell * 3 / 2 || lx < -ex - cell * 3 / 2 || lz > ez + cell * 3 / 2 || lz < -ez - cell * 3 / 2)
                continue;
            t = enter(lx, lz, dx, dz, ex, ez);
            if (t < 0 || t > cell * 3 / 2)
                continue;
            lx += (int32_t)((i64)t * dx >> 14);
            lz += (int32_t)((i64)t * dz >> 14);
            lx = lx < 0 ? -lx : lx;
            lz = lz < 0 ? -lz : lz;
            lx = lx > ex ? ex : lx;
            lz = lz > ez ? ez : lz;
            k = (int32_t)((i64)t * sun[1] / hl);       /* how far the ray climbs to it */
            put(j, i, y0 - k, y0 + (int32_t)((i64)h * part(lx, lz, bx, bz, tx, tz) >> 12) - k);
        }
}

#ifdef RD_CARDS
/* A card, as a slab square to the sun: its picture's silhouette, column
   by column across the rows, in the cell of the rows it stands in. */
#define SMOOTH (FX_M * 3 / 4)           /* how far a card's outline is smoothed for its shadow, each side */

static void stamp(const struct card_at *c)
{
    const struct card *p = RD_CARD_PIC + c->pic;
    int32_t cell = 1 << L->csh, wd = (int32_t)((i64)c->h * p->w / p->h);
    int32_t a = along(c->x, c->z) - L->u0, m = across(c->x, c->z) - L->v0, i = a >> L->csh, j, j0, j1;

    if (i < 0 || i >= L->ni)
        return;
    /* half a cell wider each side, so that the blend between rows does
       not halve a thin one's shadow */
    j0 = (m - wd / 2 - cell / 2) >> L->csh;
    j1 = (m + wd / 2 + cell / 2) >> L->csh;
    /* Each cell's column of the picture: its highest and lowest filled
       rows. Then cast smoothed: a cell takes the highest top and the lowest
       bottom within SMOOTH of it, so a crown's shadow is a round mass,
       not its leaves' teeth, which a floor seen at a shallow angle
       samples a few of, different ones each frame as the eye walks (a
       floor that glitched as one walked it). */
    {
        enum { MAXJ = 96 };
        int16_t tops[MAXJ], bots[MAXJ];
        int n = 0, w = SMOOTH >> L->csh, a0, q;

        j0 = j0 < 0 ? 0 : j0;
        for (j = j0; j <= j1 && j < NJ && n < MAXJ; j++, n++) {
            int32_t cc = j * cell + cell / 2 - (m - wd / 2), u, u0, u1, r, top = -1, bot = -1;
            tops[n] = bots[n] = -1;
            if (cc < -cell / 2 || cc >= wd + cell / 2)
                continue;
            /* the picture's columns within half a cell of the cell's middle */
            u0 = (int32_t)((i64)(cc - cell / 2) * p->w / wd);
            u1 = (int32_t)((i64)(cc + cell / 2) * p->w / wd);
            u0 = u0 < 0 ? 0 : u0;
            u1 = u1 >= p->w ? p->w - 1 : u1;
            for (r = 0; r < p->h; r++)
                for (u = u0; u <= u1; u++)
                    if (p->px[r * p->w + u] != 255) {
                        if (top < 0)
                            top = r;
                        bot = r > bot ? r : bot;
                        break;
                    }
            tops[n] = (int16_t)top;
            bots[n] = (int16_t)bot;
        }
        for (a0 = 0; a0 < n; a0++) {
            int32_t top = tops[a0], bot = bots[a0];
            if (top < 0)
                continue;
            for (q = a0 - w; q <= a0 + w; q++)
                if (q >= 0 && q < n && tops[q] >= 0) {
                    top = tops[q] < top ? tops[q] : top;
                    bot = bots[q] > bot ? bots[q] : bot;
                }
            put(j0 + a0, i, c->y + (int32_t)((i64)c->h * (p->h - 1 - bot) / p->h) - (bot == p->h - 1 ? 3 * FX_M : 0),
                c->y + (int32_t)((i64)c->h * (p->h - top) / p->h));
        }
    }
}
#endif

/* Making a level, in stages that each frame takes a share of (WORK
   cells): the ground row by row, the buildings one by one, the cards, then
   each row's floating band merged and swept. */
enum { MK_GROUND, MK_SOLIDS, MK_CARDS, MK_SWEEP, MK_DONE };
#define WORK 12000

static int prepared = -1, landing_level; /* >= 0: keep completed copies for touchdown */
static int refresh;                    /* old levels stay visible while changed casters are rebuilt */

static struct job {
    int k, stage, at, sub, p;          /* the level, the stage, how far into it, and into a caster; the CASTER row */
    int32_t x, z, reach;               /* the point it is made round, and the box of casters */
} job = { -1, MK_DONE, 0, 0, 0, 0, 0, 0 };

static int32_t gh[(640 / 4 + 2) * (NJ / 4 + 2)];   /* level 0's ground, every metre, while made */

static int32_t ground_at(int32_t cu, int32_t cv)
{
    return wd_height((int32_t)(((i64)cu * ux + (i64)cv * vx) >> 14), (int32_t)(((i64)cu * uz + (i64)cv * vz) >> 14));
}

/* A building's solids, from the job's sub-th on, while the frame's share
   lasts: job.sub then says where the next frame goes on, or -1 when the
   building is done. */
static i64 cap;
static int seen, stop;

static void solid(const int32_t o[3], const int32_t ax[3], const int32_t az[3], int32_t bx, int32_t bz,
                  int32_t tx, int32_t tz, int32_t y0, int32_t h)
{
    if (stop || seen++ < job.sub)
        return;
    if (work >= cap) {                 /* the rest is for the next frame */
        job.sub = seen - 1;
        stop = 1;
        return;
    }
    shape(o, ax, az, bx, bz, tx, tz, y0, h);
}

/* Start making level k round (x, z), into its copy. */
static void begin(int k, int32_t x, int32_t z)
{
    int32_t cell, a, c;

    L = nx + k;
    cell = 1 << L->csh;
    a = along(x, z);
    c = across(x, z);
    L->cu = a;
    L->cv = c;
    /* the player in the middle of the part that is used; the margin
       towards the sun, where along is smaller */
    L->u0 = ((a - MARGIN - (L->ni * cell - MARGIN) / 2) >> L->csh) * cell;
    L->v0 = ((c - NJ * cell / 2) >> L->csh) * cell;
    L->step = (int32_t)((i64)cell * sun[1] / hl / UNIT);
    L->ok = 0;
    job.k = k;
    job.stage = MK_GROUND;
    job.at = 0;
    job.sub = 0;
    job.p = 0;
    job.x = x;
    job.z = z;
    /* the level's box in the world, for which buildings it reaches */
    job.reach = (int32_t)(((i64)(L->ni > NJ ? L->ni : NJ) * cell) * 3 / 4);
}

#if RD_LIST
static uint32_t made[LEVELS];          /* each level's: another, its grids are others (list.h) */
#endif

static void publish(int k)
{
#if RD_LIST
    made[k]++;
#endif
    struct level old = lv[k];
    lv[k] = nx[k];
    nx[k] = old;
}

/* Go on making it until `budget` cells are done, or it is; 1 when it is
   whole, and then it takes the place of the one drawn with. */
static int more(i64 budget)
{
    int32_t cell, i, j;
    int k = job.k;

    if (job.stage == MK_DONE)
        return 0;
    L = nx + k;
    cell = 1 << L->csh;
    work = 0;
    while (work < budget && job.stage != MK_DONE) {
        switch (job.stage) {
        case MK_GROUND: {
            /* The ground, 3 m down: it still casts (the cliff, the
               terraces), but a ray that passes over level ground runs on
               below it unclipped, so that a shadow's edge on the ground is
               where two cells' rays straddle it, not where one stops. Asked
               of the world a metre apart at most, and between those,
               straight. */
            int sk = L->csh < 12 ? 12 - L->csh : 0, n = 1 << sk, gi = (L->ni >> sk) + 2;
            int16_t *gr;
            j = job.at++;
            gr = L->GR + (j >> BKS) * (L->ni >> BKS);
            if (!(j & ((1 << BKS) - 1)))
                for (i = 0; i < L->ni >> BKS; i++)
                    gr[i] = 32767;
            if (sk && (j & (n - 1)) == 0)
                for (i = 0; i < gi; i++) {
                    int jj = (j >> sk) + 1, r;
                    for (r = j ? jj : 0; r <= jj; r++)
                        gh[r * gi + i] = ground_at(L->u0 + (i << sk) * cell + cell / 2, L->v0 + (r << sk) * cell + cell / 2);
                }
            for (i = 0; i < L->ni; i++) {
                int32_t h;
                if (sk) {
                    const int32_t *g = gh + (j >> sk) * gi + (i >> sk);
                    int32_t fi = i & (n - 1), fj = j & (n - 1);
                    int32_t a0 = g[0] + (int32_t)((i64)(g[1] - g[0]) * fi >> sk), a1 = g[gi] + (int32_t)((i64)(g[gi + 1] - g[gi]) * fi >> sk);
                    h = a0 + (int32_t)((i64)(a1 - a0) * fj >> sk);
                } else
                    h = ground_at(L->u0 + i * cell + cell / 2, L->v0 + j * cell + cell / 2);
                L->S[j * L->ni + i] = q(h - 3 * FX_M);
                L->B[j * L->ni + i] = L->T[j * L->ni + i] = NONE;
                if (q(h) < gr[i >> BKS])
                    gr[i >> BKS] = q(h);
            }
            work += sk ? L->ni / 2 + ((j & (n - 1)) == 0) * gi * 8 : L->ni * 8;   /* a height asked: about 8 cells' writing */
            if (job.at == NJ)
                job.stage = MK_SOLIDS, job.at = 0;
            break;
        }
        case MK_SOLIDS: {
            /* every solid of every caster the level reaches, a large one
               over several frames: the game's CASTER rows in turn, job.p the
               row and job.at its caster */
            int32_t x0 = job.x - job.reach, z0 = job.z - job.reach, x1 = job.x + job.reach, z1 = job.z + job.reach, row = 0;
            int i = job.at;
            sh_solid_fn *out = solid;
            (void)row;                 /* a game without casters has no rows */

            (void)x0, (void)z0, (void)x1, (void)z1, (void)out, (void)i;
            seen = stop = 0;
            cap = budget;
#define CASTER(part, n, call)                                    \
            if (job.p == row) {                                  \
                if (i < (int)(n)) {                              \
                    call;                                        \
                    if (stop)                                    \
                        break;                                   \
                    job.sub = 0;                                 \
                    work += 64;                                  \
                    job.at++;                                    \
                } else                                           \
                    job.p++, job.at = 0;                         \
                break;                                           \
            }                                                    \
            row++;
#define LATE(part, call)
            do {
#include RD_CASTERS
                job.stage = MK_CARDS, job.at = 0;   /* past the last row */
            } while (0);
#undef CASTER
#undef LATE
            break;
        }
        case MK_CARDS:
            if (job.at >= RD_NCARDS) {
                job.stage = MK_SWEEP, job.at = 0;
                break;
            }
#ifdef RD_CARDS
            if (k < 2)
                stamp(RD_CARDS + job.at);
#endif
            work += 16;
            job.at++;
            break;
        case MK_SWEEP: {
            int16_t *s = L->S + job.at * L->ni, *b = L->B + job.at * L->ni, *t = L->T + job.at * L->ni;
            /* what floats on a solid standing under it joins its column */
            for (i = 0; i < L->ni; i++)
                if (b[i] != NONE && b[i] <= s[i] + FX_M * 9 / 2 / UNIT) {
                    if (t[i] > s[i])
                        s[i] = t[i];
                    b[i] = t[i] = NONE;
                }
            /* the sweep, along the row away from the sun */
            for (i = 1; i < L->ni; i++) {
                int32_t r = s[i - 1] - L->step;
                if (r > s[i])
                    s[i] = (int16_t)r;
                if (t[i - 1] != NONE && t[i - 1] - L->step > s[i]) {
                    if (t[i] == NONE || t[i - 1] - L->step > t[i])
                        t[i] = (int16_t)(t[i - 1] - L->step);
                    if (b[i] == NONE || b[i - 1] - L->step < b[i])
                        b[i] = (int16_t)(b[i - 1] - L->step);
                }
            }
            /* What a pixel looks up is only what comes from towards the
               sun, not the column's own height: a roof does not shade
               itself. */
            /* and the row into its blocks' most and least (sure(), below),
               as it goes */
            {
                int16_t *hi = L->HI + (job.at >> BKS) * (L->ni >> BKS), *lo = L->LO + (job.at >> BKS) * (L->ni >> BKS);
                if (!(job.at & ((1 << BKS) - 1)))
                    for (i = 0; i < L->ni >> BKS; i++)
                        hi[i] = NONE, lo[i] = 32767;
                for (i = L->ni - 1; i > 0; i--) {
                    int16_t v = (int16_t)(s[i - 1] - L->step < -32000 ? -32000 : s[i - 1] - L->step), top = t[i] > v ? t[i] : v;
                    s[i] = v;
                    if (top > hi[i >> BKS])
                        hi[i >> BKS] = top;
                    if (v < lo[i >> BKS])
                        lo[i >> BKS] = v;
                }
                if ((t[0] > s[0] ? t[0] : s[0]) > hi[0])
                    hi[0] = t[0] > s[0] ? t[0] : s[0];
                if (s[0] < lo[0])
                    lo[0] = s[0];
            }
            work += L->ni / 4 + L->ni / 8;
            if (++job.at == NJ)
                job.stage = MK_DONE;
            break;
        }
        }
    }
    if (job.stage != MK_DONE)
        return 0;
    L->ok = 1;
    if (prepared >= 0)
        prepared |= 1 << k;
    else
        publish(k);
    refresh &= ~(1 << k);
    job.k = -1;
    return 1;
}

static void rows_frame(uint32_t sun_yaw)   /* along the rows, away from the sun, and across */
{
    ux = -fx_sin(sun_yaw);
    uz = -fx_cos(sun_yaw);
    vx = -uz;
    vz = ux;
}

int sh_on;
static const void *made_for;           /* the world the levels were made for */

void sh_dir(int32_t d[3])
{
    uint32_t up = (uint32_t)place->sun_up < (uint32_t)(SH_UP * 65536 / 360) ? (uint32_t)(SH_UP * 65536 / 360)
                                                                            : (uint32_t)place->sun_up;
    int32_t c = fx_cos(up);

    d[0] = (int32_t)((i64)fx_sin(place->sun_yaw) * c >> 14);
    d[1] = fx_sin(up);
    d[2] = (int32_t)((i64)fx_cos(place->sun_yaw) * c >> 14);
}

/* The light's share as the shadow takes it off word g: under the hard
   finish, which shows each level as its nearest entry, a whole number of
   its ramp's steps, at least one, so that what a surface's pattern does
   to its level in the light it still does in the shade (a floor's
   pattern never stops at a line). */
#if !RD_BANDS
static int32_t share_was = -1, share_got;   /* the last asked, (ramp, share), and its answer */
#endif

static inline __attribute__((always_inline)) int32_t share(uint32_t g, int32_t sp)
{
    int32_t n, step, k;
#if RD_BANDS                            /* no memo: the bands ask it on every thread at once */
    int32_t share_got;
#else
    int32_t key = (int32_t)(g & 15) << 8 | sp;

    if (key == share_was)
        return share_got;
    share_was = key;
#endif
    n = place->look.ramp[g & 15].n;
    if (!place->look.flat || n < 2)
        return share_got = sp;
    step = 255 / (n - 1);
    k = (sp + step / 2) / step;
    return share_got = (k ? k : 1) * step;
}

void sh_dark(uint32_t *g)
{
    int32_t sp = (int32_t)(*g >> 24), l;

    if (!sp || sp >= 254) {
        if (sp != SH_SELF || place->city)
            return;                    /* not lit by the light, water or a painted card */
        sp = DR_SOME;                  /* a plant that shades itself from the levels, in what moves */
    }
    l = (int32_t)(*g >> 8 & 255) - share(*g, sp);
    *g = (*g & 0xff00ffu) | (uint32_t)(l < 0 ? 0 : l) << 8;
}

void sh_make(void)
{
    int k;

    sh_dir(sun);
    hl = fx_len(sun[0], 0, sun[2]);
    hl = hl > 64 ? hl : 64;            /* a light overhead: still a direction along the rows */
    rows_frame(place->sun_yaw);
    for (k = 0; k < LEVELS; k++)
        lv[k].ok = nx[k].ok = 0;
    job.k = -1;
    job.stage = MK_DONE;
    prepared = -1;
    refresh = 0;
    made_for = place;
}

/* Whether the place is lit from a direction, out of doors: not by
   night, and not on a world whose sun casts no shadow (place.h's
   PR_NO_SUN), lit from somewhere no direction stands for. */
static int lit(void)
{
    return !RD_INDOORS && place && place->sun_up > 0 && place->sun_up < 0x4000 && !RD_NO_SUN();
}

void sh_cost(int32_t units)
{
    work += units;
}

int sh_here(void)
{
    return RD_HERE();
}

void sh_refresh(void)
{
    prepared = -1;
    refresh = (1 << LEVELS) - 1;
    job.k = -1;
    job.stage = MK_DONE;
}

/* The landing pose is known throughout the call. Make its levels into
   the spare copies, starting with the one that shades the landing site. */
void sh_prepare_landing(int32_t x, int32_t z)
{
    if (made_for != place)
        sh_make();
    sh_refresh();
    prepared = 0;
    int32_t u = along(x, z), v = across(x, z);
    for (landing_level = 0; landing_level < LEVELS - 1; landing_level++) {
        const struct level *l = lv + landing_level;
        int32_t offset = (int32_t)((i64)(2 << l->csh) * hl >> 14);
        int32_t a = u - l->u0 - offset, b = v - l->v0;
        if (l->ok && a >= MARGIN && a < (l->ni - 4) << l->csh &&
            b >= 4 << l->csh && b < (NJ - 4) << l->csh)
            break;
    }
}

void sh_touchdown(void)
{
    if (prepared < 0) {
        sh_refresh();
        return;
    }
    for (int k = 0; k < LEVELS; k++)
        if (prepared & (1 << k))
            publish(k);
    prepared = -1;
}

void sh_again(void)
{
    made_for = 0;
}


/* Whether this frame is drawn lit out of doors, with a light above the
   horizon: then everything drawn takes its share (draw.h) until sh_light. */
int sh_off;

void sh_begin(void)
{
    sh_on = lit();                     /* (sh_off: the pass still moves a city's water) */
#if !RD_BANDS
    share_was = -1;                    /* the look may be another's */
#endif
}

/* How far, in a quarter of a level's width, the point is from where
   level l was made: 0 within an eighth, 1 within a quarter, 2 beyond or
   none made. */
static int away(const struct level *l, int32_t x, int32_t z)   /* as off, whether or not it is made */
{
    int32_t a = along(x, z) - l->cu, c = across(x, z) - l->cv, room = NJ << l->csh >> 2;

    a = a < 0 ? -a : a;
    c = c < 0 ? -c : c;
    a = a > c ? a : c;
    return a > room ? 2 : a > room / 2;
}

static int off(const struct level *l, int32_t x, int32_t z)
{
    return l->ok ? away(l, x, z) : 2;
}

int sh_ahead(int32_t x, int32_t z, int32_t budget)
{
    int k;

    if (job.stage == MK_DONE) {
        for (k = LEVELS - 1; k >= 0 && lv[k].ok; k--)
            ;
        if (k < 0)
            return 1;
        begin(k, x, z);                /* coarsest first, as shadow_follow makes them at once */
    }
    more(budget);
    return lv[0].ok && lv[1].ok && lv[2].ok;
}

uint32_t sh_hash(uint32_t h)
{
    int k;
    uint32_t i;

    for (k = 0; k < LEVELS; k++) {
        const struct level *l = lv + k;
        const uint8_t *p = (const uint8_t *)l->S;
        h = (h ^ (uint32_t)l->ok) * 16777619u;
        h = (h ^ (uint32_t)l->u0) * 16777619u;
        h = (h ^ (uint32_t)l->v0) * 16777619u;
        if (!l->ok)
            continue;
        for (i = 0; i < (uint32_t)(NJ * l->ni) * 2; i++)
            h = (h ^ p[i]) * 16777619u;
        p = (const uint8_t *)l->B;
        for (i = 0; i < (uint32_t)(NJ * l->ni) * 2; i++)
            h = (h ^ p[i]) * 16777619u;
        p = (const uint8_t *)l->T;
        for (i = 0; i < (uint32_t)(NJ * l->ni) * 2; i++)
            h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

int sh_follow(int32_t x, int32_t z)
{
    int k, made = 0;

    /* A level the eye has left: made now, round it, finest last so that
       the finer job is not lost. */
    for (k = LEVELS - 1; k >= 0; k--)
        if (off(lv + k, x, z) == 2) {
            if (job.k == k)
                job.k = -1, job.stage = MK_DONE;
            begin(k, x, z);
            more((i64)1 << 40);
            made |= 1 << k;
        }
    /* One that it is leaving: a share of making the next, finest first. */
    if (job.stage == MK_DONE)
        for (k = 0; k < LEVELS; k++)
            if (off(lv + k, x, z) == 1) {
                begin(k, x, z);
                break;
            }
    if (job.stage != MK_DONE) {
        k = job.k;
        made |= more(WORK) << k;
    }
    return made;
}

/* As sh_follow, but never more than a frame's share, for every frame of
   play: a level the eye has left, or none made, is begun round it, finest
   first, and made a share a frame, as one it is leaving is. Until it is
   whole the pass reads what levels hold the pixel: after an arrival or a
   jump the shadows come in over a second or two, the nearest first, and
   no frame pays for a level. */
static int sh_track(int32_t x, int32_t z)
{
    int k, want = -1;

    if (prepared >= 0) {
        if (!refresh)
            return 0;
        if (job.stage == MK_DONE) {
            k = landing_level;
            if (!(refresh & (1 << k)))
                for (k = 0; !(refresh & (1 << k)); k++)
                    ;
            begin(k, x, z);
        }
        k = job.k;
        return more(WORK) << k;
    }
    for (k = 0; k < LEVELS && want < 0; k++)
        if (off(lv + k, x, z) == 2 || (refresh & (1 << k)))
            want = k;
    if (want >= 0 && (job.stage == MK_DONE || job.k != want || away(nx + want, x, z) == 2))
        begin(want, x, z);             /* a level missing here: before any other */
    else if (job.stage == MK_DONE)
        for (k = 0; k < LEVELS; k++)
            if (off(lv + k, x, z) == 1) {
                begin(k, x, z);
                break;
            }
    if (job.stage == MK_DONE)
        return 0;
    k = job.k;
    return more(WORK) << k;
}

/* Each tick, round the player, not the eye: a scene's camera hundreds of
   metres off would leave a level, to be made at once, and the player's
   eyes leave it again after (an arrival); what a camera sees beyond
   the fine levels has the coarse one's shadows. In the tick, not the
   drawing, so that a level is made whether or not a frame is drawn. */
static int32_t at_x, at_z;              /* where the player stood at the last tick */

void sh_tick(int32_t x, int32_t z)
{
    at_x = x;
    at_z = z;
    if (!lit() || place->city || RD_SHADOWS_AHEAD())
        return;                        /* a city's are made with it, ahead or at once, and followed as it
                                          is drawn (sh_light) */
    if (made_for != place)
        sh_make();
    sh_track(x, z);
}

/* ---------------------------------------------------------------- each frame */

/* Card pixels in shadow: each entry of the painted ramps to its shade. */
const uint8_t shadow_dim[16] = { 0, 1, 1, 2, 3, 3, 3, 4, 4, 9, 10, 11, 12, 12, 13, 12 };
#if !RD_BANDS
static const uint8_t lvl8[8] = { 0, 37, 73, 110, 146, 183, 219, 255 };
#endif

/* The shadow height at (pu, pv) in level l, interpolated, 1/32 m; and
   whether the band of what floats holds py. */
static inline __attribute__((always_inline)) int dark(const struct level *l, int32_t pu, int32_t pv, int32_t py)
{
    int32_t i, j, fu, fv, s0_, s1_, s, ci, cj;
    const int16_t *c;

    pu -= l->u0 + (1 << l->csh >> 1);
    pv -= l->v0 + (1 << l->csh >> 1);
    i = pu >> l->csh;
    j = pv >> l->csh;
    fu = pu >> (l->csh - 8) & 255;
    fv = pv >> (l->csh - 8) & 255;
    c = l->S + j * l->ni + i;
    s0_ = c[0] * 256 + (c[1] - c[0]) * fu;
    s1_ = c[l->ni] * 256 + (c[l->ni + 1] - c[l->ni]) * fu;
    s = (int32_t)(((i64)s0_ * 256 + (i64)(s1_ - s0_) * fv) >> 16);   /* heights near q's ±32000 pass 32 bits here */
    if (py < s)
        return 1;
    ci = i + (fu >> 7);
    cj = j + (fv >> 7);
    c = l->T + cj * l->ni + ci;
    return *c != NONE && py >= l->B[cj * l->ni + ci] && py < *c;
}

#if !RD_BANDS
/* dark, asked again from a point stood off the pixel's own face by four
   of the level's cells across: the horizontal part of the face's normal,
   that long where the face is upright and none on level ground. The
   normal is the depths' own: the points of the pixel beside it and of the
   one above or below, each a neighbour on the same face where one is, the
   nearer in depth of two, crossed. zb is the pixel's row of fr_z, a its
   depth ahead and (ru, rv, rh) its ray, as shadow_draw has them; (pu, pv,
   py) what dark was asked with. Out of line: inlined, it crowds the
   registers of the loop over every pixel. */
static __attribute__((noinline)) int dark_off(const struct level *l, const int32_t *zb, int x, int y, i64 a, int32_t ru,
                                              int32_t rv, int32_t rh, const int32_t rx[3], const int32_t ry[3], int32_t pu,
                                              int32_t pv, int32_t py)
{
    int32_t z = zb[x], dl, dr, sx, sy, off = 4 << l->csh;
    const int32_t *n;
    const uint32_t *g = fr_g + (zb - fr_z);
    i64 t[2][3], c[3], b, m, mid, lo, len, an;

    /* A neighbour on the pixel's own face before one that is not, by its
       ramp and its share of the light (none, where the pass has been): a
       pilaster a hand proud of a wall is nearer the wall's pixel in depth
       than the wall's next pixel is, and the two crossed are no face at
       all, another each frame as the eye walks: the step went into the
       building and a strip of sunlit wall between two pilasters stood
       dark for a frame (an avenue, tick 1543 of its walk). */
#define ONE(q) (((g[q] ^ g[x]) & 15) == 0 && (g[q] >> 24 == g[x] >> 24 || !(g[q] >> 24)))
#define FAR_OFF 0x7fffffff
#define OTHER   0x40000000             /* added to another face's: it loses to any of the pixel's own */
    /* beside: the nearer in depth of left and right */
    dl = x > 0 && zb[x - 1] ? zb[x - 1] - z : FAR_OFF;
    dr = x + 1 < FR_W && zb[x + 1] ? zb[x + 1] - z : FAR_OFF;
    dl = dl < 0 ? -dl : dl;
    dr = dr < 0 ? -dr : dr;
    if (dl == FAR_OFF && dr == FAR_OFF)
        return 1;
    dl = dl != FAR_OFF && !ONE(x - 1) && dl < OTHER ? dl + OTHER : dl;
    dr = dr != FAR_OFF && !ONE(x + 1) && dr < OTHER ? dr + OTHER : dr;
    sx = dr <= dl ? 1 : -1;
    /* above or below, the same way */
    dl = y > 0 && zb[x - FR_W] ? zb[x - FR_W] - z : FAR_OFF;
    dr = y + 1 < FR_H && zb[x + FR_W] ? zb[x + FR_W] - z : FAR_OFF;
    dl = dl < 0 ? -dl : dl;
    dr = dr < 0 ? -dr : dr;
    if (dl == FAR_OFF && dr == FAR_OFF)
        return 1;
    dl = dl != FAR_OFF && !ONE(x - FR_W) && dl < OTHER ? dl + OTHER : dl;
    dr = dr != FAR_OFF && !ONE(x + FR_W) && dr < OTHER ? dr + OTHER : dr;
    sy = dr <= dl ? 1 : -1;
#undef ONE
#undef FAR_OFF
#undef OTHER
    n = zb + x + sx;
    an = FR_ZK / *n;
    t[0][0] = (an * (ru + sx * rx[0]) - a * ru) * sx >> RS;
    t[0][1] = (an * (rv + sx * rx[1]) - a * rv) * sx >> RS;
    t[0][2] = (an * (rh + sx * rx[2]) - a * rh) * sx >> RS;
    n = zb + x + sy * FR_W;
    an = FR_ZK / *n;
    t[1][0] = (an * (ru + sy * ry[0]) - a * ru) * sy >> RS;
    t[1][1] = (an * (rv + sy * ry[1]) - a * rv) * sy >> RS;
    t[1][2] = (an * (rh + sy * ry[2]) - a * rh) * sy >> RS;
    c[0] = t[0][1] * t[1][2] - t[0][2] * t[1][1];
    c[1] = t[0][2] * t[1][0] - t[0][0] * t[1][2];
    c[2] = t[0][0] * t[1][1] - t[0][1] * t[1][0];
    /* towards the eye */
    if (c[0] * ru + c[1] * rv + c[2] * rh > 0)
        c[0] = -c[0], c[1] = -c[1];
    /* its length, near enough: the largest part, and some of the others */
    m = c[0] < 0 ? -c[0] : c[0];
    mid = c[1] < 0 ? -c[1] : c[1];
    lo = c[2] < 0 ? -c[2] : c[2];
    if (mid > m)
        b = m, m = mid, mid = b;
    if (lo > m)
        b = m, m = lo, lo = b;
    len = m + (mid + lo) * 3 / 8;
    if (!len)
        return 1;
    return dark(l, pu + (int32_t)(c[0] * off / len), pv + (int32_t)(c[1] * off / len), py);
}
#endif

int sh_at(int32_t x, int32_t y, int32_t z)
{
    int32_t pu = along(x, z), pv = across(x, z);
    int k;

    for (k = 0; k < LEVELS; k++) {
        const struct level *l = lv + k;
        int32_t b = 2 << l->csh, bu = (int32_t)((i64)b * hl >> 14), by = (int32_t)((i64)b * sun[1] >> 14) / UNIT;
        if (l->ok && pu - bu >= l->u0 + MARGIN && pu - bu < l->u0 + ((l->ni - 4) << l->csh) && pv >= l->v0 + (4 << l->csh)
            && pv < l->v0 + ((NJ - 4) << l->csh))
            return dark(l, pu - bu, pv, y / UNIT + by);
    }
    return 0;
}

/* The ray through each pixel, in the rows' frame (along, across, up)
   and scaled so that its length ahead is 2^15, RS - 15 bits finer
   (view.h's vw_rays): a point at depth a is then the eye plus a times it,
   over 2^RS. It is linear across the picture, so it steps by a sum: the
   ray through (x, y) is r0 + x rx + y ry. */
static void rays_in(const struct view *v, int32_t *r0, int32_t *rx, int32_t *ry)
{
    struct vw_rays w;

    vw_depth_rays(v, &w);
#define TOG(r, o) o[0] = (int32_t)(((r)[0] * ux + (r)[2] * uz) * 4 / 5 >> 14), \
                  o[1] = (int32_t)(((r)[0] * vx + (r)[2] * vz) * 4 / 5 >> 14), o[2] = (int32_t)((r)[1] * 4 / 5)
    TOG(w.o, r0);
    TOG(w.x, rx);
    TOG(w.y, ry);
#undef TOG
}

/* For a check of the rays: the ray the shadows cast through
   pixel (col, row) of v, in the rows' frame, and the frame, for a sun at
   the given heading. */
void sh_rays(const struct view *v, uint32_t sun_yaw, int col, int row, i64 *got, int32_t (*m)[3])
{
    int32_t r0[3], rx[3], ry[3], k, was[4] = { ux, uz, vx, vz };

    rows_frame(sun_yaw);
    rays_in(v, r0, rx, ry);
    for (k = 0; k < 3; k++)            /* as shadow_draw sums them */
        got[k] = (int32_t)(r0[k] + ry[k] * row) + rx[k] * col;
    m[0][0] = ux, m[0][1] = 0, m[0][2] = uz;
    m[1][0] = vx, m[1][1] = 0, m[1][2] = vz;
    m[2][0] = 0, m[2][1] = FX_ONE, m[2][2] = 0;
    ux = was[0], uz = was[1], vx = was[2], vz = was[3];
}

#if !RD_BANDS
/* (A sized picture, frame.h's bands, has no pass: it would read the whole
   picture back while it is drawn a band at a time. Only the parts' own
   shadows, sh_decal, and the casts, cast.h, fall on it.) */

/* What the pass asks of each pixel, set once a frame. */
static struct {
    int32_t r0[3], rx[3], ry[3];
    int32_t eu, ev, up, vy;
    int32_t bu[LEVELS], by[LEVELS], lb[LEVELS], jlo[LEVELS];
    uint32_t lw[LEVELS], jw[LEVELS];
} P;

/* The horizontal and vertical terms of the pixel ray, shared by
   every shadow query on the same scanline or column. */
static int32_t ray_x[FR_MAX_W][3], ray_y[FR_MAX_H][3];

/* The finest level that holds the point, or -1. */
static inline __attribute__((always_inline)) int holds(int32_t pu, int32_t pv)
{
    if ((uint32_t)(pu - P.lb[0]) < P.lw[0] && (uint32_t)(pv - P.jlo[0]) < P.jw[0])
        return 0;
    if ((uint32_t)(pu - P.lb[1]) < P.lw[1] && (uint32_t)(pv - P.jlo[1]) < P.jw[1])
        return 1;
    if ((uint32_t)(pu - P.lb[2]) < P.lw[2] && (uint32_t)(pv - P.jlo[2]) < P.jw[2])
        return 2;
    return -1;
}

/* Where each pixel asked this frame stands, as ask found it: along,
   across, and its height (dark's units). Read only for a pixel it
   answered lit or dark. */
static int32_t at_u[FR_MAX_H][FR_MAX_W], at_v[FR_MAX_H][FR_MAX_W], at_y[FR_MAX_H][FR_MAX_W];

/* Pixel (x, y): 0 lit, 1 dark, 2 neither (not lit by the light, or past
   every level); 3 water, handed to the game here, and 4 a painted
   card's pixel in shadow, for done() below. */
static int ask(int x, int y)
{
    uint32_t *g = fr_g + y * FR_W;
    const int32_t *zb = fr_z + y * FR_W;
    int32_t sp = (int32_t)(g[x] >> 24), ru, rv, rh, pu, pv, py, dk;
    i64 a;
    int k;

    if (!sp || !zb[x])
        return 2;
    ru = ray_y[y][0] + ray_x[x][0];
    rv = ray_y[y][1] + ray_x[x][1];
    rh = ray_y[y][2] + ray_x[x][2];
    a = FR_ZK / zb[x];
    pu = P.eu + (int32_t)(a * ru >> RS);
    pv = P.ev + (int32_t)(a * rv >> RS);
    if (sp == 254) {
        if (!place->city)
            return 2;                  /* SH_SELF: left as it is, as what the light does not reach */
        RD_WATER(g + x, (int32_t)(((i64)pu * ux + (i64)pv * vx) >> 14), P.vy + (int32_t)(a * rh >> RS),
                    (int32_t)(((i64)pu * uz + (i64)pv * vz) >> 14));   /* water: back to the world, and moved */
        return 3;
    }
    if (sh_off)
        return 2;                      /* a check's: no shadow */
    py = (P.vy + (int32_t)(a * rh >> RS)) / UNIT;
    if ((k = holds(pu, pv)) < 0)
        return 2;
    at_u[y][x] = pu;                   /* kept for sure(), should it be a tile's corner */
    at_v[y][x] = pv;
    at_y[y][x] = py;
    dk = dark(lv + k, pu - P.bu[k], pv, py + P.by[k]);
    /* (a face turned up has all the sky's light, an upright one half: the
       ground and the roofs have no across to step out to; the ground is
       known by its ramp, which its texture's grain cannot unsettle) */
    if (dk && sp < 255 && ((g[x] & 15) < RP_GROUND || (g[x] & 15) > RP_PATH) && (int32_t)(g[x] >> 8 & 255) - sp < P.up)
        /* asked again from out of its own face: a wall's foot in the grid
           is a staircase of cells, and a face the light grazes would read
           its own building's cells beside it, a different few in each
           column and each frame, which flickered */
        dk = dark_off(lv + k, zb, x, y, a, ru, rv, rh, P.rx, P.ry, pu - P.bu[k], pv, py + P.by[k]);
    return sp == 255 ? (dk ? 4 : 2) : dk;
}

static int (*asker)(int x, int y);     /* what answers a pixel: ask, or a part's (sh_area) */

/* Whether pixel (x, y) shows a point some level holds: drawn, and near
   enough. The sky and what lies past every level are not. */
static int held_px(int x, int y)
{
    int32_t z = fr_z[y * FR_W + x];
    i64 a;

    if (!z)
        return 0;
    a = FR_ZK / z;
    return holds(P.eu + (int32_t)(a * (ray_y[y][0] + ray_x[x][0]) >> RS),
                 P.ev + (int32_t)(a * (ray_y[y][1] + ray_x[x][1]) >> RS)) >= 0;
}

/* Whether the levels can shade nothing at (along ulo .. uhi, across vlo
   .. vhi) to a height of ylo or over (lit 1), or shade everything there
   below yhi (lit 0): the cells dark reads there, a block of them at a
   time where the block's most (or least) answers for them all, and
   each where it does not. What is lit above its block's lowest ground
   is lit too: nothing drawn stands below the ground. */
static int clear_in(const struct level *l, int32_t ulo, int32_t uhi, int32_t vlo, int32_t vhi, int32_t ylo, int32_t yhi,
                    int lit)
{
    int32_t half = 1 << l->csh >> 1, i0, i1, j0, j1, nb = l->ni >> BKS, bi, bj, i, j;

    i0 = (ulo - l->u0 - half) >> l->csh;
    i1 = ((uhi - l->u0 - half) >> l->csh) + 1;
    j0 = (vlo - l->v0 - half) >> l->csh;
    j1 = ((vhi - l->v0 - half) >> l->csh) + 1;
    if (i0 < 0 || j0 < 0 || i1 >= l->ni || j1 >= NJ || (i1 - i0 + 1) * (j1 - j0 + 1) > 4096)
        return 0;                      /* past the level, or a great stretch of it: cut the tile */
    for (bj = j0 >> BKS; bj <= j1 >> BKS; bj++)
        for (bi = i0 >> BKS; bi <= i1 >> BKS; bi++) {
            int b = bj * nb + bi, ia = bi << BKS, ib = ia + (1 << BKS) - 1, ja = bj << BKS, jb = ja + (1 << BKS) - 1;
            int32_t top = lit ? (ylo > l->GR[b] - 4 ? ylo : l->GR[b] - 4) : yhi;
            if (lit ? l->HI[b] < top : l->LO[b] > top)
                continue;
            ia = ia < i0 ? i0 : ia; ib = ib > i1 ? i1 : ib;
            ja = ja < j0 ? j0 : ja; jb = jb > j1 ? j1 : jb;
            for (j = ja; j <= jb; j++) {
                const int16_t *sr = l->S + j * l->ni, *tr = l->T + j * l->ni;
                for (i = ia; i <= ib; i++)
                    if (lit ? sr[i] >= top || tr[i] >= top : sr[i] <= top)
                        return 0;
            }
        }
    return 1;
}

/* Each block of 8 x 8 pixels' farthest and nearest inverse depths of
   what the light gives a share (0, 0: nothing), made once a frame when
   first asked (reach; pass() clears blk_made). As floats, whose min and
   max are one instruction each, and exact, as the conversion is: the same
   bit for bit on every compiler; rounded outwards after. */
#define BW (FR_W / 8)
#define BH ((FR_H + 7) / 8)
static int32_t blk_lo[(FR_MAX_H + 7) / 8][FR_MAX_W / 8], blk_hi[(FR_MAX_H + 7) / 8][FR_MAX_W / 8];
static uint8_t blk_made[(FR_MAX_H + 7) / 8][FR_MAX_W / 8];

static void block(int bx, int by)
{
    const __m128i zero = _mm_setzero_si128(), top = _mm_set1_epi32(253);
    const __m128 inf = _mm_set1_ps(4e9f);
    __m128 lo = inf, hi = _mm_setzero_ps();
    const int32_t *zb = fr_z + by * 8 * FR_W + bx * 8;
    const uint32_t *g = fr_g + by * 8 * FR_W + bx * 8;
    int j, n = FR_H - by * 8 < 8 ? FR_H - by * 8 : 8;
    int32_t l, h;

    for (j = 0; j < n; j++, zb += FR_W, g += FR_W) {
        __m128i z0 = _mm_loadu_si128((const __m128i *)zb), z1 = _mm_loadu_si128((const __m128i *)(zb + 4));
        __m128i s0 = _mm_loadu_si128((const __m128i *)g), s1 = _mm_loadu_si128((const __m128i *)(g + 4));
        /* none: the sky, what the light gives no share, and what the pass
           does not shade (254 and 255: water, cards, SH_SELF) */
        __m128i t0 = _mm_srli_epi32(s0, 24), t1 = _mm_srli_epi32(s1, 24);
        __m128 n0 = _mm_castsi128_ps(_mm_or_si128(_mm_or_si128(_mm_cmpeq_epi32(t0, zero), _mm_cmpgt_epi32(t0, top)),
                                                  _mm_cmpeq_epi32(z0, zero)));
        __m128 n1 = _mm_castsi128_ps(_mm_or_si128(_mm_or_si128(_mm_cmpeq_epi32(t1, zero), _mm_cmpgt_epi32(t1, top)),
                                                  _mm_cmpeq_epi32(z1, zero)));
        __m128 f0 = _mm_cvtepi32_ps(z0), f1 = _mm_cvtepi32_ps(z1);
        hi = _mm_max_ps(hi, _mm_max_ps(_mm_andnot_ps(n0, f0), _mm_andnot_ps(n1, f1)));
        lo = _mm_min_ps(lo, _mm_min_ps(_mm_or_ps(f0, _mm_and_ps(n0, inf)), _mm_or_ps(f1, _mm_and_ps(n1, inf))));
    }
    hi = _mm_max_ps(hi, _mm_movehl_ps(hi, hi));
    hi = _mm_max_ss(hi, _mm_shuffle_ps(hi, hi, 1));
    lo = _mm_min_ps(lo, _mm_movehl_ps(lo, lo));
    lo = _mm_min_ss(lo, _mm_shuffle_ps(lo, lo, 1));
    if (_mm_cvtss_f32(hi) <= 0) {
        blk_lo[by][bx] = blk_hi[by][bx] = 0;
        return;
    }
    /* a depth as a float is within 2^-24 of itself: an integer again,
       then outwards by a millionth and two (nothing is drawn nearer than
       VW_NEAR, 2^30 at most; past it, as near as can be said) */
    h = _mm_cvttss_si32(hi);
    l = _mm_cvttss_si32(lo);
    h = (uint32_t)h > 0x7e000000u ? 0x7e000000 : h;
    blk_hi[by][bx] = h + (h >> 20) + 2;
    l = l - (l >> 20) - 2;
    blk_lo[by][bx] = l < 1 ? 1 : l;
}

/* The farthest and nearest inverse depths of what the light gives a
   share in the tile and a few pixels beyond (its blocks), into zlo and
   zhi; 0 when nothing there has a share. */
static int reach(int x0, int y0, int x1, int y1, int32_t *zlo, int32_t *zhi)
{
    int32_t l = 0x7fffffff, h = 0;
    int bx, by;

    for (by = y0 >> 3; by <= y1 >> 3; by++)
        for (bx = x0 >> 3; bx <= x1 >> 3; bx++) {
            if (!blk_made[by][bx]) {
                block(bx, by);
                blk_made[by][bx] = 1;
            }
            if (blk_hi[by][bx]) {
                h = blk_hi[by][bx] > h ? blk_hi[by][bx] : h;
                l = blk_lo[by][bx] < l ? blk_lo[by][bx] : l;
            }
        }
    *zlo = l;
    *zhi = h;
    return h != 0;
}

/* For a tile whose corners are lit or out of the light (on no one plane,
   or on one: sure): whether nothing between them can be in shadow (lit
   1); or, for one dark or out of the light at its corners, whether
   everything is (lit 0). What is drawn there lies between the corners'
   rays, from the nearest of its depths to the farthest, and the levels
   are asked over that: for lit, the depths of every pixel the light gives
   a share (reach), for dark, the corners'. The corners' own depths for a
   lit tile bounded only what lay on their plane: ground seen past a crest
   in a tile whose corners lay on the slope before it, or a stone before
   them, was left lit unasked, the levels' shadow on it never drawn (at a
   giant figure's feet, in 13 of a check's scenes). Without it every such tile was cut down to its
   pixels, most of the pass's work in a valley, for nothing; with it the
   tiles can be twice as large, and the pass costs a duel a million
   instructions less at its worst tick than the corners alone did. */
static int lit_between(int x0, int y0, int x1, int y1, int lit)
{
    static const uint8_t cx[4] = { 0, 1, 0, 1 }, cy[4] = { 0, 0, 1, 1 };
    int32_t ulo = 0x7fffffff, uhi = -0x7fffffff, vlo = 0x7fffffff, vhi = -0x7fffffff, ylo = 0x7fffffff, yhi = -0x7fffffff;
    i64 amin = (i64)1 << 62, amax = 0, a;
    int c, d, k = -1;

    if (lit) {
        int32_t zlo, zhi;
        if (!reach(x0, y0, x1, y1, &zlo, &zhi))
            return 1;                  /* nothing the light gives a share: nothing to shade */
        amin = FR_ZK / zhi;
        amax = FR_ZK / zlo;
    } else
        for (c = 0; c < 4; c++) {
            int32_t z = fr_z[(cy[c] ? y1 : y0) * FR_W + (cx[c] ? x1 : x0)];
            if (!z)
                continue;              /* the sky */
            a = FR_ZK / z;
            amin = a < amin ? a : amin;
            amax = a > amax ? a : amax;
        }
    if (!amax)
        return 0;
    for (c = 0; c < 4; c++) {
        int x = cx[c] ? x1 : x0, y = cy[c] ? y1 : y0;
        int32_t ru = ray_y[y][0] + ray_x[x][0], rv = ray_y[y][1] + ray_x[x][1];
        int32_t rh = ray_y[y][2] + ray_x[x][2];
        for (d = 0; d < 2; d++) {
            int32_t pu, pv, py, kc;
            a = d ? amax : amin;
            pu = P.eu + (int32_t)(a * ru >> RS);
            pv = P.ev + (int32_t)(a * rv >> RS);
            py = (P.vy + (int32_t)(a * rh >> RS)) / UNIT;
            kc = holds(pu, pv);
            if (kc < 0 || (k >= 0 && kc != k))
                return 0;
            k = kc;
            uhi = pu > uhi ? pu : uhi;
            pu -= P.bu[k];
            py += P.by[k];
            ulo = pu < ulo ? pu : ulo; uhi = pu > uhi ? pu : uhi;
            vlo = pv < vlo ? pv : vlo; vhi = pv > vhi ? pv : vhi;
            ylo = py < ylo ? py : ylo; yhi = py > yhi ? py : yhi;
        }
    }
    return clear_in(lv + k, ulo, uhi, vlo, vhi, ylo, yhi, lit);
}

/* Whether a tile's corners on one plane speak for the pixels between
   them: none of them in shadow (lit 1), or every one (lit 0), by the
   levels' cells under the corners' points, where ask found them. Without
   it a shadow narrower than a tile, far off, fell between the corners and
   was not drawn, and a lit gap in a shadow the same: as the eye turned,
   the corners fell on it in one frame and beside it in the next, and a
   house's shadow on a street came and went in steps of the tile, which
   looked plainly broken. */
static int sure(int x0, int y0, int x1, int y1, int lit)
{
    static const uint8_t cx[4] = { 0, 1, 0, 1 }, cy[4] = { 0, 0, 1, 1 };
    int32_t ulo = 0x7fffffff, uhi = -0x7fffffff, vlo = 0x7fffffff, vhi = -0x7fffffff, ylo = 0x7fffffff, yhi = -0x7fffffff;
    int c, k = -1;

    if (x1 - x0 <= 4 && y1 - y0 <= 4)
        return 1;                      /* three pixels between them at most: asked, they cost more than all the
                                          rest of the pass for a sliver too thin to see come and go (a
                                          world's worst tick 172 M) */
    if (asker != ask)
        return 1;                      /* a part's own (sh_area): as it was */
    if (lit && !place->city)
        return lit_between(x0, y0, x1, y1, 1);   /* every pixel's depth, not the corners' alone */
    for (c = 0; c < 4; c++) {
        int x = cx[c] ? x1 : x0, y = cy[c] ? y1 : y0, kc;
        int32_t pu = at_u[y][x], pv = at_v[y][x], py = at_y[y][x];
        kc = holds(pu, pv);
        if (kc < 0 || (k >= 0 && kc != k))
            return 0;
        k = kc;
        uhi = pu > uhi ? pu : uhi;     /* where the pixel is, for its ground, */
        pu -= P.bu[k];                 /* and where dark asks, for the shadow */
        py += P.by[k];
        ulo = pu < ulo ? pu : ulo; uhi = pu > uhi ? pu : uhi;
        vlo = pv < vlo ? pv : vlo; vhi = pv > vhi ? pv : vhi;
        ylo = py < ylo ? py : ylo; yhi = py > yhi ? py : yhi;
    }
    return clear_in(lv + k, ulo, uhi, vlo, vhi, ylo, yhi, lit);
}

/* A pixel answered dark: the light's share off it; a card's entry to its
   shaded entry (cards draw their own now, cards_draw; this for any
   other). */
static void shade_px(uint32_t *g, int dk)
{
    if (dk == 4) {
        uint32_t w = *g, r = w & 15, e = (r == RD_PAINT1 ? 8 : 0) + ((w >> 8 & 255) * 7 + 127) / 255;
        e = shadow_dim[e & 15];
        *g = (w & ~0xff0fu) | (uint32_t)(e < 8 ? RD_PAINT0 : RD_PAINT1) | (uint32_t)lvl8[e & 7] << 8;
    } else if (dk == 1)
        sh_dark(g);
}

/* The pass, as a tree of tiles: the picture in tiles of T x T pixels
   (16 in a city), each tile's corners asked. A tile whose four
   corners agree, lit or dark, on one plane, and whose ground the levels
   say holds no other answer (sure; a city's as it is), gives every pixel of it on that
   plane (its inverse depth within a 32nd of what the corners make it)
   their answer unasked, and asks the others; a lit one is left as it is.
   A tile lit at its corners on no one plane is left as it is, up to 16
   pixels, and larger when the levels say nothing between its corners is
   shaded (lit_between); one lit, or dark, at some corners and out of the
   light at the others, the same, the dark one darkened. Any other tile
   is cut in four, the middles of its edges and its middle asked, and
   each quarter done the same way, down to single pixels. Each pixel is
   answered once and shaded once. Bits 24 to 31 are the sky's to write
   after. */
#define T 32
static uint8_t sh_known[FR_MAX_H][FR_MAX_W];      /* a pixel's answer this frame, + 1; 0 not yet */

#ifdef RD_EDGES
/* For a harness that measures the pass:
   which way each pixel it did not ask was decided, the tile's (WHY_*). */
enum { WHY_LIT_UNEVEN = 1, WHY_LIT_FLAT, WHY_LIT_OUT, WHY_DARK_OUT, WHY_DARK_FLAT, WHY_OUT, WHY_SMALL };
uint8_t sh_why[FR_MAX_H][FR_MAX_W];
static void why(int x0, int y0, int x1, int y1, int tag)
{
    int i, j;
    for (j = y0; j <= y1; j++)
        for (i = x0; i <= x1; i++)
            if (!sh_known[j][i] || (sh_known[j][i] == 2 && !sh_why[j][i]))
                sh_why[j][i] = (uint8_t)tag;
}
#define WHY(x0, y0, x1, y1, tag) why(x0, y0, x1, y1, tag)
static int ask(int x, int y);
int sh_ask_px(int x, int y)            /* the pass's own question of one pixel, for the harness */
{
    return ask(x, y);
}
#else
#define WHY(x0, y0, x1, y1, tag) ((void)0)
#endif

static inline __attribute__((always_inline)) int at_px(int x, int y)
{
    uint8_t *k = &sh_known[y][x];

    if (!*k) {
        int dk = asker(x, y);
        *k = (uint8_t)(dk + 1);
        shade_px(fr_g + y * FR_W + x, dk);
    }
    return *k - 1;
}

/* Pixels xa .. xb of row y that the tile's corners do not speak for: a
   thing before what they stand on. Each run of them that is one face (one
   ramp and share of the light, depths within a 64th of each other) is
   asked at its two ends, and where those agree, lit or dark, the pixels
   between take their answer; where they do not, each is asked. Asked one
   by one they cost an arrival 8.7 M instructions a tick. */
static void thin(int y, int xa, int xb)
{
    uint32_t *g = fr_g + y * FR_W;
    const int32_t *zb = fr_z + y * FR_W;
    uint8_t *k = sh_known[y];
    int a, b, i, d;

    for (a = xa; a <= xb; a = b + 1) {
        uint32_t key = g[a] & 0xff00000fu;
        for (b = a; b < xb && !k[b + 1] && (g[b + 1] & 0xff00000fu) == key
                    && (uint32_t)(zb[b + 1] - zb[b] + (zb[b] >> 6)) <= (uint32_t)(zb[b] >> 5); b++)
            ;
        d = at_px(a, y);
        if (b - a < 2 || d > 1 || at_px(b, y) != d) {
            for (i = a + 1; i <= b; i++)
                at_px(i, y);
            continue;
        }
        for (i = a + 1; i < b; i++) {
            k[i] = (uint8_t)(d + 1);
            shade_px(g + i, d);
        }
    }
}

/* The tile from (x0, y0) to (x1, y1), its corners included, all four
   answered. */
static void sh_tile(int x0, int y0, int x1, int y1)
{
    int i, j, w = x1 - x0, h = y1 - y0;
    /* the corners' answers, + 1, each read once; all four the same, or not */
    int k00 = sh_known[y0][x0], k10 = sh_known[y0][x1], k01 = sh_known[y1][x0], k11 = sh_known[y1][x1];
    int c0 = k00 - 1, same = k00 == k10 && k00 == k01 && k00 == k11;
    int32_t z00, z10, z01, z11;
    int flat, mine;

    if (w <= 1 && h <= 1)
        return;
    z00 = fr_z[y0 * FR_W + x0], z10 = fr_z[y0 * FR_W + x1], z01 = fr_z[y1 * FR_W + x0], z11 = fr_z[y1 * FR_W + x1];
    flat = (uint64_t)((i64)z00 + z11 - z10 - z01 + (z00 >> 6)) <= (uint64_t)(z00 >> 5);   /* on one plane */
    mine = asker == ask && !place->city;   /* the levels' own, beyond a city: the tiles that ask them */
    if (same && c0 == 0 && !place->city && !flat
        && ((w <= 4 && h <= 4) || !mine || lit_between(x0, y0, x1, y1, 1))) {
        WHY(x0, y0, x1, y1, WHY_LIT_UNEVEN);
        return;
    }                        /* lit at its corners, on no one plane, and nothing between them the
                                          levels could shade: as it is. A tile of any size: one of 16 that held
                                          a house's foot or a plant left out the band of shadow beside it, a
                                          different few columns of it each frame as the eye turned (125 of a
                                          game's 257 moments in the light) */
    /* Only a mix of corner answers can take either shortcut below. */
    if (mine && !same && (w > 4 || h > 4)) {
        int n0 = (k00 == 1) + (k10 == 1) + (k01 == 1) + (k11 == 1), n1 = (k00 == 2) + (k10 == 2) + (k01 == 2) + (k11 == 2), q;
        static const uint8_t ox[4] = { 0, 1, 0, 1 }, oy[4] = { 0, 0, 1, 1 };
        if (n0 && n0 < 4 && !n1 && lit_between(x0, y0, x1, y1, 1)) {
            WHY(x0, y0, x1, y1, WHY_LIT_OUT);
            return;                    /* lit at some corners, out of the light at the others, and nothing
                                          between them the levels could shade: as it is */
        }
        if (n1 && n1 < 4 && !n0 && lit_between(x0, y0, x1, y1, 0)) {
            /* dark at some, out of the light at the others, and all
               between them in shadow: what the light gives a share and
               lies within the corners' depths dark, the rest asked */
            int32_t zlo = 0x7fffffff, zhi = 0;
            for (q = 0; q < 4; q++) {
                int32_t z = fr_z[(oy[q] ? y1 : y0) * FR_W + (ox[q] ? x1 : x0)];
                if (z) {
                    zlo = z < zlo ? z : zlo;
                    zhi = z > zhi ? z : zhi;
                }
            }
            for (j = y0; j <= y1; j++) {
                uint32_t *g = fr_g + j * FR_W;
                const int32_t *zb = fr_z + j * FR_W;
                uint8_t *kn = sh_known[j];
                for (i = x0; i <= x1; i++) {
                    uint32_t sp = g[i] >> 24;
                    if (kn[i] || !sp)
                        continue;
                    if (sp >= 254 || zb[i] < zlo || zb[i] > zhi) {
                        at_px(i, j);
                        continue;
                    }
                    sh_dark(g + i);
                    kn[i] = 2;
                }
            }
            WHY(x0, y0, x1, y1, WHY_DARK_OUT);
            return;
        }
    }
    if (same && c0 == 2) {
        /* neither lit nor dark at its corners (out of the light, past the
           levels): left, but for a city's water and cards */
        /* and for what the light does give a share, in a city: a
           thing narrower than the tile before a wall out of the light (a
           lamp post, a pilaster, a stall's post), which the corners fall
           on in one frame and beside in the next: asked, or it stood in
           the shade and out of it by turns as the eye walked, and the
           walls flickered) */
        if (!place->city) {
            /* beyond a city, a tile out of the light at its corners
               that holds anything the light reaches, unasked (a strip of
               lit ground between two unlit faces, or seen past a person),
               is cut: left as it is, its shadows were never drawn (the
               most of what a check of the edges found wrong) */
            /* (a corner the light reaches past every level says the
               tile is far: past the levels, as what lies between is; but
               not when another corner shows a point a level holds, which
               says the tile reaches nearer: a tile from the far
               field at the horizon down to the unlit ground under a
               parked hull was left whole, and the hull's shadow between
               them with it, on a landing field and on every
               ground a hull or a house stands on against the horizon) */
            if ((((fr_g[y0 * FR_W + x0] >> 24) - 1 >= 253 || !z00) && ((fr_g[y0 * FR_W + x1] >> 24) - 1 >= 253 || !z10)
                 && ((fr_g[y1 * FR_W + x0] >> 24) - 1 >= 253 || !z01) && ((fr_g[y1 * FR_W + x1] >> 24) - 1 >= 253 || !z11))
                || held_px(x0, y0) || held_px(x1, y0) || held_px(x0, y1) || held_px(x1, y1))
                for (j = 0; j <= h; j++) {
                    const uint32_t *g = fr_g + (y0 + j) * FR_W + x0;
                    const int32_t *zb = fr_z + (y0 + j) * FR_W + x0;
                    const uint8_t *k = sh_known[y0 + j] + x0;
                    uint64_t shared = g[w] >> 24, q;
                    /* most rows are sky or a face out of the light: no
                       share at all, looked for two pixels at a time */
                    for (i = 0; i < w; i += 2) {
                        __builtin_memcpy(&q, g + i, 8);
                        shared |= q & 0xff000000ff000000u;
                    }
                    if (!shared)
                        continue;
                    for (i = 0; i <= w; i++)
                        if ((g[i] >> 24) - 1 < 253 && zb[i] && !k[i])
                            goto cut;
                }
            WHY(x0, y0, x1, y1, WHY_OUT);
            return;
        }
        for (j = 0; j <= h; j++) {
            const uint32_t *g = fr_g + (y0 + j) * FR_W + x0;
            const int32_t *zb = fr_z + (y0 + j) * FR_W + x0;
            const uint8_t *k = sh_known[y0 + j] + x0;
            uint64_t drawn = (uint32_t)zb[w], shared = g[w] >> 24, q;
            /* most rows of most such tiles are sky or a wall out of
               the light: nothing drawn, or no share, looked for two
               pixels at a time before any one pixel is looked at */
            for (i = 0; i < w; i += 2) {
                __builtin_memcpy(&q, zb + i, 8);
                drawn |= q;
                __builtin_memcpy(&q, g + i, 8);
                shared |= q & 0xff000000ff000000u;
            }
            if (!drawn || !shared)
                continue;
            for (i = 0; i <= w; i++)
                if (g[i] >> 24 && zb[i] && !k[i]) {
                    int e = i;     /* to the end of what has a share and no answer, a face at a time */
                    while (e < w && g[e + 1] >> 24 && zb[e + 1] && !k[e + 1])
                        e++;
                    thin(y0 + j, x0 + i, x0 + e);
                    i = e;
                }
        }
        WHY(x0, y0, x1, y1, WHY_OUT);
        return;
    }
cut:
    if (c0 < 2 && same && flat && ((w <= 4 && h <= 4) || sure(x0, y0, x1, y1, !c0))) {   /* (sure's own first answer) */
        if (!c0 && !place->city) {
            WHY(x0, y0, x1, y1, w <= 4 && h <= 4 ? WHY_SMALL : WHY_LIT_FLAT);
            return;                    /* lit, on one plane: as it is */
        }
        if (!c0) {                     /* a city's lit tile: only its water and cards are asked, */
            for (j = 0; j <= h; j++) { /* found two pixels at a time: a pair with neither passed at once */
                const uint32_t *g = fr_g + (y0 + j) * FR_W + x0;
                for (i = 0; i <= w; i++) {
                    if (i < w) {
                        uint64_t q;
                        __builtin_memcpy(&q, g + i, 8);
                        q &= 0xfe000000fe000000u;   /* 254 or 255 in a pixel's top byte: water or a card */
                        if ((uint32_t)q != 0xfe000000u && (uint32_t)(q >> 32) != 0xfe000000u) {
                            i++;
                            continue;
                        }
                    }
                    if (!sh_known[y0 + j][x0 + i] && g[i] >> 24 >= 254)
                        at_px(x0 + i, y0 + j);
                }
            }
            WHY(x0, y0, x1, y1, WHY_LIT_FLAT);
            return;
        }
        for (j = 0; j <= h; j++) {
            uint32_t *g = fr_g + (y0 + j) * FR_W + x0;
            const int32_t *zb = fr_z + (y0 + j) * FR_W + x0;
            uint8_t *k = &sh_known[y0 + j][x0];
            /* what the corners make each depth along this row, Q8, a step a pixel */
            i64 za = ((i64)z00 * (h - j) + (i64)z01 * j) * 256 / h, zc = ((i64)z10 * (h - j) + (i64)z11 * j) * 256 / h;
            i64 zq = za, dz = (zc - za) / w;
            for (i = 0; i <= w; i++, zq += dz) {
                uint32_t v = g[i], sp = v >> 24;
                int32_t d, t, l;
                if (!sp || k[i])
                    continue;
                d = zb[i] - (int32_t)(zq >> 8);
                /* off the corners' plane by a 32nd of its depth, or the
                   ground's own rise and fall by an eighth: asked */
                t = zb[i] >> ((v & 15) - RP_GROUND <= (uint32_t)(RP_PATH - RP_GROUND) ? 3 : 5);
                if (sp >= 254 || (uint32_t)d + (uint32_t)t - 1u >= 2u * (uint32_t)t - 1u) {   /* d outside (-t, t) */
                    at_px(x0 + i, y0 + j);
                    continue;
                }
                l = (int32_t)(v >> 8 & 255) - share(v, (int32_t)sp);   /* dark, on the corners' plane */
                g[i] = (v & 0xff00ffu) | (uint32_t)(l < 0 ? 0 : l) << 8;
                k[i] = 2;
            }
        }
        WHY(x0, y0, x1, y1, w <= 4 && h <= 4 ? WHY_SMALL : WHY_DARK_FLAT);
        return;
    }
    if (w <= 2 && h <= 2) {            /* a pixel or so between the corners: each asked, no tile cut */
        for (j = y0; j <= y1; j++)
            for (i = x0; i <= x1; i++)
                at_px(i, j);
        return;
    }
    {
        int xm = (x0 + x1) / 2, ym = (y0 + y1) / 2;
        if (w > 1 && h > 1) {
            at_px(xm, y0), at_px(xm, y1), at_px(x0, ym), at_px(x1, ym), at_px(xm, ym);
            sh_tile(x0, y0, xm, ym);
            sh_tile(xm, y0, x1, ym);
            sh_tile(x0, ym, xm, y1);
            sh_tile(xm, ym, x1, y1);
        } else if (w > 1) {
            at_px(xm, y0), at_px(xm, y1);
            sh_tile(x0, y0, xm, y1);
            sh_tile(xm, y0, x1, y1);
        } else {
            at_px(x0, ym), at_px(x1, ym);
            sh_tile(x0, y0, x1, ym);
            sh_tile(x0, ym, x1, y1);
        }
    }
}

static void tiles(int (*fn)(int x, int y));

#if RD_LIST
/* The pass kept in the frame's list, as what it asks of a pixel (list.h). */
static void list_sun(void)
{
    static struct fr_sun suns[FR_LIST_SUNS];
    struct fr_sun s;
    uint32_t seg = fr_list_seg();

    if (place->city || fr_list.nsun == FR_LIST_SUNS) {
        fr_list.lacks |= FR_LACKS_SHADOW;
        return;
    }
    for (int k = 0; k < 3; k++)
        s.p[0][k] = P.r0[k], s.p[1][k] = P.rx[k], s.p[2][k] = P.ry[k];
    s.p[0][3] = (int32_t)seg, s.p[1][3] = P.eu, s.p[2][3] = P.ev, s.p[3][0] = P.vy, s.p[3][1] = P.up;
    for (int k = 0; k < LEVELS; k++) {
        const struct level *l = lv + k;
        const int32_t of[3][4] = { { l->u0, l->v0, l->csh, l->ni }, { P.bu[k], P.by[k], P.lb[k], (int32_t)P.lw[k] },
                                   { P.jlo[k], (int32_t)P.jw[k], 0, 0 } };
        __builtin_memcpy(s.p[4 + 3 * k], of, sizeof of);
        __builtin_memcpy(s.grid[k], &l->S, sizeof s.grid[k]);   /* S, B, T */
        s.made[k] = made[k];
    }
    suns[fr_list.nsun++] = s;
    fr_list.sun = suns;
}
#endif

static void pass(const struct view *v)
{
    int k;

    for (k = 0; k < LEVELS; k++) {
        const struct level *l = lv + k;
        int32_t b = 2 << l->csh, lo, hi, jhi;
        P.bu[k] = (int32_t)((i64)b * hl >> 14);
        P.by[k] = (int32_t)((i64)b * sun[1] >> 14) / UNIT;
        /* where the level may be read: past its margin, and room for the
           step off a face (face_out) inside it; none of a level not made.
           Each test below is one subtraction: pu - bu - lo wraps as
           pu - (bu + lo) does. */
        lo = l->u0 + MARGIN;
        hi = l->u0 + ((l->ni - 4) << l->csh);
        if (!l->ok)
            lo = hi = 0;
        P.jlo[k] = l->v0 + (4 << l->csh);
        jhi = l->v0 + ((NJ - 4) << l->csh);
        P.lb[k] = P.bu[k] + lo;
        P.lw[k] = (uint32_t)(hi - lo);
        P.jw[k] = (uint32_t)(jhi - P.jlo[k]);
    }
    rays_in(v, P.r0, P.rx, P.ry);
    __builtin_memset(blk_made, 0, sizeof blk_made);
    for (int x = 0; x < FR_W; x++)
        for (k = 0; k < 3; k++)
            ray_x[x][k] = P.rx[k] * x;
    for (int y = 0; y < FR_H; y++)
        for (k = 0; k < 3; k++)
            ray_y[y][k] = P.r0[k] + P.ry[k] * y;
    P.eu = along(v->x, v->z);
    P.ev = across(v->x, v->z);
    P.up = place->shade * 3 / 4;
    P.vy = v->y;
#if RD_LIST
    if (fr_listing) {
        if (!sh_off)
            list_sun();
        return;
    }
#endif
    tiles(ask);
}

/* One horizontal axis of a tower's footprint, expressed along the eye's
   rays. At a fixed depth its coordinate is linear in the screen column and row. */
void sh_axis(struct sh_axis *a, const struct vw_rays *r, i64 x, i64 z,
             int32_t nx, int32_t nz, i64 low, i64 high)
{
    a->eye = (x * nx + z * nz) >> 14;
    a->low = low;
    a->high = high;
    a->start = (r->o[0] * nx + r->o[2] * nz) >> 14;
    a->right = r->x[0] * nx + r->x[2] * nz;
    a->down = r->y[0] * nx + r->y[2] * nz;
}

/* Bound the original pixel test over a tile, including its rounded ray
   distance. Each axis grows linearly across the screen for fixed depth. */
static int band_axis(const struct sh_axis *a, int x, int y, int w, int h, i64 near, i64 far)
{
    i64 o = a->start + ((a->right * x + a->down * y) >> 14);
    i64 dx = a->right * w >> 14, dy = a->down * h >> 14;
    i64 lo = o + (dx < 0 ? dx : 0) + (dy < 0 ? dy : 0) - 5;
    i64 hi = o + (dx > 0 ? dx : 0) + (dy > 0 ? dy : 0) + 5;
    lo = a->eye + (lo * (lo < 0 ? far : near) >> (8 + VW_FINE)) - 4;
    hi = a->eye + (hi * (hi > 0 ? far : near) >> (8 + VW_FINE)) + 4;
    return hi < a->low || lo > a->high ? -1 : lo > a->low && hi < a->high;
}

/* The original callbacks sampled tiles sixteen pixels across, including
   their shared edges. The largest possible Q8 ray distance is at inverse depth 1. */
#define BAND_DISTANCE ((uint32_t)((FR_ZK << 8) / (2 * VW_F * 64)))
#define BT 16
#define BC ((FR_W + BT - 1) / BT)
#define BR ((FR_H + BT - 1) / BT)
static uint8_t whole[(FR_MAX_H + BT - 1) / BT][(FR_MAX_W + BT - 1) / BT], empty[(FR_MAX_H + BT - 1) / BT][(FR_MAX_W + BT - 1) / BT];   /* wholly shaded, and nothing left for the ordinary pass */
static int band_grid, special;          /* the grid can skip empty tiles unless water or a painted card remains */
typedef int32_t depths __attribute__((vector_size(16)));
static void tile_depth(int x, int y, int x1, int y1, uint32_t *lo, uint32_t *hi)
{
    /* Eight conservative bounds at once. A bucket spans 256 adjacent
       inverse depths; the last bucket includes everything nearer. */
    typedef int16_t buckets __attribute__((vector_size(16)));
    const buckets cap = { 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767 };
    buckets min = cap, max = { 0 };
    int32_t zmax = 0, zmin = 2147483647;
    int i, j;
    for (j = y; j <= y1; ++j) {
        const int32_t *z = fr_z + j * FR_W + x;
        for (i = 0; i + 7 <= x1 - x; i += 8) {
            depths a, b;
            __builtin_memcpy(&a, z + i, sizeof a);
            __builtin_memcpy(&b, z + i + 4, sizeof b);
            depths ga, gb;
            __builtin_memcpy(&ga, fr_g + j * FR_W + x + i, sizeof ga);
            __builtin_memcpy(&gb, fr_g + j * FR_W + x + i + 4, sizeof gb);
            a &= (ga >> 24) != 0;
            b &= (gb >> 24) != 0;
            buckets q = (buckets)_mm_packs_epi32((__m128i)((a + 255) >> 8), (__m128i)((b + 255) >> 8));
            max = (buckets)_mm_max_epi16((__m128i)max, (__m128i)q);
            q |= (q == 0) & cap;
            min = (buckets)_mm_min_epi16((__m128i)min, (__m128i)q);
        }
        if (i <= x1 - x) {
            int32_t t = (fr_g[j * FR_W + x + i] >> 24) ? z[i] : 0;
            zmax = t > zmax ? t : zmax;
            zmin = t && t < zmin ? t : zmin;
        }
    }
    for (i = 0; i < 8; ++i) {
        int32_t hi = max[i] == 32767 ? 2147483647 : (int32_t)max[i] * 256;
        int32_t low = ((int32_t)min[i] - 1) * 256 + 1;
        zmax = hi > zmax ? hi : zmax;
        zmin = low < zmin ? low : zmin;
    }
    *lo = zmax ? BAND_DISTANCE / zmax : 0;
    *hi = zmax ? BAND_DISTANCE / zmin : 0;
}

static int band_tile(const struct sh_axis *a, int n, int x, int y, int x1, int y1,
                     uint32_t lo, uint32_t hi)
{
    int k, side[4] = {0};
    if (!hi)
        return -1;
    for (k = 0; k < n; k++) {
        side[k] = band_axis(a + k, x, y, x1 - x, y1 - y, lo, hi);
        if (k < 2 && side[k] < 0)
            return -1;
    }
    if (n == 4 && side[2] > 0 && side[3] > 0)
        return -1;
    return side[0] && side[1] && (n == 2 || side[2] < 0 || side[3] < 0);
}

/* A run wholly inside the band. Under the soft finish subtract each pixel's
   share from its level and from the share itself, saturating each byte at zero.
   The hard finish still rounds to the steps of each ramp in sh_dark. */
typedef uint32_t words __attribute__((vector_size(16)));
static void band_row(uint32_t *g, int n)
{
    int i = 0;
    words exceptions = { 0 };
    if (!place->look.flat) {
        for (; i + 4 <= n; i += 4) {
            words v;
            __builtin_memcpy(&v, g + i, sizeof v);
            words sp = v & 0xff000000u;
            exceptions |= ((sp & 0xfe000000u) == 0xfe000000u);
            words take = (sp | (sp >> 16)) & ((sp & 0xfe000000u) != 0xfe000000u);
            v = (words)_mm_subs_epu8((__m128i)v, (__m128i)take);
            __builtin_memcpy(g + i, &v, sizeof v);
        }
    }
    special |= (exceptions[0] | exceptions[1] | exceptions[2] | exceptions[3]) != 0;
    for (; i < n; i++) {
        special |= g[i] >> 24 >= 254;
        sh_dark(g + i);
    }
}

/* Reject a block of 64 with its rays alone where possible, then use the
   nearest and farthest receivers. Only tiles crossing a shadow edge need
   the callback and its original subdivision. */
void sh_area(int (*fn)(int x, int y), const struct sh_axis *axes, int n)
{
    int x, y, j;
    if (!sh_on || sh_off)
        return;
#if RD_LIST
    if (fr_listing) {
        fr_list.lacks |= FR_LACKS_SHADOW;
        return;
    }
#endif
    asker = fn;
    share_was = -1;
    __builtin_memset(sh_known, 0, sizeof sh_known);
    if (band_tile(axes, n, 0, 0, FR_W - 1, FR_H - 1, 0, BAND_DISTANCE) < 0)
        return;
    band_grid = 1;
    special = 0;
    enum { large = 64 };
    for (int by = 0; by < FR_H; by += large) {
        int bottom = by + large < FR_H ? by + large : FR_H - 1;
        for (int bx = 0; bx < FR_W; bx += large) {
            int right = bx + large < FR_W ? bx + large : FR_W - 1;
            uint32_t lo = 0, hi = BAND_DISTANCE;
            int block = band_tile(axes, n, bx, by, right, bottom, lo, hi);
            if (!block) {
                tile_depth(bx, by, right, bottom, &lo, &hi);
                block = band_tile(axes, n, bx, by, right, bottom, lo, hi);
            }
            for (y = by; y < bottom; y += BT)
                for (x = bx; x < right; x += BT) {
                    int x1 = x + BT < FR_W ? x + BT : FR_W - 1;
                    int y1 = y + BT < FR_H ? y + BT : FR_H - 1;
                    int vacant = !hi;
                    int side = block ? block : band_tile(axes, n, x, y, x1, y1, lo, hi);
                    if (!side) {
                        uint32_t near, far;
                        tile_depth(x, y, x1, y1, &near, &far);
                        vacant = !far;
                        side = band_tile(axes, n, x, y, x1, y1, near, far);
                    }
                    whole[y / BT][x / BT] = side > 0;
                    empty[y / BT][x / BT] = vacant || side > 0;
                    if (!side) {
                        at_px(x, y);
                        at_px(x1, y);
                        at_px(x, y1);
                        at_px(x1, y1);
                        sh_tile(x, y, x1, y1);
                    }
                }
        }
    }
    for (y = 0; y < FR_H; y += BT) {
        for (x = 0; x < FR_W; x += BT) {
            if (!whole[y / BT][x / BT])
                continue;
            int end = x + BT;
            while (end < FR_W && whole[y / BT][end / BT])
                end += BT;
            for (j = y; j < FR_H && j <= y + BT; j++)
                band_row(fr_g + j * FR_W + x, end - x + (end < FR_W));
            x = end - BT;
        }
    }
}

static void tiles(int (*fn)(int x, int y))
{
    int x, y, t;

    asker = fn;
    share_was = -1;
#ifdef RD_EDGES
    __builtin_memset(sh_why, 0, sizeof sh_why);
#endif
    __builtin_memset(sh_known, 0, sizeof sh_known);
    t = place->city || fn != ask ? T / 2 : T;   /* a city's tiles as they were, its budget the tightest,
                                                   and a part's own */
    for (y = 0; y < FR_H; y += t)
        for (x = 0; x < FR_W; x += t)
            at_px(x, y);
    for (x = 0; x < FR_W; x += t)
        at_px(x, FR_H - 1);
    for (y = 0; y < FR_H; y += t)
        at_px(FR_W - 1, y);
    at_px(FR_W - 1, FR_H - 1);
    if (band_grid && !special && t == 2 * BT) {
        for (y = 0; y < FR_H; y += t)
            for (x = 0; x < FR_W; x += t) {
                int a = x / BT, b = y / BT, c = b + 1 < BR ? b + 1 : b;
                if (empty[b][a] && empty[b][a + 1] && empty[c][a] && empty[c][a + 1])
                    continue;
                sh_tile(x, y, x + t < FR_W ? x + t : FR_W - 1, y + t < FR_H ? y + t : FR_H - 1);
            }
        band_grid = 0;
        return;
    }
    band_grid = 0;
    for (y = 0; y < FR_H; y += t)
        for (x = 0; x < FR_W; x += t)
            sh_tile(x, y, x + t < FR_W ? x + t : FR_W - 1, y + t < FR_H ? y + t : FR_H - 1);
}
#undef T
#endif

/* The shadows parts lay themselves (sh_decal), kept until the pass. */
#define DECALS 4096                    /* a garden's trees, every blade of their crowns its own */
static int32_t decal[DECALS][DR_MAXN][3];
static uint8_t ndecal_c[DECALS];
static int ndecal;

void sh_decal(const int32_t (*w)[3], int n)
{
    int k;

    if (!sh_on || sh_off || ndecal == DECALS || n < 3)
        return;
    n = n > DR_MAXN ? DR_MAXN : n;
    for (k = 0; k < n; k++) {
        decal[ndecal][k][0] = w[k][0];
        decal[ndecal][k][1] = w[k][1];
        decal[ndecal][k][2] = w[k][2];
    }
    ndecal_c[ndecal++] = (uint8_t)n;
}

void sh_decal_now(const struct view *v, const int32_t (*w)[3], int n)
{
    const struct dr_img *img = dr_img;
    struct dv d[DR_MAXN];
    int k;

    if (!sh_on || sh_off || n < 3)
        return;
    n = n > DR_MAXN ? DR_MAXN : n;
    for (k = 0; k < n; k++) {
        d[k].c = vw_cam(v, w[k][0], w[k][1], w[k][2]);
        d[k].l = d[k].f = 0;
    }
    dr_img = 0;                        /* the caller's image is not the shadow's */
    dr_decal = 5;                      /* a person's: on what is at its depth, within a 32nd */
    dr_poly(d, n, 0, DR_FLAT);
    dr_decal = 0;
    dr_img = img;
}

static void decals(const struct view *v)
{
    const struct dr_img *img = dr_img;
    struct dv d[DR_MAXN];
    int i, k;

    dr_img = 0;
    dr_decal = 4;                      /* a part's, laid on a floor: on what lies on it as well, rust and
                                          plates a few centimetres up, within a 16th (a paving's) */
    for (i = 0; i < ndecal; i++) {
        for (k = 0; k < ndecal_c[i]; k++) {
            d[k].c = vw_cam(v, decal[i][k][0], decal[i][k][1], decal[i][k][2]);
            d[k].l = d[k].f = 0;
        }
        dr_poly(d, ndecal_c[i], 0, DR_FLAT);
    }
    dr_decal = 0;
    dr_img = img;
    ndecal = 0;
}

/* After everything is drawn and before the sky: the levels followed
   round the player, made for this world first if they are not, and the
   pass; then nothing drawn takes a share any more (the sky writes those
   bits). */
void sh_light(const struct view *v)
{
    if (!sh_on) {
        ndecal = 0;
        return;
    }
#define CASTER(part, n, call)
#define LATE(part, call) call;
#include RD_CASTERS
#undef CASTER
#undef LATE
    sh_on = 0;
    decals(v);
    RD_SPAN("shadow: the parts' own");
    if (place->city) {                 /* a city's, made with it (RD_SHADOWS_AHEAD), followed a share a frame */
        sh_track(at_x, at_z);
        RD_SPAN("shadow: sh_track");
    }
#if !RD_BANDS
    pass(v);
    RD_SPAN("shadow: the pass");
#endif
}
