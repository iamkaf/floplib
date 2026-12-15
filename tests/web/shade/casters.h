/* casters.h: what stands in tests/web/shade.c's place and casts (render/game.h's RD_CASTERS). */
#ifndef CASTER
#ifndef CASTERS_H
#define CASTERS_H
#include "render/shadow.h"
extern int nsolid;
void cast_solid(int i, sh_solid_fn *out);
#endif
#else
CASTER(solid, nsolid, cast_solid(i, out))
#endif
