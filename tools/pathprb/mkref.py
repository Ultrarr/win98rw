#!/usr/bin/env python3
"""Make tools/pathprb/pathref.h from two PATHPRB logs:
    mkref.py WIN98.LOG WIN98RW.LOG > tools/pathprb/pathref.h
WIN98.LOG: PATHPRB run on Windows 98 SE; WIN98RW.LOG: the same on win98rw
(the known differences: cases where win98rw answers otherwise today)."""
import sys


def load(name):
    cases = {}
    for line in open(name, errors='replace'):
        if line.startswith('PATH '):
            _, case, crc = line.split()[:3]
            cases[case] = crc
    return cases


w98, ours = load(sys.argv[1]), load(sys.argv[2])
print('/* What PATHPRB logs on Windows 98 SE (tools/pathprb/mkref.py): the CRC of')
print(' * each case\'s line, and win98rw\'s where it still answers otherwise. */')
print('static const struct { const char *name; DWORD se, ours; } refs[] = {')
for case, crc in w98.items():
    print('    { "%s", 0x%s, 0x%s },' % (case, crc, ours.get(case, crc)))
print('};')
