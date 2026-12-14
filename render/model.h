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

   Light: what gives it, and the place's. A game names the colours that
   give light (lamps, lit windows, neon) in md_glow_rgb before md_load: a
   triangle whose texel at its middle is one of them gives light, as does
   one whose material is unlit (FORMAT.md's FLM_UNLIT). md_light then says
   how the place lights its models: every image's colours times the
   place's light (a dusk's warmth, a night's blue), but for the colours
   that give light; and while its ramp is set, the triangles that give
   light are drawn on that ramp at its full level, which the game's place
   names as giving light (place.h's glow): unshaded, fogged half, casting
   no light's share, so that they read at night. md_load starts each
   model in its own colours, nothing drawn so. A game whose models say
   what gives light by their materials (glTF's emissive colour, which a
   lamp's shade or a neon strip carries) sets md_glow_emissive before
   md_load: then every triangle of a material with an emissive colour
   gives light, whatever its texels. A game that sets none of this draws
   as before.

   Posed: a game whose models are rigid parts on hinges, played from
   clips (model/clip.h), defines MD_POSED 1 in its render-game.h, and
   draws each at a pose with md_draw_posed: world is a matrix a node, as
   flm_world makes them (Q16, the model's own glTF frame), and each
   node's triangles are moved from where they stood at rest to where
   world puts the node. A part can be left out (a shell shed): hide, a
   byte a node, non-zero for each not drawn, or 0 for none. Without
   MD_POSED, model.c is compiled as it was.

   Skinned: a mesh whose node names a skin (glTF's skinning: a character
   with a skeleton, each vertex weighed between up to four joints) is
   baked where its joints put it at rest, posed or not. Posed, each of its
   vertices goes where its joints' matrices in world (each after the
   joint's inverse bind matrix) put it, weighed, and its normal is turned
   the same way; so a clip (model/clip.h) bends it, a walk or an idle. Its
   faces are culled and lit by their corners where they are, so a bend
   culls no face that faces the eye. It is the same in a sized picture's
   bands, which draw what md_draw_posed hands the renderer. The skin's
   rest pose need not be its bind pose. A mesh on a skin is hidden by its
   own node's byte, not its joints'.

   Lit after: a game that lights the picture itself, once it is drawn
   (a light pass of its own, from each pixel's colour, depth and normal),
   sets md_normals. Then md_draw and md_draw_posed draw every face that
   does not give light at full level (its image's colour as it is), with
   MD_SHARE as its share of the sun, so that after the shadows (cast.h,
   shadow.h) a pixel's level says how much of the sun reaches it: 255 all,
   255 - MD_SHARE none. And each face's normal goes to the faces' word
   (draw.h's dr_nrm), kept per pixel while dr_nbuf is set: x, y and z a
   signed byte each in bits 0 to 23, Q7, the world's, turned to the side
   seen, and bit 24 set. A face that gives light is drawn as without it,
   and casts no share.

   Light baked in: a game whose models carry a light worked out before
   (an occlusion baked into their vertices' colours, darker in corners
   and crevices and under what overhangs) sets md_colour_light before
   md_load. Then each vertex's colour, its grey, scales the light at that
   corner (white leaves it, black takes it all), blended across the face
   as the light is, and the share a shadow takes of the face is scaled by
   its corners' mean, so that a shadow leaves what the sky gave. A mesh
   without colours, a face that gives light (drawn on its ramp) and lit
   after (md_normals) are as before.

   Where it stands: a game that lights its places itself (a room's lamps,
   a dead tube) sets md_level before each draw, and every vertex's light
   is scaled by md_level / 256, to 255 at most, but a face's that gives
   light on its ramp. 256 leaves it as it was, and is where it starts.

   Mips: md_mipmap(levels) gives every image up to that many smaller
   images (draw.h's dr_img), from its colours as they are then, so call it
   after md_light. A face uses no level whose texel is more than half its
   own patch of the image, so an atlas's neighbours stay apart. Without
   it, images are drawn unfiltered, as ever.

   Far and simpler: a game that draws many models, many of them far off,
   sets md_far to a width in pixels, and a model whose reach (its radius
   round its origin, scaled) is narrower than that across on the picture
   is not drawn: md_draw and md_draw_posed return 0 for it before placing
   a vertex. A game that casts its moving models' shadows (md_cast) sets
   md_cast_sun, and only the triangles that face the sun are handed to the
   mask, with every double-sided one: a closed body's faces toward the sun
   cover all of it as the sun sees it, so the shadow is the same for about
   half the work, but an open one-sided surface turned from the sun casts
   nothing. Both are 0 at first: every model drawn however small, every
   triangle cast.

   Nearest first: a game whose world is one big model, its faces kept in
   whatever order its maker wrote them (a material at a time, layers laid
   over layers), sets md_near_first, and in a sized picture's bands
   (frame.h) a model drawn first in its frame, right after fr_clear, has
   its faces drawn nearest first (draw.h's dr_near_first), so a face behind
   another is passed over before its texture is read: the same picture,
   to the pixel, and much less of it drawn over. 0 at first: in order.

   A model of version 3 or 4, as glb writes them (FORMAT.md), is unpacked
   at md_load into version 2 in a room of MD_UNPACKED bytes (1 MB at first),
   which holds every model so unpacked, one after another, and the work of
   the last (flm.h's flm_unpacked says both); a version 2 model is read
   where it is. The same pictures either way.

   The limits are a game's to raise, by defining them before this header
   is first included (its render-game.h): MD_MODELS, MD_VERTS, MD_TRIS,
   MD_IMAGES, MD_TEX, MD_TEXELS, MD_PIXELS, MD_PIECES, MD_UNPACKED, MD_NODES (one
   model's nodes, 256 at first: a level's colliders and empties count) and,
   posed, MD_POSED_NODES, every model's nodes, and MD_POSED_JOINTS, every
   model's skins' joints (1024 at first; one model's 256 at most). */

#ifndef RD_MODEL_H
#define RD_MODEL_H

#include "game.h"
#include "view.h"
#include "../model/flm.h"

#ifndef MD_MODELS
#define MD_MODELS 64                   /* models, every one's */
#endif
#ifndef MD_POSED
#define MD_POSED 0
#endif

struct md_model {
    char name[48];
    struct flm m;                      /* its bytes stay in the caller's copy */
    int v0, nv, t0, nt;                /* its vertices and triangles in the pool */
    int32_t radius;                    /* round its origin, Q12 m */
    int32_t lo[3], hi[3];              /* its box, Q12 m */
    int c0, nc;                        /* its pieces' boxes (md_piece), the triangles that touch one another */
#if MD_POSED
    int n0;                            /* its nodes' rest matrices, inverted, from here (model.c) */
    int j0, nj;                        /* its skins' joints (model.c) */
#endif
};

extern struct md_model md[MD_MODELS];
extern int md_n;
extern const char *md_paint_name;      /* the material a paint moves, or 0: read at md_load */
extern int md_paint;                   /* eighths of the atlas that material's u moves by, at md_draw */
extern const uint32_t *md_glow_rgb;    /* the colours that give light, 0x00RRGGBB as the images have them: read at md_load */
extern int md_glow_n;                  /* how many */
extern int md_glow_emissive;           /* 1: a material with an emissive colour gives light: read at md_load */
extern int md_far;                     /* pixels: a model narrower on the picture is not drawn; 0 draws every one */
extern int md_cast_sun;                /* 1: md_cast hands the mask only what faces the sun, and what is double-sided */
extern int md_near_first;              /* 1: a model drawn first in its frame is drawn nearest first (below) */
extern int md_normals;                 /* 1: the game lights the picture after it is drawn (below) */
#if RD_TINT
/* MD_BOUNCE in md_colour_light reads vertex alpha as the occlusion
   multiplier instead, and RGB as extra light levels. md_fill supplies
   extra levels at draw time (a light probe, 0xRRGGBB), including for
   models without colours. Neither adds to the share a shadow takes.
   Glowing faces and md_normals ignore both. */
#define MD_BOUNCE 2
extern uint32_t md_fill;
#endif
extern int md_colour_light;            /* 1: each vertex's colour scales its light (above): read at md_load */
extern int md_level;                   /* each vertex's light times md_level / 256 at each draw (above); 256 at first */
#define MD_SHARE 253                   /* md_normals: a face's share of the sun, all a shadow may take */
void md_mipmap(int levels);            /* each image's mips, up to levels, from its colours now (after md_light) */
/* The place's light, 0x00RRGGBB (0xffffff: the colours as they are), and
   the ramp what gives light is drawn on, or -1 to draw it as the rest. */
void md_light(uint32_t rgb, int ramp);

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

#if MD_POSED
/* Model k drawn, and cast, at a pose (above): placed as md_draw places
   it, each node first moved to where world (a matrix a node, Q16, glTF's
   frame) puts it, a node whose hide byte is non-zero left out. It gives
   the faces drawn, or 1 when the body is built in an early job.

   In a sized picture's bands (render/frame.h), outdoors and with no
   lamp, md_draw_posed keeps what it was given and leaves the posing,
   lighting and setting up to an early job (frame.h's fr_early), which
   keeps the polygons for the world's stage to draw where md_draw_posed
   stood: the same pixels, off the tick's thread. md_early 0 builds every
   body in the tick, as without bands. */
#if RD_BANDS
extern int md_early;
#endif
int md_draw_posed(int k, const struct view *v, int32_t x, int32_t y, int32_t z, const int32_t basis[3][3],
                  int32_t scale, int mirror, const int32_t (*world)[12], const uint8_t *hide);
void md_cast_posed(int k, int32_t x, int32_t y, int32_t z, const int32_t basis[3][3], int32_t scale, int mirror,
                   const int32_t (*world)[12], const uint8_t *hide);
#endif

#endif
