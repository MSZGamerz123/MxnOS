#!/bin/bash
# build_initramfs.sh — build the M7b initramfs (the first program
# Linux runs under MxnOS).
#
# What it does:
#   1. Compiles init.c into a static 32-bit binary (./init).
#      Static, because there is no dynamic loader in the
#      initramfs; 32-bit, because the kernel is 32-bit.
#   2. Builds gen_init_cpio from the kernel source tree
#      (usr/gen_init_cpio.c) if it is not already built. The
#      kernel's own tool writes the cpio archive, including the
#      /dev/console device node — no root needed, no cpio
#      package needed.
#   3. Writes initramfs.cpio (UNCOMPRESSED newc cpio):
#        /dev/console  — char device 5,1 (the serial console;
#                        the kernel opens it for init's
#                        stdin/stdout/stderr. No devtmpfs in
#                        this kernel, so the node must be in
#                        the archive itself.)
#        /init         — the static init program (mode 0755).
#      Uncompressed on purpose: the kernel has RD_GZIP, but
#      uncompressed needs no decompressor at all, and the
#      archive is tiny (the init binary is ~700 KB, mostly
#      static glibc).
#
# The archive is a build artifact, never pushed to GitHub
# (like bzImage and dummy.bin). build.sh runs this script
# every time, so the initramfs is always fresh — and fails
# loudly if any step fails.
#
# Usage: ./build_initramfs.sh
# Needs: gcc (with -m32 + static libc: gcc-multilib,
# libc6-dev-i386), the kernel source tree at
# ~/workspace/linux-tiny/linux-7.3.7 (for gen_init_cpio.c).

set -e
cd "$(dirname "$0")"

echo "== 1. init.c -> static 32-bit init =="
gcc -m32 -static -O2 -Wall -o init init.c
# Deterministic archive: gen_init_cpio stores init's mtime in the
# cpio entry, and init is rebuilt on every run, so without this the
# archive SHA would drift on every build even though the bytes are
# identical. A fixed mtime (epoch 0) makes initramfs.cpio
# byte-identical across rebuilds — the SHA in the docs stays true.
touch -d @0 init
file init
echo "OK: init is $(stat -c%s init) bytes, static 32-bit"

echo "== 2. gen_init_cpio (from the kernel tree) =="
GEN_INIT_CPIO=~/workspace/linux-tiny/linux-7.3.7/usr/gen_init_cpio
if [ ! -x "$GEN_INIT_CPIO" ]; then
    gcc -O2 -o "$GEN_INIT_CPIO" \
        ~/workspace/linux-tiny/linux-7.3.7/usr/gen_init_cpio.c
fi
echo "OK: gen_init_cpio at $GEN_INIT_CPIO"

echo "== 3. initramfs.cpio (uncompressed newc) =="
cat > initramfs.list <<'EOF'
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
file /init ./init 0755 0 0
EOF
"$GEN_INIT_CPIO" -o initramfs.cpio initramfs.list
echo "OK: initramfs.cpio is $(stat -c%s initramfs.cpio) bytes"
python3 - <<'PYEOF'
# Verify the archive parses as newc cpio and holds exactly the
# three entries we asked for — no silent corruption.
import sys
d = open("initramfs.cpio", "rb").read()
pos, names = 0, []
while pos + 110 <= len(d):
    if d[pos:pos+6] != b"070701":
        print("FAIL: bad cpio magic at offset %d" % pos)
        sys.exit(1)
    h = d[pos:pos+110].decode("ascii")
    namesize = int(h[94:102], 16)
    filesize = int(h[54:62], 16)
    name = d[pos+110:pos+110+namesize-1].decode()
    names.append(name)
    # newc padding: header (110) + filename pads to a multiple of 4
    # as one unit, then the file data pads to a multiple of 4.
    name_field = ((110 + namesize + 3) & ~3) - 110
    data_field = (filesize + 3) & ~3
    pos += 110 + name_field + data_field
    if name == "TRAILER!!!":
        break
print("OK: cpio entries: %s" % names)
# (gen_init_cpio stores names without the leading slash — the
# kernel's unpacker treats them as relative to the rootfs root,
# so 'init' in the archive becomes /init. That is correct.)
want = ["dev", "dev/console", "init", "TRAILER!!!"]
if names != want:
    print("FAIL: expected %s, got %s" % (want, names))
    sys.exit(1)
print("OK: initramfs.cpio verified — /dev/console node + /init present")
PYEOF
echo "INITRAMFS BUILD OK — initramfs.cpio ready for grub.cfg."
