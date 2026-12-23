#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# mkdiscs.py DIR: the discs of CDSWAP.EXE and CDSWAPD.COM in DIR:
#   a.iso, b.iso   data discs with the same names, other contents and places
#   audio.cue      three audio tracks (10, 8 and 12 s of 440, 880, 1760 Hz)
#   mixed.cue      a.iso as track 1 and two audio tracks after it
#   two.cue        two audio tracks
#   plain.iso      a.iso without its Joliet descriptor
import math
import os
import struct
import subprocess
import sys

out = sys.argv[1]
os.makedirs(out, exist_ok=True)
mkiso = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'scripts', 'mkiso.py')


def put(name, data):
    with open(os.path.join(out, name), 'wb') as f:
        f.write(data)
    return os.path.join(out, name)


def big(disc):
    return b''.join(struct.pack('<I', ord(disc) << 24 | i) for i in range(0, 1000000, 4))


def tone(hz, seconds):
    period = 44100 // hz * 100
    wave = [int(12000 * math.sin(2 * math.pi * hz * i / 44100)) for i in range(period)]
    one = b''.join(struct.pack('<hh', w, w) for w in wave)
    size = seconds * 75 * 2352
    return (one * (size // len(one) + 1))[:size]


for d in 'AB':
    files = ['ID.TXT=' + put('id.tmp', b'This is disc %s.\r\n' % d.encode()),
             'BIG.BIN=' + put('big.tmp', big(d)),
             'ONLY%s.TXT=' % d + put('only.tmp', b'only here\r\n')]
    if d == 'B':
        files.insert(0, '0PAD.BIN=' + put('pad.tmp', b'P' * 300000))
    subprocess.check_call([sys.executable, mkiso, os.path.join(out, d.lower() + '.iso'), 'DISC_' + d] + files)
with open(os.path.join(out, 'a.iso'), 'rb') as f:
    iso = f.read()
put('plain.iso', iso[:17 * 2048] + iso[18 * 2048:19 * 2048] + iso[18 * 2048:])
for t in ('id', 'big', 'only', 'pad'):
    os.remove(os.path.join(out, t + '.tmp'))

for n, (hz, sec) in enumerate(((440, 10), (880, 8), (1760, 12)), 1):
    put('t%d.bin' % n, tone(hz, sec))


def cue(name, first, tracks):
    s = ''
    n = 1
    if first:
        s += 'FILE "%s" BINARY\r\n  TRACK 01 MODE1/2048\r\n    INDEX 01 00:00:00\r\n' % first
        n = 2
    for t in tracks:
        s += 'FILE "%s" BINARY\r\n  TRACK %02d AUDIO\r\n    INDEX 01 00:00:00\r\n' % (t, n)
        n += 1
    put(name, s.encode())


cue('audio.cue', None, ['t1.bin', 't2.bin', 't3.bin'])
cue('mixed.cue', 'a.iso', ['t2.bin', 't3.bin'])
cue('two.cue', None, ['t2.bin', 't3.bin'])
