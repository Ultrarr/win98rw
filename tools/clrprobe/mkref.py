#!/usr/bin/env python3
"""Make tools/clrprobe/clrref.h from CLRPROBE's log on Windows 98 SE
(CLRPROBE /S /8 with a Cirrus card):
    mkref.py CLRPROBE.LOG > tools/clrprobe/clrref.h
The 256-colour bitmap and those in memory are kept: the lines of the screen
depend on where the window lies and on the driver."""
import sys

print('/* What CLRPROBE logs on Windows 98 SE (tools/clrprobe/mkref.py). */')
print('static const char *const refs[] = {')
for line in open(sys.argv[1], errors='replace'):
    if line.startswith(('CLR ddb8-', 'CLR 565-', 'CLR 555-', 'CLR 24-')):
        print('    "%s",' % line.rstrip('\r\n'))
print('};')
