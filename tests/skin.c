/* skin.c: a mesh on a skin (render/model.c, MD_POSED), held to glTF's
   skinning: the test aerial, a mast of six boxes bent by two bones and
   played by its clip, sway (tests/models/skinned.glb).

   - At rest it is drawn as md_draw draws it; at half its level
     (md_level) darker, never brighter, and at 256 again as it was.
   - At each of nine times of the clip, every vertex is where the sum in
     doubles puts it: each of its joints' world matrix (flm_world of the
     clip's pose) after the joint's inverse bind matrix, moved by its
     weights; to two Q12 units (half a millimetre). Its normal is within
     a degree and a half of the same sum's.
   - Bent, the tip is moved, and the foot is not.
   - Mirrored, the picture covers what it covers unmirrored (the mast is
     the same both sides, so a face culled the wrong way would show).
   - Bent, mirrored or not, each face's normal, from its corners where
     they are, is outward: on the side of its corners' normals.
   - Hidden by its node, nothing is drawn; cast, every triangle goes to
     the mask, and with md_cast_sun fewer.
   - It prints a hash of the pictures, which the same test built by gcc
     and by clang must print alike.

     cc -O2 -DMD_POSED=1 -I tests -I . -o skin tests/skin.c render/draw.c render/frame.c \
        render/view.c render/tex.c base/fix.c model/flm.c model/clip.c -lm
     skin ATLAS.flm SKINNED.flm        (tests/skin)

   It prints what fails, and "skin: all held" with the hash. */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "render/draw.h"
#include "render/frame.h"
#include "picture.h"
#include "render/place.h"
#include "model/clip.h"
#include "../render/model.c"

struct rd_place pl;
const struct rd_place *place = &pl;
int sh_on;
void sh_dir(int32_t d[3]) { d[0] = 0, d[1] = 16384, d[2] = 0; }
void sh_dark(uint32_t *g) { (void)g; }
static int cast_n;
void cs_fill(int32_t (*w)[3], int n) { (void)w, (void)n, cast_n++; }

static uint8_t blob[1 << 18];
static uint32_t px[FR_W * FR_H], first[FR_W * FR_H];
static int fails;

static void fail(const char *what)
{
    fails++;
    printf("FAIL %s\n", what);
}

static uint32_t take(const char *path, uint8_t *to, uint32_t room)
{
    FILE *f = fopen(path, "rb");
    size_t n;

    if (!f) { perror(path); exit(1); }
    n = fread(to, 1, room, f);
    fclose(f);
    return (uint32_t)n;
}

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24); }

/* the blob: the atlas, then "aerial" */
static uint32_t make(char **paths)
{
    static uint8_t file[2][1 << 16];
    static const char *const names[2] = { "atlas", "aerial" };
    uint32_t size[2], n = 4, k;

    for (k = 0; k < 2; k++)
        size[k] = take(paths[k], file[k], sizeof file[k]);
    put32(blob, 2);
    for (k = 0; k < 2; k++) {
        put32(blob + n, size[k]);
        n += 4;
        memcpy(blob + n, names[k], strlen(names[k]) + 1);
        n += (uint32_t)strlen(names[k]) + 1;
    }
    for (k = 0; k < 2; k++)
        memcpy(blob + n, file[k], size[k]), n += size[k];
    return n;
}

/* turned by yaw about the vertical, as a basis (Q14) */
static void yawed(uint32_t yaw, int32_t b[3][3])
{
    int32_t s = fx_sin(yaw), c = fx_cos(yaw);

    b[0][0] = c, b[1][0] = 0, b[2][0] = -s;
    b[0][1] = 0, b[1][1] = 16384, b[2][1] = 0;
    b[0][2] = s, b[1][2] = 0, b[2][2] = c;
}

static int32_t world[256][12];
static struct flm_trs pose[256], from[256];

/* the aerial posed at world, 4 m ahead of an eye a metre up, turned by yaw; the triangles drawn */
static int draw(uint32_t yaw, int mirror, const uint8_t *hide)
{
    struct view vw;
    int32_t b[3][3];
    int n;

    yawed(yaw, b);
    vw_set(&vw, 0, FX_M / 2, 0, 0, 0);
    fr_clear();
    dr_begin();
    n = md_draw_posed(0, &vw, 0, 0, 4 * FX_M, (const int32_t (*)[3])b, 16, mirror, (const int32_t (*)[12])world, hide);
    fr_finish(px);
    remember(px);
    return n;
}

static int covered(const uint32_t *keep)
{
    int i, n = 0;

    for (i = 0; i < FR_W * FR_H; i++)
        if (fr_z[i])
            n++;
    if (keep)
        memcpy((void *)keep, px, sizeof px);
    return n;
}

/* vertex i of the aerial (its mesh's i) posed at world, by doubles, in the renderer's frame (Q12 m, x turned round),
   and its normal (unit) */
static void reference(int mesh, uint32_t i, double out[3], double nout[3])
{
    const struct flm *m = &md[0].m;
    struct flm_vertex v;
    double p[3] = { 0, 0, 0 }, n[3] = { 0, 0, 0 }, len;
    int skin = FLM_NONE, k, r, c;

    for (k = 0; k < m->nodes; k++) {
        struct flm_node nd;
        flm_node(m, k, &nd);
        if (nd.mesh == mesh)
            skin = nd.skin;
    }
    flm_vertex(m, mesh, i, &v);
    for (k = 0; k < 4; k++) {
        int32_t ib[12];
        double j[12];
        int node;
        if (!v.w[k])
            continue;
        node = flm_joint(m, skin, v.j[k], ib);
        for (r = 0; r < 3; r++)        /* world after the inverse bind matrix, in doubles */
            for (c = 0; c < 4; c++)
                j[r * 4 + c] = (world[node][r * 4] * (double)ib[c] + world[node][r * 4 + 1] * (double)ib[4 + c]
                                + world[node][r * 4 + 2] * (double)ib[8 + c]) / 65536.0 + (c == 3 ? world[node][r * 4 + 3] : 0);
        for (r = 0; r < 3; r++) {
            p[r] += v.w[k] / 255.0 * (j[r * 4] * v.p[0] + j[r * 4 + 1] * v.p[1] + j[r * 4 + 2] * v.p[2]) / 65536.0
                  + v.w[k] / 255.0 * j[r * 4 + 3];
            n[r] += v.w[k] / 255.0 * (j[r * 4] * v.n[0] + j[r * 4 + 1] * v.n[1] + j[r * 4 + 2] * v.n[2]);
        }
    }
    len = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    out[0] = -p[0] / 16, out[1] = p[1] / 16, out[2] = p[2] / 16;
    nout[0] = -n[0] / len, nout[1] = n[1] / len, nout[2] = n[2] / len;
}

int main(int argc, char **argv)
{
    static uint8_t hide[256];
    const struct md_model *o;
    struct flc clip;
    int sway, k, i, worst = 0, skinned = 0;
    double worst_n = 1;

    if (argc != 3) {
        fprintf(stderr, "usage: skin ATLAS.flm SKINNED.flm\n");
        return 2;
    }
    for (k = 0; k < FR_RAMPS; k++)
        pl.look.ramp[k].n = 1;
    pl.sun_up = 0x2000, pl.shade = 128, pl.far = 4000 * FX_M;
    fr_look(&pl.look);
    if (md_load(blob, make(argv + 1)) || md_n != 1) {
        fail("the blob did not load as one model");
        return 1;
    }
    o = md;
    for (i = 0; i < o->nv; i++)
        skinned += vnode[o->v0 + i] == SKINNED;
    if (!skinned || skinned != o->nv || o->nj != 2)
        fail("the aerial's vertices are not all on its skin of two joints");
    if ((sway = flc_find(&o->m, "sway")) == FLM_NONE)
        fail("no clip sway");

    /* at rest: as md_draw draws it */
    {
        struct view vw;
        int32_t b[3][3];
        int same = 0, cov = 0;
        yawed(0x4000, b);
        vw_set(&vw, 0, FX_M / 2, 0, 0, 0);
        fr_clear(), dr_begin();
        if (md_draw(0, &vw, 0, 0, 4 * FX_M, (const int32_t (*)[3])b, 16, 0) <= 0)
            fail("at rest, md_draw drew nothing");
        fr_finish(px);
        remember(px);
        memcpy(first, px, sizeof px);
        flm_rest(&o->m, pose);
        flm_world(&o->m, pose, world);
        if (draw(0x4000, 0, 0) <= 0)
            fail("posed at rest, it drew nothing");
        for (k = 0; k < FR_W * FR_H; k++)
            if (fr_z[k])
                cov++, same += px[k] == first[k];
        if (cov < 200 || same * 100 < cov * 99)
            fail("posed at rest, it is not the picture drawn at rest");
    }

    /* where it stands (md_level): half the light, darker and never brighter; back to 256, as it was */
    {
        int cov = 0, darker = 0, brighter = 0;
        md_level = 128;
        draw(0x4000, 0, 0);
        for (k = 0; k < FR_W * FR_H; k++)
            if (fr_z[k]) {
                int dk = 0, bk = 0;
                for (int c = 0; c < 24; c += 8)
                    dk |= (px[k] >> c & 255) < (first[k] >> c & 255), bk |= (px[k] >> c & 255) > (first[k] >> c & 255);
                cov++, darker += dk, brighter += bk;
            }
        md_level = 256;
        if (!cov || darker * 2 < cov || brighter)
            fail("at half its level, not darker, or brighter somewhere");
        draw(0x4000, 0, 0);
        if (memcmp(px, first, sizeof px))
            fail("at its level again, not the picture it was");
    }

    /* through the clip: every vertex and normal where the doubles put them */
    flc_start(&clip, &o->m, sway);
    for (int step = 0; step < 9; step++) {
        int32_t b[3][3] = { { 16384, 0, 0 }, { 0, 16384, 0 }, { 0, 0, 16384 } };
        flc_pose(&clip, pose, from);
        flm_world(&o->m, pose, world);
        moves(&here, o, (const int32_t (*)[12])world);
        place_posed(&here, o, 0, 0, 0, (const int32_t (*)[3])b, 16, 0);
        for (i = 0; i < o->nv; i++) {
            double want[3], wn[3], got_n[3], len, dot;
            i64 t[3];
            reference(0, (uint32_t)i, want, wn);
            for (k = 0; k < 3; k++) {
                int d = (int)fabs(wp[i][k] - want[k]) + 1;
                worst = d > worst ? d : worst;
            }
            skin(&here, o->v0 + i, 1, t);
            len = sqrt((double)(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]));
            for (k = 0; k < 3; k++)
                got_n[k] = t[k] / len;
            dot = got_n[0] * wn[0] + got_n[1] * wn[1] + got_n[2] * wn[2];
            worst_n = dot < worst_n ? dot : worst_n;
        }
        flc_step(&clip, 65536 / 8);   /* an eighth of a second */
    }
    printf("through the clip: every vertex within %d Q12 units, every normal within %.2f degrees\n", worst,
           acos(worst_n > 1 ? 1 : worst_n) * 180 / 3.14159265358979);
    if (worst > 2)
        fail("through the clip, a vertex is not where glTF's skinning puts it");
    if (worst_n < cos(1.5 * 3.14159265358979 / 180))
        fail("through the clip, a normal is not where glTF's skinning turns it");

    /* bent: the tip moved, the foot not */
    {
        int32_t b[3][3] = { { 16384, 0, 0 }, { 0, 16384, 0 }, { 0, 0, 16384 } };
        static int32_t rest[MD_VERTS][3];
        int32_t top = 0, tip = 0, foot = 0;
        flm_rest(&o->m, pose);
        flm_world(&o->m, pose, world);
        moves(&here, o, (const int32_t (*)[12])world);
        place_posed(&here, o, 0, 0, 0, (const int32_t (*)[3])b, 16, 0);
        memcpy(rest, wp, sizeof wp);
        flc_start(&clip, &o->m, sway);
        flc_step(&clip, 65536 / 2);  /* the key at half a second, bent most */
        flc_pose(&clip, pose, from);
        flm_world(&o->m, pose, world);
        moves(&here, o, (const int32_t (*)[12])world);
        place_posed(&here, o, 0, 0, 0, (const int32_t (*)[3])b, 16, 0);
        for (i = 0; i < o->nv; i++)
            top = rest[i][1] > top ? rest[i][1] : top;
        for (i = 0; i < o->nv; i++) {
            int32_t d = abs(wp[i][2] - rest[i][2]) + abs(wp[i][1] - rest[i][1]);
            if (rest[i][1] == top)
                tip = d > tip ? d : tip;
            if (rest[i][1] < FX_M / 4)
                foot = d > foot ? d : foot;
        }
        printf("bent: the tip moved %d mm, the foot %d\n", tip * 1000 / FX_M, foot * 1000 / FX_M);
        if (tip < FX_M / 5 || foot > 2)
            fail("bent, the tip did not move, or the foot did");

        /* bent, each face's normal from its corners where they are, mirrored or not, outward: on the side of its
           corners' normals in doubles (a box's corners' normals lean out of each of its faces) */
        for (int mirror = 0; mirror < 2; mirror++) {
            int32_t yb[3][3];
            yawed(0x2000, yb);
            moves(&here, o, (const int32_t (*)[12])world);
            place_posed(&here, o, 0, 0, 0, (const int32_t (*)[3])yb, 16, mirror);
            for (i = 0; i < o->nt; i++) {
                const struct tri *q = mt + o->t0 + i;
                double sum[3] = { 0, 0, 0 }, p[3], nn[3], w[3];
                i64 n[3];
                for (k = 0; k < 3; k++) {
                    reference(0, q->v[k], p, nn);
                    if (mirror)
                        nn[0] = -nn[0];
                    for (int r = 0; r < 3; r++)
                        sum[r] += nn[r];
                }
                for (int r = 0; r < 3; r++)
                    w[r] = (sum[0] * yb[r][0] + sum[1] * yb[r][1] + sum[2] * yb[r][2]) / 16384;
                posed_normal(&here, q, (const int32_t (*)[3])yb, mirror, 14, n);
                if (n[0] * w[0] + n[1] * w[1] + n[2] * w[2] <= 0) {
                    fail(mirror ? "bent and mirrored, a face's normal turned in" : "bent, a face's normal turned in");
                    break;
                }
            }
        }
        for (k = 0; k < 8; k++)
            if (draw((uint32_t)k << 13, 0, 0) <= 0)
                fail("bent, it drew nothing from a side");
        /* mirrored: the mast is the same both sides, so it covers the same */
        for (k = 0; k < 8; k += 2) {
            int a, m;
            draw((uint32_t)k << 13, 0, 0), a = covered(first);
            draw((uint32_t)k << 13, 1, 0), m = covered(0);
            if (abs(a - m) * 50 > a)
                fail("bent and mirrored, it covers more than 2% otherwise");
        }
        /* hidden by its node: nothing */
        for (i = 0; i < o->m.nodes; i++)
            hide[i] = 1;
        if (draw(0, 0, hide))
            fail("hidden, it drew something");
        /* cast: every triangle, and to the sun fewer */
        {
            int every, lit;
            cast_n = 0;
            md_cast_posed(0, 0, 0, 4 * FX_M, (const int32_t (*)[3])b, 16, 0, (const int32_t (*)[12])world, 0);
            every = cast_n;
            md_cast_sun = 1, cast_n = 0;
            md_cast_posed(0, 0, 0, 4 * FX_M, (const int32_t (*)[3])b, 16, 0, (const int32_t (*)[12])world, 0);
            lit = cast_n, md_cast_sun = 0;
            if (every != o->nt || lit <= 0 || lit >= every)
                fail("bent and cast, not every triangle, or to the sun not fewer");
        }
    }

    if (fails)
        printf("skin: %d failed, hash %08x\n", fails, pictures);
    else
        printf("skin: all held, hash %08x\n", pictures);
    return fails != 0;
}
