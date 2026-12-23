#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# cddrive.py E9LOG DISCS SOCKET [--qemu DRIVE] [--limit S] [--until TEXT]
# Changes the disc of the emulated CD-ROM drive when a probe asks for it
# ("@CD load A", "@CD eject" in the debug console's log; the discs are
# mkdiscs.py's). SOCKET is 86Box's automation socket (--automation unix:PATH),
# or QEMU's monitor with --qemu and the drive's name (e.g. ide1-cd0; QEMU
# has no audio discs). When the log stands still for --stall seconds a
# picture is taken (SOCKET.N.png, or .ppm) and Esc is pressed: Windows 98
# asks for the disc of an open file on a blue screen. "@CD later A" is
# done at such a stop, with Enter in place of Esc. Ends at TEXT (default "done") or after S seconds.
import argparse
import os
import socket
import time

ap = argparse.ArgumentParser()
ap.add_argument('log')
ap.add_argument('discs')
ap.add_argument('socket')
ap.add_argument('--qemu')
ap.add_argument('--limit', type=float, default=600)
ap.add_argument('--stall', type=float, default=12)
ap.add_argument('--until', default=': done')
a = ap.parse_args()
names = {'A': 'a.iso', 'B': 'b.iso', 'AUDIO': 'audio.cue', 'MIXED': 'mixed.cue',
         'TWO': 'two.cue', 'PLAIN': 'plain.iso'}


def send(cmd):
    s = socket.socket(socket.AF_UNIX)
    s.settimeout(5)
    s.connect(a.socket)
    f = s.makefile('rwb')
    if a.qemu:
        time.sleep(0.1)
        s.recv(4096)
    f.write(cmd.encode() + b'\n')
    f.flush()
    if a.qemu:
        time.sleep(0.2)
        r = s.recv(4096)
    else:
        r = f.readline()
    s.close()
    return r.decode('latin-1').strip()


def disc(words):
    if words[0] == 'eject':
        return send('eject -f ' + a.qemu if a.qemu else 'cd eject 0')
    path = os.path.abspath(os.path.join(a.discs, names[words[1]]))
    if a.qemu:  # "change" alone is refused while the guest holds the door
        send('eject -f ' + a.qemu)
        return send('change %s %s' % (a.qemu, path))
    return send('cd load 0 ' + path)


def key(name, code):
    if a.qemu:
        return send('sendkey ' + name)
    send('key down %d' % code)
    send('key up %d' % code)


later = None
t0 = last = time.time()
pos = shots = 0
rest = ''
while time.time() - t0 < a.limit:
    time.sleep(0.1)
    try:
        with open(a.log, 'rb') as f:
            f.seek(pos)
            new = f.read()
    except FileNotFoundError:
        continue
    if new:
        pos += len(new)
        last = time.time()
        rest += new.decode('latin-1')
        *lines, rest = rest.split('\n')
        for x in lines:
            if '@CD ' in x:
                w = x.split('@CD ')[1].split()
                if w[0] == 'later':
                    later = w[1]
                    continue
                later = None
                r = disc(w)
                print('%6.1f %s -> %s' % (time.time() - t0, x.strip(), r), flush=True)
            elif 'CDSWAP' in x and a.until in x:
                raise SystemExit(0)
    elif pos and time.time() - last > a.stall:
        last = time.time()
        shots += 1
        pic = '%s.%d.%s' % (a.socket, shots, 'ppm' if a.qemu else 'png')
        send(('screendump ' if a.qemu else 'screenshot ') + pic)
        time.sleep(1)
        if later:
            r = disc(['load', later])
            print('%6.1f @CD later %s -> %s' % (time.time() - t0, later, r), flush=True)
            time.sleep(3)
        key('ret' if later else 'esc', 28 if later else 1)
        print('%6.1f no output, picture %s, %s' % (time.time() - t0, pic, 'Enter' if later else 'Esc'), flush=True)
        later = None
raise SystemExit('cddrive: time limit')
