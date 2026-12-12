#!/usr/bin/env python3
# tostart.py: from boot (intro playing) to a running NFS2 SE race, by screenshots. MON = QEMU monitor socket.
import os, sys, time, socket
from PIL import Image
SOCK = os.environ.get('MON', '/tmp/nfs2.sock')
def mon(c):
    s = socket.socket(socket.AF_UNIX); s.connect(SOCK); s.recv(4096)
    s.send((c + '\n').encode()); time.sleep(0.5); s.close()
def shot():
    p = '/tmp/ts-%d.ppm' % os.getpid(); mon('screendump ' + p); time.sleep(1.0)
    return Image.open(p).convert('RGB')
ROWS = {'set': 137, 'track': 173, 'p1': 209, 'opp': 283, 'start': 322}
def white(im, x0, x1, y):
    return sum(1 for x in range(x0, x1) for yy in range(y - 8, y + 8) if min(im.getpixel((x, yy))) > 200)
def cursor_row(im):
    best = None
    for k, y in ROWS.items():
        w = white(im, 172, 196, y + 4)
        if w > 8 and (best is None or w > best[1]): best = (k, w)
    return best and best[0]
t0 = time.time()
while time.time() - t0 < float(sys.argv[1] if len(sys.argv) > 1 else 600):
    im = shot()
    ok = im.size == (640, 480)
    r = cursor_row(im) if ok else None
    logo = ok and (r is not None or white(im, 20, 210, 60) > 1000)
    print(round(time.time() - t0), 'size', im.size, 'logo', logo, 'cursor', r, flush=True)
    if r == 'start': mon('sendkey ret 300'); print('race', flush=True); sys.exit(0)
    if r: mon('sendkey down 300'); time.sleep(2.5); continue
    if logo: mon('sendkey esc 300'); time.sleep(4); continue   # a submenu is open
    if ok: mon('sendkey ret 300'); time.sleep(6)               # intro video: Enter skips it
    else: time.sleep(5)                                         # still booting (desktop mode)
print('no start'); sys.exit(1)
