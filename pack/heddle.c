/* pack/heddle.c: Heddle's reader, for pack.c, which reads back every
   member it makes: the LZMA decoder, the fields joined again, and the x86
   filter that ../heddle/pack.c's compare uses. A unit of its own, beside
   pack.c, since the reader and the packer each have statics of the same
   names.

       cc -O2 pack/pack.c pack/heddle.c -llzma -o flop-pack */
#define HEDDLE_CHECKED
#include "../heddle/unpack.c"
#include "../heddle/unsplit.c"
#include "../heddle/lzma/Bra86.c"
