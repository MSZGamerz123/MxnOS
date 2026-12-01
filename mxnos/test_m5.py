#!/usr/bin/env python3
"""test_m5.py — prove the M5 Multiboot info: EBX into the kernel,
the memory map + module list parsed in krt.c, and the shell
commands `modules` and `memmap`.

Part A (host): run the compiled host binary with "modules" and
"memmap" on stdin. On the host there is no GRUB, so both must
honestly say "no Multiboot info on host" — and the shell must
still work around them.

Part B (QEMU): build the ISO (which carries the 256-byte dummy
module — see build.sh and grub.cfg — and, since M6, the bzImage
module too), boot it, and type real commands through the monitor:
  1. "modules" + Enter  (must list both modules: the dummy module
     (address, size 256 bytes, string "dummy") and the bzImage
     (795,136 bytes, string "bzImage"))
  2. "memmap" + Enter   (must print the map: at least one
     "available" region, and the low-memory region at 0x0)
  3. "exit" + Enter     (leaves the shell)
The boot log must also show "Multiboot: magic OK" — the proof
that GRUB's EBX actually reached the kernel.

Then the regression: test_m3.py + test_m4.py + test_m4b.py must
all still exit 0.

Usage: ./test_m5.py   (it runs ./build.sh itself)
Exit 0 = proof passed. Exit 1 = something did not work.
"""

import os
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
KIRO_DIR = os.path.dirname(HERE)
MON_SOCK = "/tmp/m5-mon"
SERIAL_LOG = os.path.join(HERE, "m5-serial.log")
SHOT_PPM = os.path.join(HERE, "m5-shot.ppm")
DUMMY = os.path.join(HERE, "dummy.bin")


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
    print("== ./build.sh (shell kernel + dummy module ISO) ==")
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
    return True


def run_host_part():
    print("== Part A: host binary — modules/memmap with no GRUB ==")
    r = subprocess.run(
        ["./kernel.host"], cwd=HERE, input="modules\nmemmap\nexit\n",
        capture_output=True, text=True)
    print(r.stdout)
    if r.returncode != 0:
        print("FAIL: kernel.host exited %d" % r.returncode)
        return False
    ok = True
    for text, what in [
        ("modules: no Multiboot info on host", "modules stub"),
        ("memmap: no Multiboot info on host", "memmap stub"),
        ("MxnOS says goodbye.", "shell still exits after the stubs"),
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
        print("== typing 'modules' + Enter ==")
        mon_send(sock, "sendkey m-o-d-u-l-e-s-ret", wait=2.0)
        print("== typing 'memmap' + Enter ==")
        mon_send(sock, "sendkey m-e-m-m-a-p-ret", wait=2.0)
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
        ("modules: 2 module(s)", "two modules loaded (dummy + bzImage)"),
        ("(256 bytes) dummy", "dummy module: 256 bytes, string 'dummy'"),
        ("(795136 bytes) bzImage", "bzImage module: 795136 bytes, string 'bzImage'"),
        ("mem: lower", "mem_lower/mem_upper printed"),
        ("type 1 (available)", "at least one available RAM region"),
        ("mem: 0x0000000000000000 - 0x000000000009fc00",
         "low-memory region starts at 0x0"),
        ("MxnOS says goodbye.", "exit left the shell"),
    ]:
        if text in log:
            print("OK: %s ('%s')" % (what, text))
        else:
            print("FAIL: missing %s ('%s')" % (what, text))
            ok = False
    # The module line must carry a real address, not 0x00000000.
    if "module 0: 0x00000000" in log:
        print("FAIL: module start address is zero — GRUB did not load it")
        ok = False
    else:
        print("OK: module start address is a real address")
    # modules before memmap before goodbye.
    order = ["modules: 2 module(s)", "memmap:", "MxnOS says goodbye."]
    positions = [log.find(t) for t in order]
    if all(p >= 0 for p in positions) and positions == sorted(positions):
        print("OK: commands ran in the typed order (modules, memmap, exit)")
    else:
        print("FAIL: commands out of order: %s" % positions)
        ok = False
    if ok:
        print("M5 QEMU PROOF OK — GRUB's info reached the kernel, and "
              "the shell lists it.")
        return True
    print("M5 QEMU PROOF FAILED — see the log above.")
    return False


def run_regression():
    print("== regression: test_m3.py + test_m4.py + test_m4b.py ==")
    for t in ("./test_m3.py", "./test_m4.py", "./test_m4b.py"):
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
    print("M5 PROOF OK — host + QEMU, regression passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
