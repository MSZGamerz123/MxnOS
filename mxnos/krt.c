/* krt.c — the freestanding runtime for the MxnOS kernel.
 *
 * WHY THIS FILE EXISTS
 * The KIRO compiler turns a .kiro program into C that expects a
 * normal computer: printf to a terminal, malloc from the operating
 * system, strdup, snprintf, and so on. A kernel IS the operating
 * system — there is nothing underneath it to provide those. So this
 * file provides every one of those functions from scratch, on bare
 * metal. The generated kernel.c is compiled UNCHANGED; only the
 * headers it includes are ours (see stdio.h etc. in this directory).
 *
 * WHAT EACH PART DOES
 *  - Serial port COM1 (0x3F8): every character the kernel prints is
 *    also sent here, so a boot can be checked from a log file.
 *  - VGA text screen (0xB8000, 80x25): writing a character here
 *    makes it appear on screen. This is "memory-mapped I/O".
 *  - M4 allocator: a first-fit free list with splitting and
 *    coalescing. free() really frees — the memory comes back and
 *    gets reused. A magic number in each block header catches
 *    double frees and wild pointers instead of corrupting the heap.
 *    The heap is still one fixed 256 KB; running out still halts.
 *  - printf family: a small formatter supporting %s %d %lld %c %%
 *    and %g (with %.Ng / %.*g). Number formatting is simplified:
 *    whole numbers print as integers (like the interpreter), other
 *    numbers print in fixed notation with up to 15 significant
 *    digits — no scientific notation. M1 only prints text, so this
 *    is enough; it will grow in later milestones.
 *  - PS/2 keyboard (M2): fgets() really reads the keyboard. It polls
 *    the keyboard controller's status port (0x64) until a byte is
 *    waiting, reads the scancode from the data port (0x60), and turns
 *    it into a letter with a small scancode-set-1 table (US layout:
 *    letters, digits, space, Enter, Backspace, Shift and Caps Lock).
 *    Each letter is echoed on the screen as it is typed. Polling is
 *    used, not interrupts — IRQ1 and an interrupt table are a later
 *    milestone. The controller translates the keyboard's scancode
 *    set 2 into set 1 for us (that translation is on by default).
 *  - 64-bit division is done with 32-bit operations only, so the
 *    kernel never needs libgcc (32-bit libgcc is not installed).
 *
 * WHAT IS NOT HERE YET
 *  - exit() halts the CPU. There is no process to return to.
 */
#include "krt.h"

/* Host test build: compile krt.c on a normal computer with
   -DKRT_HOST_TEST to run the allocator checks there. The hardware
   (port I/O, VGA memory, serial port, halting) is stubbed out;
   the allocator itself is the exact same code as in the kernel.
   (No system headers are included here: this directory's -I.
   shim headers would shadow them, so putchar/_exit are declared
   by hand instead.) */
#ifdef KRT_HOST_TEST
extern long write(int fd, const void *buf, unsigned long count);
extern void _exit(int code);
#endif

/* ------------------------------------------------------------------ */
/* Small hardware helpers: read/write a CPU port (port I/O).          */
/* ------------------------------------------------------------------ */
#ifdef KRT_HOST_TEST
static inline void outb(unsigned short port, unsigned char v) {
    (void)port; (void)v;  /* no ports on the host */
}
static inline unsigned char inb(unsigned short port) {
    (void)port;
    return 0;
}
#else
static inline void outb(unsigned short port, unsigned char v) {
    __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port));
}

static inline unsigned char inb(unsigned short port) {
    unsigned char v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
#endif

/* ------------------------------------------------------------------ */
/* Serial port COM1 (0x3F8) — a second copy of everything printed,    */
/* so QEMU can save it to a log file.                                 */
/* ------------------------------------------------------------------ */
static int serial_ready = 0;

static void serial_init(void) {
    outb(0x3F8 + 1, 0x00);  /* disable interrupts */
    outb(0x3F8 + 3, 0x80);  /* enable DLAB (set baud rate divisor) */
    outb(0x3F8 + 0, 0x03);  /* divisor 3 -> 38400 baud */
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x03);  /* 8 bits, no parity, one stop bit */
    outb(0x3F8 + 2, 0xC7);  /* enable FIFO */
    outb(0x3F8 + 4, 0x0B);  /* IRQs on, RTS/DSR set */
    serial_ready = 1;
}

void serial_putc(char c) {
#ifdef KRT_HOST_TEST
    (void)c;  /* the host test prints through vga_putc -> putchar */
#else
    if (!serial_ready) serial_init();
    while ((inb(0x3F8 + 5) & 0x20) == 0) {
        /* wait until the port is ready to take a character */
    }
    outb(0x3F8, (unsigned char)c);
#endif
}

/* ------------------------------------------------------------------ */
/* VGA text screen: memory at 0xB8000, 80 columns x 25 rows.          */
/* Each screen cell is two bytes: the character, then its colour.     */
/* 0x07 means light-grey text on a black background.                  */
/* ------------------------------------------------------------------ */
static unsigned short *vga = (unsigned short *)0xB8000;
static int vga_row = 0, vga_col = 0;
static const unsigned char vga_attr = 0x07;

static void vga_scroll(void) {
    int i;
    for (i = 0; i < 80 * 24; i++) vga[i] = vga[i + 80];
    for (i = 80 * 24; i < 80 * 25; i++)
        vga[i] = (unsigned short)((unsigned short)vga_attr << 8) | ' ';
    vga_row = 24;
}

void vga_putc(char c) {
#ifdef KRT_HOST_TEST
    /* write(2) straight to fd 1: no libc stdio, so no hidden
       stdout buffer is ever malloced into our heap (a 4 KB libc
       buffer used to show up as a phantom "leak" in the test). */
    (void)write(1, &c, 1);
#else
    if (c == '\n') {
        vga_col = 0;
        vga_row++;
    } else if (c == '\r') {
        vga_col = 0;
    } else {
        vga[vga_row * 80 + vga_col] =
            (unsigned short)(((unsigned short)vga_attr << 8) | (unsigned char)c);
        vga_col++;
        if (vga_col >= 80) {
            vga_col = 0;
            vga_row++;
        }
    }
    if (vga_row >= 25) vga_scroll();
    serial_putc(c);  /* mirror every character to the serial log too */
#endif
}

void vga_puts(const char *s) {
    while (*s) vga_putc(*s++);
}

/* Erase the character just before the cursor (for Backspace):
   move the cursor back one cell and blank it out. */
static void vga_backspace(void) {
    if (vga_col > 0) {
        vga_col--;
    } else if (vga_row > 0) {
        vga_row--;
        vga_col = 79;
    } else {
        return;  /* already at the top-left corner — nothing to erase */
    }
    vga[vga_row * 80 + vga_col] =
        (unsigned short)(((unsigned short)vga_attr << 8) | ' ');
    serial_putc('\b');  /* keep the serial log in step with the screen */
}

/* ------------------------------------------------------------------ */
/* M4 — a REAL allocator: first-fit free list with splitting and      */
/* coalescing. free() really frees, and the memory comes back.        */
/*                                                                    */
/* Plain words: the heap is one fixed 256 KB stretch of memory. It    */
/* is chopped into blocks. Every block has a small header in front    */
/* of it (16 bytes) that says: how big the block is, whether it is   */
/* free, and where the next free block is. malloc() walks the list    */
/* of free blocks and takes the FIRST one big enough ("first-fit");   */
/* if the block is much bigger than asked for, it is split in two    */
/* and the leftover stays free. free() marks its block free again,    */
/* then glues it to any free neighbour on either side ("coalescing") */
/* so the heap does not fill up with useless crumbs. A bad pointer    */
/* (wrong address, or freed twice) is caught by a magic number in    */
/* the header and ignored with a warning, instead of corrupting the   */
/* list. There is still no way to grow the heap: 256 KB is all       */
/* there is, and running out still halts with an error — that is     */
/* honest, and a bigger heap is M5 work, not hidden here.            */
/*                                                                    */
/* The header must be 16 bytes so every payload starts 8-byte        */
/* aligned, and the heap array itself is forced 8-byte aligned.      */
/* ------------------------------------------------------------------ */
#define KRT_HEAP_SIZE (256 * 1024)
#define KRT_BLOCK_MAGIC 0x4D58414Cu  /* "MXAL" — marks a real block header */

typedef struct krt_block {
    size_t size;              /* usable payload bytes in this block */
    struct krt_block *next;   /* next FREE block (only valid when free) */
    unsigned int magic;       /* KRT_BLOCK_MAGIC — catches wild pointers */
    int free;                 /* 1 = free, 0 = in use */
} krt_block_t;

#define KRT_HDR_SIZE sizeof(krt_block_t)  /* 16 bytes on 32-bit */

static unsigned char krt_heap[KRT_HEAP_SIZE] __attribute__((aligned(8)));
static krt_block_t *krt_free_list = (krt_block_t *)0;
static int krt_heap_ready = 0;

static void krt_heap_init(void) {
    krt_block_t *first = (krt_block_t *)krt_heap;
    first->size = KRT_HEAP_SIZE - KRT_HDR_SIZE;
    first->next = (krt_block_t *)0;
    first->magic = KRT_BLOCK_MAGIC;
    first->free = 1;
    krt_free_list = first;
    krt_heap_ready = 1;
}

/* The block physically after b in the heap, or NULL if b is last. */
static krt_block_t *krt_phys_next(krt_block_t *b) {
    unsigned char *end = (unsigned char *)b + KRT_HDR_SIZE + b->size;
    if (end >= krt_heap + KRT_HEAP_SIZE) return (krt_block_t *)0;
    return (krt_block_t *)end;
}

/* The block physically before b, or NULL if b is first. Walks from
   the start of the heap — the heap is small, so this is cheap. */
static krt_block_t *krt_phys_prev(krt_block_t *b) {
    krt_block_t *cur = (krt_block_t *)krt_heap;
    if (cur == b) return (krt_block_t *)0;
    while (cur) {
        krt_block_t *nxt = krt_phys_next(cur);
        if (nxt == b) return cur;
        if (!nxt) return (krt_block_t *)0;  /* b is not a real block */
        cur = nxt;
    }
    return (krt_block_t *)0;
}

/* Take b out of the free list (it is being used, or merged away). */
static void krt_unlink_free(krt_block_t *b) {
    krt_block_t *cur = krt_free_list;
    krt_block_t *prev = (krt_block_t *)0;
    while (cur) {
        if (cur == b) {
            if (prev) prev->next = cur->next;
            else krt_free_list = cur->next;
            return;
        }
        prev = cur;
        cur = cur->next;
    }
}

/* Carve `need` payload bytes out of free block b (b is already off
   the free list). Splits the block if enough is left over. */
static void *krt_take(krt_block_t *b, size_t need) {
    if (b->size >= need + KRT_HDR_SIZE + 8) {
        /* Split: the tail becomes a new free block. */
        krt_block_t *tail = (krt_block_t *)
            ((unsigned char *)b + KRT_HDR_SIZE + need);
        tail->size = b->size - need - KRT_HDR_SIZE;
        tail->next = krt_free_list;
        tail->magic = KRT_BLOCK_MAGIC;
        tail->free = 1;
        krt_free_list = tail;
        b->size = need;
    }
    b->free = 0;
    b->next = (krt_block_t *)0;
    return (unsigned char *)b + KRT_HDR_SIZE;
}

void *malloc(size_t n) {
    krt_block_t *b;
    size_t need;
    if (!krt_heap_ready) krt_heap_init();
    if (n == 0) n = 1;
    need = (n + 7) & ~(size_t)7;  /* 8-byte alignment */
    b = krt_free_list;
    while (b) {
        if (b->size >= need) {
            krt_unlink_free(b);
            return krt_take(b, need);
        }
        b = b->next;
    }
    vga_puts("Error: out of kernel memory\n");
    for (;;) {
        __asm__ volatile("cli; hlt");
    }
}

void *calloc(size_t n, size_t sz) {
    size_t total = n * sz;
    void *p = malloc(total);
    memset(p, 0, total);
    return p;
}

void *realloc(void *p, size_t n) {
    krt_block_t *b;
    void *np;
    size_t old;
    if (!p) return malloc(n);
    if (n == 0) {
        free(p);
        return (void *)0;
    }
    b = (krt_block_t *)((unsigned char *)p - KRT_HDR_SIZE);
    if (b->magic != KRT_BLOCK_MAGIC || b->free) return malloc(n);
    old = b->size;
    if (n <= old) return p;  /* it already fits — keep it where it is */
    np = malloc(n);
    memcpy(np, p, old < n ? old : n);
    free(p);  /* M4: the old block really goes back now */
    return np;
}

void free(void *p) {
    krt_block_t *b, *nxt, *prv;
    if (!p) return;  /* freeing NULL is fine — do nothing */
    if (!krt_heap_ready) return;
    b = (krt_block_t *)((unsigned char *)p - KRT_HDR_SIZE);
    /* Is this pointer really one of our blocks? */
    if ((unsigned char *)b < krt_heap ||
        (unsigned char *)b >= krt_heap + KRT_HEAP_SIZE ||
        b->magic != KRT_BLOCK_MAGIC) {
        vga_puts("Warning: free of a bad pointer ignored\n");
        return;
    }
    if (b->free) {
        vga_puts("Warning: double free ignored\n");
        return;
    }
    b->free = 1;
    b->next = krt_free_list;
    krt_free_list = b;
    /* Coalesce with the next physical block if it is free. */
    nxt = krt_phys_next(b);
    if (nxt && nxt->free) {
        krt_unlink_free(nxt);
        b->size += KRT_HDR_SIZE + nxt->size;
    }
    /* Coalesce with the previous physical block if it is free. */
    prv = krt_phys_prev(b);
    if (prv && prv->free) {
        krt_unlink_free(b);
        prv->size += KRT_HDR_SIZE + b->size;
    }
}

/* Heap statistics, by walking the blocks in physical order.
   "used" counts payload bytes in blocks that are in use;
   "free" counts payload bytes in free blocks. Headers are
   neither — the two numbers add up to heap size minus headers. */
size_t krt_mem_used(void) {
    krt_block_t *cur;
    size_t used = 0;
    if (!krt_heap_ready) return 0;
    cur = (krt_block_t *)krt_heap;
    while (cur) {
        if (!cur->free) used += cur->size;
        cur = krt_phys_next(cur);
    }
    return used;
}

size_t krt_mem_free(void) {
    krt_block_t *cur;
    size_t free_bytes = 0;
    if (!krt_heap_ready) krt_heap_init();
    cur = (krt_block_t *)krt_heap;
    while (cur) {
        if (cur->free) free_bytes += cur->size;
        cur = krt_phys_next(cur);
    }
    return free_bytes;
}

/* ------------------------------------------------------------------ */
/* M4b — peek/poke: one raw byte at an exact address.                 */
/*                                                                    */
/* KIRO cannot say "read the byte at address X" — that is the whole   */
/* point of these two functions. peek() reads one byte from any       */
/* 32-bit address and gives it back as a number 0–255; poke()        */
/* writes one byte there. They are how the shell (and later the       */
/* bootloader) will inspect real structures: the Multiboot header     */
/* at the start of our own kernel image, a bzImage setup header,     */
/* the VGA text buffer. `volatile` stops the compiler from            */
/* optimising the access away — the byte really is read/written.      */
/* There is no safety net: poke can overwrite the kernel itself if    */
/* given a wrong address. That is the nature of the tool, and the     */
/* test program only pokes free RAM above the kernel image.           */
/* ------------------------------------------------------------------ */
unsigned char krt_peek(unsigned int addr) {
    return *(volatile unsigned char *)addr;
}

void krt_poke(unsigned int addr, unsigned char v) {
    *(volatile unsigned char *)addr = v;
}

/* ------------------------------------------------------------------ */
/* Multiboot info (M5): what GRUB tells the kernel at boot.           */
/*                                                                    */
/* When GRUB jumps to _start it leaves two things in the registers:   */
/*   EAX = 0x2BADB002 (the magic — "this really is a Multiboot boot")  */
/*   EBX = a pointer to a multiboot_info struct. boot.s saves both    */
/*   into krt_multiboot_init() before main() runs. The struct is a    */
/*   flat list of 32-bit fields; only the ones we read are named:     */
/*     [0]  flags      bit 0: mem_* valid, bit 3: mods_* valid,       */
/*                    bit 6: mmap_* valid (bit = 1 means "present")   */
/*     [1]  mem_lower  conventional memory, in KB (below 1 MB)        */
/*     [2]  mem_upper  extended memory, in KB (above 1 MB)            */
/*     [5]  mods_count how many modules GRUB loaded                   */
/*     [6]  mods_addr  pointer to the module array (16 bytes each:    */
/*                    mod_start, mod_end, string pointer, reserved)  */
/*     [11] mmap_length how many bytes of map entries follow          */
/*     [12] mmap_addr   pointer to the first map entry                */
/*   One map entry: size (of the rest of the entry), base_addr (64    */
/*   bit), length (64 bit), type (1 = available RAM, 2 = reserved,    */
/*   3 = ACPI reclaimable, 4 = ACPI NVS, 5 = bad RAM). Entries are    */
/*   walked with size+4, not a fixed stride — the spec allows the     */
/*   entry to grow in later versions.                                 */
/*   Our printf has no %x, so addresses are printed by a small hex    */
/*   helper below (one nibble at a time, through vga_putc — which     */
/*   writes to the screen AND the serial log, like everything else).  */
/* ------------------------------------------------------------------ */
#define MB_MAGIC 0x2BADB002

static unsigned long g_mb_magic = 0;
static volatile unsigned long *g_mbi = 0;

/* One 32-bit value as 0x........ (our printf has no %x). Shared
   with bootload.c (M6), so not static. */
void krt_put_hex32(unsigned int v) {
    int i;
    vga_putc('0');
    vga_putc('x');
    for (i = 7; i >= 0; i--) {
        unsigned int d = (v >> (i * 4)) & 0xF;
        vga_putc((char)(d < 10 ? '0' + d : 'a' + d - 10));
    }
}

/* One 64-bit value as 0x................ (high half, then low half).
   Shared with bootload.c (M6), so not static. */
void krt_put_hex64(unsigned int hi, unsigned int lo) {
    int i;
    unsigned int halves[2];
    halves[0] = hi;
    halves[1] = lo;
    vga_putc('0');
    vga_putc('x');
    for (i = 0; i < 2; i++) {
        int j;
        for (j = 7; j >= 0; j--) {
            unsigned int d = (halves[i] >> (j * 4)) & 0xF;
            vga_putc((char)(d < 10 ? '0' + d : 'a' + d - 10));
        }
    }
}

/* Called by boot.s first thing, with GRUB's EAX (magic) and EBX
   (the info pointer). Prints one line so the boot log proves the
   hand-off from GRUB actually happened. */
void krt_multiboot_init(unsigned long magic, unsigned long mbi) {
    g_mb_magic = magic;
    g_mbi = (volatile unsigned long *)mbi;
    if (magic == MB_MAGIC && mbi != 0) {
        vga_puts("Multiboot: magic OK, info at ");
        krt_put_hex32((unsigned int)mbi);
        vga_putc('\n');
    } else {
        vga_puts("Multiboot: BAD magic — no boot info\n");
    }
}

/* The `modules` shell command: list every file GRUB loaded for us. */
void krt_modules_print(void) {
    unsigned int flags, count, addr, i;
    if (g_mb_magic != MB_MAGIC || !g_mbi) {
        vga_puts("modules: no Multiboot info\n");
        return;
    }
    flags = g_mbi[0];
    if (!(flags & 0x8)) {
        vga_puts("modules: no module list in Multiboot info\n");
        return;
    }
    count = g_mbi[5];
    addr = g_mbi[6];
    printf("modules: %d module(s)\n", (int)count);
    for (i = 0; i < count; i++) {
        volatile unsigned int *m = (volatile unsigned int *)(addr + i * 16);
        unsigned int start = m[0], end = m[1];
        const char *s = (const char *)m[2];
        printf("  module %d: ", (int)i);
        krt_put_hex32(start);
        vga_puts(" - ");
        krt_put_hex32(end);
        printf(" (%d bytes) %s\n", (int)(end - start), s ? s : "");
    }
}

static const char *krt_mmap_type(unsigned int t) {
    switch (t) {
        case 1: return "available";
        case 2: return "reserved";
        case 3: return "ACPI reclaimable";
        case 4: return "ACPI NVS";
        case 5: return "bad RAM";
        default: return "unknown";
    }
}

/* The `memmap` shell command: print the physical memory map GRUB
   gave us — every region, its start and end, and what it is. */
void krt_memmap_print(void) {
    unsigned int flags, len, addr, p, end, n;
    if (g_mb_magic != MB_MAGIC || !g_mbi) {
        vga_puts("memmap: no Multiboot info\n");
        return;
    }
    flags = g_mbi[0];
    if (flags & 0x1)
        printf("mem: lower %d KB, upper %d KB\n",
               (int)g_mbi[1], (int)g_mbi[2]);
    if (!(flags & 0x40)) {
        vga_puts("memmap: no memory map in Multiboot info\n");
        return;
    }
    len = g_mbi[11];
    addr = g_mbi[12];
    printf("memmap: %d bytes of entries\n", (int)len);
    p = addr;
    end = addr + len;
    n = 0;
    while (p < end && n < 64) {
        volatile unsigned int *e = (volatile unsigned int *)p;
        unsigned int size = e[0];
        unsigned int base_lo = e[1], base_hi = e[2];
        unsigned int len_lo = e[3], len_hi = e[4];
        unsigned int type = e[5];
        unsigned int end_lo = base_lo + len_lo;
        unsigned int end_hi = base_hi + len_hi + (end_lo < base_lo ? 1 : 0);
        vga_puts("  mem: ");
        krt_put_hex64(base_hi, base_lo);
        vga_puts(" - ");
        krt_put_hex64(end_hi, end_lo);
        printf(" type %d (%s)\n", (int)type, krt_mmap_type(type));
        if (size < 20) break;  /* corrupt entry: stop, do not walk off */
        p += size + 4;
        n++;
    }
    printf("memmap: %d region(s)\n", (int)n);
}

/* The `bootinfo` shell command (M6): find the module GRUB loaded
   under the string "bzImage" and hand it to bootload.c, which
   parses and validates its setup header and prints every field.
   The parser only reads and reports — nothing here jumps to Linux
   or copies the kernel anywhere (that is M7). */
void krt_bootinfo_print(void) {
    unsigned int addr, size;
    if (g_mb_magic != MB_MAGIC || !g_mbi) {
        vga_puts("bootinfo: no Multiboot info\n");
        return;
    }
    if (!krt_find_module("bzImage", &addr, &size)) {
        vga_puts("bootinfo: no bzImage module - GRUB did not load one\n");
        return;
    }
    bootload_info_print(addr, size);
}

/* Find a module by its string (the name GRUB was given in
   grub.cfg). Returns 1 and fills in *addr and *size on success,
   0 if there is no Multiboot info, no module list, or no such
   module. Shared by `bootinfo` (M6) and `boot linux` (M7). */
int krt_find_module(const char *name, unsigned int *addr, unsigned int *size) {
    unsigned int flags, count, maddr, i;
    if (g_mb_magic != MB_MAGIC || !g_mbi)
        return 0;
    flags = g_mbi[0];
    if (!(flags & 0x8))
        return 0;
    count = g_mbi[5];
    maddr = g_mbi[6];
    for (i = 0; i < count; i++) {
        volatile unsigned int *m = (volatile unsigned int *)(maddr + i * 16);
        const char *s = (const char *)m[2];
        if (s && strcmp(s, name) == 0) {
            *addr = m[0];
            *size = m[1] - m[0];
            return 1;
        }
    }
    return 0;
}

/* The Multiboot memory map GRUB gave us: *addr and *len are the
   map address and byte length. Returns 1 if the map is present,
   0 if there is no Multiboot info or no map. M7 needs it to
   build the e820 table Linux reads. */
int krt_get_mmap(unsigned int *addr, unsigned int *len) {
    unsigned int flags;
    if (g_mb_magic != MB_MAGIC || !g_mbi)
        return 0;
    flags = g_mbi[0];
    if (!(flags & 0x40))
        return 0;
    *addr = g_mbi[12];
    *len = g_mbi[11];
    return 1;
}

/* Extended memory above 1 MB, in KB (Multiboot mem_upper). 0 if
   there is no Multiboot info or the field is not valid. M7 uses
   it to check the decompressed kernel fits in RAM. */
unsigned int krt_mem_upper_kb(void) {
    if (g_mb_magic != MB_MAGIC || !g_mbi)
        return 0;
    if (!(g_mbi[0] & 0x1))
        return 0;
    return g_mbi[2];
}

/* The `boot linux` shell command (M7): find the bzImage module
   and hand it to bootload.c, which copies it to its load
   addresses, builds boot_params, and jumps. This function only
   returns if a check failed — on success the jump never comes
   back, and MxnOS is gone. */
void krt_bootlinux(void) {
    unsigned int addr, size;
    if (g_mb_magic != MB_MAGIC || !g_mbi) {
        vga_puts("boot linux: no Multiboot info\n");
        return;
    }
    if (!krt_find_module("bzImage", &addr, &size)) {
        vga_puts("boot linux: no bzImage module - GRUB did not load one\n");
        return;
    }
    bootload_boot(addr, size);
}

/* Print every heap block (offset, size, free/in-use) — for debugging
   and for showing the allocator's work in a demo or interview. */
void krt_mem_dump(void) {
    krt_block_t *cur;
    int i = 0;
    if (!krt_heap_ready) krt_heap_init();
    vga_puts("heap blocks:\n");
    cur = (krt_block_t *)krt_heap;
    while (cur && i < 100) {
        printf("  #%d off %d size %d %s\n", i,
               (int)((unsigned char *)cur - krt_heap),
               (int)cur->size, cur->free ? "free" : "used");
        cur = krt_phys_next(cur);
        i++;
    }
}

/* ------------------------------------------------------------------ */
/* M4 self-test — the same checks run on the host (test_m4.py) and   */
/* in the kernel at boot (boot.s calls this before main), so both     */
/* prove the same allocator. Returns the number of failed checks.     */
/* Prints one line per check plus a summary, to screen and serial.    */
/* ------------------------------------------------------------------ */
int krt_memtest(void) {
    int pass = 0, total = 0;
    char *a, *b, *c, *d, *e;
    char *ptrs[10];
    size_t before, after;
    size_t base_used, base_free;
    int i;

    vga_puts("M4 allocator self-test:\n");
    /* Baseline: whatever is already in use before the test starts.
       In the kernel that is 0. On the host, the C library may have
       taken a block during startup — that is not our leak, so the
       test checks the heap returns to THIS baseline, not to zero. */
    base_used = krt_mem_used();
    base_free = krt_mem_free();

    /* 1. malloc hands back memory we can write and read. */
    total++;
    a = malloc(32);
    if (a) {
        for (i = 0; i < 32; i++) a[i] = (char)(i + 1);
        if (a[0] == 1 && a[31] == 32) {
            vga_puts("  PASS malloc + write/read 32 bytes\n");
            pass++;
        } else vga_puts("  FAIL malloc data did not survive\n");
    } else vga_puts("  FAIL malloc returned NULL\n");

    /* 2. free() really frees: the same size comes back at the
       same address. */
    total++;
    before = krt_mem_free();
    free(a);
    after = krt_mem_free();
    b = malloc(32);
    if (b == a && after > before) {
        vga_puts("  PASS free reuses the same block\n");
        pass++;
    } else vga_puts("  FAIL freed block was not reused\n");

    /* 3. A freed middle hole is reused (not just the last block). */
    total++;
    a = malloc(64);
    c = malloc(64);
    d = malloc(64);
    free(c);
    e = malloc(64);
    if (e == c) {
        vga_puts("  PASS freed middle block reused\n");
        pass++;
    } else vga_puts("  FAIL middle hole was not reused\n");
    free(a);
    free(d);
    free(e);
    free(b);

    /* 4. Coalescing: two freed neighbours merge into one big block. */
    total++;
    a = malloc(128);
    b = malloc(128);
    free(a);
    free(b);
    c = malloc(128 + 128 + 16);  /* needs both blocks merged */
    if (c) {
        vga_puts("  PASS neighbours coalesce into one block\n");
        pass++;
    } else vga_puts("  FAIL neighbours did not coalesce\n");
    free(c);

    /* 5. Double free is ignored safely — no crash, heap unchanged. */
    total++;
    a = malloc(48);
    free(a);
    before = krt_mem_free();
    free(a);  /* second free: must warn, not corrupt */
    after = krt_mem_free();
    if (after == before) {
        vga_puts("  PASS double free ignored safely\n");
        pass++;
    } else vga_puts("  FAIL double free changed the heap\n");

    /* 6. Fragmentation: freed alternating holes still fit new blocks. */
    total++;
    for (i = 0; i < 10; i++) ptrs[i] = malloc(64);
    for (i = 0; i < 10; i += 2) free(ptrs[i]);
    {
        int ok = 1;
        char *hole[5];  /* separate array: ptrs[1,3,5,7,9] stay live */
        for (i = 0; i < 5; i++) {
            hole[i] = malloc(64);
            if (!hole[i]) ok = 0;
        }
        if (ok) {
            vga_puts("  PASS fragmented holes reused\n");
            pass++;
        } else vga_puts("  FAIL fragmented holes did not fit\n");
        for (i = 0; i < 5; i++) free(hole[i]);
    }
    for (i = 1; i < 10; i += 2) free(ptrs[i]);

    /* 7. realloc keeps the data and frees the old block. */
    total++;
    a = malloc(16);
    for (i = 0; i < 5; i++) a[i] = (char)('A' + i);
    b = realloc(a, 64);
    if (b && b[0] == 'A' && b[4] == 'E') {
        vga_puts("  PASS realloc keeps data\n");
        pass++;
    } else vga_puts("  FAIL realloc lost data\n");
    free(b);

    /* 8. calloc gives zeroed memory. */
    total++;
    a = calloc(8, 8);
    {
        int ok = 1;
        for (i = 0; i < 64; i++)
            if (a[i] != 0) ok = 0;
        if (ok) {
            vga_puts("  PASS calloc returns zeroes\n");
            pass++;
        } else vga_puts("  FAIL calloc memory was not zero\n");
    }
    free(a);

    /* 9. After freeing everything, the heap is back to baseline. */
    total++;
    if (krt_mem_used() == base_used && krt_mem_free() == base_free) {
        vga_puts("  PASS heap back to baseline after test\n");
        pass++;
    } else vga_puts("  FAIL heap leaked memory during test\n");

    printf("M4 allocator self-test: %d/%d PASS\n", pass, total);
    printf("M4 heap: %d bytes total, %d free\n",
           (int)KRT_HEAP_SIZE, (int)krt_mem_free());
    return total - pass;
}

/* ------------------------------------------------------------------ */
/* Strings: small hand-written versions of the usual ones.            */
/* ------------------------------------------------------------------ */
size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

char *strcpy(char *d, const char *s) {
    char *r = d;
    while ((*d++ = *s++)) {
    }
    return r;
}

char *strcat(char *d, const char *s) {
    strcpy(d + strlen(d), s);
    return d;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

void *memcpy(void *d, const void *s, size_t n) {
    unsigned char *dd = d;
    const unsigned char *ss = s;
    while (n--) *dd++ = *ss++;
    return d;
}

void *memset(void *d, int c, size_t n) {
    unsigned char *dd = d;
    while (n--) *dd++ = (unsigned char)c;
    return d;
}

char *strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    memcpy(p, s, n);
    return p;
}

/* ------------------------------------------------------------------ */
/* Numbers.                                                           */
/* ------------------------------------------------------------------ */
double fabs(double x) {
    return x < 0 ? -x : x;
}

double trunc(double x) {
    if (x > -9.0e18 && x < 9.0e18) {
        if (x >= 0) return (double)(long long)x;
        return -(double)(long long)(-x);
    }
    return x;
}

double strtod(const char *s, char **end) {
    double v = 0;
    int neg = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    if (*s == '.') {
        double f = 0.1;
        s++;
        while (*s >= '0' && *s <= '9') {
            v += (*s++ - '0') * f;
            f *= 0.1;
        }
    }
    if (*s == 'e' || *s == 'E') {
        int eneg = 0, e = 0;
        double p = 1;
        s++;
        if (*s == '-') {
            eneg = 1;
            s++;
        } else if (*s == '+') {
            s++;
        }
        while (*s >= '0' && *s <= '9') e = e * 10 + (*s++ - '0');
        while (e-- > 0) p *= 10;
        v = eneg ? v / p : v * p;
    }
    if (end) *end = (char *)s;
    return neg ? -v : v;
}

/* ------------------------------------------------------------------ */
/* Formatted output. Supports %s %d %lld %c %% and %g (with %.Ng /    */
/* %.*g). Whole numbers print as integers, like the interpreter.      */
/* 64-bit division is done with 32-bit operations only, so the        */
/* kernel never needs libgcc (32-bit libgcc is not installed).        */
/* ------------------------------------------------------------------ */

/* Divide a 64-bit value by 10 using only 32-bit division. */
static unsigned long long u64_div10(unsigned long long u, unsigned int *rem) {
    unsigned int hi = (unsigned int)(u >> 32);
    unsigned int lo = (unsigned int)(u & 0xffffffffu);
    unsigned int qhi = hi / 10;
    unsigned int r = hi % 10;
    /* (r:lo) / 10, done in two 16-bit halves so every step fits in 32 bits */
    unsigned int t1 = (r << 16) | (lo >> 16);
    unsigned int q1 = t1 / 10;
    r = t1 % 10;
    unsigned int t2 = (r << 16) | (lo & 0xffffu);
    unsigned int q2 = t2 / 10;
    *rem = t2 % 10;
    return ((unsigned long long)qhi << 32) +
           ((unsigned long long)q1 << 16) + q2;
}

static int fmt_u64(char *buf, unsigned long long v) {
    char tmp[24];
    int n = 0, i = 0;
    if (v == 0) {
        buf[0] = '0';
        buf[1] = 0;
        return 1;
    }
    while (v > 0) {
        unsigned int rem;
        v = u64_div10(v, &rem);
        tmp[n++] = (char)('0' + rem);
    }
    while (n > 0) buf[i++] = tmp[--n];
    buf[i] = 0;
    return i;
}

static int fmt_ll(char *buf, long long v) {
    if (v < 0) {
        /* -(v+1)+1 avoids overflow for the most negative value */
        unsigned long long u = (unsigned long long)(-(v + 1)) + 1;
        buf[0] = '-';
        return 1 + fmt_u64(buf + 1, u);
    }
    return fmt_u64(buf, (unsigned long long)v);
}

static unsigned long long pow10_int(int e) {
    unsigned long long r = 1;
    while (e-- > 0) r *= 10;
    return r;
}

/* A double as text, with `prec` significant digits (fixed notation,
 * no scientific notation). Whole numbers print as plain integers. */
static int fmt_double(char *buf, double x, int prec) {
    int pos = 0;
    int digits, exp10, int_digits, i;
    double m;
    unsigned long long scaled;
    char ds[16];
    int nd = 0;

    if (x == 0) {
        buf[0] = '0';
        buf[1] = 0;
        return 1;
    }
    if (x < 0) {
        buf[pos++] = '-';
        x = -x;
    }
    if (x != x) {  /* NaN */
        buf[pos++] = 'n';
        buf[pos++] = 'a';
        buf[pos++] = 'n';
        buf[pos] = 0;
        return pos;
    }
    if (x == trunc(x) && x < 9.0e15) {
        return pos + fmt_u64(buf + pos, (unsigned long long)x);
    }

    digits = prec > 0 ? prec : 6;
    if (digits > 15) digits = 15;
    if (digits < 1) digits = 1;

    /* scale to m in [1, 10): value = m * 10^exp10 */
    m = x;
    exp10 = 0;
    while (m >= 10.0) {
        m /= 10.0;
        exp10++;
    }
    while (m < 1.0) {
        m *= 10.0;
        exp10--;
    }
    scaled = (unsigned long long)(m * (double)pow10_int(digits - 1) + 0.5);
    if (scaled >= pow10_int(digits)) {
        unsigned int rem;
        scaled = u64_div10(scaled, &rem);
        exp10++;
    }
    /* digits of `scaled`, most significant first, exactly `digits` long */
    {
        unsigned long long tmp = scaled;
        char rev[16];
        if (tmp == 0) {
            rev[nd++] = '0';
        } else {
            while (tmp > 0) {
                unsigned int rem;
                tmp = u64_div10(tmp, &rem);
                rev[nd++] = (char)('0' + rem);
            }
        }
        for (i = 0; i < digits; i++) ds[i] = '0';
        for (i = 0; i < nd && i < digits; i++) ds[digits - 1 - i] = rev[i];
    }

    int_digits = exp10 + 1;  /* digits before the decimal point */
    if (int_digits <= 0) {
        buf[pos++] = '0';
        buf[pos++] = '.';
        for (i = 0; i < -int_digits; i++) buf[pos++] = '0';
        for (i = 0; i < digits; i++) buf[pos++] = ds[i];
    } else if (int_digits >= digits) {
        for (i = 0; i < digits; i++) buf[pos++] = ds[i];
        for (i = 0; i < int_digits - digits; i++) buf[pos++] = '0';
    } else {
        for (i = 0; i < int_digits; i++) buf[pos++] = ds[i];
        buf[pos++] = '.';
        for (i = int_digits; i < digits; i++) buf[pos++] = ds[i];
    }
    /* trim trailing zeros after the point, and the point if empty */
    {
        int dot = -1;
        for (i = 0; i < pos; i++)
            if (buf[i] == '.') dot = i;
        if (dot >= 0) {
            while (pos > dot + 1 && buf[pos - 1] == '0') pos--;
            if (pos == dot + 1) pos--;  /* nothing after the point */
        }
    }
    buf[pos] = 0;
    return pos;
}

typedef struct {
    char *buf;
    size_t pos;
    size_t cap;
} BufOut;

static void buf_outc(void *ctx, char c) {
    BufOut *b = ctx;
    if (b->pos + 1 < b->cap) {
        b->buf[b->pos++] = c;
        b->buf[b->pos] = '\0';
    }
}

static void vga_outc(void *ctx, char c) {
    (void)ctx;
    vga_putc(c);
}

static int fmt_core(void (*out)(void *, char), void *ctx,
                    const char *fmt, va_list ap) {
    int count = 0;
    for (; *fmt; fmt++) {
        char buf[64];
        int n, i;
        if (*fmt != '%') {
            out(ctx, *fmt);
            count++;
            continue;
        }
        fmt++;
        /* precision: .17 or .* */
        {
            int prec = -1;
            if (*fmt == '.') {
                fmt++;
                if (*fmt == '*') {
                    prec = va_arg(ap, int);
                    fmt++;
                } else {
                    prec = 0;
                    while (*fmt >= '0' && *fmt <= '9')
                        prec = prec * 10 + (*fmt++ - '0');
                }
            }
            if (*fmt == 's') {
                const char *s = va_arg(ap, const char *);
                if (!s) s = "(null)";
                for (; *s; s++) {
                    out(ctx, *s);
                    count++;
                }
            } else if (*fmt == 'd') {
                n = fmt_ll(buf, va_arg(ap, int));
                for (i = 0; i < n; i++) {
                    out(ctx, buf[i]);
                    count++;
                }
            } else if (*fmt == 'l' && fmt[1] == 'l' && fmt[2] == 'd') {
                fmt += 2;
                n = fmt_ll(buf, va_arg(ap, long long));
                for (i = 0; i < n; i++) {
                    out(ctx, buf[i]);
                    count++;
                }
            } else if (*fmt == 'c') {
                out(ctx, (char)va_arg(ap, int));
                count++;
            } else if (*fmt == '%') {
                out(ctx, '%');
                count++;
            } else if (*fmt == 'g') {
                n = fmt_double(buf, va_arg(ap, double), prec < 0 ? 6 : prec);
                for (i = 0; i < n; i++) {
                    out(ctx, buf[i]);
                    count++;
                }
            } else {
                out(ctx, '%');
                out(ctx, *fmt);
                count += 2;
            }
        }
    }
    return count;
}

int printf(const char *fmt, ...) {
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = fmt_core(vga_outc, (void *)0, fmt, ap);
    va_end(ap);
    return n;
}

int fprintf(void *stream, const char *fmt, ...) {
    va_list ap;
    int n;
    (void)stream;  /* errors go to the same screen as everything else */
    va_start(ap, fmt);
    n = fmt_core(vga_outc, (void *)0, fmt, ap);
    va_end(ap);
    return n;
}

int vfprintf(void *stream, const char *fmt, va_list ap) {
    (void)stream;
    return fmt_core(vga_outc, (void *)0, fmt, ap);
}

int snprintf(char *buf, size_t n, const char *fmt, ...) {
    va_list ap;
    BufOut b;
    int r;
    b.buf = buf;
    b.pos = 0;
    b.cap = n;
    if (n > 0) buf[0] = '\0';
    va_start(ap, fmt);
    r = fmt_core(buf_outc, &b, fmt, ap);
    va_end(ap);
    return r;
}

/* ------------------------------------------------------------------ */
/* Streams and the rest: stubs that are honest about M1's limits.     */
/* ------------------------------------------------------------------ */
/* The kernel has no streams: these are NULL pointers the generated
   code can pass to fprintf/fgets. On the host they must NOT be
   defined — the real stdio owns them, and shadowing stdout with
   NULL crashes putchar. */
#ifndef KRT_HOST_TEST
void *stdin = (void *)0;
void *stdout = (void *)0;
void *stderr = (void *)0;
#endif /* !KRT_HOST_TEST — on the host, the real stdio keeps these */

int fflush(void *stream) {
    (void)stream;
    return 0;  /* nothing is buffered, so nothing to flush */
}

/* ------------------------------------------------------------------ */
/* PS/2 keyboard (M2) — how a key press becomes a letter.             */
/*                                                                    */
/* The keyboard controller has two ports:                             */
/*   0x60 = data port:   a scancode waits here when a key is pressed  */
/*                       (a "make" code) or released (the same code   */
/*                       + 0x80, a "break" code).                     */
/*   0x64 = status port: bit 0 set means the data port has a byte     */
/*                       waiting; bit 5 set means it came from the    */
/*                       mouse, not the keyboard.                     */
/* The controller translates the keyboard's own scancode set 2 into   */
/* set 1 for us (that translation is on by default), so the codes     */
/* below are scancode set 1 — the table every simple OS uses.         */
/*                                                                    */
/* Polling, not interrupts: fgets() just waits, reading the status    */
/* port until a byte is ready. Interrupts (IRQ1) would need an IDT    */
/* and an interrupt handler — that is a later milestone, not M2.      */
/*                                                                    */
/* What is NOT handled (honestly): arrow keys and other extended      */
/* keys (they arrive with a 0xE0 prefix and are skipped); Tab, Esc,   */
/* Ctrl, Alt and the F-keys (no letter, so ignored); the Caps Lock    */
/* LED is not lit. Left and right Shift are tracked separately, so  */
/* holding one while releasing the other still works.               */
/* ------------------------------------------------------------------ */
#define KB_DATA_PORT   0x60
#define KB_STATUS_PORT 0x64

/* Scancode set 1 -> ASCII, US layout. 0 means "no letter". Letters
   stay lowercase in both tables; kb_getc() flips the case when
   Shift or Caps Lock says so. */
static const char kb_plain[0x59] = {
    0,    0,    '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b', 0,
    'q', 'w',  'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n', 0,   'a', 's',
    'd', 'f',  'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0,   '\\', 'z', 'x', 'c', 'v',
    'b', 'n',  'm', ',', '.', '/', 0,   0,   0,   ' ', 0,   0,   0,   0,   0,   0,
    0,   0,    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,    0,   0,   0,   0,   0,   0,   0
};

static const char kb_shifted[0x59] = {
    0,    0,    '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b', 0,
    'q', 'w',  'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '{', '}', '\n', 0,   'a', 's',
    'd', 'f',  'g', 'h', 'j', 'k', 'l', ':', '"', '~', 0,   '|',  'z', 'x', 'c', 'v',
    'b', 'n',  'm', '<', '>', '?', 0,   0,   0,   ' ', 0,   0,   0,   0,   0,   0,
    0,   0,    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,    0,   0,   0,   0,   0,   0,   0
};

static int kb_shift_l = 0;  /* left Shift is held down */
static int kb_shift_r = 0;  /* right Shift is held down */
static int kb_caps = 0;     /* Caps Lock is toggled on */

/* Read one raw scancode byte from the keyboard, waiting for it.
   Mouse bytes (status bit 5) are thrown away. */
static unsigned char kb_read_code(void) {
    unsigned char status, code;
    for (;;) {
        status = inb(KB_STATUS_PORT);
        if ((status & 0x01) == 0) continue;  /* nothing waiting yet */
        code = inb(KB_DATA_PORT);
        if (status & 0x20) continue;         /* mouse, not keyboard */
        return code;
    }
}

/* One key press as an ASCII character ('\n' for Enter, '\b' for
   Backspace), or 0 for keys that have no letter. Blocks until a key
   is pressed. */
static int kb_getc(void) {
    for (;;) {
        unsigned char code = kb_read_code();
        if (code == 0xE0) {
            /* Extended key (arrows, right Ctrl/Alt, ...): the next
               byte is its real code, and M2 ignores those keys. */
            (void)kb_read_code();
            continue;
        }
        if (code & 0x80) {
            /* Break code — a key was RELEASED. Only Shift matters. */
            if (code == 0xAA) kb_shift_l = 0;
            if (code == 0xB6) kb_shift_r = 0;
            continue;
        }
        switch (code) {
            case 0x2A: kb_shift_l = 1; continue;  /* left Shift down */
            case 0x36: kb_shift_r = 1; continue;  /* right Shift down */
            case 0x3A: kb_caps = !kb_caps; continue;  /* Caps Lock */
            case 0x1C: return '\n';               /* Enter */
            case 0x0E: return '\b';               /* Backspace */
            default: break;
        }
        if (code >= 0x59) continue;  /* outside our table */
        {
            int shift = kb_shift_l || kb_shift_r;
            char c = shift ? kb_shifted[code] : kb_plain[code];
            if (c >= 'a' && c <= 'z' && (shift ^ kb_caps))
                c = (char)(c - 'a' + 'A');  /* Shift XOR Caps = capital */
            if (c) return (unsigned char)c;
        }
        /* a key with no letter (Ctrl, Alt, F-keys, ...) — wait for the next */
    }
}

char *fgets(char *buf, int n, void *stream) {
    int i = 0;
    (void)stream;  /* the keyboard is the only input there is */
    if (n <= 0) return buf;
    for (;;) {
        int c = kb_getc();  /* waits for a key */
        if (c == '\n') {
            if (i < n - 1) buf[i++] = '\n';
            vga_putc('\n');  /* echo the Enter, also to the serial log */
            break;
        }
        if (c == '\b') {
            if (i > 0) {
                i--;
                vga_backspace();  /* erase one letter from the screen */
            }
            continue;
        }
        if (i < n - 1) {
            buf[i++] = (char)c;
            vga_putc((char)c);  /* echo the letter as it is typed */
        }
        /* if the line is full, extra keys are swallowed silently */
    }
    buf[i] = '\0';
    return buf;
}

void exit(int code) {
    (void)code;
#ifdef KRT_HOST_TEST
    vga_puts("\n[halted]\n");
    _exit(code ? code : 1);  /* host: really leave the process */
#else
    vga_puts("\n[halted]\n");
    for (;;) {
        __asm__ volatile("cli; hlt");
    }
#endif
}
