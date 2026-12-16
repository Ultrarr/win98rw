#!/usr/bin/env python3
"""Make tools/penprobe/penref.h from PENPROBE logs:
    mkref.py WIN98.LOG WIN98RW.LOG > tools/penprobe/penref.h
WIN98.LOG: PENPROBE run on Windows 98 SE; WIN98RW.LOG: the same on win98rw
(the known differences: cases where win98rw draws otherwise today)."""
import sys

def load(f):
    pens, api = {}, []
    order = []
    for l in open(f, errors='replace'):
        l = l.rstrip('\r\n')
        if l.startswith('PEN '):
            name, rest = l[4:].split(' ', 1)
            crc, extra = rest[:8], rest[8:]
            pens[name] = (crc, extra)
            order.append(name)
        elif l.startswith('PENAPI '):
            api.append(l)
    return pens, api, order

w98, api, order = load(sys.argv[1])
ours, _, _ = load(sys.argv[2])
print('/* What PENPROBE logs on Windows 98 SE (tools/penprobe/mkref.py): each case\'s')
print(' * CRC, and win98rw\'s where it still draws the case otherwise. */')
print('static const struct { const char *name; DWORD w98, ours; const char *extra; } refs[] = {')
for n in order:
    c, e = w98[n]
    o = ours.get(n, (c, e))[0]
    print('    { "%s", 0x%s, 0x%s, "%s" },' % (n, c, o, e))
print('};')
print('static const char *const api_refs[] = {')
for l in api:
    print('    "%s",' % l.replace('\\', '\\\\').replace('"', '\\"'))
print('};')
