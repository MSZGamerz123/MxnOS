#!/usr/bin/env python3
"""test_init.py — prove the M7b initramfs: Linux runs its first
program instead of panicking.

The bzImage is Linux 7.3.7-mxnos-tiny, 852,480 bytes, 32-bit,
SHA-256 92333d87477c4e8e6539bd8686b4ab583c8813d8ae1c8691c0dd0d78cc82464a
(rebuilt 2 Dec 2026 with CONFIG_BLK_DEV_INITRD=y — the M7 kernel
had initrd support off, so this is a new kernel build, not the
M7 one — and rebuilt a second time the same day with
CONFIG_BINFMT_ELF=y, which tinyconfig had also left off; without
it the kernel cannot execute any ELF binary, so /init failed
with ENOEXEC). Its header, unchanged where it matters:
code32_start 0x100000, protocol 2.15, LOAD_HIGH set,
relocatable 0, pref_address 0x1000000 (16 MB), init_size
3,756,032, XZ payload at 0x4079. New sizes from the rebuild:
payload_length 819,600,
kernel image 836,096 bytes (852,480 - 16,384 setup).

The initramfs is an uncompressed newc cpio archive
(initramfs.cpio, built fresh by build_initramfs.sh): /dev/console
(char 5,1 — the kernel has no devtmpfs, so the node must be in
the archive) and /init, a static 32-bit C program (init.c) that
prints "Hello from MxnOS init" and runs a tiny command loop
(hello / poweroff). It never exits — PID 1 exiting would panic
the kernel.

What M7b does (the hand-off in bootload.c, on top of M7):
  - GRUB loads the initramfs as a third Multiboot module
    ("initramfs", see grub.cfg);
  - MxnOS copies it to a fixed address, 0x02000000 (32 MB —
    clear of the decompressed kernel at 16 MB + init_size and
    of MxnOS at 2 MB), after checking the e820 map covers that
    range as available RAM, the same way it checks the kernel
    range;
  - boot_params gets ramdisk_image (0x218) = 0x02000000 and
    ramdisk_size (0x21C) = the archive size, and the command
    line gains "init=/init";
  - the kernel relocates the initrd itself during early boot
    and runs /init (it prints "Run /init as init process").
  MxnOS does NOT decompress anything here either — the cpio is
  uncompressed, and the kernel unpacks it.

Part A (host): run the compiled host binary with "boot linux"
on stdin. On the host there is no GRUB and no bzImage module,
so it must honestly say "boot linux: no Multiboot info on
host" — and the shell must still work around it.

Part B (QEMU): build the ISO (which carries the dummy module,
the bzImage module AND the initramfs module — see build.sh and
grub.cfg), boot it, and type real commands through the monitor:
  1. "boot linux" + Enter (the hand-off — never returns)
Then poll the serial log for up to 45 s. The proof is the
init's own banner in the serial log:
  "Hello from MxnOS init"
— and the ABSENCE of the M7 panic:
  "No working init found" must NOT appear, and neither must
  "Kernel panic". Before the banner, the log must show the
  kernel's own "Run /init as init process" line and MxnOS's
  "boot: initramfs ... -> 0x02000000" line, and the "init> "
  prompt after the banner proves the command loop is alive.

Then the regression: test_m3.py + test_m4.py + test_m4b.py +
test_m5.py + test_m6.py + test_m7.py must all still exit 0.

Usage: ./test_init.py   (it runs ./build.sh itself)
Exit 0 = proof passed. Exit 1 = something did not work.
"""

import hashlib
import os
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
MON_SOCK = "/tmp/init-mon"
SERIAL_LOG = os.path.join(HERE, "init-serial.log")
SHOT_PPM = os.path.join(HERE, "init-shot.ppm")
DUMMY = os.path.join(HERE, "dummy.bin")
BZIMAGE = os.path.join(HERE, "bzImage")
BZIMAGE_SHA256 = (
    "92333d87477c4e8e6539bd8686b4ab583c8813d8ae1c8691c0dd0d78cc82464a"
)
BZIMAGE_SIZE = 852480
INITRAMFS = os.path.join(HERE, "initramfs.cpio")


def mon_send(sock, cmd, wait=1.0):
    sock.sendall((cmd + "\n").encode())
    time.sleep(wait)
    out = b""
    sock.settimeout(0.5)
    try:
        while True:
            chunk = sock.recv(4096)
            if not chunk:
                break
            out += chunk
            if b"(qemu)" in out:
                break
    except socket.timeout:
        pass
    return out.decode(errors="replace")


def run_build():
    print("== ./build.sh (shell kernel + dummy + bzImage + initramfs ISO) ==")
    b = subprocess.run(["./build.sh"], cwd=HERE,
                       capture_output=True, text=True)
    print(b.stdout[-1500:])
    if b.returncode != 0:
        print("FAIL: ./build.sh exited %d" % b.returncode)
        print(b.stderr)
        return False
    print("OK: build.sh exit 0")
    size = os.path.getsize(DUMMY)
    print("OK: dummy.bin is %d bytes" % size)
    if size != 256:
        print("FAIL: dummy.bin must be exactly 256 bytes, got %d" % size)
        return False
    if not os.path.exists(BZIMAGE):
        print("FAIL: bzImage is missing")
        return False
    size = os.path.getsize(BZIMAGE)
    print("OK: bzImage is %d bytes" % size)
    if size != BZIMAGE_SIZE:
        print("FAIL: bzImage must be %d bytes, got %d"
              % (BZIMAGE_SIZE, size))
        return False
    with open(BZIMAGE, "rb") as f:
        digest = hashlib.sha256(f.read()).hexdigest()
    if digest != BZIMAGE_SHA256:
        print("FAIL: bzImage SHA-256 mismatch: %s" % digest)
        return False
    print("OK: bzImage SHA-256 matches 92333d87...")
    if not os.path.exists(INITRAMFS):
        print("FAIL: initramfs.cpio is missing")
        return False
    size = os.path.getsize(INITRAMFS)
    print("OK: initramfs.cpio is %d bytes" % size)
    with open(INITRAMFS, "rb") as f:
        head = f.read(6)
    if head != b"070701":
        print("FAIL: initramfs.cpio is not a newc cpio archive")
        return False
    print("OK: initramfs.cpio has newc cpio magic")
    return True


def run_host_part():
    print("== Part A: host binary — boot linux with no GRUB ==")
    r = subprocess.run(
        ["./kernel.host"], cwd=HERE, input="boot linux\nexit\n",
        capture_output=True, text=True)
    print(r.stdout)
    if r.returncode != 0:
        print("FAIL: kernel.host exited %d" % r.returncode)
        return False
    ok = True
    for text, what in [
        ("boot linux: no Multiboot info on host", "boot linux stub"),
        ("MxnOS says goodbye.", "shell still exits after the stub"),
    ]:
        if text in r.stdout:
            print("OK: host %s ('%s')" % (what, text))
        else:
            print("FAIL: host missing %s ('%s')" % (what, text))
            ok = False
    return ok


def run_qemu_part():
    for f in (MON_SOCK, SERIAL_LOG, SHOT_PPM):
        if os.path.exists(f):
            os.remove(f)
    rd_size = os.path.getsize(INITRAMFS)
    print("== Part B: booting mxnos.iso in QEMU ==")
    qemu = subprocess.Popen(
        ["qemu-system-i386",
         "-cdrom", os.path.join(HERE, "mxnos.iso"),
         "-serial", "file:" + SERIAL_LOG,
         "-display", "none",
         "-monitor", "unix:" + MON_SOCK + ",server,nowait"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for _ in range(50):
            if os.path.exists(MON_SOCK):
                break
            time.sleep(0.1)
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.connect(MON_SOCK)
        mon_send(sock, "", wait=0.5)
        print("== waiting 6s for the kernel to reach the prompt ==")
        time.sleep(6)
        print("== typing 'boot linux' + Enter ==")
        mon_send(sock, "sendkey b-o-o-t-spc-l-i-n-u-x-ret", wait=2.0)
        print("== waiting up to 45s for the init banner ==")
        found = False
        for _ in range(45):
            time.sleep(1)
            if os.path.exists(SERIAL_LOG):
                with open(SERIAL_LOG, "r", errors="replace") as f:
                    if "Hello from MxnOS init" in f.read():
                        found = True
                        break
        print("== init banner %s ==" % ("seen" if found else "NOT seen"))
        time.sleep(3)
        mon_send(sock, "screendump " + SHOT_PPM, wait=1.0)
        mon_send(sock, "quit", wait=1.0)
        sock.close()
    finally:
        try:
            qemu.wait(timeout=10)
        except subprocess.TimeoutExpired:
            qemu.kill()
            qemu.wait()

    print("== serial log ==")
    with open(SERIAL_LOG, "r", errors="replace") as f:
        log = f.read()
    print(log)
    print("== checks ==")
    ok = True
    for text, what in [
        ("Multiboot: magic OK", "GRUB hand-off reached the kernel"),
        ("M4 allocator self-test: 9/9 PASS", "allocator still 9/9"),
        ("MxnOS v0.1 - kernel M7b", "M7b version line"),
        ("boot: Linux hand-off - bzImage at 0x", "hand-off started"),
        ("boot: setup 16384 bytes -> 0x00090000, kernel 836096 bytes -> 0x00100000",
         "setup + kernel copied to their load addresses"),
        ("boot: initramfs %d bytes -> 0x02000000" % rd_size,
         "initramfs copied to 32 MB"),
        ("boot: decompressed kernel will run at 0x0000000001000000",
         "decompressed kernel target is pref_address 16 MB"),
        ("boot: boot_params at 0x00090000, cmdline at 0x0009e000, e820:",
         "boot_params + cmdline + e820 built"),
        ("boot: jumping to Linux at 0x00100000", "the jump happened"),
        ("Linux version 7.3.7-mxnos-tiny", "LINUX BOOTED - its own first line"),
        ("Run /init as init process", "kernel ran /init from the initramfs"),
        ("Hello from MxnOS init", "INIT RAN - the first program"),
        ("MxnOS init: Linux 7.3.7-mxnos-tiny is up", "init status line"),
        ("init> ", "init command loop is alive"),
    ]:
        if text in log:
            print("OK: %s ('%s')" % (what, text))
        else:
            print("FAIL: missing %s ('%s')" % (what, text))
            ok = False
    if "boot: FAIL" in log:
        print("FAIL: 'boot: FAIL' found — a hand-off check refused the jump")
        ok = False
    else:
        print("OK: no boot FAIL line in the log")
    # The M7 panic must be GONE: no "No working init found",
    # no "Kernel panic", no "Attempted to kill init".
    for bad, what in [
        ("No working init found", "the M7 no-init panic"),
        ("Kernel panic", "any kernel panic"),
        ("Attempted to kill init", "init exiting (it must never exit)"),
    ]:
        if bad in log:
            print("FAIL: '%s' found — %s" % (bad, what))
            ok = False
        else:
            print("OK: no '%s' in the log" % bad)
    # The banner must come after the jump and after the version line.
    order = ["boot: jumping to Linux at 0x00100000",
             "Linux version 7.3.7-mxnos-tiny",
             "Hello from MxnOS init"]
    positions = [log.find(t) for t in order]
    if all(p >= 0 for p in positions) and positions == sorted(positions):
        print("OK: init banner came after the jump and the version line")
    else:
        print("FAIL: banner out of order: %s" % positions)
        ok = False
    if ok:
        print("M7b QEMU PROOF OK — Linux ran its first program, "
              "no 'No working init found' panic.")
        return True
    print("M7b QEMU PROOF FAILED — see the log above.")
    return False


def run_regression():
    print("== regression: test_m3.py + test_m4.py + test_m4b.py + "
          "test_m5.py + test_m6.py + test_m7.py ==")
    for t in ("./test_m3.py", "./test_m4.py", "./test_m4b.py",
              "./test_m5.py", "./test_m6.py", "./test_m7.py"):
        r = subprocess.run([t], cwd=HERE, capture_output=True, text=True)
        tail = [ln for ln in r.stdout.splitlines()
                if "PROOF OK" in ln or "FAILED" in ln]
        print("  %s exit %d %s" % (t, r.returncode, tail))
        if r.returncode != 0:
            print("FAIL: %s failed" % t)
            print(r.stdout[-1500:])
            return False
    print("OK: regression passed")
    return True


def main():
    if not run_build():
        return 1
    if not run_host_part():
        return 1
    if not run_qemu_part():
        return 1
    if not run_regression():
        return 1
    print("M7b PROOF OK — host + QEMU, regression passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
