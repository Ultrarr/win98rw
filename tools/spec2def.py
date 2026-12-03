#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A .spec file (Wine's and ReactOS's export lists) to a MinGW .def file for
i386: stdcall, fastcall, cdecl and extern entries (every argument is 4
bytes but double and int64). Usage: spec2def.py file.spec NAME.SYS out.def
[--implib], where --implib writes the .def for an import library
(dlltool -k) instead: decorated names, no private, data or C++ entries."""
import re, sys
out = ['LIBRARY ' + sys.argv[2], 'EXPORTS']
for ln in open(sys.argv[1]):
    ln = ln.split('#')[0].strip()
    if not ln or ln.startswith(';'):
        continue
    m = re.match(r'@\s+(\w+)\s+((?:-\S+\s+)*)(\S+?)\s*(?:\((.*?)\))?(?:\s+(\S+))?$', ln)
    if not m:
        continue
    kind, flags, name, args, target = m.groups()
    if '-arch=' in flags and 'i386' not in flags and 'x86' not in flags:
        continue
    if re.search(r'-arch=\S*!?(amd64|arm|win64)', flags) and 'i386' not in flags:
        continue
    impl = target or name
    if kind == 'extern':
        out.append(f'  {name}={impl} DATA'); continue
    if kind in ('stub',):
        continue
    nargs = len(args.split()) if args else 0
    size = 4 * nargs  # ptr/long only in these specs
    if args and ('double' in args or 'int64' in args):
        size = sum(8 if a in ('double', 'int64') else 4 for a in args.split())
    if kind == 'stdcall':
        sym = f'{impl}@{size}'
    elif kind == 'fastcall':
        sym = f'@{impl}@{size}'
    else:
        sym = impl
    priv = ' PRIVATE' if '-private' in flags else ''
    out.append(f'  {name}={sym}{priv}' if name != sym else f'  {name}{priv}')
if '--implib' in sys.argv:
    imp = out[:2]
    for l in out[2:]:
        name, _, sym = l.strip().partition('=')
        if l.endswith((' PRIVATE', ' DATA')) or name.startswith('?'):
            continue
        imp.append('  ' + (sym or name))
    out = imp
open(sys.argv[3], 'w').write('\n'.join(out) + '\n')
