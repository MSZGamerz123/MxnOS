/* linker.ld — tells the linker where each part of the kernel goes
 * in memory. GRUB loads the kernel at 2 MB (0x200000); the Multiboot
 * header goes first so GRUB can find it in the first 8 KB.
 *
 * M7 moved the kernel here from 1 MB: a Linux bzImage's
 * protected-mode part must load at 0x100000 (code32_start), and
 * the kernel is not relocatable, so MxnOS itself moved out of
 * the way (design doc §4.2, option 2). GRUB loads the modules
 * after the kernel, so nothing else moves with it.
 */
ENTRY(_start)

SECTIONS
{
    . = 2M;

    /* .multiboot MUST live inside .text, first: the Multiboot spec
       requires the header in the first 8 KB of the file, and a
       standalone .multiboot output section is not ALLOC so ld puts it
       at the END of the file (GRUB then says "no multiboot header"). */
    .text :
    {
        *(.multiboot)
        *(.text)
        *(.text.*)
    }

    .rodata :
    {
        *(.rodata)
    }

    .data :
    {
        *(.data)
    }

    .bss :
    {
        *(.bss)
        *(COMMON)
    }
}
