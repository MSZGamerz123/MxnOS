#!/usr/bin/env bash
# 04-repack-v0.4.sh — rebuild the SquashFS filesystem and the bootable ISO.
# v0.4 = v0.3 with ONE change: the logo swaps from sample #2 to sample #5
# (double-outline hexagon, the user's pick 2026-11-29 11:17 IST), plus
# version strings bumped 0.3 -> 0.4. Same pipeline as 04-repack-v0.3.sh.
# Plymouth initrd NOT rebuilt; icon theme untouched.
# Run AFTER the branding + version-string work. Needs sudo (mksquashfs must
# run as root to preserve file ownership) and: squashfs-tools, xorriso,
# isolinux (for /usr/lib/ISOLINUX/isohdpfx.bin — BIOS boot).
# Output: mxnos-v0.4.iso
set -euo pipefail

cd "$(dirname "$0")/.."
OUT="mxnos-v0.4.iso"

command -v mksquashfs >/dev/null || { echo "Missing mksquashfs. Run: sudo apt install squashfs-tools"; exit 1; }
command -v xorriso >/dev/null || { echo "Missing xorriso."; exit 1; }
[ -d work/edit ] || { echo "work/edit/ missing. Run 02 + 03 first."; exit 1; }
# NOTE (2026-11-28): the squashfs is the OUTPUT of this step, so requiring it
# to pre-exist is wrong — a killed earlier run leaves no file and the check
# would fail forever. Check the other casper boot files instead.
[ -f work/iso/casper/vmlinuz ] || { echo "Original ISO tree missing under work/iso/ (vmlinuz)."; exit 1; }
[ -f work/iso/casper/initrd.lz ] || { echo "Original ISO tree missing under work/iso/ (initrd.lz)."; exit 1; }
[ -f /usr/lib/ISOLINUX/isohdpfx.bin ] || { echo "Missing /usr/lib/ISOLINUX/isohdpfx.bin — run: sudo apt install isolinux"; exit 1; }
[ -f work/iso/boot/grub/efi.img ] || echo "WARNING: work/iso/boot/grub/efi.img missing — UEFI boot entry will be skipped."

echo "== Rebuilding filesystem.squashfs (takes several minutes) =="
# -processors 2 -mem 1G: this VM has ~1.2 GB free RAM; 4 xz threads OOM it.
sudo mksquashfs work/edit work/iso/casper/filesystem.squashfs -noappend -comp gzip -processors 2 -mem 1G

echo "== Regenerating filesystem.manifest from the chroot dpkg database =="
python3 - <<'PYEOF'
import re
pkgs = {}
cur = {}
for line in open('work/edit/var/lib/dpkg/status', errors='replace'):
    line = line.rstrip('\n')
    if line == '':
        if cur.get('Status') == 'install ok installed' and 'Package' in cur and 'Version' in cur:
            pkgs[cur['Package']] = cur['Version']
        cur = {}
    elif ': ' in line:
        k, v = line.split(': ', 1)
        cur[k] = v
if cur.get('Status') == 'install ok installed' and 'Package' in cur and 'Version' in cur:
    pkgs[cur['Package']] = cur['Version']
with open('work/iso/casper/filesystem.manifest', 'w') as f:
    for p in sorted(pkgs):
        f.write(f"{p} {pkgs[p]}\n")
print(f"manifest: {len(pkgs)} installed packages")
PYEOF

echo "== Updating filesystem.size =="
printf "%s" "$(du -sx --block-size=1 work/edit | cut -f1)" > work/iso/casper/filesystem.size

echo "== Rebuilding md5sum.txt for the ISO tree =="
cd work/iso
find . -type f -print0 | xargs -0 md5sum | grep -v "md5sum.txt" | grep -v "isolinux/boot.cat" > md5sum.txt
cd ../..

echo "== Building $OUT with xorriso =="
xorriso -as mkisofs \
  -isohybrid-mbr /usr/lib/ISOLINUX/isohdpfx.bin \
  -c isolinux/boot.cat \
  -b isolinux/isolinux.bin \
  -no-emul-boot -boot-load-size 4 -boot-info-table \
  -eltorito-alt-boot -e boot/grub/efi.img -no-emul-boot -isohybrid-gpt-basdat \
  -V "MxnOS v0.4" \
  -o "$OUT" \
  work/iso

ls -la "$OUT"
echo "OK — $OUT built."
echo "Test it: qemu-system-x86_64 -cdrom $OUT -m 2048 -boot d"
