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
import sys
import time

from qemulib import connect, take_ppm, write_png

log, mon, png = sys.argv[1:4]
limit = float(sys.argv[4]) if len(sys.argv) > 4 else 90
MARK = b'fonts from C:\\WINDOWS\\OEM'


def command(s, cmd):
    s.sendall(cmd.encode() + b'\n')
    time.sleep(0.5)
    try:
        s.recv(65536)
    except OSError:
        pass


s = connect(mon)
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
        w, h, pix = take_ppm(ppm)
        write_png(w, h, pix, png)
        print('sysboot: screen %dx%d, %s' % (w, h, os.path.basename(png)))
        ok = w >= 640 and h >= 480
    except (OSError, ValueError) as e:
        print('sysboot: no screenshot:', e)
else:
    print('sysboot: the shell did not start within %.0f s' % limit)
command(s, 'quit')
sys.exit(0 if ok else 1)
