#!/usr/bin/env python3
"""Make tools/apiprobe/apiref.h from two APIPROBE logs:
    mkref.py WIN98.LOG WIN98RW.LOG > tools/apiprobe/apiref.h
A line is known by its text up to the first colon. Where win98rw answers
otherwise today, or not at all (a function it does not have), its line is
kept next to Windows 98's."""
import sys


def load(name):
    lines = {}
    for line in open(name, encoding='latin-1'):
        line = line.rstrip('\r\n')
        if line.startswith('API '):
            key, n = line.split(':')[0], 0
            while (key, n) in lines:    # the same call again
                n += 1
            lines[key, n] = line
    return lines


def text(line):
    return '"%s"' % line.replace('\\', '\\\\').replace('"', '\\"') if line else 'NULL'


w98, ours = load(sys.argv[1]), load(sys.argv[2])
print('/* What APIPROBE logs on Windows 98 SE (tools/apiprobe/mkref.py), and what')
print(' * win98rw logs where it still differs. */')
print('static const struct { const char *se, *ours; } refs[] = {')
for key, line in w98.items():
    mine = ours.get(key)
    if mine:
        print('    { %s, %s },' % (text(line), text(None if mine == line else mine)))
for key, line in ours.items():
    if key not in w98:
        print('    { NULL, %s },' % text(line))
print('};')
