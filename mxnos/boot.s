/* boot.s — the first code that runs in MxnOS.
 *
 * GRUB (the bootloader) loads our kernel into memory and jumps here.
 * This file does three small jobs, then hands over to the kernel:
 *   1. It carries the Multiboot header, the magic number GRUB looks
 *      for to recognise a bootable kernel (every OS has one of these,
 *      Linux included).
 *   2. It sets up a stack, so the kernel can call functions.
 *   3. It saves what GRUB left in the registers — EAX (the magic
 *      0x2BADB002) and EBX (the Multiboot info pointer) — into
 *      krt_multiboot_init() (M5), proves the allocator (M4), then
 *      calls main() — which is the compiled KIRO program.
 *      (Before M5 this file threw EBX away, so the kernel never
 *      knew what memory the machine had or what GRUB had loaded.)
 *      The kernel is linked at 2 MB (M7 moved it from 1 MB so a
 *      Linux bzImage can load at 0x100000); the stack is a symbol,
 *      so it moves with the kernel and nothing here changes.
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
    /* M5: GRUB leaves EAX = magic, EBX = Multiboot info pointer.
       Hand both to the runtime before anything else touches them:
       push the 2nd argument (EBX) first, then the 1st (EAX). */
    push %ebx
    push %eax
    call krt_multiboot_init
    add $8, %esp
    call krt_memtest       /* M4: prove the allocator before the shell */
    call main              /* run the kernel (compiled KIRO) */
    cli                    /* main returned: stop interrupts... */
1:  hlt                    /* ...and halt forever */
    jmp 1b
.size _start, . - _start

/* Tell the linker this code never needs an executable stack
   (silences the "missing .note.GNU-stack" warning at link time). */
.section .note.GNU-stack,"",@progbits
