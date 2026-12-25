#!/usr/bin/env python3
"""Make tools/timeprob/timeref.h from the logs of both programs:
    mkref.py DOS98.LOG DOSRW.LOG WIN98.LOG WINRW.LOG > tools/timeprob/timeref.h
(TIMEPRBD on Windows 98 and on win98rw, then TIMEPRBW.) All have the same
calls in the same order. Where win98rw answers otherwise today, its line is
kept next to Windows 98's."""
import sys


def load(name):
    lines = (line.rstrip('\r\n') for line in open(name, encoding='latin-1'))
    return [line for line in lines if line.startswith('TIME ')]


def row(a, b):
    return '    { "%s", %s },' % (a, 'NULL' if a == b else '"%s"' % b)


logs = [load(name) for name in sys.argv[1:5]]
if len(logs) != 4 or len({len(log) for log in logs}) != 1:
    sys.exit('four logs with the same calls: %s lines' % [len(log) for log in logs])
print('/* What TIMEPRBD and TIMEPRBW log on Windows 98 SE (tools/timeprob/mkref.py),')
print(' * and what win98rw logs where it still differs. */')
print('static const struct { const char *se, *ours; } refs[] = {')
for d98, drw, w98, wrw in zip(*logs):
    dos, win = row(d98, drw), row(w98, wrw)
    print(dos if dos == win else '#ifdef __WINDOWS__\n%s\n#else\n%s\n#endif' % (win, dos))
print('};')
