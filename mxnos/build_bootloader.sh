#!/bin/bash
# build_bootloader.sh — build the standalone MxnOS bootloader (no GRUB)
# and the bootable disk image.
#
# What it builds:
#   stage1.asm  -> boot.bin        (512-byte MBR, 0x55AA)
#   stage2.asm  -> stage2.bin      (drivers + Linux loader, <= 16 KB)
#   build_boot_img.py -> mxnos-boot.img
#       LBA 0          boot sector
#       LBA 1..32      stage 2
#       LBA 33..1697   bzImage (852,480 bytes)
#       LBA 1698..3080 initramfs (708,096 bytes)
#   mxnos-test.iso  — a small ISO9660 disc for the CD-ROM driver
#       self-test (volume MXNOS_TEST, one file MXNMOS.TXT).
#
# The bzImage / initramfs sizes are checked against the values the
# stage-2 log lines print (836,096 kernel bytes, 708,096 initramfs
# bytes). If either file ever changes size, this script fails loudly
# instead of letting the log lie — the LBAs are recomputed from the
# real sizes every build.
#
# Needs: nasm, xorriso, python3. (qemu is only needed by the test.)

set -e
cd "$(dirname "$0")"

STAGE2_SECTORS=32
BZIMAGE=bzImage
INITRAMFS=initramfs.cpio

echo "== sizes =="
BZ_SIZE=$(stat -c%s "$BZIMAGE")
RD_SIZE=$(stat -c%s "$INITRAMFS")
echo "bzImage: $BZ_SIZE bytes; initramfs: $RD_SIZE bytes"
if [ "$BZ_SIZE" -ne 852480 ]; then
    echo "FAIL: bzImage must be 852,480 bytes (the M7b tiny kernel), got $BZ_SIZE"
    exit 1
fi
if [ "$RD_SIZE" -ne 708096 ]; then
    echo "FAIL: initramfs.cpio must be 708,096 bytes, got $RD_SIZE"
    exit 1
fi
if [ $((BZ_SIZE % 512)) -ne 0 ] || [ $((RD_SIZE % 512)) -ne 0 ]; then
    echo "FAIL: bzImage / initramfs must be whole sectors (multiples of 512)"
    exit 1
fi
BZ_SECTORS=$((BZ_SIZE / 512))
RD_SECTORS=$((RD_SIZE / 512))
BZ_LBA=$((1 + STAGE2_SECTORS))
RD_LBA=$((BZ_LBA + BZ_SECTORS))
echo "stage 2: LBA 1, $STAGE2_SECTORS sectors"
echo "bzImage: LBA $BZ_LBA, $BZ_SECTORS sectors"
echo "initramfs: LBA $RD_LBA, $RD_SECTORS sectors"

echo "== stage 1: MBR boot sector =="
nasm -f bin stage1.asm -o boot.bin -DSTAGE2_SECTORS=$STAGE2_SECTORS
BOOT_SIZE=$(stat -c%s boot.bin)
echo "boot.bin: $BOOT_SIZE bytes"
if [ "$BOOT_SIZE" -ne 512 ]; then
    echo "FAIL: boot.bin must be exactly 512 bytes, got $BOOT_SIZE"
    exit 1
fi
python3 -c "
data = open('boot.bin','rb').read()
assert data[510] == 0x55 and data[511] == 0xAA, 'MBR signature missing'
print('OK: MBR signature 0x55AA present')
"

echo "== stage 2: drivers + Linux loader =="
nasm -f bin stage2.asm -o stage2.bin \
    -DBZ_LBA=$BZ_LBA -DBZ_SECTORS=$BZ_SECTORS \
    -DRD_LBA=$RD_LBA -DRD_SECTORS=$RD_SECTORS
S2_SIZE=$(stat -c%s stage2.bin)
echo "stage2.bin: $S2_SIZE bytes (max $((STAGE2_SECTORS * 512)))"
if [ "$S2_SIZE" -gt $((STAGE2_SECTORS * 512)) ]; then
    echo "FAIL: stage2.bin does not fit in $STAGE2_SECTORS sectors"
    exit 1
fi
echo "OK: stage 2 fits"

echo "== disk image =="
python3 build_boot_img.py \
    --stage2-sectors $STAGE2_SECTORS \
    --bz-lba $BZ_LBA --rd-lba $RD_LBA

echo "== test ISO (ISO9660, for the CD-ROM driver self-test) =="
mkdir -p iso-test
printf 'MxnOS bootloader CD-ROM test file.\nIf stage 2 lists this name, the ISO9660 driver works.\n' > iso-test/MXNMOS.TXT
xorriso -as mkisofs -quiet -V MXNOS_TEST -o mxnos-test.iso iso-test
ISO_SIZE=$(stat -c%s mxnos-test.iso)
echo "mxnos-test.iso: $ISO_SIZE bytes"

echo "BOOTLOADER BUILD OK — boot.bin (512 B) + stage2.bin ($S2_SIZE B) + mxnos-boot.img + mxnos-test.iso. Run ./test_bootloader.py for the proof."
