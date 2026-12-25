#!/usr/bin/env python3
"""The host's side of VOLSWAP.EXE (scripts/volswap.sh).

  volswap.py make DIR FAT        a.img, b.img: two different disks
  volswap.py serve DIR LOG PID   changes the disk of the drive `stick` when
                                 the probe asks (QEMU's monitor at DIR/mon)
  volswap.py check DIR LOG       the probe's log and both disks: 0 if right

SPDX-License-Identifier: GPL-2.0-or-later"""
import os
import re
import socket
import struct
import subprocess
import sys
import time

START = 63
SHAPE = {'12': (12, 1, 8), '16': (64, 6, 4), '32': (40, 11, 1)}    # MiB, type, sectors per cluster


def run(*cmd, check=True):
    return subprocess.run(cmd, check=check, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)


def files_of(n):
    """The files of disk n, in the order they are written: at other places
    on the other disk."""
    files = [('WHO.TXT', b'this is disk ' + n.encode()),
             ('DATA.BIN', b''.join(b'%s data %08d ' % (n.encode(), i) for i in range(0, 400000 if n == 'A' else 300000, 16))),
             ('OLD.TXT', b'old ' * 500)]
    pad = ('PAD.BIN', bytes(3000 if n == 'A' else 150000))
    return files + [pad] if n == 'A' else [pad] + files


def make(where, fat):
    mib, kind, spc = SHAPE[fat]
    total = mib * 2048 // 1008 * 1008

    def chs(lba):
        c, r = divmod(lba, 1008)
        h, s = divmod(r, 63)
        return bytes([h, ((c >> 2) & 0xC0) | (s + 1), c & 0xFF])
    for n in 'AB':
        img = f'{where}/{n.lower()}.img'
        with open(img, 'wb') as f:
            f.truncate(total * 512)
            f.seek(446)
            f.write(b'\0' + chs(START) + bytes([kind]) + chs(total - 1) + struct.pack('<II', START, total - START))
            f.seek(510)
            f.write(b'\x55\xaa')
        run('mkfs.fat', '-F', fat, '-s', str(spc), '-n', 'DISK' + n, '-i', '1111000' + n, '-g', '16/63', '-h', '63',
            '--offset', str(START), img, str((total - START) // 2))
        for name, data in files_of(n):
            with open(f'{where}/{name}', 'wb') as f:
                f.write(data)
            run('mcopy', '-i', f'{img}@@{START * 512}', f'{where}/{name}', '::/')


def monitor(where, line):
    with socket.socket(socket.AF_UNIX) as s:
        s.settimeout(5)
        s.connect(where + '/mon')
        time.sleep(0.05)
        s.recv(4096)
        s.sendall(line.encode() + b'\n')
        time.sleep(0.1)
        s.recv(8192)


def serve(where, log, pid):
    done = 0
    while os.path.exists('/proc/' + pid):
        time.sleep(0.05)
        try:
            with open(log, 'rb') as f:
                asked = re.findall(rb'@DISK (\w+) ?(\w*)\r?\n', f.read())
        except OSError:
            continue
        for verb, disk in asked[done:]:
            done += 1
            if verb == b'end':
                return
            monitor(where, 'eject -f stick')
            if verb == b'load':
                monitor(where, f'change stick {where}/{disk.decode().lower()}.img raw')


def check(where, log):
    bad = []

    def want(ok, what):
        if not ok:
            bad.append(what)
    with open(log, 'rb') as f:
        lines = [m.decode('latin-1').rstrip() for m in re.findall(rb'VOLSWAP: ([^\n]*)', f.read())]
    want(lines and lines[-1] == 'done', 'the probe did not end')
    part, name = {}, None
    for line in lines:
        if re.match(r'\d ', line):
            name = line
            part[name] = []
        elif name:
            part[name].append(line)
    for title in ('1 disk A', '2 disk B', '2 disk A again', "3 disk B, A's files open", '3 disk A again', '3 closed',
                  '4 disk B', '6 disk A'):
        n = re.search('disk ([AB])', title)
        n = n[1] if n else 'A'
        text = '\n'.join(part.get(title, []))
        want(f'type 2 volume 1 [DISK{n}] 1111000{n.lower()} [FAT' in text, f'{title}: not the volume of disk {n}')
        want(f'[this is disk {n}]' in text, f'{title}: not the files of disk {n}')
    empty = '\n'.join(part.get('5 no disk', []))
    for line in ('type 2 volume 0 [] 00000000 [] error 21', 'space 0, 0 clusters of 0, error 15', 'search fails, error 21',
                 'open NOWHERE.TXT: fails, error 21'):
        want(line in empty, f'5 no disk: not "{line}"')
    for n, new, gone in (('A', {'A-CLOSED.TXT': b'c' * 3000}, 'OLD.TXT'),
                         ('B', {'B-NEW.TXT': b'b' * 5000, 'B-TWO.TXT': b'B' * 40000}, None)):
        img = f'{where}/{n.lower()}.img@@{START * 512}'
        with open(img.split('@')[0], 'rb') as f, open(f'{where}/part', 'wb') as g:
            f.seek(START * 512)
            g.write(f.read())
        r = run('fsck.fat', '-n', f'{where}/part', check=False)
        # Windows' VFAT.VXD puts a number of its own over a boot sector's OEM
        # name and brings FAT32's free count up to date later than the FAT: a
        # disk pulled out before that has an old hint, on Windows 98 SE too
        if os.environ.get('VFAT') and not [x for x in r.stdout.split('\n')[1:] if not re.match(
                r'There are differences between boot|This is mostly harmless|  ([3-9]|10):|  Not automatically|'
                r'Free cluster summary wrong|  Auto-correcting|Leaving filesystem unchanged|\S+/part: |$', x)]:
            r.returncode = 0
        want(r.returncode == 0, f'disk {n}: fsck.fat: {r.stdout[:800]}')
        files = dict(files_of(n), **new)
        files.pop(gone, None)
        for name, data in files.items():
            r = subprocess.run(['mtype', '-i', img, '::/' + name], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
            want(r.stdout == data, f'disk {n}: {name} is not what it was, or missing')
        there = {os.path.basename(x) for x in run('mdir', '-b', '-i', img, '::/').stdout.split()}
        other = {x for x in there if x.startswith('B-' if n == 'A' else 'A-')}
        want(not other, f'disk {n}: {other} of the other disk')
        if n == 'A':
            want(run('mdir', '-i', img, '::/A-DIR', check=False).returncode == 0, 'disk A: no A-DIR')
            want(gone not in there, f'disk A: {gone} is still there')
    for b in bad:
        print('volswap:', b)
    return bool(bad)


if __name__ == '__main__':
    sys.exit({'make': make, 'serve': serve, 'check': check}[sys.argv[1]](*sys.argv[2:]))
