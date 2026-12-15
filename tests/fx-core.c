/* fx-core.c: the table of a small core that draws, for tests/fx: what a
   game would call of the renderer, with the effects' player (WITH 1) or
   without it, so that the linker keeps that and no more. */
#include "floplib.h"
#include "render/fx.h"
#include "render/particle.h"
#include "render/place.h"

static struct rd_place pl;
const struct rd_place *place = &pl;
int sh_on;
void sh_dir(int32_t d[3]) { d[0] = 0, d[1] = 16384, d[2] = 0; }
void sh_dark(uint32_t *g) { (void)g; }
void cs_fill(int32_t (*w)[3], int n) { (void)w, (void)n; }
static void none(void) { }
#define V(f) (void *)(f)
__attribute__((section(".flop_table"), used)) void *const flop_table[] = {
    V(none), V(none), V(none), V(none), V(none), V(none), V(none), V(none), V(none), V(none), V(none), V(none),
    V(fr_look), V(fr_clear), V(dr_begin), V(dr_poly_any), V(fr_finish), V(vw_set), V(vw_look_at), V(&dr_img), V(fx_turn),
    V(pt_init), V(pt_burst), V(pt_line), V(pt_tick), V(pt_draw), V(pt_live),
#if WITH
    V(fx_load), V(fx_init), V(fx_start), V(fx_move), V(fx_stop), V(fx_on), V(fx_tick), V(fx_draw), V(fx_live),
#endif
};
