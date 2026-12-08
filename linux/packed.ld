/* packed.ld: the packed Linux executable's layout, for pack.

   The program first, at 0x400000: its initialised data in .data, then from
   the next page its code and read-only data in .prog, then from the page
   after that the bss, the decoder's state included. pack compresses
   __prog_size bytes from __prog: the data, the zeros up to the code's page
   (which cost the stream a few bytes), and the code. In the packed file all
   of it is zero-fill, mapped read and write; once unpacked, the stub makes
   the code's pages read and execute only. Then, a page boundary (__file,
   where the file itself is mapped) and the 176 bytes of pack's ELF and
   program headers later, the stub and the decoder, which stay as they are
   and are mapped read and execute only; the stream's hash and the stream
   follow them, at __stream, to the end of the file. The decoder's state
   goes first in the bss, and __scratch after it is where the stub unpacks
   the program's streams (../heddle/unsplit.c) before it puts them
   together in place: bss that the program finds all zeros again. */

ENTRY(stub)
SECTIONS
{
    . = 0x400000;
    __prog = .;
    .data : { *(EXCLUDE_FILE(*stub.o *unpack.o *unsplit.o) .data*) }
    . = ALIGN(0x1000);
    __code = .;
    .prog : {
        *(EXCLUDE_FILE(*stub.o *unpack.o *unsplit.o) .text*)
        __text_end = .;
        *(EXCLUDE_FILE(*stub.o *unpack.o *unsplit.o) .rodata*)
    }
    __code_size = SIZEOF(.prog);
    __prog_size = . - __prog;
    . = ALIGN(0x1000);
    .bss (NOLOAD) : { *stub.o(.bss*) *unpack.o(.bss*) *unsplit.o(.bss*) __scratch = .; *(.bss*) *(COMMON) }
    . = ALIGN(0x1000);
    __file = .;
    . += 176;
    .stub : { *stub.o(.text*) *stub.o(.rodata*) *unpack.o(.text*) *unpack.o(.rodata*)
            *unsplit.o(.text*) *unsplit.o(.rodata*) }
    __stream = .;
    .stubdata : { *stub.o(.data*) *unpack.o(.data*) *unsplit.o(.data*) }
    ASSERT(SIZEOF(.stubdata) == 0, "the stub has data, which its read-only segment cannot hold")
    .none : { *(.got*) *(.iplt) *(.igot.plt) *(.rela*) }
    ASSERT(SIZEOF(.none) == 0, "the program needs relocating, which nothing here does")
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
