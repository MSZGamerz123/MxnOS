#!/usr/bin/env python3
"""build_boot_img.py — assemble the MxnOS boot disk image.

Layout (LBAs come from build_bootloader.sh, computed from the real
file sizes every build):
    LBA 0            boot.bin (the 512-byte MBR stage 1)
    LBA 1..32        stage2.bin, padded to 32 sectors
    LBA BZ_LBA..     bzImage
    LBA RD_LBA..     initramfs.cpio

Checks: boot.bin is 512 bytes with the 0x55AA signature, stage2.bin
fits in its sectors, and the final image size is exactly the sum of
its parts. The image is a plain raw hard-disk image for
`qemu-system-i386 -hda mxnos-boot.img`.
"""

import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SECTOR = 512


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage2-sectors", type=int, default=32)
    ap.add_argument("--bz-lba", type=int, required=True)
    ap.add_argument("--rd-lba", type=int, required=True)
    args = ap.parse_args()

    boot = open(os.path.join(HERE, "boot.bin"), "rb").read()
    if len(boot) != SECTOR:
        print("FAIL: boot.bin must be 512 bytes, got %d" % len(boot))
        return 1
    if boot[510] != 0x55 or boot[511] != 0xAA:
        print("FAIL: boot.bin has no 0x55AA signature")
        return 1

    stage2 = open(os.path.join(HERE, "stage2.bin"), "rb").read()
    if len(stage2) > args.stage2_sectors * SECTOR:
        print("FAIL: stage2.bin (%d bytes) exceeds %d sectors"
              % (len(stage2), args.stage2_sectors))
        return 1
    stage2_padded = stage2 + b"\x00" * (
        args.stage2_sectors * SECTOR - len(stage2))

    bz = open(os.path.join(HERE, "bzImage"), "rb").read()
    rd = open(os.path.join(HERE, "initramfs.cpio"), "rb").read()
    if len(bz) % SECTOR or len(rd) % SECTOR:
        print("FAIL: bzImage / initramfs must be whole sectors")
        return 1
    if args.bz_lba != 1 + args.stage2_sectors:
        print("FAIL: bzImage LBA %d does not follow stage 2" % args.bz_lba)
        return 1
    if args.rd_lba != args.bz_lba + len(bz) // SECTOR:
        print("FAIL: initramfs LBA %d does not follow the bzImage"
              % args.rd_lba)
        return 1

    img = boot + stage2_padded + bz + rd
    out = os.path.join(HERE, "mxnos-boot.img")
    with open(out, "wb") as f:
        f.write(img)
    print("mxnos-boot.img: %d bytes (%d sectors)" %
          (len(img), len(img) // SECTOR))
    print("  LBA 0: boot sector; LBA 1-%d: stage 2; LBA %d-%d: bzImage; "
          "LBA %d-%d: initramfs" % (
              args.stage2_sectors, args.bz_lba,
              args.bz_lba + len(bz) // SECTOR - 1, args.rd_lba,
              args.rd_lba + len(rd) // SECTOR - 1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
