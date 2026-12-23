#!/usr/bin/env python3
"""Make tools/hatchprb/hatchref.h from two HATCHPRB logs:
    mkref.py WIN98.LOG WIN98RW.LOG > tools/hatchprb/hatchref.h
Only the bitmaps' cases are kept: those on the screen depend on its depth.
Where win98rw draws a case otherwise today, its line is kept too."""
import sys


def load(name):
    cases = {}
    for line in open(name, errors='replace'):
        line = line.rstrip('\r\n')
        if line.startswith('HATCH ') and line.split()[1].split('-')[0] in ('32', '24', '565', '555', '8', '4', '1'):
            cases[line.split()[1]] = line
    return cases


w98, ours = load(sys.argv[1]), load(sys.argv[2])
print('/* What HATCHPRB logs on Windows 98 SE (tools/hatchprb/mkref.py), and what')
print(' * win98rw logs where it still differs. */')
print('static const struct { const char *se, *ours; } refs[] = {')
for name, line in w98.items():
    mine = ours.get(name, line)
    print('    { "%s", %s },' % (line, 'NULL' if mine == line else '"%s"' % mine))
print('};')
