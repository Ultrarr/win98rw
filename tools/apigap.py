#!/usr/bin/env python3
"""apigap.py: which Win32 functions programs or Windows 98 offer that our
DLLs do not export yet (docs/TESTING.md, "API gaps").

  apigap.py exports DIR > ref.tsv
      the exports of every PE DLL under DIR (an installed Windows 98, or
      our build directory) as "DLL<TAB>name<TAB>ordinal"; only names and
      ordinals are read, the interface of the DLLs
  apigap.py imports DIR > imp.tsv
      the imports of every PE file under DIR (a program's files) as
      "file<TAB>DLL<TAB>name"
  apigap.py gap REF.tsv BUILD [IMP.tsv]
      per DLL we build, the reference's exports we lack; with IMP.tsv,
      instead the imports of those programs we lack, most used first, and
      the system DLLs they import that we do not build at all

Needs pefile (pip install pefile). A missing import does not stop a
program from loading: KERNEL32 binds it to a stub that fails the way a
Windows 98 stub fails when tools/w32stubs.py knows its arguments, or
raises C0000139 when called otherwise (w32/kernel32/pe.c).
"""
import collections
import os
import sys

import pefile


def pe_files(top):
    for root, _, files in os.walk(top):
        for f in files:
            p = os.path.join(root, f)
            try:
                with open(p, 'rb') as fh:
                    d = fh.read()
                if d[:2] != b'MZ':
                    continue
                pe = pefile.PE(data=d, fast_load=True)
                pe.parse_data_directories(directories=[0, 1])
            except Exception:
                continue
            yield p, pe


def cmd_exports(top):
    for p, pe in pe_files(top):
        exp = getattr(pe, 'DIRECTORY_ENTRY_EXPORT', None)
        for s in getattr(exp, 'symbols', []):
            n = s.name.decode('latin1') if s.name else '#%d' % s.ordinal
            print('%s\t%s\t%d' % (os.path.basename(p).upper(), n, s.ordinal))


def cmd_imports(top):
    for p, pe in pe_files(top):
        for e in getattr(pe, 'DIRECTORY_ENTRY_IMPORT', []):
            dll = e.dll.decode('latin1').upper()
            for i in e.imports:
                n = i.name.decode('latin1') if i.name else '#%d' % i.ordinal
                print('%s\t%s\t%s' % (os.path.relpath(p, top), dll, n))


def load(tsv):
    t = collections.defaultdict(set)
    with open(tsv) as fh:
        for line in fh:
            f = line.rstrip('\n').split('\t')
            if len(f) >= 2:
                t[f[0]].add(f[1])
            if len(f) >= 3:
                t[f[0]].add('#' + f[2])
    return t


def cmd_gap(ref_tsv, build, imp_tsv=None):
    ref = load(ref_tsv)
    ours = collections.defaultdict(set)
    for p, pe in pe_files(build):
        exp = getattr(pe, 'DIRECTORY_ENTRY_EXPORT', None)
        d = os.path.basename(p).upper()
        for s in getattr(exp, 'symbols', []):
            if s.name:
                ours[d].add(s.name.decode('latin1'))
            ours[d].add('#%d' % s.ordinal)
    if not imp_tsv:
        for d in sorted(ours):
            if d not in ref:
                continue
            miss = sorted(n for n in ref[d] if not n.startswith('#') and n not in ours[d])
            have = len([n for n in ref[d] if not n.startswith('#')])
            print('%s: %d of %d missing' % (d, len(miss), have))
            for n in miss:
                print('    ' + n)
        return
    miss = collections.defaultdict(lambda: collections.defaultdict(set))
    nodll = collections.defaultdict(set)
    with open(imp_tsv) as fh:
        for line in fh:
            f, d, n = line.rstrip('\n').split('\t')
            if d in ours:
                if n not in ours[d]:
                    miss[d][n].add(f)
            elif d in ref:
                nodll[d].add(f)
    for d in sorted(miss):
        print('%s: %d missing' % (d, len(miss[d])))
        for n, users in sorted(miss[d].items(), key=lambda x: (-len(x[1]), x[0])):
            print('    %-40s %3d  %s' % (n, len(users), ', '.join(sorted(users))[:80]))
    print('system DLLs we do not build:')
    for d, users in sorted(nodll.items(), key=lambda x: -len(x[1])):
        print('    %-16s %3d  %s' % (d, len(users), ', '.join(sorted(users))[:80]))


def main(a):
    if len(a) >= 2 and a[0] == 'exports':
        cmd_exports(a[1])
    elif len(a) >= 2 and a[0] == 'imports':
        cmd_imports(a[1])
    elif len(a) in (3, 4) and a[0] == 'gap':
        cmd_gap(*a[1:])
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main(sys.argv[1:])
