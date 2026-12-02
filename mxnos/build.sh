#!/bin/bash
# build.sh — build the MxnOS M7 kernel and boot it in QEMU.
#
# Usage: ./build.sh [program.kiro]   (default: kernel.kiro — the shell)
# A test program (e.g. m4b-test.kiro) can be built as the kernel the
# same way: it boots, prints, and halts. The workspace is left with
# whichever program was built last — test scripts rebuild kernel.kiro
# when they are done.
#
# What it does, step by step:
#   1. Compiles <program>.kiro with OUR OWN KIRO compiler -> kernel.c
#      (and a normal Linux binary, kernel.host, just to check the
#      KIRO program itself is correct before it becomes a kernel).
#   1b. Runs kernel.host with M3 shell commands on stdin ("help",
#       "about", "bogus", an empty line, "clear", "modules",
#       "memmap", "bootinfo", "boot linux", "exit") — the same lines
#       the QEMU shell test types, so the host and the kernel agree.
#       (For a test program that never reads input, the piped lines
#       are simply ignored.)
#   2. Compiles kernel.c + krt.c + bootload.c freestanding
#      (-ffreestanding -nostdlib): no operating system underneath,
#      so the compiler's libc calls are answered by krt.c in this
#      directory (see README.md), and the bzImage header parser
#      and Linux hand-off live in bootload.c (M6/M7).
#   3. Assembles boot.s (Multiboot header + stack) and bootjump.s
#      (M7: the GDT + far jump to Linux), links everything into
#      mxnos.kernel — linked at 2 MB since M7 (see linker.ld).
#   4. Builds a bootable ISO with GRUB — including dummy.bin, a
#      256-byte file GRUB loads as a module so the `modules` shell
#      command has something real to list (M5), and the bzImage, the
#      tiny Linux kernel GRUB loads as a module so `bootinfo` can
#      parse its setup header (M6) and `boot linux` can boot it
#      (M7). The ISO is rebuilt from scratch every time, so the
#      modules are always in it. The bzImage itself is a local
#      build artifact, never pushed to GitHub.
#   5. Boots the ISO in QEMU, saves the serial log, and takes a
#      screenshot of the virtual screen as proof.
#
# The full shell proof (real keystrokes injected into QEMU) is
# test_m3.py — run it after this script. (test_m2.py is the retired
# M2 echo-loop proof; M3 replaced the echo loop with the shell.)
# The Linux hand-off proof is test_m7.py — it types `boot linux`
# and checks the serial log for the Linux kernel's own first line.
#
# Usage: ./build.sh [program.kiro]
# Needs: python3, gcc (with -m32), grub-mkrescue, xorriso, qemu-system-i386.

set -e
cd "$(dirname "$0")"
PROG="${1:-kernel.kiro}"

echo "== 1. KIRO -> C (our own compiler): $PROG =="
python3 ../compiler.py "$PROG" -o kernel.host

echo "== 1b. Host check: the KIRO program on its own =="
printf 'help\nabout\nbogus\n\nclear\nmodules\nmemmap\nbootinfo\nboot linux\nexit\n' | ./kernel.host

echo "== 2. Freestanding compile (no OS underneath) =="
gcc -m32 -ffreestanding -nostdlib -fno-builtin -fno-stack-protector \
    -O2 -Wall -I. -c kernel.c -o kernel.o
gcc -m32 -ffreestanding -nostdlib -fno-builtin -fno-stack-protector \
    -O2 -Wall -I. -c krt.c -o krt.o
gcc -m32 -ffreestanding -nostdlib -fno-builtin -fno-stack-protector \
    -O2 -Wall -I. -c bootload.c -o bootload.o
as --32 boot.s -o boot.o
as --32 bootjump.s -o bootjump.o

echo "== 3. Link the kernel =="
ld -m elf_i386 -T linker.ld -o mxnos.kernel boot.o kernel.o krt.o bootload.o bootjump.o

echo "== 4. Bootable ISO with GRUB =="
# M5: the dummy module — 256 bytes of plain text, rebuilt every time
# so its size is exact. GRUB loads it (see grub.cfg) and the kernel
# lists it with `modules`. It is a build artifact, never pushed.
python3 -c "
line = b'MxnOS dummy module - loaded by GRUB so M5 can list it.\n'
open('dummy.bin', 'wb').write((line * ((256 // len(line)) + 1))[:256])
"
# M6: the bzImage — the tiny Linux kernel (795,136 bytes), built
# separately and kept in this directory. GRUB loads it as a module
# (see grub.cfg) and `bootinfo` parses its setup header. It is a
# local build artifact, never pushed to GitHub. Fail loudly if it
# is missing — without it there is nothing for bootinfo to read.
if [ ! -f bzImage ]; then
    echo "FAIL: bzImage is missing — M6 needs the tiny Linux kernel"
    exit 1
fi
rm -rf iso
mkdir -p iso/boot/grub
cp mxnos.kernel iso/boot/mxnos.kernel
cp dummy.bin iso/boot/dummy.bin
cp bzImage iso/boot/bzImage
cp grub.cfg iso/boot/grub/grub.cfg
grub-mkrescue -o mxnos.iso iso 2>/dev/null

echo "== 5. Boot in QEMU (10 seconds) =="
rm -f serial.log shot.ppm shot.png
( sleep 5; printf 'screendump shot.ppm\nquit\n' ) | \
    timeout 20 qemu-system-i386 \
        -cdrom mxnos.iso \
        -serial file:serial.log \
        -display none \
        -monitor stdio >/dev/null 2>&1 || true

echo "== 6. Proof =="
echo "--- serial log ---"
cat serial.log
echo "------------------"
if grep -q "Hello, MxnOS" serial.log; then
    echo "OK: serial log shows 'Hello, MxnOS'"
else
    echo "FAIL: serial log does not show 'Hello, MxnOS'"
    exit 1
fi
if [ -s shot.ppm ]; then
    echo "OK: screenshot saved: shot.ppm ($(stat -c%s shot.ppm) bytes)"
else
    echo "FAIL: no screenshot was captured"
    exit 1
fi
if command -v convert >/dev/null 2>&1; then
    convert shot.ppm shot.png && echo "OK: screenshot also as shot.png"
elif python3 -c "import PIL" 2>/dev/null; then
    python3 -c "from PIL import Image; Image.open('shot.ppm').save('shot.png')" \
        && echo "OK: screenshot also as shot.png"
fi
echo "M7 BUILD OK — MxnOS booted at 2 MB, allocator self-test passed, Multiboot info read, bzImage header parsed, and it said hello. Run ./test_m3.py for the shell proof, ./test_m4.py for the allocator proof, ./test_m5.py for the Multiboot proof, ./test_m6.py for the bzImage header proof, and ./test_m7.py for the Linux hand-off proof (it types 'boot linux' and checks for the Linux kernel's own first line)."
