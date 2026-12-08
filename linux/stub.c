/* stub.c: the packed Linux executable's entry point. It checks the packed program,
   unpacks its streams into the bss, puts the program together from them in
   the place it was linked for (../heddle/unsplit.c), makes its code
   read and execute only, then enters it at _start with the stack as the
   kernel left it. A damaged file, or a kernel that refuses the change of
   protection, exits with 1 rather than run anything.

   packed.ld puts this, the decoder (../heddle/unpack.c) and unsplit.c
   after the program, in the part of the file pack leaves
   unpacked; the decoder's state goes with the program's bss, before
   __scratch, where the streams are unpacked and which unsplit.c leaves
   zero. A core loaded from the data file (../base/image.c) is unpacked by
   this same heddle_decode: the file has one
   decoder. pack writes at __stream the FNV-1a hash of the rest of the
   file, then the size the stream unpacks to, then the stream, to the end
   of the file; the file's own second program header, mapped at __file,
   gives the file's size, so the stream's length is not stored.

   Assembly, because GCC's -Oz made it 126 bytes (before the call filter,
   which unsplit.c now does). The kernel starts us with %rsp 16-byte
   aligned, so each call finds the stack as the ABI wants it, and %rsp is
   back where it was for _start. */

__asm__(".section .text.stub,\"ax\",@progbits\n"
        ".globl stub\n"
        "stub:\n"
        "mov __file + 64 + 56 + 32, %esi\n"   /* p_filesz: the file's size */
        "add $__file, %esi\n"                 /* the file's end */
        "mov $__stream + 4, %edi\n"           /* the size and the stream */
        "sub %edi, %esi\n"                    /* to the end */
        "mov $0x811c9dc5, %eax\n"             /* FNV-1a, as pack hashes */
        "xor %ecx, %ecx\n"
        "1: movzbl (%rdi,%rcx), %edx\n"
        "xor %edx, %eax\n"
        "imul $16777619, %eax, %eax\n"
        "inc %ecx\n"
        "cmp %esi, %ecx\n"
        "jb 1b\n"
        "cmp __stream, %eax\n"
        "jne 2f\n"
        "mov $__stream + 8, %edi\n"           /* src: the stream */
        "sub $4, %esi\n"                      /* n */
        "mov $__prog, %edx\n"                 /* image and its capacity */
        "mov $__prog_size, %ecx\n"
        "mov $__scratch, %r8d\n"              /* scratch and its capacity */
        "mov __stream + 4, %r9d\n"
        "call heddle_decode\n"
        "test %eax, %eax\n"
        "jnz 2f\n"
        "push $10\n"                          /* mprotect(__code, __code_size, */
        "pop %rax\n"
        "mov $__code, %edi\n"
        "mov $__code_size, %esi\n"
        "push $5\n"                           /* read and execute) */
        "pop %rdx\n"
        "syscall\n"
        "test %eax, %eax\n"
        "jz _start\n"
        "2: mov $231, %eax\n"                 /* exit_group(1) */
        "push $1\n"
        "pop %rdi\n"
        "syscall\n");
