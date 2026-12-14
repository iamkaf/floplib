/* image.ld: the core's image, which the data file carries and each shell
   loads wherever it gets memory (../base/image.c): linked at 0,
   position-independent, and laid out for image, beside this: the entry
   table at its first byte (the game's array of pointers in .flop_table,
   floplib.h's entries first), the initialised data (pointers included,
   which the loader relocates), then from the next page the code, to
   __text_end, and the read-only data, to __end; then, from the next page
   to __bss_end, the bss, which the loader allocates as zeros and unpacks
   the image's streams into before it puts the image together. A core
   whose bss is smaller than those streams need is given the pages past
   __bss_end that they do (the section's first u32, the memory in all,
   which image writes), so no core pads its bss for them. */

ENTRY(flop_table)
SECTIONS
{
    . = 0;
    .head : { KEEP(*(.flop_table)) }
    .data : { *(.data*) *(.got) *(.got.plt) }
    . = ALIGN(0x1000);
    __code = .;
    .text : { *(.text*) }
    __text_end = .;
    .rodata : { *(.rodata*) }
    __end = .;
    . = ALIGN(0x1000);
    .bss (NOLOAD) : { *(.bss*) *(COMMON) *(.dynbss) }
    . = ALIGN(0x1000);
    __bss_end = .;
    /* What ld makes for a position-independent program, past the image:
       image reads the relocations here and keeps nothing else. */
    .rela.dyn : { *(.rela*) }
    .dynamic : { *(.dynamic) }
    .dynsym : { *(.dynsym) }
    .dynstr : { *(.dynstr) }
    .hash : { *(.hash) }
    .gnu.hash : { *(.gnu.hash) }
    .gnu.version : { *(.gnu.version) }
    .gnu.version_d : { *(.gnu.version_d) }
    .gnu.version_r : { *(.gnu.version_r) }
    .interp : { *(.interp) }
    .plt : { *(.plt*) }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
