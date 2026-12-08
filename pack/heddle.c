/* pack/heddle.c: Heddle's reader and encoder, for pack.c: the LZMA
   decoder, the fields joined again and the x86 filter, by which pack.c
   reads back every member it makes, and the LZMA SDK's encoder
   (../heddle/lzma/), by which ../heddle/pack.c compresses. A unit of its
   own, beside pack.c, since the reader and the packer each have statics of
   the same names. The SDK is as it was written, so its few warnings are
   let be here.

       cc -O2 pack/pack.c pack/heddle.c -o flop-pack

   With -DHEDDLE_LIBLZMA, liblzma compresses, and this is the reader alone. */
#define HEDDLE_CHECKED
#include "../heddle/unpack.c"
#include "../heddle/unsplit.c"
#include "../heddle/lzma/Bra86.c"
#ifndef HEDDLE_LIBLZMA
#define _7ZIP_ST                /* one thread: the SDK's threads are not vendored */
#if defined __clang__
#pragma clang diagnostic ignored "-Wall"
#pragma clang diagnostic ignored "-Wextra"
#elif defined __GNUC__
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wdangling-pointer"
#elif defined _MSC_VER
#pragma warning(push, 1)
#endif
#include "../heddle/lzma/LzFind.c"
#include "../heddle/lzma/LzmaEnc.c"
#endif
