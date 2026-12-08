/* stub.c: the packed Windows executable's entry point, with the decoder. It checks
   the packed program, unpacks its streams into the program's own bss, just
   past its last byte, puts the program together from them in the place it
   was linked for (../heddle/unsplit.c, which leaves that bss zero
   again), makes its code read and execute only, then runs it. No page is
   ever writable and executable at once: the code is written while it is
   data, as image.c does with the core.

   Everything here goes to the section .stub, which the build merges with
   the import tables and pack leaves unpacked; the decoder's
   state goes to .sbss, outside the program, so unpacking cannot overwrite
   it. A core loaded from the data file (../base/image.c) is unpacked by
   this same heddle_decode: the file has one decoder. */

#pragma clang section text=".stub" data=".stubd" rodata=".stubr" bss=".sbss"
#include "../heddle/unpack.c"
#include "../heddle/unsplit.c"

__declspec(dllimport) int FlushInstructionCache(void *, const void *, uintptr_t);
__declspec(dllimport) int VirtualProtect(void *, uintptr_t, uint32_t, uint32_t *);
__declspec(dllimport) int TerminateProcess(void *, uint32_t);
void start(void);              /* main.c */
extern char __ImageBase;

/* Filled in by pack, as RVAs and sizes: where the program goes and its size,
   where the stream is and its length, the stream's FNV-1a hash, the size
   it unpacks to, and the size of its code, at its start. In .stubd, not
   .sbss, so pack has bytes to write them into. */
__attribute__((section(".stubd"))) uint32_t packed[7];
static uint32_t was;

/* A damaged disk exits with 1 rather than run what it unpacked. */
void stub(void)
{
    uint8_t *b = (uint8_t *)&__ImageBase, *s = b + packed[2], *to = b + packed[0];
    uint32_t h = 0x811c9dc5u, i;

    for (i = 0; i < packed[3]; i++)
        h = (h ^ s[i]) * 16777619u;
    if (h != packed[4] || heddle_decode(s, packed[3], to, packed[1], to + packed[1], packed[5])
        || !VirtualProtect(to, packed[6], 0x20, &was)       /* PAGE_EXECUTE_READ */
        || !FlushInstructionCache((void *)-1, to, packed[6])) {
        TerminateProcess((void *)-1, 1);
        for (;;) {}
    }
    start();
}
