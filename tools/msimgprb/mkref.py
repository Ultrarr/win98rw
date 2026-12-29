#!/usr/bin/env python3
"""Make tools/msimgprb/msimgref.h from two MSIMGPRB logs of all groups:
    mkref.py WIN98.LOG WIN98RW.LOG > tools/msimgprb/msimgref.h
The CRC-32 of each case's line on Windows 98 SE in their order, and of
win98rw's where it answers or draws otherwise today."""
import sys
import zlib


def load(name):
    cases = []
    for line in open(name, errors='replace'):
        p = line.split()
        if p[:1] == ['MSIMG']:
            if len(p) == 5 and p[3].isdigit() and p[3] != '0':
                p[3] = '1'
            cases.append((p[1], zlib.crc32(' '.join(p).encode())))
    return cases


def rows(items, n):
    return ',\n'.join('    ' + ', '.join(items[i:i + n]) for i in range(0, len(items), n))


w98, ours = load(sys.argv[1]), load(sys.argv[2])
if [c[0] for c in w98 if c[0] != 'export'] != [c[0] for c in ours if c[0] != 'export']:
    sys.exit('the logs do not have the same cases')
other = [(i, o[0], o[1]) for i, (w, o) in enumerate(zip(w98, ours)) if w != o]
print('/* What MSIMGPRB logs on Windows 98 SE (tools/msimgprb/mkref.py): the CRC of')
print(" * each case's line, and win98rw's where it differs (docs/cleanroom/msimg32.md). */")
print('static const DWORD se[] = {')
print(rows(['0x%08x' % c[1] for c in w98], 10))
print('};')
print('static const struct { int i; DWORD crc; } ours[] = {')
print(rows(['{ %d, 0x%08x }' % (i, crc) for i, name, crc in other], 5))
print('};')
print(len(w98), 'cases,', len(other), 'differ', file=sys.stderr)
