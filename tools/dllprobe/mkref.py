#!/usr/bin/env python3
"""Make tools/dllprobe/dllref.h from two DLLPROB logs:
    mkref.py WIN98.LOG WIN98RW.LOG > tools/dllprobe/dllref.h
One string for each case. Its lines start with a blank (both systems), "-"
(Windows 98 SE only) or "+" (win98rw only)."""
import difflib
import sys


def load(name):
    cases = []
    for line in open(name, encoding='latin-1'):
        line = line.rstrip('\r\n')
        if line.startswith('== '):
            cases.append([line, []])
        elif cases and not line.startswith('DLLPROB:'):
            cases[-1][1].append(line)
    return cases


print("""/* What each case of DLLPROB logs (tools/dllprobe/mkref.py): lines of both
 * systems, "-" of Windows 98 SE only, "+" of win98rw only. */
static const char *const refs[] = {""")
for (name, se), (_, ours) in zip(load(sys.argv[1]), load(sys.argv[2])):
    print('    /* %s */' % name)
    if 'INFO' in name:
        print('    NULL,')
        continue
    for d in difflib.ndiff(se, ours):
        if d[0] != '?':
            print('    "%s\\n"' % (d[0] + d[2:]).replace('\\', '\\\\').replace('"', '\\"'))
    print('    "",')
print('};')
