/* flm.h: a floplib model, read: the nodes, the triangles, the materials,
   the textures, the animations and the skins that tools/glb made from a
   .glb (the bytes: FORMAT.md).

   Freestanding C for a game's core: no OS, no allocation, no C library,
   no floating point. Everything is read in place from the bytes given,
   which must stay while the model is used; whatever is decoded goes where
   the caller says.

   The numbers, as glTF's frame has them (+y up, a model faces +z, metres):
   - a position or a translation is Q16 metres (65536 a metre);
   - a rotation is a unit quaternion (x, y, z, w), Q14 (16384 is 1);
   - a scale, and every entry of a matrix, is Q16 (65536 is 1);
   - a normal is Q7 (127 is 1), a texture coordinate Q16 (65536 across the
     texture), a colour sRGB bytes with alpha 0 .. 255;
   - a time is Q16 seconds.
   A matrix is 3 rows of 4: the rotation and scale in the first three
   columns, the translation in the fourth; a point p goes to
   m[r * 4 + 0] p0 + m[r * 4 + 1] p1 + m[r * 4 + 2] p2 (each >> 16) +
   m[r * 4 + 3].

   The rules:
   - flm_open checks everything once: every count, range, name and index.
     If it returns 0, nothing else here can read outside the bytes, and
     each call given a number in range does what it says.
   - Nodes come parents first: a node's parent has a smaller number, so
     one pass in order sees every parent before its children (flm_world).
     A node is found by name (flm_find): a socket_* empty's matrix from
     flm_world is where a part goes, whose own origin is its mount point.
   - A node with a collider names its shape's mesh, which is not drawn.
   - A texture is in its model, or, with glb -t, in a file that many
     models share, each texture once: flm_share gives it.
   - A mesh's triangles are its parts', one part a material. flm_walk
     starts on a part and flm_next gives each triangle as three of its
     mesh's vertex numbers; flm_vertex reads any vertex by number.
   - An animation sets some nodes' translation, rotation or scale over
     time: fill a pose with flm_rest, let flm_pose overwrite what an
     animation moves at a time, then flm_world turns it into a matrix a
     node. Rotations between keys are normalized linear (nlerp), not
     slerp: within a few degrees for keys a quarter turn apart.
   - The same bytes give the same numbers from any compiler. */

#ifndef FLM_H
#define FLM_H

#include <stdint.h>

enum { FLM_HAS_NORMALS = 1, FLM_HAS_TEXCOORDS = 2, FLM_HAS_COLOURS = 4, FLM_HAS_SKIN = 8 };
enum { FLM_OPAQUE, FLM_MASK, FLM_BLEND };                      /* a material's alpha */
enum { FLM_DOUBLE_SIDED = 1, FLM_UNLIT = 2 };                  /* its flags */
enum { FLM_TRANSLATION, FLM_ROTATION, FLM_SCALE };             /* what a channel moves */
enum { FLM_STEP, FLM_LINEAR, FLM_CUBIC };                      /* and how between keys */
enum { FLM_CONVEX = 1, FLM_TRIMESH, FLM_BOX };                 /* a node's collider */
enum { FLM_STATIC = 1, FLM_KINEMATIC, FLM_DYNAMIC, FLM_TRIGGER = 4 };   /* and how it moves */
#define FLM_NONE (-1)

#define FLM_SECTIONS 19

struct flm {
    const uint8_t *s[FLM_SECTIONS];    /* each section's bytes, in FORMAT.md's order */
    uint32_t len[FLM_SECTIONS];
    int nodes, meshes, parts, materials, textures, animations, channels, skins;
    uint32_t vertices, indices, keys;  /* in every mesh, part and channel */
    int wide;                          /* indices in three planes, not two */
    const struct flm *shared;          /* the shared textures' file (flm_share), or 0 */
};

struct flm_trs { int32_t t[3]; int16_t r[4]; int32_t s[3]; };

struct flm_node {
    const char *name;
    int parent, mesh, skin;            /* FLM_NONE if none */
    int collider;                      /* 0, or its mesh is a collider, not drawn: FLM_CONVEX, _TRIMESH, _BOX */
    int motion;                        /* a collider's: 0 not said, FLM_STATIC, _KINEMATIC, _DYNAMIC; + FLM_TRIGGER */
    struct flm_trs rest;
};

struct flm_mesh {
    const char *name;
    int first_part, parts;
    uint32_t vertices;
    int has;                           /* FLM_HAS_* */
};

struct flm_part {
    int mesh, material;                /* material FLM_NONE: none given */
    uint32_t triangles;
};

struct flm_material {
    const char *name;
    uint8_t base[4];                   /* sRGB and alpha: the colour, times the texture's and the vertices' */
    uint8_t emissive[3];               /* sRGB: the light it gives */
    uint8_t alpha, cutoff;             /* FLM_OPAQUE, _MASK (below cutoff is not drawn) or _BLEND */
    uint8_t metallic, roughness;       /* 0 .. 255, kept though the maps are not */
    uint8_t flags;                     /* FLM_DOUBLE_SIDED, FLM_UNLIT */
    int texture;                       /* its base colour's, or FLM_NONE */
};

struct flm_texture {
    const char *name;
    int w, h;
    int palette;                       /* its colours, if it is stored as a palette (1 .. 256), else 0 */
    int alpha;                         /* 1 if a texel is not opaque */
    int wrap_s, wrap_t;                /* 0 repeat, 1 clamp, 2 mirror */
    int filter;                        /* magnification: 0 not said, 1 nearest, 2 linear */
    int shared;                        /* 1 if its pixels are in the shared file */
};

struct flm_anim { const char *name; int first, channels; uint32_t length; int loop; };   /* loop: 1 if it repeats (glTF's extras.loop) */
struct flm_channel { int node, path, interp; uint32_t keys; };
struct flm_skin { const char *name; int skeleton, joints; };

struct flm_vertex {
    int32_t p[3];                      /* Q16 m */
    int8_t n[3];                       /* Q7; 0 if the mesh has none */
    int32_t t[2];                      /* Q16 */
    uint8_t c[4];                      /* 255s if the mesh has none */
    uint8_t j[4], w[4];                /* joints (of the skin's list) and weights summing to 255 */
};

struct flm_walk { const uint8_t *lo, *hi, *top; uint32_t at, end, hw; };

int  flm_open(struct flm *m, const void *data, uint32_t size);   /* 0, or < 0: not a model, or damaged */
/* the file of textures that models made with glb -t share, opened by
   flm_open: 0, or < 0 if a texture of m is not there as m says. Until it
   is given, a shared texture's texels read as 0. */
int  flm_share(struct flm *m, const struct flm *shared);

/* Versions 3 and 4, the smaller forms tools/glb writes (FORMAT.md), are
   unpacked into version 2 before flm_open reads them. flm_unpacked: the
   bytes of version 2 it makes, 0 if it is not a version 3 or 4 model or is
   damaged, and in words the work flm_unpack needs beside them.
   flm_unpack: 0, or < 0 if damaged or given too little room. Nothing is
   allocated; the work is free again once it returns. */
uint32_t flm_unpacked(const void *data, uint32_t size, uint32_t *words);
int  flm_unpack(const void *data, uint32_t size, void *out, uint32_t cap, uint32_t *work, uint32_t words);

void flm_node(const struct flm *m, int i, struct flm_node *n);
int  flm_find(const struct flm *m, const char *name);            /* the first node of that name, or FLM_NONE */
void flm_mesh(const struct flm *m, int i, struct flm_mesh *o);
void flm_part(const struct flm *m, int i, struct flm_part *o);
void flm_material(const struct flm *m, int i, struct flm_material *o);
void flm_texture(const struct flm *m, int i, struct flm_texture *o);
void flm_anim(const struct flm *m, int i, struct flm_anim *o);
void flm_channel(const struct flm *m, int i, struct flm_channel *o);
void flm_skin(const struct flm *m, int i, struct flm_skin *o);
/* skin s's joint k: its node, and the matrix that takes the mesh to the joint's frame at rest */
int  flm_joint(const struct flm *m, int s, int k, int32_t inverse_bind[12]);

void flm_vertex(const struct flm *m, int mesh, uint32_t i, struct flm_vertex *v);
void flm_walk(const struct flm *m, int part, struct flm_walk *w);
int  flm_next(struct flm_walk *w, uint32_t v[3]);                 /* 1 and a triangle, or 0 at the end */

/* the texel at (x, y), row 0 the image's top, as 0xAARRGGBB: at once from
   a palette, and by adding along its row otherwise */
uint32_t flm_texel(const struct flm *m, int tex, int x, int y);
void flm_pixels(const struct flm *m, int tex, uint32_t *out);    /* all w * h of them, rows from the top */

/* channel c's key k: its time, and its value (3 or 4 numbers; a cubic key's
   in-tangent, value and out-tangent, 9 or 12) */
uint32_t flm_key(const struct flm *m, int c, uint32_t k, int32_t *value);
void flm_rest(const struct flm *m, struct flm_trs *pose);        /* every node as it stands */
void flm_pose(const struct flm *m, int anim, uint32_t t, struct flm_trs *pose);
/* every node of pose moved toward to's by f, Q16 (0 stays, 65536 is to):
   translations and scales straight, rotations the nearer way round,
   normalized linear (as flm_pose's) */
void flm_mix(const struct flm *m, struct flm_trs *pose, const struct flm_trs *to, uint32_t f);
void flm_matrix(const struct flm_trs *trs, int32_t out[12]);
void flm_mul(const int32_t a[12], const int32_t b[12], int32_t out[12]);   /* a after b */
void flm_world(const struct flm *m, const struct flm_trs *pose, int32_t (*out)[12]);
void flm_apply(const int32_t mx[12], const int32_t p[3], int32_t out[3]);
/* a matrix inverted (out may be a); one with no volume (a scale of 0) as the one that moves nothing */
void flm_invert(const int32_t a[12], int32_t out[12]);

#endif
