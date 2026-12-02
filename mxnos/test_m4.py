#!/usr/bin/env python3
"""test_m4.py — prove the M4 real allocator, on the host and in QEMU.

Part A (host): compiles the REAL krt.c with -DKRT_HOST_TEST (only
the hardware is stubbed: port I/O, VGA memory, serial port) and
runs test_m4_host.c — the same krt_memtest() the kernel runs at
boot, plus a 600-cycle random alloc/free stress loop that checks
every block's bytes before freeing it. bootload.c (M6) is linked
too, so krt_bootinfo_print — which calls it — resolves; the
allocator test itself is unchanged.

Part B (QEMU): boots mxnos.iso and checks the serial log for the
allocator self-test lines boot.s runs before main() — the kernel
proves its own heap on every boot. Then it types "help" and "exit"
through the QEMU monitor, so the shell is proven to still work on
top of the new allocator (the shell's strings and lists all go
through malloc/free now).

Usage: ./test_m4.py   (run ./build.sh first — it makes mxnos.iso)
Exit 0 = proof passed. Exit 1 = something did not work.
"""

import os
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
MON_SOCK = "/tmp/m4-mon"
SERIAL_LOG = os.path.join(HERE, "m4-serial.log")
SHOT_PPM = os.path.join(HERE, "m4-shot.ppm")
HOST_BIN = "/tmp/m4-host-test"


def run_host_part():
    print("== Part A: host test of the real krt.c ==")
    cc = subprocess.run(
        ["gcc", "-DKRT_HOST_TEST", "-fno-builtin", "-Wall",
         "-O1", "-I.", "-o", HOST_BIN, "test_m4_host.c", "krt.c",
         "bootload.c"],
        cwd=HERE, capture_output=True, text=True)
    if cc.returncode != 0:
        print("FAIL: host test did not compile")
        print(cc.stdout)
        print(cc.stderr)
        return False
    if cc.stderr.strip():
        print("note: compiler warnings (host build only):")
        print(cc.stderr)
    run = subprocess.run([HOST_BIN], capture_output=True, text=True)
    print(run.stdout)
    if run.stderr:
        print(run.stderr)
    if run.returncode != 0:
        print("FAIL: host test exited %d" % run.returncode)
        return False
    if "HOST M4 TEST PASS" not in run.stdout:
        print("FAIL: host test did not print its PASS line")
        return False
    print("OK: host part passed (krt_memtest + 600-cycle stress)")
    return True


def mon_send(sock, cmd, wait=1.0):
    """Send one monitor command, wait, and return what came back."""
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
        mon_send(sock, "", wait=0.5)  # swallow the greeting

        print("== waiting 6s for boot + self-test + prompt ==")
        time.sleep(6)

        print("== typing 'help' + Enter ==")
        print("   monitor:", mon_send(sock, "sendkey h-e-l-p-ret", wait=2.0).strip())
        print("== typing 'exit' + Enter ==")
        print("   monitor:", mon_send(sock, "sendkey e-x-i-t-ret", wait=2.0).strip())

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

    checks = [
        ("M4 allocator self-test:", "self-test ran at boot"),
        ("M4 allocator self-test: 9/9 PASS", "all 9 allocator checks passed"),
        ("M4 heap: 262144 bytes total", "heap size line present"),
        ("Hello, MxnOS", "boot hello line"),
        ("MxnOS v0.1 - kernel M7", "M7 version line"),
        ("Commands:", "help listed the commands"),
        ("MxnOS says goodbye.", "exit left the shell"),
    ]
    ok = True
    for text, what in checks:
        if text in log:
            print("OK: %s ('%s')" % (what, text))
        else:
            print("FAIL: missing %s ('%s')" % (what, text))
            ok = False
    # The self-test must run BEFORE the shell greeting.
    if log.find("M4 allocator self-test:") >= 0 and \
            log.find("Hello, MxnOS") >= 0 and \
            log.find("M4 allocator self-test:") < log.find("Hello, MxnOS"):
        print("OK: self-test printed before the shell started")
    else:
        print("FAIL: self-test did not run before the shell")
        ok = False
    # No failure or warning lines from the allocator.
    if "FAIL" in log:
        print("FAIL: a FAIL line is in the serial log")
        ok = False
    else:
        print("OK: no FAIL line in the serial log")
    # The self-test deliberately double-frees once, so exactly one
    # "double free ignored" warning must be in the log — that is the
    # safety check working. A bad-pointer warning must never appear.
    if log.count("Warning: double free ignored") == 1:
        print("OK: exactly one double-free warning (the deliberate test)")
    else:
        print("FAIL: expected exactly one double-free warning, found %d"
              % log.count("Warning: double free ignored"))
        ok = False
    if "Warning: free of a bad pointer" in log:
        print("FAIL: bad-pointer warning in the serial log")
        ok = False
    else:
        print("OK: no bad-pointer warnings in the serial log")

    if ok:
        print("M4 QEMU PROOF OK — the kernel's own heap test passed at boot, "
              "and the shell still works on top of it.")
        return True
    print("M4 QEMU PROOF FAILED — see the log above.")
    return False


def main():
    ok = run_host_part()
    if not ok:
        return 1
    if not run_qemu_part():
        return 1
    print("M4 PROOF OK — host + QEMU both passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
