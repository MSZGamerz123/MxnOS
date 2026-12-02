#!/usr/bin/env python3
"""test_m6.py — prove the M6 bzImage header parser: bootload.c
reads the setup header of the real Linux kernel GRUB loaded as a
module, validates it (magic, HdrS, protocol, LOAD_HIGH, entry
address), detects the payload compression from its magic bytes,
and reports every field — without jumping anywhere (that is M7).

The bzImage is Linux 7.3.7-mxnos-tiny, 795,136 bytes, 32-bit,
SHA-256 6a977dab771a2bca00dd78673ba24bd5d5254aa613ed5c36454ac1dfd5b7e419.
Its header (verified from the file, not taken on trust — and
checked against struct setup_header in the kernel source tree
that built it, arch/x86/include/uapi/asm/bootparam.h):
  boot magic 0xAA55, setup_sects 31 (setup 16,384 bytes),
  protocol 2.15, loadflags 0x01 (LOAD_HIGH set),
  code32_start 0x100000, relocatable 0,
  pref_address 0x1000000 (16 MB), init_size 3,612,672,
  payload_offset 121, payload_length 761,260,
  XZ payload magic at file offset 0x4079.
CORRECTION (M7, 2 Dec 2026): this docstring used to say
pref_address was 0x372000 and init_size 776,424, and that
payload_offset/payload_length were both 0. Those were read at
the WRONG offsets (8 bytes too far — the parser skipped
hardware_subarch_data). The true values are the ones above:
0x1000000 is pref_address (at 0x258), 3,612,672 is init_size
(at 0x260), 776,424 is kernel_info_offset (at 0x268), and the
payload fields really are 121 / 761,260 (at 0x248 / 0x24C).
The original bzImage-build brief had these right; M6 had
"corrected" them away. The parser now reads the true offsets.

Part A (host): run the compiled host binary with "bootinfo" on
stdin. On the host there is no GRUB and no bzImage module, so it
must honestly say "no Multiboot info on host" — and the shell
must still work around it.

Part B (QEMU): build the ISO (which carries the dummy module AND
the bzImage module — see build.sh and grub.cfg), boot it, and type
real commands through the monitor:
  1. "bootinfo" + Enter  (must print every header field above,
     "bootinfo: OK - header valid", and the 1 MB collision note)
  2. "modules" + Enter   (must list both modules: dummy + bzImage)
  3. "exit" + Enter      (leaves the shell)
The boot log must also show "Multiboot: magic OK" — the proof
that GRUB's EBX actually reached the kernel.

Then the regression: test_m3.py + test_m4.py + test_m4b.py +
test_m5.py must all still exit 0.

Usage: ./test_m6.py   (it runs ./build.sh itself)
Exit 0 = proof passed. Exit 1 = something did not work.
"""

import hashlib
import os
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
KIRO_DIR = os.path.dirname(HERE)
MON_SOCK = "/tmp/m6-mon"
SERIAL_LOG = os.path.join(HERE, "m6-serial.log")
SHOT_PPM = os.path.join(HERE, "m6-shot.ppm")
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
    print("== Part A: host binary — bootinfo with no GRUB ==")
    r = subprocess.run(
        ["./kernel.host"], cwd=HERE, input="bootinfo\nexit\n",
        capture_output=True, text=True)
    print(r.stdout)
    if r.returncode != 0:
        print("FAIL: kernel.host exited %d" % r.returncode)
        return False
    ok = True
    for text, what in [
        ("bootinfo: no Multiboot info on host", "bootinfo stub"),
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
        print("== typing 'bootinfo' + Enter ==")
        mon_send(sock, "sendkey b-o-o-t-i-n-f-o-ret", wait=2.0)
        print("== typing 'modules' + Enter ==")
        mon_send(sock, "sendkey m-o-d-u-l-e-s-ret", wait=2.0)
        mon_send(sock, "screendump " + SHOT_PPM, wait=1.0)
        print("== typing 'exit' + Enter ==")
        mon_send(sock, "sendkey e-x-i-t-ret", wait=2.0)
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
        ("bootinfo: bzImage at 0x", "bootinfo found the bzImage module"),
        ("boot magic: 0x0000aa55 OK", "boot magic 0xAA55"),
        ("signature: HdrS OK", "HdrS signature"),
        ("setup_sects: 31 (setup 16384 bytes)", "setup_sects 31"),
        ("protocol: 2.15", "protocol 2.15"),
        ("loadflags: 0x00000001 (LOAD_HIGH yes)", "LOAD_HIGH set"),
        ("code32_start: 0x00100000", "code32_start 0x100000"),
        ("kernel: 7.3.7-mxnos-tiny", "kernel version string"),
        ("relocatable: no", "not relocatable"),
        ("pref_address: 0x0000000001000000", "pref_address 0x1000000 (16 MB)"),
        ("init_size: 3612672 bytes", "init_size 3612672"),
        ("kernel_info_offset: 0x000bd8e8", "kernel_info_offset 776424"),
        ("payload_offset: 121, payload_length: 761260", "payload fields 121 / 761260"),
        ("payload: XZ at file offset 0x00004079", "XZ payload at 0x4079"),
        ("bootinfo: OK - header valid", "header valid verdict"),
        ("1 MB collision", "collision reported as an open issue"),
        ("modules: 2 module(s)", "both modules listed"),
        ("(795136 bytes) bzImage", "bzImage module in the list"),
        ("MxnOS says goodbye.", "exit left the shell"),
    ]:
        if text in log:
            print("OK: %s ('%s')" % (what, text))
        else:
            print("FAIL: missing %s ('%s')" % (what, text))
            ok = False
    if "bootinfo: FAIL" in log:
        print("FAIL: 'bootinfo: FAIL' found — the parser rejected the header")
        ok = False
    else:
        print("OK: no bootinfo FAIL line in the log")
    # bootinfo before modules before goodbye.
    order = ["bootinfo: bzImage at 0x", "modules: 2 module(s)",
             "MxnOS says goodbye."]
    positions = [log.find(t) for t in order]
    if all(p >= 0 for p in positions) and positions == sorted(positions):
        print("OK: commands ran in the typed order (bootinfo, modules, exit)")
    else:
        print("FAIL: commands out of order: %s" % positions)
        ok = False
    if ok:
        print("M6 QEMU PROOF OK — the real bzImage header was parsed "
              "and validated, and nothing jumped.")
        return True
    print("M6 QEMU PROOF FAILED — see the log above.")
    return False


def run_regression():
    print("== regression: test_m3.py + test_m4.py + test_m4b.py + test_m5.py ==")
    for t in ("./test_m3.py", "./test_m4.py", "./test_m4b.py",
              "./test_m5.py"):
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
    print("M6 PROOF OK — host + QEMU, regression passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
