/* boot.s — the first code that runs in MxnOS.
 *
 * GRUB (the bootloader) loads our kernel into memory and jumps here.
 * This file does three small jobs, then hands over to the kernel:
 *   1. It carries the Multiboot header, the magic number GRUB looks
 *      for to recognise a bootable kernel (every OS has one of these,
 *      Linux included).
 *   2. It sets up a stack, so the kernel can call functions.
 *   3. It calls main() — which is the compiled KIRO program.
 *      (M4: it first calls krt_memtest(), the allocator self-test,
 *      so the boot log proves the heap works before the shell runs.)
 *
 * After main() returns, the CPU just halts forever.
 */

.set ALIGN,    1<<0             /* align loaded modules on page boundaries */
.set MEMINFO,  1<<1             /* provide memory map */
.set FLAGS,    ALIGN | MEMINFO  /* Multiboot 'flag' field */
.set MAGIC,    0x1BADB002        /* magic number: lets GRUB find the header */
.set CHECKSUM, -(MAGIC + FLAGS) /* checksum: magic + flags + checksum == 0 */

/* The Multiboot header must sit in the first 8 KB of the kernel file. */
.section .multiboot
.align 4
    .long MAGIC
    .long FLAGS
    .long CHECKSUM

/* A 16 KB stack for the kernel, in uninitialised memory. */
.section .bss
.align 16
stack_bottom:
    .skip 16384
stack_top:

.section .text
.global _start
.type _start, @function
_start:
    mov $stack_top, %esp   /* set up the stack */
    call krt_memtest       /* M4: prove the allocator before the shell */
    call main              /* run the kernel (compiled KIRO) */
    cli                    /* main returned: stop interrupts... */
1:  hlt                    /* ...and halt forever */
    jmp 1b
.size _start, . - _start

/* Tell the linker this code never needs an executable stack
   (silences the "missing .note.GNU-stack" warning at link time). */
.section .note.GNU-stack,"",@progbits
