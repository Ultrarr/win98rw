#!/usr/bin/env python3
"""Make the references of FONTPRB (fontref.h) or ROTPRB (tools/rotprb/rotref.h)
from two of its logs:
    mkref.py FONTPRB WIN98.LOG WIN98RW.LOG > tools/fontprb/fontref.h
Only the checksums are kept, in the order of the cases (the system's own
fonts, own-*, are left out)."""
import sys


probe = sys.argv[1]


def load(name):
    cases = []
    for line in open(name, errors='replace'):
        f = line.split()
        if len(f) > 2 and f[0] + 'PRB' == probe and not f[1].startswith('own-'):
            cases.append((f[1], f[2]))
    return cases


w98, ours = load(sys.argv[2]), load(sys.argv[3])
if [c[0] for c in w98] != [c[0] for c in ours]:
    sys.exit('the logs have other cases')
print(f'/* The checksums {probe} logs on Windows 98 SE (tools/fontprb/mkref.py) */')
print('static const DWORD se[] = {')
for i in range(0, len(w98), 8):
    print('    ' + ' '.join('0x%s,' % c[1] for c in w98[i:i + 8]))
print('};')
print('/* and those of win98rw where it still differs */')
print('static const struct { int i; DWORD crc; } ours[] = {')
for i, (a, b) in enumerate(zip(w98, ours)):
    if a != b:
        print('    { %d, 0x%s },  /* %s */' % (i, b[1], a[0]))
print('};')
