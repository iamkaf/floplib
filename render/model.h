/* model.h: models drawn by the renderer (model.c): each a model of
   floplib's format (FORMAT.md), made from a .glb by tools/glb and read
   with model/flm.c. A game hands md_load one blob of them, which its data
   file carries as a section of its own:

       u32 n                 files
       n times: u32 size, then the name, NUL-ended
       then each file's bytes, in the same order

   The first file is the textures' file every model shares (glb -t), named
   "atlas"; each after it is a model, found by its name (md_find).

   At load each model's meshes are put where their nodes stand at rest and
   kept as vertices and triangles in the renderer's frame: Q12 metres, x
   right, y up, z ahead (glTF's frame with x turned round, which is the
   renderer's left-handed one). Colliders and anything without a material
   are left out.

   Each material is an image (draw.h's dr_img): its texture's texels as up
   to 256 colours, each times the material's colour, point-sampled on the
   face; a material with no texture is an image of one texel. A MASK
   material's clear texels are cut out, and a double-sided one that is not
   opaque is drawn from both sides. Light is per vertex, from the normals.

   A paint: a game whose kit paints by moving one material's texture
   coordinates across its atlas (a team's colour, a livery) names that
   material in md_paint_name before md_load, and sets md_paint before each
   draw: that material's u is moved by md_paint eighths of the atlas.

   The limits are a game's to raise, by defining them before this header
   is first included (its render-game.h): MD_MODELS, MD_VERTS, MD_TRIS,
   MD_IMAGES, MD_TEX, MD_TEXELS, MD_PIXELS and MD_PIECES. */

#ifndef RD_MODEL_H
#define RD_MODEL_H

#include "game.h"
#include "view.h"
#include "../model/flm.h"

#ifndef MD_MODELS
#define MD_MODELS 64                   /* models, every one's */
#endif

struct md_model {
    char name[48];
    struct flm m;                      /* its bytes stay in the caller's copy */
    int v0, nv, t0, nt;                /* its vertices and triangles in the pool */
    int32_t radius;                    /* round its origin, Q12 m */
    int32_t lo[3], hi[3];              /* its box, Q12 m */
    int c0, nc;                        /* its pieces' boxes (md_piece), the triangles that touch one another */
};

extern struct md_model md[MD_MODELS];
extern int md_n;
extern const char *md_paint_name;      /* the material a paint moves, or 0: read at md_load */
extern int md_paint;                   /* eighths of the atlas that material's u moves by, at md_draw */

int md_load(const uint8_t *p, uint32_t n);   /* the blob's bytes, kept by the caller; 0, or non-zero if damaged */
int md_find(const char *name);               /* a model by name, or -1 */
/* Where model k's node of that name stands at rest, as glTF has it (Q16 m,
   Q14 quaternion): 0, or -1 if it has none. */
int md_socket(int k, const char *name, struct flm_trs *trs);

/* Model k drawn: its frame is the columns of basis (right, up, ahead,
   Q14, as world vectors), at (x, y, z) Q12 m, scaled by scale (Q4),
   mirrored across if mirror. Faces turned away are not drawn but for a
   double-sided material's. Returns the triangles handed to the renderer. */
int md_draw(int k, const struct view *v, int32_t x, int32_t y, int32_t z, const int32_t basis[3][3],
            int32_t scale, int mirror);
/* Piece i of every model's: its box in the model's frame, Q12 m (a
   shadow's caster, game.h's RD_CASTERS). */
extern int32_t (*md_piece)[2][3];

/* The same model's triangles in the world, each handed to the sun's mask
   for its shadow (cast.h's cs_fill), between cs_begin and cs_end. */
void md_cast(int k, int32_t x, int32_t y, int32_t z, const int32_t basis[3][3], int32_t scale, int mirror);

#endif
