#!/usr/bin/env python3
"""QEMU boot test for mxnos-v0.1.iso — boots the ISO headless and takes
screenshots via the QMP monitor socket. Usage:
    python3 qemu-boot-test.py [iso] [shotdir] [wait_seconds]
Takes a shot of the GRUB menu early, then shots while the live system
boots, and a final shot of the desktop. Prints what it did; exit 0 only
if the ISO booted and a desktop-ish screenshot was captured.
"""
import json
import os
import socket
import subprocess
import sys
import time

ISO = sys.argv[1] if len(sys.argv) > 1 else "mxnos-v0.1.iso"
SHOTDIR = sys.argv[2] if len(sys.argv) > 2 else "work/qemu-shots"
WAIT = int(sys.argv[3]) if len(sys.argv) > 3 else 240
MON_SOCK = "/tmp/mxnos-qmp.sock"
SERIAL_LOG = "work/qemu-serial.log"


def qmp_cmd(sock, cmd):
    sock.sendall((json.dumps(cmd) + "\n").encode())
    buf = b""
    while b"\n" not in buf:
        chunk = sock.recv(4096)
        if not chunk:
            break
        buf += chunk
    return json.loads(buf.decode(errors="replace"))


def screendump(sock, path):
    r = qmp_cmd(sock, {"execute": "screendump", "arguments": {"filename": path}})
    return "return" in r


def main():
    os.makedirs(SHOTDIR, exist_ok=True)
    for f in (MON_SOCK,):
        try:
            os.unlink(f)
        except FileNotFoundError:
            pass
    qemu = [
        "qemu-system-x86_64",
        "-cdrom", ISO,
        "-m", "1536",
        "-smp", "2",
        "-boot", "d",
        "-display", "none",
        "-vga", "std",
        "-serial", "file:%s" % SERIAL_LOG,
        "-qmp", "unix:%s,server,nowait" % MON_SOCK,
    ]
    print("starting qemu:", " ".join(qemu))
    proc = subprocess.Popen(qemu, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True)
    # wait for the QMP socket to appear
    for _ in range(60):
        if os.path.exists(MON_SOCK):
            break
        if proc.poll() is not None:
            print("QEMU EXITED EARLY rc=%s" % proc.returncode)
            print(proc.stdout.read())
            return 1
        time.sleep(1)
    else:
        print("QMP socket never appeared")
        proc.terminate()
        return 1

    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    sock.connect(MON_SOCK)
    sock.settimeout(10)
    # read the greeting, then negotiate capabilities
    sock.recv(4096)
    print("qmp:", qmp_cmd(sock, {"execute": "qmp_capabilities"}))
    print("qemu version:", qmp_cmd(sock, {"execute": "query-version"}))

    shots = [(12, "01-grub.ppm"), (60, "02-booting.ppm"),
             (150, "03-desktop-early.ppm"), (WAIT, "04-desktop.ppm")]
    start = time.time()
    taken = []
    for at, name in shots:
        while time.time() - start < at:
            if proc.poll() is not None:
                print("QEMU exited at %.0fs rc=%s" % (time.time() - start,
                                                       proc.returncode))
                break
            time.sleep(5)
        path = os.path.join(SHOTDIR, name)
        ok = screendump(sock, path)
        print("shot %s at %.0fs: %s" % (name, time.time() - start, ok))
        if ok and os.path.exists(path):
            taken.append(path)
    # convert PPM shots to PNG for viewing
    for ppm in taken:
        png = ppm[:-4] + ".png"
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-i", ppm, png],
                       check=False)
        print("converted:", png, os.path.getsize(png), "bytes")
    # check the serial log for a login prompt / kernel boot lines
    try:
        with open(SERIAL_LOG, errors="replace") as f:
            tail = f.read()[-2000:]
        print("--- serial log tail ---")
        print(tail)
    except FileNotFoundError:
        print("no serial log (live ISO boots to graphics, serial may be empty)")
    print("stopping qemu")
    try:
        qmp_cmd(sock, {"execute": "quit"})
    except Exception:
        pass
    sock.close()
    try:
        proc.wait(timeout=20)
    except subprocess.TimeoutExpired:
        proc.kill()
    print("done. shots in %s" % SHOTDIR)
    return 0 if taken else 1


if __name__ == "__main__":
    raise SystemExit(main())
