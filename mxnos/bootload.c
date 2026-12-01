/* bootload.c — M6: parse + validate a Linux bzImage setup header.
 *
 * This file only READS and REPORTS. It never jumps to Linux and
 * never copies the kernel anywhere (that is M7). The parser runs
 * on the bzImage GRUB loaded as a module: krt.c finds the module
 * in the Multiboot module list, this file reads its setup header
 * from the module's address in memory (paging is off, so a
 * physical address is the address).
 *
 * Header layout (Linux/x86 Boot Protocol, kernel.org):
 *   0x1F1  setup_sects    (u8)   setup size = (sects+1)*512 (0 means 4)
 *   0x1FE  boot magic     (u16)  must be 0xAA55
 *   0x202  signature      (4)    must be "HdrS"
 *   0x206  protocol       (u16)  0x020F = version 2.15
 *   0x20E  kernel_version pointer (u16) — string at 0x200+ptr
 *   0x211  loadflags      (u8)   bit 0 = LOAD_HIGH (bzImage)
 *   0x214  code32_start   (u32)  32-bit entry address
 *   0x23C  relocatable    (u8)
 *   0x23E  xloadflags     (u16)  bit 0 = 64-bit kernel
 *   0x250  payload_offset (u32)  0x254 payload_length (u32)
 *          (this kernel leaves both zero — see the payload scan)
 *   0x260  pref_address   (u64)
 *   0x268  init_size      (u32)
 *   0x26C  handover_offset (u32)
 *
 * Compression is detected from the payload's own magic bytes,
 * never assumed: the payload starts at (setup_sects+1)*512, and
 * the first 512 bytes there are scanned for the XZ magic
 * (FD 37 7A 58 5A 00) or the gzip magic (1F 8B). This kernel's
 * XZ stream starts 121 bytes into the payload (file offset
 * 0x4079) — the first bytes there are the decompressor's entry
 * code, not the compressed stream.
 *
 * NOTE (verified from the file, 2 Dec 2026 — do not take the
 * old brief's numbers on trust): pref_address is 0x372000
 * (3,612,672), init_size is 776,424. The setup_data field at
 * 0x258 holds 0x1000000 — that is NOT pref_address.
 */
#include "krt.h"

#define BZ_SECTS_OFF     0x1F1
#define BZ_MAGIC_OFF     0x1FE
#define BZ_SIG_OFF       0x202
#define BZ_PROTO_OFF     0x206
#define BZ_VERPTR_OFF    0x20E
#define BZ_LOADFLAGS_OFF 0x211
#define BZ_CODE32_OFF    0x214
#define BZ_RELOC_OFF     0x23C
#define BZ_XLOAD_OFF     0x23E
#define BZ_PAYOFF_OFF    0x250
#define BZ_PAYLEN_OFF    0x254
#define BZ_PREF_OFF      0x260
#define BZ_INIT_OFF      0x268
#define BZ_HANDOVER_OFF  0x26C

#define BZ_MAGIC 0xAA55
#define BZ_PROTO_MIN 0x0202   /* need >= 2.02 for the 32-bit protocol */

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

void bootload_info_print(unsigned int addr, unsigned int size) {
    const unsigned char *img = (const unsigned char *)addr;
    unsigned int magic, sects, setup_bytes, proto, loadflags, code32;
    unsigned int reloc, xload, payoff, paylen, init_size, handover;
    unsigned long long pref;
    unsigned int comp_off = 0, scan_len;
    int comp;
    char ver[65];
    unsigned int vptr, vi;

    vga_puts("bootinfo: bzImage at ");
    krt_put_hex32(addr);
    printf(" (%d bytes)\n", (int)size);

    if (size < 0x280) {
        printf("  bootinfo: FAIL - image too small for a setup header (%d bytes)\n",
               (int)size);
        return;
    }

    /* 1. Boot magic 0xAA55 at 0x1FE. */
    magic = bl_u16(img, BZ_MAGIC_OFF);
    vga_puts("  boot magic: ");
    krt_put_hex32(magic);
    if (magic != BZ_MAGIC) {
        vga_puts(" FAIL - expected 0xaa55\n");
        vga_puts("  bootinfo: FAIL - bad boot magic (expected 0xAA55)\n");
        return;
    }
    vga_puts(" OK\n");

    /* 2. "HdrS" signature at 0x202. */
    if (img[BZ_SIG_OFF] != 'H' || img[BZ_SIG_OFF + 1] != 'd' ||
        img[BZ_SIG_OFF + 2] != 'r' || img[BZ_SIG_OFF + 3] != 'S') {
        vga_puts("  signature: FAIL - expected HdrS\n");
        vga_puts("  bootinfo: FAIL - bad HdrS signature\n");
        return;
    }
    vga_puts("  signature: HdrS OK\n");

    /* 3. Setup size, from setup_sects (0 means 4). */
    sects = img[BZ_SECTS_OFF];
    setup_bytes = (sects ? sects + 1 : 5) * 512;
    printf("  setup_sects: %d (setup %d bytes)\n", (int)sects, (int)setup_bytes);
    if (setup_bytes > size) {
        vga_puts("  bootinfo: FAIL - setup bigger than the module\n");
        return;
    }

    /* 4. Protocol version — need >= 2.02 for the 32-bit protocol. */
    proto = bl_u16(img, BZ_PROTO_OFF);
    printf("  protocol: %d.%d\n", (int)(proto >> 8), (int)(proto & 0xFF));
    if (proto < BZ_PROTO_MIN) {
        vga_puts("  bootinfo: FAIL - protocol too old (need >= 2.02)\n");
        return;
    }

    /* 5. LOAD_HIGH — bit 0 of loadflags: bzImage, not zImage. */
    loadflags = img[BZ_LOADFLAGS_OFF];
    vga_puts("  loadflags: ");
    krt_put_hex32(loadflags);
    if (loadflags & 0x01) {
        vga_puts(" (LOAD_HIGH yes)\n");
    } else {
        vga_puts(" (LOAD_HIGH no)\n");
        vga_puts("  bootinfo: FAIL - LOAD_HIGH not set (zImage, not bzImage)\n");
        return;
    }

    /* 6. 32-bit entry address. */
    code32 = bl_u32(img, BZ_CODE32_OFF);
    vga_puts("  code32_start: ");
    krt_put_hex32(code32);
    vga_putc('\n');
    if (code32 == 0) {
        vga_puts("  bootinfo: FAIL - code32_start is zero\n");
        return;
    }

    /* 7. Kernel version string (pointer at 0x20E, text at 0x200+ptr). */
    vptr = bl_u16(img, BZ_VERPTR_OFF);
    if (0x200 + vptr < size) {
        for (vi = 0; vi < 64 && img[0x200 + vptr + vi] != 0; vi++)
            ver[vi] = (char)img[0x200 + vptr + vi];
        ver[vi] = 0;
    } else {
        ver[0] = 0;
    }
    printf("  kernel: %s\n", ver[0] ? ver : "(version string out of range)");

    /* 8. Relocatable? 64-bit? */
    reloc = img[BZ_RELOC_OFF];
    printf("  relocatable: %s\n", reloc ? "yes" : "no");
    xload = bl_u16(img, BZ_XLOAD_OFF);
    printf("  64-bit kernel: %s\n", (xload & 0x01) ? "yes" : "no");

    /* 9. Preferred address and image size. */
    pref = bl_u64(img, BZ_PREF_OFF);
    vga_puts("  pref_address: ");
    krt_put_hex64((unsigned int)(pref >> 32), (unsigned int)pref);
    vga_putc('\n');
    init_size = bl_u32(img, BZ_INIT_OFF);
    printf("  init_size: %d bytes\n", (int)init_size);

    /* 10. Handover offset — only meaningful if it points inside
       the image; this kernel leaves it unset. */
    handover = bl_u32(img, BZ_HANDOVER_OFF);
    if (handover < init_size) {
        vga_puts("  handover_offset: ");
        krt_put_hex32(handover);
        vga_putc('\n');
    } else {
        vga_puts("  handover_offset: not set by this kernel\n");
    }

    /* 11. Payload fields as the header reports them. */
    payoff = bl_u32(img, BZ_PAYOFF_OFF);
    paylen = bl_u32(img, BZ_PAYLEN_OFF);
    if (payoff == 0 && paylen == 0) {
        vga_puts("  payload_offset: 0, payload_length: 0 (header leaves them zero)\n");
    } else {
        printf("  payload_offset: %d, payload_length: %d\n",
               (int)payoff, (int)paylen);
    }

    /* 12. Compression, from the payload's own magic bytes. */
    scan_len = 512;
    if (setup_bytes + scan_len > size)
        scan_len = (size > setup_bytes) ? size - setup_bytes : 0;
    comp = bl_find_compression(img, setup_bytes, scan_len, &comp_off);
    if (comp == 2) {
        vga_puts("  payload: XZ at file offset ");
        krt_put_hex32(comp_off);
        vga_putc('\n');
    } else if (comp == 1) {
        vga_puts("  payload: gzip at file offset ");
        krt_put_hex32(comp_off);
        vga_putc('\n');
    } else {
        vga_puts("  payload: no compression magic in the first 512 bytes\n");
    }

    vga_puts("  bootinfo: OK - header valid\n");

    /* The 1 MB collision (design doc §4.2): the bzImage's
       protected-mode part wants to load at code32_start, which
       is 0x100000 — exactly where the MxnOS kernel itself is
       linked. Reported here, NOT resolved here; M7 decides. */
    if (code32 == 0x100000) {
        vga_puts("  NOTE: code32_start is 0x00100000, where the MxnOS kernel is linked - 1 MB collision, open issue for M7\n");
    }
}
