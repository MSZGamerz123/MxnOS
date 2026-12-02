#!/usr/bin/env python3
"""test_m3.py — prove the M3 shell with REAL keystrokes.

Boots mxnos.iso in QEMU, then types real commands into the guest
through the QEMU monitor (`sendkey` — the same keys a person would
press on a keyboard), and checks the serial log for the shell's
answers. Nothing is faked: if the kernel never reads the keys, the
log will not contain them and this script fails.

What it types:
  1. "help" + Enter        (lists the commands)
  2. "about" + Enter       (says what MxnOS is)
  3. "bogus" + Enter       (unknown command)
  4. Enter on an empty line (just asks again — does NOT exit)
  5. "clear" + Enter       (30 blank lines scroll the screen)
  6. "exit" + Enter        (leaves the shell, kernel says goodbye)

Expected serial log, in order:
  Hello, MxnOS
  MxnOS v0.1 - kernel M7
  MxnOS> Commands:
  MxnOS> MxnOS is an operating system written in KIRO,
  MxnOS> Unknown command: bogus
  MxnOS> MxnOS says goodbye.

Usage: ./test_m3.py   (run ./build.sh first — it makes mxnos.iso)
Exit 0 = proof passed. Exit 1 = something did not work; the log and
the screenshot are left on disk to look at.
"""

import os
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
MON_SOCK = "/tmp/m3-mon"
SERIAL_LOG = os.path.join(HERE, "m3-serial.log")
SHOT_PPM = os.path.join(HERE, "m3-shot.ppm")
SHOT_PNG = os.path.join(HERE, "m3-shot.png")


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

        print("== typing 'help' + Enter ==")
        print("   monitor:", mon_send(sock, "sendkey h-e-l-p-ret", wait=2.0).strip())
        print("== typing 'about' + Enter ==")
        print("   monitor:", mon_send(sock, "sendkey a-b-o-u-t-ret", wait=2.0).strip())
        print("== typing 'bogus' + Enter ==")
        print("   monitor:", mon_send(sock, "sendkey b-o-g-u-s-ret", wait=2.0).strip())
        print("== Enter on an empty line (must NOT exit) ==")
        print("   monitor:", mon_send(sock, "sendkey ret", wait=2.0).strip())

        print("== screenshot (shell output, before clear) ==")
        mon_send(sock, "screendump " + SHOT_PPM, wait=1.0)

        print("== typing 'clear' + Enter ==")
        print("   monitor:", mon_send(sock, "sendkey c-l-e-a-r-ret", wait=2.0).strip())
        print("== typing 'exit' + Enter ==")
        print("   monitor:", mon_send(sock, "sendkey e-x-i-t-ret", wait=2.0).strip())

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
            print("note: could not make a PNG (%s); m3-shot.ppm is the proof" % e)

    print("== serial log ==")
    with open(SERIAL_LOG, "r", errors="replace") as f:
        log = f.read()
    print(log)
    print("== checks ==")

    checks = [
        ("Hello, MxnOS", "boot hello line"),
        ("MxnOS v0.1 - kernel M7", "M7 version line"),
        ("Commands:", "help listed the commands"),
        ("help    - show this list", "help text present"),
        ("MxnOS is an operating system written in KIRO,", "about text present"),
        ("Unknown command: bogus", "unknown command handled"),
        ("MxnOS says goodbye.", "exit left the shell"),
    ]
    ok = True
    for text, what in checks:
        if text in log:
            print("OK: %s ('%s')" % (what, text))
        else:
            print("FAIL: missing %s ('%s')" % (what, text))
            ok = False
    # help must come before about, about before the unknown-command line.
    order = ["Commands:", "MxnOS is an operating system", "Unknown command: bogus",
             "MxnOS says goodbye."]
    positions = [log.find(t) for t in order]
    if all(p >= 0 for p in positions) and positions == sorted(positions):
        print("OK: commands ran in the typed order (help, about, bogus, exit)")
    else:
        print("FAIL: commands out of order: %s" % positions)
        ok = False
    # clear printed 30 blank lines in a row (a run of newlines).
    if "\n" * 20 in log:
        print("OK: clear printed a long run of blank lines")
    else:
        print("FAIL: no long run of blank lines — clear did not run")
        ok = False
    if "You typed:" in log:
        print("FAIL: 'You typed:' found — the old M2 echo loop is still in there")
        ok = False
    else:
        print("OK: no M2 echo left (the shell replaced it)")

    if ok:
        print("M3 SHELL PROOF OK — real keys went in, real shell answers came back.")
        return 0
    print("M3 SHELL PROOF FAILED — see the log above.")
    return 1


if __name__ == "__main__":
    sys.exit(main())
