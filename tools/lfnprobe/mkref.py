#!/usr/bin/env python3
"""Make tools/lfnprobe/lfnref.h from two LFNPROBE logs of the same build:
    mkref.py WIN98.LOG WIN98RW.LOG > tools/lfnprobe/lfnref.h
Both have the same calls in the same order. Where win98rw answers
otherwise today, its line is kept next to Windows 98's."""
import sys


def load(name):
    lines = (line.rstrip('\r\n') for line in open(name, encoding='latin-1'))
    return [line for line in lines if line.startswith('LFN ')]


def text(line):
    return '"%s"' % line.replace('\\', '\\\\').replace('"', '\\"') if line else 'NULL'


w98, ours = load(sys.argv[1]), load(sys.argv[2])
if len(w98) != len(ours):
    sys.exit('%d lines against %d' % (len(w98), len(ours)))
print('/* What LFNPROBE logs on Windows 98 SE (tools/lfnprobe/mkref.py), and what')
print(' * win98rw logs where it still differs. */')
print('static const struct { const char *se, *ours; } refs[] = {')
for a, b in zip(w98, ours):
    print('    { %s, %s },' % (text(a), text(None if a == b else b)))
print('};')
