/* clip.h: a model's clips played, for a game's core: which clip a model
   is in and how far, on by a tick at a time, looping or holding at its
   end, and faded from the clip before over a time the game gives. The
   pose that comes out is every node's translation, rotation and scale
   (flm.h's flm_trs), which flm_world turns into a matrix a node: a model
   of rigid parts on hinges is drawn part by part at those matrices, and
   its empties (a socket, a hitbox) ride them.

   A clip is one of the model's animations (flm.h), found by name. It
   loops if its animation says so (glTF's extras.loop, FORMAT.md); one
   that does not holds its last pose at its end, and flc_step says when it
   got there.

   Freestanding C, integers only: the same steps give the same poses from
   any compiler. A player holds no pointer but to its model, so a game
   keeps players in its own state, and hashes them, as it likes. */

#ifndef FLC_H
#define FLC_H

#include "flm.h"

struct flc {
    const struct flm *m;
    int anim;                          /* the clip playing, or FLM_NONE: the rest pose */
    int from;                          /* the clip it fades from, or FLM_NONE: the rest pose */
    uint32_t t, from_t;                /* how far into each, Q16 seconds */
    uint32_t fade, fade_len;           /* how far into the fade, and how long it is, Q16 s; fade_len 0: none */
    int done;                          /* a clip that does not loop has reached its end */
};

int  flc_find(const struct flm *m, const char *name);   /* the animation of that name, or FLM_NONE */
/* clip anim of model m from its start, at once (FLM_NONE: the rest pose) */
void flc_start(struct flc *c, const struct flm *m, int anim);
/* clip anim from its start, faded in over fade (Q16 s) from the pose now,
   which goes on moving under it: the clip it was playing goes on (a fade
   begun in a fade fades from the newer clip) */
void flc_play(struct flc *c, int anim, uint32_t fade);
/* on by dt, Q16 s: returns 1 on the step a clip that does not loop
   reaches its end, else 0 */
int  flc_step(struct flc *c, uint32_t dt);
/* the pose now, every node's (m->nodes of them): the rest pose, the clip
   over it, and while it fades, mixed from the clip before, whose pose
   goes in from (as many nodes, the caller's room) */
void flc_pose(const struct flc *c, struct flm_trs *pose, struct flm_trs *from);
/* the length of clip anim, Q16 s, 0 for none */
uint32_t flc_length(const struct flm *m, int anim);

#endif
