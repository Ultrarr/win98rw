#!/usr/bin/env python3
"""Watches a boot of the system disk (build/system.img) in QEMU, for
scripts/test-qemu.sh: waits until the log (QEMU's debug console) shows
that GDI32 loaded the fonts from C:\\WINDOWS, which the desktop shell does
when it starts, gives it a few seconds to draw, then takes a screenshot
through the QEMU monitor, saves it as PNG and quits QEMU.

    sysboot.py LOG MONITOR-SOCKET PNG [SECONDS]

Exit 0 when the shell started and the screen is in a graphics mode
(at least 640x480; FreeDOS's text mode is 720x400), 1 otherwise.
"""
import os
import socket
import struct
import sys
import time
import zlib

log, mon, png = sys.argv[1:4]
limit = float(sys.argv[4]) if len(sys.argv) > 4 else 90
MARK = b'fonts from C:\\WINDOWS\\OEM'


def connect():
    for _ in range(100):
        try:
            s = socket.socket(socket.AF_UNIX)
            s.connect(mon)
            return s
        except OSError:
            time.sleep(0.1)
    return None


def command(s, cmd):
    s.sendall(cmd.encode() + b'\n')
    time.sleep(0.5)
    try:
        s.recv(65536)
    except OSError:
        pass


def write_png(ppm, out):
    data = open(ppm, 'rb').read()
    parts = data.split(maxsplit=4)
    assert parts[0] == b'P6' and parts[3] == b'255'
    w, h, pix = int(parts[1]), int(parts[2]), parts[4]
    raw = b''.join(b'\0' + pix[y * w * 3:(y + 1) * w * 3] for y in range(h))
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    with open(out, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))
    return w, h


s = connect()
if not s:
    print('sysboot: no QEMU monitor')
    sys.exit(1)
s.settimeout(1)
start = time.time()
seen = False
while time.time() - start < limit:
    try:
        seen = MARK in open(log, 'rb').read()
    except OSError:
        pass
    if seen:
        break
    time.sleep(0.5)
ok = 0
if seen:
    print('sysboot: shell started after %.0f s' % (time.time() - start))
    time.sleep(4)
    ppm = png[:-4] + '.ppm'
    command(s, 'screendump ' + ppm)
    for _ in range(20):
        if os.path.exists(ppm) and os.path.getsize(ppm) > 0:
            break
        time.sleep(0.2)
    try:
        w, h = write_png(ppm, png)
        os.remove(ppm)
        print('sysboot: screen %dx%d, %s' % (w, h, os.path.basename(png)))
        ok = w >= 640 and h >= 480
    except (OSError, AssertionError, IndexError, ValueError) as e:
        print('sysboot: no screenshot:', e)
else:
    print('sysboot: the shell did not start within %.0f s' % limit)
command(s, 'quit')
sys.exit(0 if ok else 1)
