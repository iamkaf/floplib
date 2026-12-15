/* tex.c: the materials and their tiles (tex.h). One generator, from
   the art-texture study: hashed value noise, cells (stones, clods, gravel),
   blocks (masonry, tiles), wear and seams; a material is a row of
   numbers that says how much of each. */

#include "game.h"
#include "tex.h"
#include "place.h"

uint8_t tx_tile[TX_TILES][TX_BYTES];

const int8_t tx_of[FR_RAMPS] = {
    [RP_SKY] = -1,
    [RP_GRASS] = TX_GRASS, [RP_ROCK] = TX_ROCK, [RP_PATH] = TX_PATH,
    [RP_WALL] = TX_WALL, [RP_WALL2] = TX_WALL, [RP_ROOF] = TX_ROOF,
    [RP_STONE] = TX_STONE, [RP_RUIN] = TX_STONE,
    [RP_LIGHT] = -1, [RP_STAR] = -1, [RP_BODY] = -1, [RP_RING] = -1,
};
/* A game's own ramps, past RP_RING, take the grass's on the soft finish
   (0), and none on the hard one. */
_Static_assert(RP_RING < FR_RAMPS, "every ramp has its entry");

/* A city's finish: walls are flat tones; only the ground is laid. */
const int8_t tx_flat[FR_RAMPS] = {
    [RP_SKY] = -1, [RP_GRASS] = TX_FLAGS, [RP_ROCK] = -1, [RP_PATH] = TX_SLABS,
    [RP_WALL] = -1, [RP_WALL2] = -1, [RP_ROOF] = -1, [RP_STONE] = -1, [RP_RUIN] = -1,
    [RP_LIGHT] = -1, [RP_STAR] = -1, [RP_BODY] = -1, [RP_RING] = -1,
    [RP_RING + 1 ... FR_RAMPS - 1] = -1,
};

const struct tex tx_mat[TX_TILES] = {
    /*          sh contrast */
    [TX_GRASS] = { 5, 150 },
    [TX_ROCK]  = { 4, 140 },
    [TX_PATH]  = { 5, 110 },
    [TX_WALL]  = { 5, 200 },
    [TX_ROOF]  = { 5, 200 },
    [TX_STONE] = { 5, 150 },
    [TX_FLAGS] = { 3, 255 },          /* slabs 8 x 4 m, joints a quarter of a metre: a court of great stones */
    [TX_SLABS] = { 5, 255 },
};

#define CELLS  1                       /* pattern: stones round a hashed point each */
#define BLOCKS 2                       /* pattern: a grid of blocks */
#define OFFSET 1                       /* blocks: every other row moves half a block */
#define BEVEL  2                       /* blocks: light top edge, dark bottom */

static const struct gen {
    uint8_t pat;                       /* 0 noise only, CELLS, BLOCKS */
    uint8_t cu, cv;                    /* log2 of a cell's width and height, texels */
    uint8_t seam;                      /* seams narrower than this go darker */
    uint8_t tone;                      /* how much each cell's tone varies */
    uint8_t noise;                     /* log2 of the largest octave (high nibble), octaves (low) */
    uint8_t namp;                      /* noise strength */
    uint8_t wear;                      /* where a second noise passes this, the surface darkens */
    uint8_t flags;
} gens[TX_TILES] = {
    /*            pat     cu cv seam tone noise namp wear flags */
    [TX_GRASS] = { CELLS,  2, 2, 0,   70,  0x32, 50,  0,   0 },
    [TX_ROCK]  = { CELLS,  4, 4, 1,   70,  0x53, 60,  0,   0 },
    [TX_PATH]  = { CELLS,  2, 2, 1,   110, 0x43, 50,  0,   0 },
    [TX_WALL]  = { BLOCKS, 5, 4, 2,   40,  0x42, 24,  180, OFFSET | BEVEL },
    [TX_ROOF]  = { BLOCKS, 3, 3, 1,   50,  0x32, 30,  0,   OFFSET | BEVEL },
    [TX_STONE] = { CELLS,  4, 4, 1,   50,  0x43, 40,  0,   0 },
    [TX_GRAIN] = { 0,      0, 0, 0,   0,   0x12, 128, 0,   0 },
    [TX_FLAGS] = { BLOCKS, 6, 5, 1,   60,  0x00, 0,   0,   OFFSET },
    [TX_SLABS] = { BLOCKS, 6, 4, 4,   60,  0x00, 0,   0,   OFFSET },   /* joints of four texels each side, 25 cm, as the flags': wider than the
                                                                           10 cm a walk covers in a tick twice over, so one is on a pixel two or
                                                                           three frames and not one (chosen by eye; draw.c draws it soft) */
};

#define MASK (TX_SIZE - 1)

static uint32_t hash(int x, int y, uint32_t k)
{
    return fx_hash((uint32_t)x + k * 0x9e3779b9u, (uint32_t)y);
}

/* Smooth value noise on a lattice of 2^s texels that wraps with the tile:
   0 .. 255. */
static int noise(int u, int v, int s, uint32_t k)
{
    int m = MASK >> s, x = u >> s, y = v >> s, fx, fy, a, b, c, d;

    fx = (u & ((1 << s) - 1)) << (8 - s);
    fy = (v & ((1 << s) - 1)) << (8 - s);
    fx = fx * fx * (768 - 2 * fx) >> 16;
    fy = fy * fy * (768 - 2 * fy) >> 16;
    a = (int)(hash(x & m, y & m, k) & 255);
    b = (int)(hash((x + 1) & m, y & m, k) & 255);
    c = (int)(hash(x & m, (y + 1) & m, k) & 255);
    d = (int)(hash((x + 1) & m, (y + 1) & m, k) & 255);
    a += (b - a) * fx >> 8;
    c += (d - c) * fx >> 8;
    return a + ((c - a) * fy >> 8);
}

/* Octaves of it, each half the size and half the weight: about -128 .. 127. */
static int fbm(int u, int v, int spec, uint32_t k)
{
    int s = spec >> 4, n = spec & 15, sum = 0, tot = 0, amp = 256;

    for (; n > 0 && s >= 0; n--, s--, amp >>= 1) {
        sum += (noise(u, v, s, k + (uint32_t)s) - 128) * amp;
        tot += amp;
    }
    return tot ? sum / tot : 0;
}

/* One texel of material m. */
static int gen(int m, int u, int v)
{
    const struct gen *p = gens + m;
    int t = 128, e = 99, id = 0, lv = 0, cw = 1 << p->cu, ch = 1 << p->cv;

    if (p->pat == CELLS) {
        /* The nearest and next-nearest of a hashed point per cell: the
           gap between them is the seam, the nearest's hash its tone. */
        int cx = u >> p->cu, cy = v >> p->cu, dx, dy, f1 = 1 << 30, f2 = 1 << 30;
        for (dy = -1; dy <= 1; dy++)
            for (dx = -1; dx <= 1; dx++) {
                int gx = cx + dx, gy = cy + dy;
                uint32_t h = hash(gx & (MASK >> p->cu), gy & (MASK >> p->cu), (uint32_t)m);
                int px = gx * cw + (int)(h & (uint32_t)(cw - 1)) - u;
                int py = gy * cw + (int)(h >> 8 & (uint32_t)(cw - 1)) - v;
                int d = px * px + py * py;
                if (d < f1) {
                    f2 = f1;
                    f1 = d;
                    id = (int)(h >> 16);
                } else if (d < f2)
                    f2 = d;
            }
        e = (f2 - f1) >> p->cu;
    } else if (p->pat == BLOCKS) {
        int row = v >> p->cv, uu = u + ((p->flags & OFFSET) && (row & 1) ? cw / 2 : 0), lu = uu & (cw - 1);
        lv = v & (ch - 1);
        e = lu < cw - 1 - lu ? lu : cw - 1 - lu;
        e = lv < e ? lv : e;
        e = ch - 1 - lv < e ? ch - 1 - lv : e;
        id = (int)hash((uu >> p->cu) & (MASK >> p->cu), row & (MASK >> p->cv), (uint32_t)m);
        if (p->flags & BEVEL)
            t += lv == ch - 2 ? 40 : lv == 1 ? -40 : 0;
    }
    t += ((id & 255) - 128) * p->tone >> 8;
    t += fbm(u, v, p->noise, (uint32_t)m * 7) * p->namp >> 7;
    if (p->wear) {
        int w = noise(u, v, 5, (uint32_t)m + 50) - p->wear;
        if (w > 0)
            t -= t * (w * 4 > 80 ? 80 : w * 4) >> 8;
    }
    if (e < p->seam)
        t = t * 9 / 16;                /* a seam: darker, not black */
    return t < 0 ? 0 : t > 255 ? 255 : t;
}

#if RD_LIST
uint32_t tx_made;
#endif

void tex_make(void)
{
    int m, l, u, v;

#if RD_LIST
    tx_made++;
#endif

    for (m = 0; m < TX_TILES; m++) {
        uint8_t *t = tx_tile[m];
        int32_t sum = 0;

        for (v = 0; v < TX_SIZE; v++)
            for (u = 0; u < TX_SIZE; u++)
                sum += t[v * TX_SIZE + u] = (uint8_t)gen(m, u, v);
        /* Centred on 128, so that a texture fading out keeps the
           surface's brightness. */
        sum = sum / (TX_SIZE * TX_SIZE) - 128;
        for (u = 0; u < TX_SIZE * TX_SIZE; u++) {
            int x = t[u] - sum;
            t[u] = (uint8_t)(x < 0 ? 0 : x > 255 ? 255 : x);
        }
        /* Each smaller copy the mean of the four texels above it. */
        for (l = 1; l < TX_MIPS; l++) {
            const uint8_t *a = t + TX_MIP(l - 1);
            uint8_t *b = t + TX_MIP(l);
            int n = TX_SIZE >> l;
            for (v = 0; v < n; v++)
                for (u = 0; u < n; u++) {
                    const uint8_t *q = a + 2 * v * 2 * n + 2 * u;
                    b[v * n + u] = (uint8_t)((q[0] + q[1] + q[2 * n] + q[2 * n + 1] + 2) >> 2);
                }
        }
    }
}
