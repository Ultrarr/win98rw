#!/usr/bin/env python3
"""Watches a boot of the system disk (build/system.img) in QEMU, for
scripts/test-qemu.sh: waits until the log (QEMU's debug console) shows
that GDI32 loaded the fonts from C:\\WINDOWS, which the desktop shell does
when it starts, gives it a few seconds to draw, then takes a screenshot
through the QEMU monitor, saves it as PNG and quits QEMU.

    sysboot.py LOG MONITOR-SOCKET PNG [SECONDS]

Exit 0 when the shell started and the screen is in a graphics mode
(at least 640x480; FreeDOS's text mode is 720x400), 1 otherwise.

When the shell does not start, it prints where the machine stands: the
CPU's registers a few times, the interrupt controllers, the first text
of the screen and a picture (docs/testing/boot.md, "A boot that stops").
"""
import os
import sys
import time

from qemulib import connect, take_ppm, write_png

log, mon, png = sys.argv[1:4]
limit = float(sys.argv[4]) if len(sys.argv) > 4 else 90
MARK = b'fonts from C:\\WINDOWS\\OEM'


def command(s, cmd):
    """Sends cmd and returns what the monitor says until its next prompt."""
    s.sendall(cmd.encode() + b'\n')
    out = b''
    end = time.time() + 3
    while time.time() < end:
        try:
            part = s.recv(65536)
        except OSError:
            break
        if not part:
            break
        out += part
        if b'\n' in out and out.rstrip().endswith(b'(qemu)'):
            break
    # the monitor echoes the command, with escape sequences, on the first line
    text = out.decode('latin-1').replace('\r', '')
    return text.partition('\n')[2].rpartition('(qemu)')[0]


def end_qemu(s):
    """Quits QEMU. The socket stays open until QEMU closes it: on a busy
    host it may not have read the command yet."""
    try:
        s.sendall(b'quit\n')
        s.settimeout(20)
        while s.recv(65536):
            pass
    except OSError:
        pass


def screenshot(s):
    """The screen as PNG; its width and height, or None."""
    ppm = png[:-4] + '.ppm'
    command(s, 'screendump ' + ppm)
    for _ in range(20):
        if os.path.exists(ppm) and os.path.getsize(ppm) > 0:
            break
        time.sleep(0.2)
    try:
        w, h, pix = take_ppm(ppm)
        write_png(w, h, pix, png)
    except (OSError, ValueError) as e:
        print('sysboot: no screenshot:', e)
        return None
    print('sysboot: screen %dx%d, %s' % (w, h, os.path.basename(png)))
    return w, h


def where(s):
    """Where a machine that stopped stands."""
    for _ in range(5):                  # one place or a loop, HLT=1: it waits
        regs = command(s, 'info registers').split('\n')
        print('\n'.join(x for x in regs if x.startswith(('EAX', 'ESI', 'EIP', 'CS', 'SS', 'CR0'))))
        time.sleep(0.2)
    print('\n'.join(x for x in command(s, 'info pic').split('\n') if x.startswith('pic')))
    cells = bytes(int(v, 16) for line in command(s, 'xp /4000xb 0xb8000').split('\n')
                  for v in line.partition(':')[2].split())
    for y in range(0, len(cells), 160):
        line = cells[y:y + 160:2].decode('cp437').replace('\0', ' ').rstrip()
        if line:
            print('screen: ' + line)


s = connect(mon)
if not s:
    print('sysboot: no QEMU monitor')
    sys.exit(1)
s.settimeout(1)
command(s, 'info status')               # past the monitor's greeting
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
    size = screenshot(s)
    ok = size is not None and size[0] >= 640 and size[1] >= 480
else:
    print('sysboot: the shell did not start within %.0f s' % limit)
    where(s)
    screenshot(s)
end_qemu(s)
sys.exit(0 if ok else 1)
