/* linker.ld — tells the linker where each part of the kernel goes
 * in memory. GRUB loads the kernel at 1 MB (0x100000); the Multiboot
 * header goes first so GRUB can find it in the first 8 KB.
 */
ENTRY(_start)

SECTIONS
{
    . = 1M;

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
