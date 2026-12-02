#!/usr/bin/env python3
"""test_m4b.py — prove the M4b low-level builtins: hex literals,
int(), peek/poke — in the interpreter, in the compiled host binary,
and in QEMU as a real kernel.

One test program (m4b-test.kiro) runs in all three places:
  - interpreter:  peek/poke use a 64 KB scratch RAM.
  - compiled host binary: same scratch RAM (via __STDC_HOSTED__).
  - QEMU kernel: peek/poke touch REAL memory — the round-trip
    pokes free RAM above the kernel image (0x300000), and the
    magic check reads our own Multiboot header at 0x200000
    (02 B0 AD 1B). M7 moved the kernel from 1 MB to 2 MB so a
    Linux bzImage can load at 0x100000; the poke scratch moved
    with it, past the kernel and the modules.

The host runs and the QEMU run agree on every line except the
magic bytes (scratch RAM on the host, the real header in QEMU),
so each part checks its own lines. After the QEMU part, the shell
kernel is rebuilt (./build.sh) so the workspace is left as it was,
and test_m3.py + test_m4.py run as the regression.

Usage: ./test_m4b.py
Exit 0 = proof passed. Exit 1 = something did not work.
"""

import os
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
KIRO_DIR = os.path.dirname(HERE)
MON_SOCK = "/tmp/m4b-mon"
SERIAL_LOG = os.path.join(HERE, "m4b-serial.log")
SHOT_PPM = os.path.join(HERE, "m4b-shot.ppm")
HOST_BIN = "/tmp/m4b-host"

# Lines every environment must print, in order. (The magic-byte
# lines 2/176/173/27 are QEMU-only — see below.)
PORTABLE = [
    "Hello, MxnOS",
    "M4b test: hex, int, peek, poke",
    "16", "255", "753664", "3", "5", "65", "4660",
    "M4b test done",
]
MAGIC = ["2", "176", "173", "27"]  # QEMU only: Multiboot magic bytes


def lines_of(text):
    return [ln.strip() for ln in text.splitlines()]


def check_subsequence(have, want, where):
    """want must appear in have, in order (other lines may sit between)."""
    pos = 0
    for w in want:
        found = False
        while pos < len(have):
            if have[pos] == w:
                found = True
                pos += 1
                break
            pos += 1
        if not found:
            print("FAIL: %s is missing line '%s'" % (where, w))
            return False
    print("OK: %s printed all expected lines in order" % where)
    return True


def run_host_part():
    print("== Part A1: interpreter ==")
    r = subprocess.run(
        [sys.executable, os.path.join(KIRO_DIR, "kiro.py"),
         os.path.join(HERE, "m4b-test.kiro")],
        capture_output=True, text=True)
    print(r.stdout)
    if r.stderr:
        print(r.stderr)
    if r.returncode != 0:
        print("FAIL: interpreter exited %d" % r.returncode)
        return False
    interp_lines = lines_of(r.stdout)
    if not check_subsequence(interp_lines, PORTABLE, "interpreter"):
        return False

    print("== Part A2: compiled host binary ==")
    cc = subprocess.run(
        [sys.executable, os.path.join(KIRO_DIR, "compiler.py"),
         os.path.join(HERE, "m4b-test.kiro"), "-o", HOST_BIN],
        capture_output=True, text=True)
    if cc.returncode != 0:
        print("FAIL: compiler failed:\n%s" % cc.stderr)
        return False
    print(cc.stdout.strip())
    r = subprocess.run([HOST_BIN], capture_output=True, text=True)
    print(r.stdout)
    if r.stderr:
        print(r.stderr)
    if r.returncode != 0:
        print("FAIL: compiled binary exited %d" % r.returncode)
        return False
    host_lines = lines_of(r.stdout)
    if not check_subsequence(host_lines, PORTABLE, "compiled host binary"):
        return False
    # Interpreter and compiled must agree on the portable lines.
    if [l for l in interp_lines if l in PORTABLE] == \
            [l for l in host_lines if l in PORTABLE]:
        print("OK: interpreter and compiled outputs agree")
    else:
        print("FAIL: interpreter and compiled outputs differ")
        return False
    return True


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


def run_qemu_part():
    print("== Part B: build the test program as the kernel ==")
    b = subprocess.run(["./build.sh", "m4b-test.kiro"], cwd=HERE,
                       capture_output=True, text=True)
    print(b.stdout[-2000:])
    if b.returncode != 0:
        print("FAIL: ./build.sh m4b-test.kiro exited %d" % b.returncode)
        print(b.stderr)
        return False
    print("OK: test kernel built (build.sh exit 0)")

    for f in (MON_SOCK, SERIAL_LOG, SHOT_PPM):
        if os.path.exists(f):
            os.remove(f)
    print("== booting the test kernel in QEMU ==")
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
        print("== waiting 6s for boot + test ==")
        time.sleep(6)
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
    have = lines_of(log)
    if not check_subsequence(have, PORTABLE, "QEMU kernel"):
        ok = False
    # Magic bytes must come after the 4660 line, in order.
    idx = have.index("4660") if "4660" in have else -1
    tail = have[idx + 1:] if idx >= 0 else []
    if tail[:4] == MAGIC:
        print("OK: QEMU kernel read its own Multiboot magic (2, 176, 173, 27)")
    else:
        print("FAIL: magic bytes after 4660 are %s, expected %s"
              % (tail[:4], MAGIC))
        ok = False
    if "M4 allocator self-test: 9/9 PASS" in log:
        print("OK: allocator self-test still 9/9 under the test kernel")
    else:
        print("FAIL: allocator self-test did not pass under the test kernel")
        ok = False
    if ok:
        print("M4b QEMU PROOF OK — peek/poke touched real memory.")
        return True
    print("M4b QEMU PROOF FAILED — see the log above.")
    return False


def restore_shell_kernel():
    print("== restoring the shell kernel ==")
    b = subprocess.run(["./build.sh"], cwd=HERE,
                       capture_output=True, text=True)
    print(b.stdout.strip().splitlines()[-1] if b.stdout else "")
    if b.returncode != 0:
        print("FAIL: ./build.sh (restore) exited %d" % b.returncode)
        print(b.stderr)
        return False
    print("OK: shell kernel rebuilt")
    return True


def run_regression():
    print("== regression: test_m3.py + test_m4.py ==")
    for t in ("./test_m3.py", "./test_m4.py"):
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
    ok = run_host_part()
    qemu_ok = False
    try:
        qemu_ok = run_qemu_part()
    finally:
        restored = restore_shell_kernel()
    if not ok or not qemu_ok or not restored:
        return 1
    if not run_regression():
        return 1
    print("M4b PROOF OK — interpreter + compiled + QEMU, shell restored, "
          "regression passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
