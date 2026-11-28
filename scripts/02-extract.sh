#!/usr/bin/env bash
# 02-extract.sh — extract the Mint ISO and unpack its SquashFS filesystem.
# Run from ~/workspace/mxnos-mint/. Needs: xorriso, squashfs-tools (unsquashfs).
# No root needed for extraction itself (xorriso + unsquashfs run as user).
set -euo pipefail

cd "$(dirname "$0")/.."
ISO="linuxmint-22.3-cinnamon-64bit.iso"

command -v xorriso >/dev/null || { echo "Missing xorriso. Install it first."; exit 1; }
command -v unsquashfs >/dev/null || { echo "Missing unsquashfs. Run: sudo apt install squashfs-tools"; exit 1; }
[ -f "$ISO" ] || { echo "ISO not found. Run scripts/01-download-verify.sh first."; exit 1; }

mkdir -p work/iso work/edit

echo "== Extracting ISO contents to work/iso/ =="
xorriso -osirrox on -indev "$ISO" -extract / work/iso
ls work/iso/casper/

echo "== Unpacking filesystem.squashfs to work/edit/ (takes a few minutes) =="
rm -rf work/edit
unsquashfs -d work/edit work/iso/casper/filesystem.squashfs

echo "== Staging MxnOS files into the unpacked system =="
cp -r files/etc-mxnos/* work/edit/ 2>/dev/null || true
cp files/packages.txt work/edit/mxnos-packages.txt
cp scripts/customize-inner.sh work/edit/mxnos-customize-inner.sh
chmod +x work/edit/mxnos-customize-inner.sh

echo "OK — extracted system is at work/edit/ (root of the future MxnOS)."
echo "Next: sudo ./scripts/03-customize.sh"
