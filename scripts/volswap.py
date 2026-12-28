#!/usr/bin/env python3
"""The host's side of VOLSWAP.EXE (scripts/volswap.sh).

  volswap.py make DIR FAT        a.img, b.img: two different disks
  volswap.py serve DIR LOG PID   changes the disk of the drive `stick` when
                                 the probe asks (QEMU's monitor at DIR/mon)
  volswap.py check DIR LOG       the probe's log and both disks: 0 if right

SPDX-License-Identifier: GPL-2.0-or-later"""
import difflib
import os
import re
import socket
import struct
import subprocess
import sys
import time

START = 63                          # a diskette has no partitions: 0 (start_of)
SHAPE = {'12': (12, 1, 8), '16': (64, 6, 4), '32': (40, 11, 1)}    # MiB, type, sectors per cluster


def start_of(where):
    """The first sector of the FAT volume of a.img and b.img"""
    return 0 if os.path.getsize(where + '/a.img') == 2880 * 512 else START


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


def fill(where, img, start, n):
    for name, data in files_of(n):
        with open(f'{where}/{name}', 'wb') as f:
            f.write(data)
        run('mcopy', '-i', f'{img}@@{start * 512}', f'{where}/{name}', '::/')


# On the diskettes of the case floppy-names: written by Linux (mtools)
LONG = 'Written by another system.txt'
INNER = 'Directory of another system/Inner file with a long name.txt'


def make(where, fat, driver=''):
    if driver == 'names':
        for n in 'AB':
            img = f'{where}/{n.lower()}.img'
            run('mkfs.fat', '-C', '-n', 'DISK' + n, '-i', '1111000' + n, img, '1440')
            run('mmd', '-i', img, '::/' + INNER.split('/')[0], '::/Empty directory')
            for name in ('WHO.TXT', LONG, INNER):
                with open(where + '/part', 'wb') as f:
                    f.write(b'this is disk ' + n.encode())
                run('mcopy', '-i', img, where + '/part', '::/' + name)
        os.replace(where + '/b.img', where + '/b0.img')
        with open(where + '/b0.img', 'rb') as f, open(where + '/b.img', 'wb') as g:
            g.write(f.read())
        return
    if fat == 'floppy':
        for n in 'AB':
            img = f'{where}/{n.lower()}.img'
            run('mkfs.fat', '-C', '-n', 'DISK' + n, '-i', '1111000' + n, img, '1440')
            fill(where, img, 0, n)
        return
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
        fill(where, img, START, n)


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
    done, drive = 0, 'stick' if start_of(where) else 'floppy0'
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
            monitor(where, 'eject -f ' + drive)
            if verb in (b'load', b'protect'):
                monitor(where, f'change {drive} {where}/{disk.decode().lower()}.img raw read-' + ('only' if verb == b'protect' else 'write'))


def check_names(where, log):
    """FLOPPRB: what Windows 98 SE says to the same calls, and then both disks"""
    bad = []
    with open(log, 'rb') as f:
        got = [m.decode('latin-1').rstrip() for m in re.findall(rb'FLOPPRB: ([^\n]*)', f.read())]
    with open(os.path.dirname(os.path.abspath(__file__)) + '/../tools/flopprb/se.txt') as f:
        want = f.read().splitlines()
    bad += [x for x in difflib.unified_diff(want, got, 'Windows 98 SE', 'here', lineterm='', n=1)]
    a, b = where + '/a.img', where + '/b.img'
    r = run('fsck.fat', '-n', a, check=False)
    if r.returncode:
        bad.append('disk A: fsck.fat: ' + r.stdout[:800])
    for name, data in (('WHO.TXT', b'this is disk A'), (LONG, b'this is disk A'), (INNER, b'this is disk A'),
                       ('Renamed to another long name.txt', b'a' * 3000), ('Copied on the same diskette.txt', b'a' * 3000),
                       ('Directory with a long name/A file inside it.document', b'i' * 5000),
                       ('Directory with a long name/Moved here.txt', b'b' * 700), ('The last one.txt', b'e' * 1234)):
        r = subprocess.run(['mtype', '-i', a, '::/' + name], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        if r.stdout != data:
            bad.append(f'disk A: {name} is not what it was, or missing')
    with open(b, 'rb') as f, open(where + '/b0.img', 'rb') as g:
        if f.read() != g.read():
            bad.append('disk B changed, though it is write-protected')
    for x in bad:
        print('volswap:', x)
    return bool(bad)


def check(where, log):
    if os.path.exists(where + '/b0.img'):
        return check_names(where, log)
    bad, start = [], start_of(where)

    def want(ok, what):
        if not ok:
            bad.append(what)
    with open(log, 'rb') as f:
        trace = f.read()
        lines = [m.decode('latin-1').rstrip() for m in re.findall(rb'VOLSWAP: ([^\n]*)', trace)]
    want(lines and lines[-1] == 'done', 'the probe did not end')
    part, name = {}, None
    for line in lines:
        if re.match(r'\d ', line):
            name = line
            part[name] = []
        elif name:
            part[name].append(line)
    absent = os.environ.get('VOLSWAP_MODE') == 'absent'
    titles = ['1 disk A', '2 disk B', '2 disk A again']
    if not absent:
        titles += ["3 disk B, A's files open", '3 disk A again', '3 closed', '4 disk B', '6 disk A']
    for title in titles:
        n = re.search('disk ([AB])', title)
        n = n[1] if n else 'A'
        text = '\n'.join(part.get(title, []))
        want(f'type 2 volume 1 [DISK{n}] 1111000{n.lower()} [FAT' in text, f'{title}: not the volume of disk {n}')
        want(f'[this is disk {n}]' in text, f'{title}: not the files of disk {n}')
    empty = '\n'.join(part.get('5 no disk', []))
    errors = ['type 2 volume 0 [] 00000000 [] error 21', 'space 0, 0 clusters of 0, error 15', 'search fails, error 21']
    if not absent:
        errors.append('open NOWHERE.TXT: fails, error 21')
    for line in errors:
        want(line in empty, f'5 no disk: not "{line}"')
    a = {'A-CLOSED.TXT': b'c' * 3000}
    b = {'B-NEW.TXT': b'b' * 5000}
    if not absent:
        b['B-TWO.TXT'] = b'B' * 40000
    # The stock VFAT has its own write-back and error policy. Check the
    # stronger guarantees for the kernel and its built-in FAT driver.
    if not os.environ.get('VFAT'):
        def expect(line, count=1):
            want(lines.count('  ' + line) == count, f'expected {count} occurrence(s) of "{line}"')

        want(not re.search(rb'\b[1-9]\d* sectors not written', trace), 'pending sectors lost')
        expect("write 20000 to A's: 1 count 20000 error 0", 1 if absent else 2)
        expect("read A's DATA.BIN at 0: 1 count 16 [A data 00000000 ] error 0")
        expect("close A's DATA.BIN: 1 error 0")
        expect("close A's: 1 error 0", 1 if absent else 2)
        a['A-OPEN.TXT'] = b'o' * 20000
        if absent:
            expect('write after eject: 0 count 0 error 21')
            expect('read after eject at 100000: 0 count 0 [] error 21')
        else:
            expect("write 20000 more to A's: 0 count 0 error 21")
            expect("read A's DATA.BIN at 100000: 0 count 0 [] error 21")
            expect("write 100 more to A's: 0 count 0 error 21")
            expect("read A's DATA.BIN at 200000: 1 count 16 [A data 00200000 ] error 0")
            expect("write 100 to A's: 1 count 100 error 0")
            a['A-OPEN.TXT'] += b'r' * 100
            a['A-LATE.TXT'] = b'l' * 20000
    for n, new, gone in (('A', a, 'OLD.TXT'), ('B', b, None)):
        img = f'{where}/{n.lower()}.img@@{start * 512}'
        with open(img.split('@')[0], 'rb') as f, open(f'{where}/part', 'wb') as g:
            f.seek(start * 512)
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
