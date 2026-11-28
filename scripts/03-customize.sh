#!/usr/bin/env bash
# 03-customize.sh — HOST side. Mounts the chroot binds, runs customize-inner.sh
# inside work/edit/, then unmounts. Needs sudo (mount + chroot).
# Run AFTER scripts/02-extract.sh.
set -euo pipefail

cd "$(dirname "$0")/.."
[ -d work/edit ] || { echo "work/edit/ missing. Run scripts/02-extract.sh first."; exit 1; }
[ -x work/edit/mxnos-customize-inner.sh ] || { echo "customize-inner.sh missing in work/edit/. Re-run 02-extract.sh."; exit 1; }

echo "== Binding /dev /proc /sys into the chroot =="
sudo mount --bind /dev work/edit/dev
sudo mount -t proc none work/edit/proc
sudo mount -t sysfs none work/edit/sys
sudo mount -t devpts none work/edit/dev/pts
sudo cp /etc/resolv.conf work/edit/etc/resolv.conf
sudo cp /etc/hosts work/edit/etc/hosts

cleanup() {
    echo "== Unmounting =="
    sudo umount work/edit/dev/pts || true
    sudo umount work/edit/sys || true
    sudo umount work/edit/proc || true
    sudo umount work/edit/dev || true
}
trap cleanup EXIT

echo "== Running customize-inner.sh inside the chroot =="
sudo chroot work/edit /mxnos-customize-inner.sh

echo "OK — system customized. Next: sudo ./scripts/04-repack.sh"
