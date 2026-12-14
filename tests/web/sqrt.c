/* tests/web/sqrt.c: base/fix.c's fx_sqrt in WebAssembly, for tests/web/sqrt.mjs
   to hold to the root rounded down. */
#include "../../base/fix.h"
uint32_t root(uint32_t hi, uint32_t lo) { return fx_sqrt((uint64_t)hi << 32 | lo); }
