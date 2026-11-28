#!/usr/bin/env python3
"""test_m2.py — prove M2 keyboard input with REAL keystrokes.

Boots mxnos.iso in QEMU, then types real keys into the guest through
the QEMU monitor (`sendkey` — the same keys a person would press on a
keyboard), and checks the serial log for the lines the kernel printed
back. Nothing is faked: if the kernel never reads the keys, the log
will not contain them and this script fails.

What it types:
  1. "manjot" + Enter
  2. "hellp", Backspace, "o" + Enter   (tests Backspace: "hellp" -> "hello")
  3. Enter on an empty line            (stops the loop, kernel says goodbye)

Expected serial log, in order:
  Hello, MxnOS
  MxnOS v0.1 - kernel M2
  MxnOS> manjot
  You typed: manjot
  MxnOS> hello
  You typed: hello
  MxnOS> MxnOS says goodbye.

Usage: ./test_m2.py   (run ./build.sh first — it makes mxnos.iso)
Exit 0 = proof passed. Exit 1 = something did not work; the log and
the screenshot are left on disk to look at.
"""

import os
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
MON_SOCK = "/tmp/m2-mon"
SERIAL_LOG = os.path.join(HERE, "m2-serial.log")
SHOT_PPM = os.path.join(HERE, "m2-shot.ppm")
SHOT_PNG = os.path.join(HERE, "m2-shot.png")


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


def main():
    for f in (MON_SOCK, SERIAL_LOG, SHOT_PPM):
        if os.path.exists(f):
            os.remove(f)

    print("== booting mxnos.iso in QEMU ==")
    qemu = subprocess.Popen(
        ["qemu-system-i386",
         "-cdrom", os.path.join(HERE, "mxnos.iso"),
         "-serial", "file:" + SERIAL_LOG,
         "-display", "none",
         "-monitor", "unix:" + MON_SOCK + ",server,nowait"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        # Wait for the monitor socket to appear.
        for _ in range(50):
            if os.path.exists(MON_SOCK):
                break
            time.sleep(0.1)
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.connect(MON_SOCK)
        mon_send(sock, "", wait=0.5)  # swallow the greeting

        print("== waiting 6s for the kernel to reach the prompt ==")
        time.sleep(6)

        print("== typing 'manjot' + Enter ==")
        print("   monitor:", mon_send(sock, "sendkey m-a-n-j-o-t-ret", wait=2.0).strip())
        print("== typing 'hellp', Backspace, 'o' + Enter ==")
        print("   monitor:", mon_send(sock, "sendkey h-e-l-l-p-backspace-o-ret", wait=2.0).strip())
        print("== Enter on an empty line (stop) ==")
        print("   monitor:", mon_send(sock, "sendkey ret", wait=2.0).strip())

        print("== screenshot ==")
        mon_send(sock, "screendump " + SHOT_PPM, wait=1.0)
        mon_send(sock, "quit", wait=1.0)
        sock.close()
    finally:
        try:
            qemu.wait(timeout=10)
        except subprocess.TimeoutExpired:
            qemu.kill()
            qemu.wait()

    # Screenshot as PNG too (same trick as build.sh).
    if os.path.exists(SHOT_PPM) and os.path.getsize(SHOT_PPM) > 0:
        try:
            from PIL import Image
            Image.open(SHOT_PPM).save(SHOT_PNG)
            print("OK: screenshot saved:", SHOT_PNG)
        except Exception as e:  # noqa: BLE001 - PIL may be missing
            print("note: could not make a PNG (%s); m2-shot.ppm is the proof" % e)

    print("== serial log ==")
    with open(SERIAL_LOG, "r", errors="replace") as f:
        log = f.read()
    print(log)
    print("== checks ==")

    checks = [
        ("Hello, MxnOS", "boot hello line"),
        ("MxnOS v0.1 - kernel M2", "M2 version line"),
        ("MxnOS> manjot", "first line echoed as typed"),
        ("You typed: manjot", "kernel printed the first line back"),
        ("You typed: hello", "Backspace fixed 'hellp' into 'hello'"),
        ("MxnOS says goodbye.", "empty line stopped the loop"),
    ]
    ok = True
    for text, what in checks:
        if text in log:
            print("OK: %s ('%s')" % (what, text))
        else:
            print("FAIL: missing %s ('%s')" % (what, text))
            ok = False
    if "You typed: hellp" in log:
        print("FAIL: 'hellp' was printed back — Backspace did not work")
        ok = False
    else:
        print("OK: 'hellp' was never printed back (Backspace worked)")

    if ok:
        print("M2 KEYBOARD PROOF OK — real keys went in, real lines came back.")
        return 0
    print("M2 KEYBOARD PROOF FAILED — see the log above.")
    return 1


if __name__ == "__main__":
    sys.exit(main())
