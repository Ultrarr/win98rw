#!/usr/bin/env python3
"""Checks the display chip's hardware cursor in QEMU, for
scripts/test-qemu.sh: waits until the log (QEMU's debug console) shows
"ACCTEST: cursor shown at X,Y" (tests/acctest.c shows GDI32's arrow
there, over a blue square, for a few seconds), takes a screenshot through
the QEMU monitor and checks the arrow in it: black and white where it has
them, the blue square through the rest of its 32x32 pixels. QEMU draws
the chips' cursors only into what it shows, never into the video memory,
so this is the only way to see one.

    cursorshot.py LOG MONITOR-SOCKET PNG [SECONDS]

Exit 0 when the arrow is there, 1 otherwise; prints what it found.
"""
import os
import re
import socket
import struct
import sys
import time
import zlib

log, mon, png = sys.argv[1:4]
limit = float(sys.argv[4]) if len(sys.argv) > 4 else 80
MARK = re.compile(rb'ACCTEST: cursor shown at (\d+),(\d+)')
# GDI32's arrow (w32/gdi32/disp.c) is icons/cursors/cur-arrow.cur: '#' black,
# '.' white, '~' the screen inverted, ' ' the screen


def load_arrow():
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'icons', 'cursors', 'cur-arrow.cur')
    b = open(path, 'rb').read()
    off = struct.unpack('<I', b[18:22])[0]
    d = b[off:]
    xor, andm = d[48:176], d[176:304]       # 40-byte header, 2 colours, rows bottom up
    rows = []
    for y in range(32):
        x_row, a_row = xor[(31 - y) * 4:(32 - y) * 4], andm[(31 - y) * 4:(32 - y) * 4]
        row = ''
        for x in range(32):
            a = (a_row[x // 8] >> (7 - x % 8)) & 1
            v = (x_row[x // 8] >> (7 - x % 8)) & 1
            row += (' ' if not v else '~') if a else ('.' if v else '#')
        rows.append(row)
    return rows


ARROW = load_arrow()


def connect():
    for _ in range(100):
        try:
            s = socket.socket(socket.AF_UNIX)
            s.connect(mon)
            return s
        except OSError:
            time.sleep(0.1)
    return None


def write_png(w, h, pix, out):
    raw = b''.join(b'\0' + pix[y * w * 3:(y + 1) * w * 3] for y in range(h))
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    with open(out, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


def check(w, h, pix, cx, cy):
    bad = []
    for y in range(32):
        for x in range(32):
            c = ARROW[y][x] if y < len(ARROW) and x < len(ARROW[y]) else ' '
            if cx + x >= w or cy + y >= h:
                continue
            r, g, b = pix[((cy + y) * w + cx + x) * 3:((cy + y) * w + cx + x) * 3 + 3]
            if c == '#':
                good = max(r, g, b) <= 40
            elif c == '.':
                good = min(r, g, b) >= 215
            elif c == '~':
                good = r >= 200 and g >= 200 and b <= 40       # blue inverted: yellow
            else:
                good = b >= 200 and max(r, g) <= 40
            if not good:
                bad.append('(%d,%d) %r is %02x%02x%02x' % (x, y, c, r, g, b))
    return bad


s = connect()
if not s:
    print('cursorshot: no QEMU monitor')
    sys.exit(1)
s.settimeout(1)
start = time.time()
m = None
while time.time() - start < limit and not m:
    try:
        m = MARK.search(open(log, 'rb').read())
    except OSError:
        pass
    time.sleep(0.2)
if not m:
    print('cursorshot: ACCTEST did not show the cursor within %.0f s' % limit)
    sys.exit(1)
cx, cy = int(m.group(1)), int(m.group(2))
ppm = png[:-4] + '.ppm'
s.sendall(('screendump ' + ppm + '\n').encode())
for _ in range(50):
    if os.path.exists(ppm) and os.path.getsize(ppm) > 0:
        break
    time.sleep(0.1)
time.sleep(0.3)
try:
    parts = open(ppm, 'rb').read().split(maxsplit=4)
    assert parts[0] == b'P6' and parts[3] == b'255'
    w, h, pix = int(parts[1]), int(parts[2]), parts[4]
    os.remove(ppm)
except (OSError, AssertionError, IndexError, ValueError) as e:
    print('cursorshot: no screenshot:', e)
    sys.exit(1)
write_png(w, h, pix, png)
bad = check(w, h, pix, cx, cy)
if bad:
    print('cursorshot: the arrow at %d,%d is wrong in %d of 1024 pixels: %s' % (cx, cy, len(bad), '; '.join(bad[:8])))
    sys.exit(1)
print('cursorshot: the arrow at %d,%d on a %dx%d screen: PASS' % (cx, cy, w, h))
