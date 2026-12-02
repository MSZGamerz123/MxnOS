/* bootjump.s — M7: the last jump. The hand-off to Linux.
 *
 * The C code in bootload.c does all the preparation (copy the
 * setup to 0x90000, copy the protected-mode kernel to 0x100000,
 * build boot_params + e820 + command line). This file does the
 * one thing C cannot: load a new GDT and far-jump to the kernel.
 *
 * The Linux/x86 32-bit boot protocol (kernel.org, boot.rst §1.13)
 * requires at the jump:
 *   - CPU in 32-bit protected mode, paging disabled (already true:
 *     GRUB put us here and we never enabled paging).
 *   - A GDT with __BOOT_CS (0x10) and __BOOT_DS (0x18), both 4 GB
 *     flat segments; CS = 0x10, DS = ES = SS = 0x18.
 *   - Interrupts disabled.
 *   - %esi = base address of struct boot_params (0x90000);
 *     %ebp = %edi = %ebx = 0.
 *   - Jump to the 32-bit entry point (code32_start, 0x100000).
 *
 * The GDT itself lives in bootload.c (a 24-byte table: null, code,
 * data). This file only loads the descriptor C hands it and jumps.
 * It never returns — after the jump, Linux owns the machine.
 */

.section .text
.global boot_linux_jump
.type boot_linux_jump, @function
/* void boot_linux_jump(unsigned int entry, unsigned int boot_params,
 *                      void *gdt_desc);
 *   entry       = 0x100000 (code32_start)
 *   boot_params = 0x90000
 *   gdt_desc    = address of a 6-byte descriptor {u16 limit, u32 base}
 */
boot_linux_jump:
    mov 4(%esp), %eax    /* entry point */
    mov 8(%esp), %esi    /* boot_params -> ESI (the protocol's argument) */
    mov 12(%esp), %ecx   /* GDT descriptor pointer */
    cli                  /* interrupts off, as the protocol requires */
    lgdt (%ecx)          /* load the new GDT */
    mov $0x18, %edx      /* __BOOT_DS */
    mov %dx, %ds
    mov %dx, %es
    mov %dx, %fs
    mov %dx, %gs
    mov %dx, %ss
    xor %ebp, %ebp       /* EBP = 0 */
    xor %edi, %edi       /* EDI = 0 */
    xor %ebx, %ebx       /* EBX = 0 */
    /* Far jump to CS=0x10, EIP=entry. push CS then EIP; lret pops
       EIP first, then CS. */
    pushl $0x10
    pushl %eax
    lret
.size boot_linux_jump, . - boot_linux_jump

/* Tell the linker this code never needs an executable stack
   (silences the "missing .note.GNU-stack" warning at link time). */
.section .note.GNU-stack,"",@progbits
