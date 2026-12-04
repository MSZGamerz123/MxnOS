#!/usr/bin/env python3
"""test_bootloader.py — prove the standalone MxnOS bootloader (no GRUB).

The bootloader is two stages, both built by build_bootloader.sh:
  stage 1 (boot.bin, 512 bytes, 0x55AA) — BIOS loads it at 0x7C00;
      it loads stage 2 with INT 13h and jumps to it.
  stage 2 (stage2.bin) — CPUID, e820 RAM map, A20, protected mode,
      ATA PIO (hard disk) + ATAPI/ISO9660 (CD-ROM) storage drivers,
      PCI scan + e1000 NIC driver (ARP test), then the proven M7b
      Linux hand-off: setup -> 0x90000, kernel -> 0x100000,
      initramfs -> 0x2000000, boot_params + e820 + cmdline, jump.

QEMU boots the disk image directly (no CD boot, no GRUB):
  qemu-system-i386 -hda mxnos-boot.img -cdrom mxnos-test.iso \
      -m 128 -serial file:bootloader-serial.log \
      -netdev user,id=net0 -device e1000,netdev=net0

The proof is the serial log, which must show:
  - the driver self-test: CPU vendor, RAM size, ATA disk found,
    CD-ROM + ISO9660 volume + root entry, PCI NIC found, e1000
    link up, ARP reply from the QEMU gateway (10.0.2.2)
  - the Linux boot: 'Linux version 7.3.7-mxnos-tiny',
    'Run /init as init process', 'Hello from MxnOS init' and the
    'init> ' prompt — and NO 'Kernel panic' / 'No working init found'.
  - the driver lines must come BEFORE the Linux version line
    (they are the bootloader's own work, not Linux's).

Then the regression: test_m3.py + test_m4.py + test_m4b.py +
test_m5.py + test_m6.py + test_m7.py + test_init.py must all still
exit 0 — the M1-M7b kernel is untouched by this work.

Usage: ./test_bootloader.py
Exit 0 = proof passed. Exit 1 = something did not work.
"""

import os
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
MON_SOCK = "/tmp/boot-mon"
SERIAL_LOG = os.path.join(HERE, "bootloader-serial.log")
SHOT_PPM = os.path.join(HERE, "bootloader-shot.ppm")
BOOT_BIN = os.path.join(HERE, "boot.bin")
STAGE2_BIN = os.path.join(HERE, "stage2.bin")
IMG = os.path.join(HERE, "mxnos-boot.img")
TEST_ISO = os.path.join(HERE, "mxnos-test.iso")

EXPECTED_IMG_SIZE = (1 + 32 + 1665 + 1383) * 512  # 1,577,472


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
    print("== ./build_bootloader.sh ==")
    b = subprocess.run(["./build_bootloader.sh"], cwd=HERE,
                       capture_output=True, text=True)
    print(b.stdout[-2000:])
    if b.returncode != 0:
        print("FAIL: ./build_bootloader.sh exited %d" % b.returncode)
        print(b.stderr)
        return False
    print("OK: build_bootloader.sh exit 0")
    with open(BOOT_BIN, "rb") as f:
        boot = f.read()
    if len(boot) != 512 or boot[510] != 0x55 or boot[511] != 0xAA:
        print("FAIL: boot.bin is not a 512-byte MBR with 0x55AA")
        return False
    print("OK: boot.bin is 512 bytes with the 0x55AA signature")
    s2 = os.path.getsize(STAGE2_BIN)
    print("OK: stage2.bin is %d bytes (max 16384)" % s2)
    if s2 > 16384:
        print("FAIL: stage2.bin exceeds 32 sectors")
        return False
    size = os.path.getsize(IMG)
    print("OK: mxnos-boot.img is %d bytes" % size)
    if size != EXPECTED_IMG_SIZE:
        print("FAIL: mxnos-boot.img must be %d bytes, got %d"
              % (EXPECTED_IMG_SIZE, size))
        return False
    if not os.path.exists(TEST_ISO):
        print("FAIL: mxnos-test.iso is missing")
        return False
    print("OK: mxnos-test.iso exists (%d bytes)"
          % os.path.getsize(TEST_ISO))
    return True


def run_qemu_part():
    for f in (MON_SOCK, SERIAL_LOG, SHOT_PPM):
        if os.path.exists(f):
            os.remove(f)
    print("== booting mxnos-boot.img in QEMU (no GRUB, no CD boot) ==")
    qemu = subprocess.Popen(
        ["qemu-system-i386",
         "-hda", IMG,
         "-cdrom", TEST_ISO,
         "-m", "128",
         "-serial", "file:" + SERIAL_LOG,
         "-display", "none",
         "-netdev", "user,id=net0",
         "-device", "e1000,netdev=net0",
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
        print("== waiting up to 60s for the init banner ==")
        found = False
        for _ in range(60):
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
        ("MxnOS bootloader stage 2 (protected mode)",
         "stage 2 reached protected mode"),
        ("CPU: ", "CPU driver printed the vendor"),
        ("RAM: 127 MB usable", "RAM driver found 127 MB via e820"),
        ("ATA: ", "storage driver found the hard disk"),
        ("CD-ROM: ", "CD-ROM probe ran"),
        ("ISO9660: volume MXNOS_TEST", "ISO9660 driver read the PVD"),
        ("MXNMOS.TXT", "ISO9660 driver listed the root directory"),
        ("ISO9660 root entries: ", "ISO9660 root walk finished"),
        ("PCI: net 8086:100E", "PCI scan found the e1000 NIC"),
        ("NIC: e1000", "NIC driver initialised the e1000"),
        ("link up", "NIC link is up"),
        ("NET: ARP request sent (TX done)", "NIC sent a frame"),
        ("NET: ARP reply from 10.0.2.2", "NIC got the gateway ARP reply"),
        ("boot: setup 16384 bytes -> 0x00090000",
         "setup copied to 0x90000"),
        ("boot: kernel 836096 bytes -> 0x00100000",
         "kernel copied to 0x100000"),
        ("boot: initramfs 708096 bytes -> 0x02000000",
         "initramfs copied to 32 MB"),
        ("boot: boot_params at 0x00090000, cmdline at 0x0009e000, e820:",
         "boot_params + cmdline + e820 built"),
        ("boot: jumping to Linux at 0x00100000", "the jump happened"),
        ("Linux version 7.3.7-mxnos-tiny", "LINUX BOOTED"),
        ("Run /init as init process", "kernel ran /init"),
        ("Hello from MxnOS init", "INIT RAN - the first program"),
        ("init> ", "init command loop is alive"),
    ]:
        if text in log:
            print("OK: %s ('%s')" % (what, text))
        else:
            print("FAIL: missing %s ('%s')" % (what, text))
            ok = False
    if "BOOT FAIL" in log:
        print("FAIL: 'BOOT FAIL' found in the log")
        ok = False
    else:
        print("OK: no BOOT FAIL line in the log")
    for bad, what in [
        ("No working init found", "the M7 no-init panic"),
        ("Kernel panic", "any kernel panic"),
        ("Attempted to kill init", "init exiting"),
    ]:
        if bad in log:
            print("FAIL: '%s' found — %s" % (bad, what))
            ok = False
        else:
            print("OK: no '%s' in the log" % bad)
    # The driver lines must come before the Linux version line:
    # they are the bootloader's work, not Linux's.
    order = ["CPU: ", "RAM: 127 MB usable", "ATA: ",
             "PCI: net 8086:100E", "NET: ARP reply from 10.0.2.2",
             "boot: jumping to Linux at 0x00100000",
             "Linux version 7.3.7-mxnos-tiny",
             "Hello from MxnOS init"]
    positions = [log.find(t) for t in order]
    if all(p >= 0 for p in positions) and positions == sorted(positions):
        print("OK: drivers ran before Linux booted, in order")
    else:
        print("FAIL: proof lines out of order: %s" % positions)
        ok = False
    if os.path.exists(SHOT_PPM) and os.path.getsize(SHOT_PPM) > 0:
        print("OK: VGA screenshot saved (%d bytes)"
              % os.path.getsize(SHOT_PPM))
    else:
        print("FAIL: no VGA screenshot")
        ok = False
    if ok:
        print("BOOTLOADER PROOF OK — BIOS -> MBR -> stage 2 (drivers) "
              "-> Linux -> /init, no GRUB anywhere.")
        return True
    print("BOOTLOADER PROOF FAILED — see the log above.")
    return False


def run_regression():
    print("== regression: test_m3..m7 + test_init (M1-M7b untouched) ==")
    for t in ("./test_m3.py", "./test_m4.py", "./test_m4b.py",
              "./test_m5.py", "./test_m6.py", "./test_m7.py",
              "./test_init.py"):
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
    if not run_qemu_part():
        return 1
    if not run_regression():
        return 1
    print("BOOTLOADER PROOF OK — drivers + Linux boot, regression passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
