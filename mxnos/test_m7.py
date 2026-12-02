#!/usr/bin/env python3
"""test_m7.py — prove the M7 Linux hand-off: MxnOS boots Linux.

The bzImage is Linux 7.3.7-mxnos-tiny, 795,136 bytes, 32-bit,
SHA-256 6a977dab771a2bca00dd78673ba24bd5d5254aa613ed5c36454ac1dfd5b7e419.
Its header (verified from the file, at the TRUE offsets — see
test_m6.py for the M6 offset correction): code32_start 0x100000,
protocol 2.15, LOAD_HIGH set, relocatable 0, pref_address
0x1000000 (16 MB), init_size 3,612,672, XZ payload at 0x4079.

What M7 does (the hand-off in bootload.c):
  - resolves the 1 MB collision by moving MxnOS itself to
    0x200000 (linker.ld) — the kernel is not relocatable, so
    Linux keeps 0x100000;
  - copies the setup (16,384 bytes) to 0x90000 and the
    protected-mode kernel (778,752 bytes) to 0x100000;
  - builds boot_params at 0x90000 (zero page + setup header +
    type_of_loader, CAN_USE_HEAP, heap_end_ptr, cmd_line_ptr),
    the command line "console=ttyS0" at 0x9E000, and the e820
    map from GRUB's Multiboot memory map;
  - loads a GDT (__BOOT_CS 0x10, __BOOT_DS 0x18) and jumps to
    0x100000 with ESI=0x90000, EBP=EDI=EBX=0 (32-bit protocol).
  The kernel's own stub then decompresses the XZ payload and
  runs at pref_address 0x1000000. MxnOS does NOT decompress XZ
  itself (design doc section 2.4) — it moves the compressed
  bytes, like GRUB does.

Part A (host): run the compiled host binary with "boot linux"
on stdin. On the host there is no GRUB and no bzImage module,
so it must honestly say "boot linux: no Multiboot info on
host" — and the shell must still work around it.

Part B (QEMU): build the ISO (which carries the dummy module
AND the bzImage module — see build.sh and grub.cfg), boot it,
and type real commands through the monitor:
  1. "boot linux" + Enter (the hand-off — never returns)
Then poll the serial log for up to 30 s. The proof is the
Linux kernel's own first line in the serial log:
  "Linux version 7.3.7-mxnos-tiny"
That line — and only that line — proves the hand-off worked.
Before it, the log must also show MxnOS's own pre-jump lines
("boot: Linux hand-off", "boot: jumping to Linux") and the
usual boot lines ("Multiboot: magic OK", allocator 9/9 PASS).

With no initrd and no root filesystem the kernel then panics
("No working init found") — that is EXPECTED and fine, not a
failure: the success criterion is the version line, and the
panic line is checked only as the expected aftermath. If the
jump were wrong, there would be no version line at all — just
a hang or a triple fault.

Then the regression: test_m3.py + test_m4.py + test_m4b.py +
test_m5.py + test_m6.py must all still exit 0.

Usage: ./test_m7.py   (it runs ./build.sh itself)
Exit 0 = proof passed. Exit 1 = something did not work.
"""

import hashlib
import os
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
MON_SOCK = "/tmp/m7-mon"
SERIAL_LOG = os.path.join(HERE, "m7-serial.log")
SHOT_PPM = os.path.join(HERE, "m7-shot.ppm")
DUMMY = os.path.join(HERE, "dummy.bin")
BZIMAGE = os.path.join(HERE, "bzImage")
BZIMAGE_SHA256 = (
    "6a977dab771a2bca00dd78673ba24bd5d5254aa613ed5c36454ac1dfd5b7e419"
)
BZIMAGE_SIZE = 795136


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
    print("== ./build.sh (shell kernel + dummy + bzImage ISO) ==")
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
    print("OK: bzImage SHA-256 matches 6a977dab...")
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
        print("== waiting up to 30s for Linux to print its version line ==")
        found = False
        for _ in range(30):
            time.sleep(1)
            if os.path.exists(SERIAL_LOG):
                with open(SERIAL_LOG, "r", errors="replace") as f:
                    if "Linux version 7.3.7-mxnos-tiny" in f.read():
                        found = True
                        break
        print("== Linux version line %s ==" % ("seen" if found else "NOT seen"))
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
        ("MxnOS v0.1 - kernel M7", "M7 version line"),
        ("boot: Linux hand-off - bzImage at 0x", "hand-off started"),
        ("boot: setup 16384 bytes -> 0x00090000, kernel 778752 bytes -> 0x00100000",
         "setup + kernel copied to their load addresses"),
        ("boot: decompressed kernel will run at 0x0000000001000000",
         "decompressed kernel target is pref_address 16 MB"),
        ("boot: boot_params at 0x00090000, cmdline at 0x0009e000, e820:",
         "boot_params + cmdline + e820 built"),
        ("boot: jumping to Linux at 0x00100000", "the jump happened"),
        ("Linux version 7.3.7-mxnos-tiny", "LINUX BOOTED - its own first line"),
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
    # The version line must come after the jump line.
    order = ["boot: jumping to Linux at 0x00100000",
             "Linux version 7.3.7-mxnos-tiny"]
    positions = [log.find(t) for t in order]
    if all(p >= 0 for p in positions) and positions == sorted(positions):
        print("OK: Linux printed its version line after the jump")
    else:
        print("FAIL: version line not after the jump: %s" % positions)
        ok = False
    # Expected aftermath (no initrd, no rootfs): the kernel panics
    # because there is no init. That is the design, not a failure.
    if "No working init found" in log or "Kernel panic" in log:
        print("OK: expected aftermath — kernel panicked with no init "
              "(no initrd/rootfs by design)")
    else:
        print("NOTE: no panic line yet in the log (the kernel may "
              "still have been booting when QEMU was stopped) — "
              "not a failure, the version line is the proof")
    if ok:
        print("M7 QEMU PROOF OK — MxnOS booted Linux 7.3.7-mxnos-tiny.")
        return True
    print("M7 QEMU PROOF FAILED — see the log above.")
    return False


def run_regression():
    print("== regression: test_m3.py + test_m4.py + test_m4b.py + "
          "test_m5.py + test_m6.py ==")
    for t in ("./test_m3.py", "./test_m4.py", "./test_m4b.py",
              "./test_m5.py", "./test_m6.py"):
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
    print("M7 PROOF OK — host + QEMU, regression passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
