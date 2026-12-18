#!/usr/bin/env python3
"""Drive FSPROBE.EXE from outside through QEMU's monitor.

    fsdrive.py MONITOR_SOCKET DEBUGCON_LOG OUT_DIR [TIMEOUT_S]

Follows the probe's lines on the debug console (port E9h) and answers
its requests: "@ALTTAB" sends Alt+Tab, "@KEY x" sends the key and
"@SHOT name" saves the screen as OUT_DIR/name.png. For every picture it
counts the 16x16 colour blocks of the probe's palette that are on the
screen (entry i = red i, green 3i, blue 255-i). Ends at "FSPROBE: done"
(or another probe's "...PROBE: done", LOSTPROBE's for one).
Needs Pillow. Works the same for Windows 98 and win98rw.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import socket
import sys
import time

from PIL import Image


def monitor(sock, cmd):
    s = socket.socket(socket.AF_UNIX)
    s.connect(sock)
    s.settimeout(2)
    try:
        s.recv(4096)
    except OSError:
        pass
    s.sendall((cmd + "\n").encode())
    time.sleep(0.3)
    try:
        s.recv(65536)
    except OSError:
        pass
    s.close()


def palette_blocks(path):
    im = Image.open(path).convert("RGB")
    w, h = im.size
    hits = 0
    for i in range(256):
        row, col = divmod(i, 16)
        x = int((col + 0.5) * w / 16)
        y = int((row + 0.5) * h / 16)
        r, g, b = im.getpixel((x, y))
        want = (i, (3 * i) & 255, 255 - i)
        if all(abs(a - e) <= 4 for a, e in zip((r, g, b), want)):
            hits += 1
    return w, h, hits


def main():
    sock, log, out = sys.argv[1:4]
    limit = float(sys.argv[4]) if len(sys.argv) > 4 else 600
    os.makedirs(out, exist_ok=True)
    start = time.time()
    seen = 0
    while time.time() - start < limit:
        try:
            with open(log, "rb") as f:
                lines = f.read().decode("latin-1").splitlines()
        except OSError:
            lines = []
        new, seen = lines[seen:], len(lines)
        for ln in new:
            if ln.startswith("@ALTTAB"):
                print(ln, flush=True)
                monitor(sock, "sendkey alt-tab")
            elif ln.startswith("@KEY "):
                print(ln, flush=True)
                monitor(sock, "sendkey " + ln[5:].strip())
            elif ln.startswith("@SHOT "):
                name = ln[6:].strip()
                ppm = os.path.join(out, name + ".ppm")
                monitor(sock, "screendump " + ppm)
                time.sleep(0.7)
                png = os.path.join(out, name + ".png")
                Image.open(ppm).save(png)
                os.remove(ppm)
                w, h, hits = palette_blocks(png)
                print(f"SHOT {name}: {w}x{h}, probe palette blocks {hits}/256", flush=True)
            elif ln.rstrip().endswith("PROBE: done"):
                print("done", flush=True)
                return 0
        time.sleep(0.2)
    print("timeout", flush=True)
    return 1


if __name__ == "__main__":
    sys.exit(main())
