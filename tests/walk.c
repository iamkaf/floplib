/* walk.c: a model walked by the reader (model/flm.h), every number it
   gives, as text, for tests/test.py to hold to tests/reference.py's
   reading of the .glb, and to the same walk built by another compiler.

     walk [-s SHARED.flm] MODEL.flm [TEXDIR]

   With -s, the model's shared textures are read from SHARED.flm, which
   glb -t made (flm_share). With TEXDIR, each texture's pixels go to TEXDIR/N.rgba, R G B A bytes,
   rows from the top. The walk is hosted, the reader is not: it includes
   model/flm.c as a game's core would compile it. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../model/flm.c"

static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
    const uint8_t *b = p;

    while (n--)
        h = (h ^ *b++) * 16777619u;
    return h;
}

static void mat(const char *pre, const int32_t m[12])
{
    int k;

    printf("%s", pre);
    for (k = 0; k < 12; k++)
        printf(" %d", m[k]);
    printf("\n");
}

static int load(const char *path, uint8_t *data, size_t cap, struct flm *m)
{
    FILE *f = fopen(path, "rb");
    size_t n;
    int r;

    if (!f) {
        fprintf(stderr, "walk: cannot read %s\n", path);
        exit(2);
    }
    n = fread(data, 1, cap, f);
    fclose(f);
    if (n > 6 && (data[4] == 3 || data[4] == 4)) {   /* versions 3 and 4: unpacked into version 2 first */
        uint32_t words, size = flm_unpacked(data, (uint32_t)n, &words);
        uint8_t *v2 = malloc(size + 1);
        uint32_t *work = malloc(sizeof *work * (words + 1));
        if (!size || flm_unpack(data, (uint32_t)n, v2, size, work, words)) {
            printf("unpack failed\n");
            exit(1);
        }
        free(work);
        data = v2, n = size;
    }
    if ((r = flm_open(m, data, (uint32_t)n)))
        printf("open %d\n", r);
    return r;
}

int main(int argc, char **argv)
{
    static uint8_t data[64 << 20], sdata[16 << 20];
    struct flm m, shared;
    int i, k, e, r;

    if (argc > 2 && !strcmp(argv[1], "-s")) {
        if (load(argv[2], sdata, sizeof sdata, &shared))
            return 1;
        argv += 2, argc -= 2;
    } else
        argv[0] = 0;
    if (argc < 2) {
        fprintf(stderr, "usage: walk [-s SHARED.flm] MODEL.flm [TEXDIR]\n");
        return 2;
    }
    if (load(argv[1], data, sizeof data, &m))
        return 1;
    if (!argv[0])
        for (i = 0; i < m.textures; i++) {
            struct flm_texture tx;
            flm_texture(&m, i, &tx);
            if (tx.shared) {
                printf("texture %d is shared: walk -s SHARED.flm\n", i);
                return 1;
            }
        }
    if (argv[0] && (r = flm_share(&m, &shared))) {
        printf("share %d\n", r);
        return 1;
    }
    printf("model nodes %d meshes %d parts %d materials %d textures %d animations %d channels %d skins %d\n",
           m.nodes, m.meshes, m.parts, m.materials, m.textures, m.animations, m.channels, m.skins);
    for (i = 0; i < m.nodes; i++) {
        struct flm_node nd;
        flm_node(&m, i, &nd);
        printf("node %d \"%s\" parent %d mesh %d skin %d collider %d motion %d t %d %d %d r %d %d %d %d s %d %d %d\n", i,
               nd.name, nd.parent, nd.mesh, nd.skin, nd.collider, nd.motion, nd.rest.t[0], nd.rest.t[1], nd.rest.t[2], nd.rest.r[0], nd.rest.r[1], nd.rest.r[2],
               nd.rest.r[3], nd.rest.s[0], nd.rest.s[1], nd.rest.s[2]);
        if (flm_find(&m, nd.name) > i)
            printf("find %d wrong\n", i);
    }
    for (i = 0; i < m.meshes; i++) {
        struct flm_mesh me;
        flm_mesh(&m, i, &me);
        printf("mesh %d \"%s\" parts %d vertices %u has %d\n", i, me.name, me.parts, me.vertices, me.has);
        for (k = me.first_part; k < me.first_part + me.parts; k++) {
            struct flm_part pa;
            struct flm_walk w;
            uint32_t t[3];
            flm_part(&m, k, &pa);
            printf("part mesh %d material %d triangles %u\n", pa.mesh, pa.material, pa.triangles);
            flm_walk(&m, k, &w);
            while (flm_next(&w, t)) {
                printf("tri");
                for (e = 0; e < 3; e++) {
                    struct flm_vertex v;
                    flm_vertex(&m, i, t[e], &v);
                    printf(" | %d %d %d", v.p[0], v.p[1], v.p[2]);
                    if (me.has & FLM_HAS_NORMALS) printf(" n %d %d %d", v.n[0], v.n[1], v.n[2]);
                    if (me.has & FLM_HAS_TEXCOORDS) printf(" t %d %d", v.t[0], v.t[1]);
                    if (me.has & FLM_HAS_COLOURS) printf(" c %d %d %d %d", v.c[0], v.c[1], v.c[2], v.c[3]);
                    if (me.has & FLM_HAS_SKIN)
                        printf(" j %d %d %d %d w %d %d %d %d", v.j[0], v.j[1], v.j[2], v.j[3], v.w[0], v.w[1], v.w[2], v.w[3]);
                }
                printf("\n");
            }
        }
    }
    for (i = 0; i < m.materials; i++) {
        struct flm_material ma;
        flm_material(&m, i, &ma);
        printf("material %d \"%s\" base %d %d %d %d emissive %d %d %d alpha %d cutoff %d metallic %d roughness %d flags %d texture %d\n",
               i, ma.name, ma.base[0], ma.base[1], ma.base[2], ma.base[3], ma.emissive[0], ma.emissive[1], ma.emissive[2],
               ma.alpha, ma.cutoff, ma.metallic, ma.roughness, ma.flags, ma.texture);
    }
    for (i = 0; i < m.textures; i++) {
        struct flm_texture tx;
        uint32_t *px;
        flm_texture(&m, i, &tx);
        px = malloc(sizeof *px * (size_t)(tx.w * tx.h + 1));
        flm_pixels(&m, i, px);
        for (k = 0; k < tx.w * tx.h; k++)
            if (px[k] != flm_texel(&m, i, k % tx.w, k / tx.w))
                printf("texel %d %d wrong\n", i, k);
        if (argc > 2) {
            char path[4096];
            FILE *o;
            snprintf(path, sizeof path, "%s/%d.rgba", argv[2], i);
            if ((o = fopen(path, "wb"))) {
                for (k = 0; k < tx.w * tx.h; k++) {
                    uint8_t c[4] = { (uint8_t)(px[k] >> 16), (uint8_t)(px[k] >> 8), (uint8_t)px[k], (uint8_t)(px[k] >> 24) };
                    fwrite(c, 1, 4, o);
                }
                fclose(o);
            }
        }
        printf("texture %d \"%s\" %d x %d palette %d alpha %d wrap %d %d filter %d pixels %08x\n", i, tx.name, tx.w, tx.h,
               tx.palette, tx.alpha, tx.wrap_s, tx.wrap_t, tx.filter, fnv(2166136261u, px, sizeof *px * (size_t)(tx.w * tx.h)));
        free(px);
    }
    for (i = 0; i < m.animations; i++) {
        struct flm_anim an;
        flm_anim(&m, i, &an);
        printf("animation %d \"%s\" channels %d length %u loop %d\n", i, an.name, an.channels, an.length, an.loop);
        for (k = an.first; k < an.first + an.channels; k++) {
            struct flm_channel ch;
            uint32_t kk;
            flm_channel(&m, k, &ch);
            printf("channel node %d path %d interp %d keys %u\n", ch.node, ch.path, ch.interp, ch.keys);
            for (kk = 0; kk < ch.keys; kk++) {
                int32_t v[12];
                int nv = (ch.path == FLM_ROTATION ? 4 : 3) * (ch.interp == FLM_CUBIC ? 3 : 1);
                printf("key %u", flm_key(&m, k, kk, v));
                for (e = 0; e < nv; e++)
                    printf(" %d", v[e]);
                printf("\n");
            }
        }
    }
    for (i = 0; i < m.skins; i++) {
        struct flm_skin sk;
        flm_skin(&m, i, &sk);
        printf("skin %d \"%s\" skeleton %d joints %d\n", i, sk.name, sk.skeleton, sk.joints);
        for (k = 0; k < sk.joints; k++) {
            int32_t ib[12];
            char pre[32];
            snprintf(pre, sizeof pre, "joint %d", flm_joint(&m, i, k, ib));
            mat(pre, ib);
        }
    }
    {   /* the poses: at rest, and each animation at nine times over its length */
        static struct flm_trs pose[4096];
        static int32_t world[4096][12];
        if (m.nodes <= 4096) {
            flm_rest(&m, pose);
            flm_world(&m, pose, world);
            for (i = 0; i < m.nodes; i++) {
                char pre[32];
                snprintf(pre, sizeof pre, "rest %d", i);
                mat(pre, world[i]);
            }
            for (i = 0; i < m.animations; i++) {
                struct flm_anim an;
                flm_anim(&m, i, &an);
                for (k = 0; k <= 8; k++) {
                    uint32_t t = (uint32_t)((uint64_t)an.length * (uint32_t)k / 8);
                    flm_rest(&m, pose);
                    flm_pose(&m, i, t, pose);
                    for (e = 0; e < m.nodes; e++)
                        printf("pose %d %u %d t %d %d %d r %d %d %d %d s %d %d %d\n", i, t, e, pose[e].t[0], pose[e].t[1],
                               pose[e].t[2], pose[e].r[0], pose[e].r[1], pose[e].r[2], pose[e].r[3], pose[e].s[0],
                               pose[e].s[1], pose[e].s[2]);
                }
            }
        }
    }
    return 0;
}
