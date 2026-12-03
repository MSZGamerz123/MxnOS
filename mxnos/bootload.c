/* bootload.c — M6 + M7: read a Linux bzImage, then boot it.
 *
 * M6 (reporting only): parse + validate the setup header of the
 * bzImage GRUB loaded as a module, and print every field.
 * M7 (the hand-off): copy the setup to 0x90000 and the
 * protected-mode kernel to 0x100000, build boot_params + e820 +
 * command line, load a GDT, and jump to Linux via the 32-bit boot
 * protocol. After the jump, MxnOS is gone — Linux owns the machine.
 *
 * Header layout (Linux/x86 Boot Protocol, kernel.org; offsets
 * checked against struct setup_header in
 * arch/x86/include/uapi/asm/bootparam.h of the tree that built
 * this kernel — NOT taken from memory):
 *   0x1F1  setup_sects    (u8)   setup size = (sects+1)*512 (0 means 4)
 *   0x1FE  boot magic     (u16)  must be 0xAA55
 *   0x202  signature      (4)    must be "HdrS"
 *   0x206  protocol       (u16)  0x020F = version 2.15
 *   0x20E  kernel_version pointer (u16) — string at 0x200+ptr
 *   0x210  type_of_loader (u8)   the loader sets it (we use 0xFF)
 *   0x211  loadflags      (u8)   bit 0 = LOAD_HIGH (bzImage),
 *                                bit 7 = CAN_USE_HEAP (the loader sets it)
 *   0x214  code32_start   (u32)  32-bit entry address
 *   0x224  heap_end_ptr   (u16)  the loader sets it (0xDE00)
 *   0x228  cmd_line_ptr   (u32)  the loader sets it
 *   0x230  kernel_alignment (u32)
 *   0x234  relocatable    (u8)   0 = this kernel is NOT relocatable
 *   0x236  xloadflags     (u16)  bit 0 = 64-bit kernel
 *   0x238  cmdline_size   (u32)  2047 here
 *   0x23C  hardware_subarch (u32)
 *   0x248  payload_offset (u32)  121: the XZ stream starts 121 bytes
 *                                into the protected-mode image
 *   0x24C  payload_length (u32)  761,260 bytes of XZ stream
 *   0x250  setup_data     (u64)  0 here
 *   0x258  pref_address   (u64)  0x1000000 (16 MB) — where the
 *                                decompressed kernel runs
 *   0x260  init_size      (u32)  3,612,672 bytes the kernel needs
 *                                from pref_address
 *   0x264  handover_offset (u32) 0 = not set by this kernel
 *   0x268  kernel_info_offset (u32) 776,424
 *
 * CORRECTION (found while building M7, 2 Dec 2026): M6 read the
 * fields after xloadflags at the WRONG offsets — 8 bytes too far
 * (it skipped hardware_subarch_data). So M6 reported
 * pref_address 0x372000 and init_size 776,424, and said
 * payload_offset/payload_length were both 0. All three were
 * wrong: the real values are pref_address 0x1000000, init_size
 * 3,612,672, payload_offset 121, payload_length 761,260 — the
 * numbers the original bzImage-build brief had, which M6 had
 * "corrected" away. The values M6 got right (magic, HdrS,
 * protocol, LOAD_HIGH, code32_start, XZ at 0x4079) were all read
 * at offsets that were never shifted, so the M6 verdict stood;
 * only the fields after xloadflags were wrong. This file now
 * reads them at the true offsets, checked against the kernel
 * source tree's struct setup_header and re-read from the file.
 *
 * Compression is detected from the payload's own magic bytes,
 * never assumed: the payload starts at setup_bytes + 121, and
 * the first 512 bytes there are scanned for the XZ magic
 * (FD 37 7A 58 5A 00) or the gzip magic (1F 8B). This kernel's
 * XZ stream starts 121 bytes into the payload (file offset
 * 0x4079) — the first bytes there are the decompressor's entry
 * code, not the compressed stream.
 *
 * M7b (initramfs, 2 Dec 2026): the hand-off now also carries
 * an initramfs. GRUB loads it as a third Multiboot module
 * ("initramfs", see grub.cfg); MxnOS copies it to a fixed
 * address (INITRD_ADDR, 32 MB — clear of the decompressed
 * kernel at 16 MB + init_size, clear of MxnOS at 2 MB, and
 * inside the e820 available range, which is checked the same
 * way as the kernel range) and tells Linux about it through
 * boot_params: ramdisk_image (0x218) and ramdisk_size (0x21C),
 * plus "init=/init" on the command line. The kernel relocates
 * the initrd itself during early boot (relocate_initrd in
 * arch/x86/kernel/setup.c), so MxnOS only has to put it
 * somewhere in RAM and point at it — exactly like GRUB does.
 * initrd_addr_max (0x22C) needs no setting: the bzImage
 * header itself carries 0x7FFFFFFF there, and the header copy
 * puts it in boot_params. The cpio is UNCOMPRESSED (the
 * kernel has RD_GZIP, but uncompressed needs no decompressor
 * at all). Without an initramfs module the boot still goes
 * ahead and Linux panics exactly as in M7 — the warning is
 * printed loudly instead of silently.
 *
 * DECOMPRESSION (say this plainly): MxnOS does NOT decompress
 * the XZ payload. The protected-mode image copied to 0x100000
 * IS the kernel's own self-extracting stub (head_32.S +
 * decompress_kernel + the XZ stream); it decompresses itself
 * after the jump, exactly as the boot protocol requires and as
 * the design doc says (§2.4: "No decompression in the
 * bootloader"). Writing an XZ decoder in MxnOS would be a
 * multi-thousand-line job and the wrong one — GRUB does exactly
 * what we do: move the compressed bytes and jump. What M7 does
 * check before jumping is that the payload really is XZ (magic
 * scan), and it refuses to jump on anything else.
 *
 * The 1 MB collision (design doc §4.2) is resolved by option 2:
 * MOVE MxnOS. The kernel is NOT relocatable (relocatable_kernel
 * is 0 at the true offset 0x234), so option 1 (load Linux
 * higher) is impossible. Option 3 (copy Linux over MxnOS last,
 * with a trampoline) works but is intricate assembly for no
 * gain. So MxnOS is now linked at 0x200000 (linker.ld) and
 * Linux loads at 0x100000 — no overlap, a plain copy, and the
 * decompressed kernel runs at 0x1000000 (16 MB), which is free.
 */
#include "krt.h"

#define BZ_SECTS_OFF     0x1F1
#define BZ_MAGIC_OFF     0x1FE
#define BZ_SIG_OFF       0x202
#define BZ_PROTO_OFF     0x206
#define BZ_VERPTR_OFF    0x20E
#define BZ_TYPE_OFF      0x210
#define BZ_LOADFLAGS_OFF 0x211
#define BZ_CODE32_OFF    0x214
#define BZ_RAMDISK_IMG_OFF 0x218  /* ramdisk_image (u32) — M7b */
#define BZ_RAMDISK_SZ_OFF  0x21C  /* ramdisk_size (u32) — M7b */
#define BZ_HEAPEND_OFF   0x224
#define BZ_CMDLINE_OFF   0x228
#define BZ_RELOC_OFF     0x234
#define BZ_XLOAD_OFF     0x236
#define BZ_CMDLINE_SZ_OFF 0x238
#define BZ_PAYOFF_OFF    0x248
#define BZ_PAYLEN_OFF    0x24C
#define BZ_PREF_OFF      0x258
#define BZ_INIT_OFF      0x260
#define BZ_HANDOVER_OFF  0x264
#define BZ_KINFO_OFF     0x268

#define BZ_MAGIC 0xAA55
#define BZ_PROTO_MIN 0x0202   /* need >= 2.02 for the 32-bit protocol */

/* boot_params (the "zero page", 4 KB at 0x90000). The setup header
   is copied into it at offset 0x1F1; the loader fills the rest. */
#define BP_BASE          0x90000
#define BP_SIZE          0x1000
#define BP_E820_ENTRIES  0x1E8   /* u8: how many e820 entries follow */
#define BP_HDR_OFF       0x1F1   /* setup header starts here in boot_params */
#define BP_E820_TABLE    0x2D0   /* 128 entries max, 20 bytes each */
#define BP_HDR_LEN       0x7B    /* setup header: 0x1F1..0x26C */
#define BP_CMDLINE_ADDR  0x9E000 /* base + 0xE000, per the sample config */
#define E820_MAX         128

/* M7b: where MxnOS copies the initramfs before the jump.
   32 MB — clear of the decompressed kernel (16 MB + init_size,
   ~19.6 MB), clear of MxnOS itself (2 MB), and inside the
   128 MB of RAM QEMU gives us. The e820 coverage is checked
   before the copy, the same way as for the kernel range. */
#define INITRD_ADDR      0x2000000

/* The GDT for the jump (Linux 32-bit boot protocol): __BOOT_CS
   is selector 0x10 (entry 2) and __BOOT_DS is selector 0x18
   (entry 3) — both 4 GB flat. The table therefore needs FOUR
   entries (32 bytes, limit 31): null, a spare code segment at
   0x08 (unused), __BOOT_CS, __BOOT_DS. (M7's first attempt had
   only three entries — code at 0x08, data at 0x10 — so loading
   DS with 0x18 faulted with #GP, error code 0x18, and the
   machine triple-faulted and rebooted. The QEMU -d int log
   showed the fault at the `mov %edx,%ds` in bootjump.s; the
   fix is this fourth entry.) */
static const unsigned char boot_gdt[32] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xFF, 0xFF, 0x00, 0x00, 0x00, 0x9A, 0xCF, 0x00,
    0xFF, 0xFF, 0x00, 0x00, 0x00, 0x9A, 0xCF, 0x00,
    0xFF, 0xFF, 0x00, 0x00, 0x00, 0x92, 0xCF, 0x00,
};

struct boot_gdtr {
    unsigned short limit;
    unsigned int base;
} __attribute__((packed));

/* The jump itself lives in bootjump.s (assembly: lgdt, segments,
   ESI/EBP/EDI/EBX, far jump). On the host build there is no GDT
   and no Linux to jump to, so the stub only exists so the host
   link succeeds — the boot function never reaches it on the host
   (there is no Multiboot info there). */
#ifdef KRT_HOST_TEST
void boot_linux_jump(unsigned int entry, unsigned int boot_params,
                     void *gdt_desc) {
    (void)entry; (void)boot_params; (void)gdt_desc;
}
#else
void boot_linux_jump(unsigned int entry, unsigned int boot_params,
                     void *gdt_desc);
#endif

static unsigned int bl_u16(const unsigned char *p, unsigned int off) {
    return (unsigned int)p[off] | ((unsigned int)p[off + 1] << 8);
}

static unsigned int bl_u32(const unsigned char *p, unsigned int off) {
    return (unsigned int)p[off] | ((unsigned int)p[off + 1] << 8) |
           ((unsigned int)p[off + 2] << 16) | ((unsigned int)p[off + 3] << 24);
}

static unsigned long long bl_u64(const unsigned char *p, unsigned int off) {
    return (unsigned long long)bl_u32(p, off) |
           ((unsigned long long)bl_u32(p, off + 4) << 32);
}

static void bl_put_u16(unsigned char *p, unsigned int off, unsigned int v) {
    p[off] = (unsigned char)(v & 0xFF);
    p[off + 1] = (unsigned char)((v >> 8) & 0xFF);
}

static void bl_put_u32(unsigned char *p, unsigned int off, unsigned int v) {
    p[off] = (unsigned char)(v & 0xFF);
    p[off + 1] = (unsigned char)((v >> 8) & 0xFF);
    p[off + 2] = (unsigned char)((v >> 16) & 0xFF);
    p[off + 3] = (unsigned char)((v >> 24) & 0xFF);
}

static void bl_put_u64(unsigned char *p, unsigned int off,
                       unsigned long long v) {
    bl_put_u32(p, off, (unsigned int)(v & 0xFFFFFFFF));
    bl_put_u32(p, off + 4, (unsigned int)(v >> 32));
}

/* A copy that is safe even if source and destination overlap:
   forwards when the destination is below the source, backwards
   when it is above. (Our copies never overlap, but a bootloader
   must not corrupt its own source by assuming that.) */
static void bl_memmove(unsigned int dst, unsigned int src, unsigned int n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    unsigned int i;
    if (dst <= src) {
        for (i = 0; i < n; i++) d[i] = s[i];
    } else {
        for (i = n; i > 0; i--) d[i - 1] = s[i - 1];
    }
}

/* Scan [base, base+len) for the XZ magic (6 bytes) or the gzip
   magic (2 bytes). Returns 2 for XZ, 1 for gzip, 0 for neither;
   *found gets the offset (from the image start) where the magic
   was seen. */
static int bl_find_compression(const unsigned char *img, unsigned int base,
                               unsigned int len, unsigned int *found) {
    static const unsigned char xz_magic[6] =
        {0xFD, 0x37, 0x7A, 0x58, 0x5A, 0x00};
    unsigned int i, j;
    for (i = 0; i + 6 <= len; i++) {
        int match = 1;
        for (j = 0; j < 6; j++)
            if (img[base + i + j] != xz_magic[j]) { match = 0; break; }
        if (match) { *found = base + i; return 2; }
    }
    for (i = 0; i + 2 <= len; i++) {
        if (img[base + i] == 0x1F && img[base + i + 1] == 0x8B) {
            *found = base + i;
            return 1;
        }
    }
    return 0;
}

/* Everything the boot path needs from the header, in one place. */
struct bz_info {
    unsigned int setup_bytes;
    unsigned int proto;
    unsigned int loadflags;
    unsigned int code32;
    unsigned int reloc;
    unsigned int xload;
    unsigned int cmdline_size;
    unsigned int payoff;
    unsigned int paylen;
    unsigned long long pref;
    unsigned int init_size;
    unsigned int handover;
    unsigned int kinfo;
    int comp;               /* 2 = XZ, 1 = gzip, 0 = none found */
    unsigned int comp_off;  /* file offset of the compression magic */
    char version[65];
};

/* Validate the header and fill in the info. Returns 0 on success.
   On failure returns -1 and *why points at a short reason string
   (a static string — no allocation, this runs before the jump). */
static const char *bl_fail_why = 0;

static int bl_parse(const unsigned char *img, unsigned int size,
                    struct bz_info *info) {
    unsigned int magic, sects, vptr, vi;
    unsigned int scan_len;

    if (size < 0x280) {
        bl_fail_why = "image too small for a setup header";
        return -1;
    }
    magic = bl_u16(img, BZ_MAGIC_OFF);
    if (magic != BZ_MAGIC) {
        bl_fail_why = "bad boot magic (expected 0xAA55)";
        return -1;
    }
    if (img[BZ_SIG_OFF] != 'H' || img[BZ_SIG_OFF + 1] != 'd' ||
        img[BZ_SIG_OFF + 2] != 'r' || img[BZ_SIG_OFF + 3] != 'S') {
        bl_fail_why = "bad HdrS signature";
        return -1;
    }
    sects = img[BZ_SECTS_OFF];
    info->setup_bytes = (sects ? sects + 1 : 5) * 512;
    if (info->setup_bytes > size) {
        bl_fail_why = "setup bigger than the module";
        return -1;
    }
    info->proto = bl_u16(img, BZ_PROTO_OFF);
    if (info->proto < BZ_PROTO_MIN) {
        bl_fail_why = "protocol too old (need >= 2.02)";
        return -1;
    }
    info->loadflags = img[BZ_LOADFLAGS_OFF];
    if (!(info->loadflags & 0x01)) {
        bl_fail_why = "LOAD_HIGH not set (zImage, not bzImage)";
        return -1;
    }
    info->code32 = bl_u32(img, BZ_CODE32_OFF);
    if (info->code32 == 0) {
        bl_fail_why = "code32_start is zero";
        return -1;
    }
    vptr = bl_u16(img, BZ_VERPTR_OFF);
    if (0x200 + vptr < size) {
        for (vi = 0; vi < 64 && img[0x200 + vptr + vi] != 0; vi++)
            info->version[vi] = (char)img[0x200 + vptr + vi];
        info->version[vi] = 0;
    } else {
        info->version[0] = 0;
    }
    info->reloc = img[BZ_RELOC_OFF];
    info->xload = bl_u16(img, BZ_XLOAD_OFF);
    info->cmdline_size = bl_u32(img, BZ_CMDLINE_SZ_OFF);
    info->payoff = bl_u32(img, BZ_PAYOFF_OFF);
    info->paylen = bl_u32(img, BZ_PAYLEN_OFF);
    info->pref = bl_u64(img, BZ_PREF_OFF);
    info->init_size = bl_u32(img, BZ_INIT_OFF);
    info->handover = bl_u32(img, BZ_HANDOVER_OFF);
    info->kinfo = bl_u32(img, BZ_KINFO_OFF);
    scan_len = 512;
    if (info->setup_bytes + scan_len > size)
        scan_len = (size > info->setup_bytes) ? size - info->setup_bytes : 0;
    info->comp = bl_find_compression(img, info->setup_bytes, scan_len,
                                     &info->comp_off);
    return 0;
}

void bootload_info_print(unsigned int addr, unsigned int size) {
    const unsigned char *img = (const unsigned char *)addr;
    struct bz_info info;

    vga_puts("bootinfo: bzImage at ");
    krt_put_hex32(addr);
    printf(" (%d bytes)\n", (int)size);

    if (bl_parse(img, size, &info) != 0) {
        printf("  bootinfo: FAIL - %s\n", bl_fail_why);
        return;
    }

    vga_puts("  boot magic: ");
    krt_put_hex32(0xAA55);
    vga_puts(" OK\n");
    vga_puts("  signature: HdrS OK\n");
    printf("  setup_sects: %d (setup %d bytes)\n",
           (int)img[BZ_SECTS_OFF], (int)info.setup_bytes);
    printf("  protocol: %d.%d\n", (int)(info.proto >> 8), (int)(info.proto & 0xFF));
    vga_puts("  loadflags: ");
    krt_put_hex32(info.loadflags);
    vga_puts(" (LOAD_HIGH yes)\n");
    vga_puts("  code32_start: ");
    krt_put_hex32(info.code32);
    vga_putc('\n');
    printf("  kernel: %s\n", info.version[0] ? info.version : "(version string out of range)");
    printf("  relocatable: %s\n", info.reloc ? "yes" : "no");
    printf("  64-bit kernel: %s\n", (info.xload & 0x01) ? "yes" : "no");
    vga_puts("  pref_address: ");
    krt_put_hex64((unsigned int)(info.pref >> 32), (unsigned int)info.pref);
    vga_putc('\n');
    printf("  init_size: %d bytes\n", (int)info.init_size);
    if (info.handover == 0) {
        vga_puts("  handover_offset: not set by this kernel\n");
    } else {
        vga_puts("  handover_offset: ");
        krt_put_hex32(info.handover);
        vga_putc('\n');
    }
    vga_puts("  kernel_info_offset: ");
    krt_put_hex32(info.kinfo);
    vga_putc('\n');
    if (info.payoff == 0 && info.paylen == 0) {
        vga_puts("  payload_offset: 0, payload_length: 0 (header leaves them zero)\n");
    } else {
        printf("  payload_offset: %d, payload_length: %d\n",
               (int)info.payoff, (int)info.paylen);
    }
    if (info.comp == 2) {
        vga_puts("  payload: XZ at file offset ");
        krt_put_hex32(info.comp_off);
        vga_putc('\n');
    } else if (info.comp == 1) {
        vga_puts("  payload: gzip at file offset ");
        krt_put_hex32(info.comp_off);
        vga_putc('\n');
    } else {
        vga_puts("  payload: no compression magic in the first 512 bytes\n");
    }

    vga_puts("  bootinfo: OK - header valid\n");

    /* The 1 MB collision (design doc §4.2) is resolved in M7:
       MxnOS is now linked at 0x200000, so code32_start 0x100000
       is free for Linux. */
    if (info.code32 == 0x100000) {
        vga_puts("  NOTE: code32_start is 0x00100000 - the 1 MB collision is resolved: MxnOS is linked at 0x00200000 now (M7)\n");
    }
}

/* ------------------------------------------------------------------ */
/* M7 — the hand-off. Copy the setup and the protected-mode kernel   */
/* to their load addresses, build boot_params + e820 + command line,  */
/* load the GDT, and jump. This function never returns on success:    */
/* after the jump, Linux owns the machine. On any failed check it     */
/* prints exactly what failed and returns to the shell instead — a    */
/* bootloader must never jump to a kernel it has not verified.        */
/*                                                                    */
/* M7b adds the initramfs: rd_addr/rd_size are the GRUB module        */
/* ("initramfs"); rd_size 0 means no module was loaded, and the      */
/* boot goes ahead exactly as in M7 (Linux then panics with no       */
/* init — the warning is printed, not hidden).                        */
/* ------------------------------------------------------------------ */

/* Does the Multiboot memory map cover [base, base+len) as
   available RAM (type 1)? Used for the decompressed kernel
   range (M7) and the initramfs range (M7b). */
static int bl_range_covered(unsigned int mmap_addr, unsigned int mmap_len,
                            unsigned long long base, unsigned long long len) {
    unsigned int mmap_p = mmap_addr, mmap_end = mmap_addr + mmap_len, i = 0;
    while (mmap_p < mmap_end && i < 64) {
        volatile unsigned int *e = (volatile unsigned int *)mmap_p;
        unsigned int esize = e[0];
        unsigned long long ebase = (unsigned long long)e[1] |
                                   ((unsigned long long)e[2] << 32);
        unsigned long long elen = (unsigned long long)e[3] |
                                  ((unsigned long long)e[4] << 32);
        unsigned int type = e[5];
        if (type == 1 && ebase <= base && ebase + elen >= base + len)
            return 1;
        if (esize < 20) break;
        mmap_p += esize + 4;
        i++;
    }
    return 0;
}

void bootload_boot(unsigned int addr, unsigned int size,
                   unsigned int rd_addr, unsigned int rd_size) {
    const unsigned char *img = (const unsigned char *)addr;
    struct bz_info info;
    unsigned int img_size, i;
    unsigned int mmap_addr, mmap_len, mmap_p, mmap_end, e820_n;
    unsigned int ram_top;
    unsigned char *bp = (unsigned char *)BP_BASE;
    struct boot_gdtr gdtr;

    vga_puts("boot: Linux hand-off - bzImage at ");
    krt_put_hex32(addr);
    printf(" (%d bytes)\n", (int)size);

    if (bl_parse(img, size, &info) != 0) {
        printf("boot: FAIL - %s (not jumping)\n", bl_fail_why);
        return;
    }
    if (info.code32 != 0x100000) {
        vga_puts("boot: FAIL - code32_start is not 0x100000 (this loader only boots the standard address)\n");
        return;
    }
    if (info.comp != 2) {
        vga_puts("boot: FAIL - payload is not XZ (this kernel was built XZ-only; its stub cannot decompress anything else)\n");
        return;
    }
    if (info.payoff + info.paylen > size) {
        vga_puts("boot: FAIL - payload runs past the end of the module\n");
        return;
    }

    /* The decompressed kernel runs at pref_address and needs
       init_size bytes there. Both must fit in RAM, and the e820
       map we hand Linux must cover that range as available RAM. */
    if (krt_mem_upper_kb() == 0) {
        vga_puts("boot: FAIL - no memory size from Multiboot (cannot check the kernel fits)\n");
        return;
    }
    ram_top = 0x100000 + krt_mem_upper_kb() * 1024;
    if ((unsigned long long)info.pref + info.init_size > ram_top) {
        vga_puts("boot: FAIL - decompressed kernel does not fit in RAM\n");
        return;
    }
    if (!krt_get_mmap(&mmap_addr, &mmap_len)) {
        vga_puts("boot: FAIL - no memory map from Multiboot (cannot build e820)\n");
        return;
    }
    if (!bl_range_covered(mmap_addr, mmap_len, info.pref, info.init_size)) {
        vga_puts("boot: FAIL - e820 map does not cover the decompressed kernel range as available RAM\n");
        return;
    }

    /* M7b: the initramfs. It must fit in RAM and the e820 map
       must cover its destination as available RAM — the same
       checks as the kernel range. The copy goes to a fixed
       address (32 MB) instead of leaving the archive where
       GRUB put it, so the boot log says exactly where Linux's
       first program lives. */
    if (rd_size > 0) {
        if ((unsigned long long)INITRD_ADDR + rd_size > ram_top) {
            vga_puts("boot: FAIL - initramfs does not fit in RAM\n");
            return;
        }
        if (!bl_range_covered(mmap_addr, mmap_len, INITRD_ADDR, rd_size)) {
            vga_puts("boot: FAIL - e820 map does not cover the initramfs range as available RAM\n");
            return;
        }
        printf("boot: initramfs %d bytes -> 0x02000000\n", (int)rd_size);
    } else {
        vga_puts("boot: no initramfs module - Linux will panic with no init (M7 behaviour)\n");
    }

    img_size = size - info.setup_bytes;
    printf("boot: setup %d bytes -> 0x00090000, kernel %d bytes -> 0x00100000\n",
           (int)info.setup_bytes, (int)img_size);
    vga_puts("boot: decompressed kernel will run at ");
    krt_put_hex64((unsigned int)(info.pref >> 32), (unsigned int)info.pref);
    printf(" (%d bytes, e820 covers it)\n", (int)info.init_size);

    /* 1. The setup (16,384 bytes) to 0x90000. */
    bl_memmove(BP_BASE, addr, info.setup_bytes);
    /* 2. The protected-mode kernel (the self-extracting stub plus
       the XZ stream) to 0x100000. The stub decompresses itself
       after the jump — MxnOS moves the compressed bytes, exactly
       like GRUB does. */
    bl_memmove(0x100000, addr + info.setup_bytes, img_size);
    /* 2b. M7b: the initramfs to its fixed address (32 MB). */
    if (rd_size > 0)
        bl_memmove(INITRD_ADDR, rd_addr, rd_size);

    /* 3. boot_params: the first 4 KB at 0x90000. Zero everything
       except the setup header (0x1F1..0x26C), which the setup
       copy already put there, then fill the loader fields. */
    memset(bp, 0, BP_HDR_OFF);
    memset(bp + BP_HDR_OFF + BP_HDR_LEN, 0, BP_SIZE - (BP_HDR_OFF + BP_HDR_LEN));
    bp[BZ_TYPE_OFF] = 0xFF;              /* unknown bootloader */
    bp[BZ_LOADFLAGS_OFF] |= 0x80;        /* CAN_USE_HEAP */
    bl_put_u16(bp, BZ_HEAPEND_OFF, 0xDE00);   /* heap_end 0xE000 - 0x200 */
    bl_put_u32(bp, BZ_CMDLINE_OFF, BP_CMDLINE_ADDR);
    /* M7b: the initramfs — ramdisk_image / ramdisk_size point
       Linux at the archive MxnOS copied to 32 MB. The fields
       are 0 (from the header copy) when there is no module,
       which is exactly the M7 case. initrd_addr_max needs no
       setting: the header itself carries 0x7FFFFFFF there. */
    if (rd_size > 0) {
        bl_put_u32(bp, BZ_RAMDISK_IMG_OFF, INITRD_ADDR);
        bl_put_u32(bp, BZ_RAMDISK_SZ_OFF, rd_size);
    }
    /* Command line: the kernel prints to serial. The file also has
       console=ttyS0 baked in, but a supplied command line is what
       the kernel actually uses, so pass it explicitly. init=/init
       (M7b) names the first program explicitly — the kernel
       would default to /init anyway, but saying it is honest
       about what the initramfs holds. */
    {
        const char *cmd = "console=ttyS0 init=/init";
        unsigned char *dst = (unsigned char *)BP_CMDLINE_ADDR;
        unsigned int ci = 0;
        while (cmd[ci] != 0) { dst[ci] = (unsigned char)cmd[ci]; ci++; }
        dst[ci] = 0;
    }

    /* 4. e820: copy the Multiboot memory map into boot_params.
       The types match one-to-one (1 = available, 2 = reserved,
       3 = ACPI reclaimable, 4 = ACPI NVS, 5 = bad RAM). */
    e820_n = 0;
    mmap_p = mmap_addr;
    mmap_end = mmap_addr + mmap_len;
    i = 0;
    while (mmap_p < mmap_end && i < 64 && e820_n < E820_MAX) {
        volatile unsigned int *e = (volatile unsigned int *)mmap_p;
        unsigned int esize = e[0];
        unsigned long long base = (unsigned long long)e[1] |
                                  ((unsigned long long)e[2] << 32);
        unsigned long long len = (unsigned long long)e[3] |
                                 ((unsigned long long)e[4] << 32);
        unsigned int type = e[5];
        unsigned char *ent = bp + BP_E820_TABLE + e820_n * 20;
        bl_put_u64(ent, 0, base);
        bl_put_u64(ent, 8, len);
        bl_put_u32(ent, 16, type);
        e820_n++;
        if (esize < 20) break;
        mmap_p += esize + 4;
        i++;
    }
    bp[BP_E820_ENTRIES] = (unsigned char)e820_n;
    printf("boot: boot_params at 0x00090000, cmdline at 0x0009e000, e820: %d entries\n",
           (int)e820_n);

    /* 5. The jump. This never returns. */
    vga_puts("boot: jumping to Linux at 0x00100000 - MxnOS is done, Linux owns the machine now\n");
    gdtr.limit = 31;
    gdtr.base = (unsigned int)boot_gdt;
    boot_linux_jump(info.code32, BP_BASE, &gdtr);

    /* Reached only if the jump somehow returned — it must not. */
    vga_puts("boot: FAIL - the jump returned (this must never happen)\n");
}
