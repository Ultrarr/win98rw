#!/usr/bin/env python3
"""Instruction profile by function from qprof.so output (scripts/qprof.sh).

    qprof.py OUT SYMDIR [PHASES [TOP]]

SYMDIR holds `nm -n` listings: kernel.nm (W98RW.SYS), KERNEL32.DLL.nm,
USER32.DLL.nm, GDI32.DLL.nm at their fixed bases, and EXE listings
(*.EXE.nm) for 400000h (several processes share that address: all are
named). Real-mode/V86 code is shown by 256-byte block.
SPDX-License-Identifier: GPL-2.0-or-later"""
import bisect, collections, os, sys

PHASE_NAMES = {1: 'idle (Sleep(0) loop)', 2: 'start and end a program (/C)',
               3: 'start a program with a window (/W)', 4: 'start FM.EXE',
               5: 'create, paint, destroy a window', 6: 'PostMessage round trip',
               7: 'SendMessage to the shell'}
MODS = [('kernel.nm', 'K', 0xC0000000, 0xC1000000),
        ('KERNEL32.DLL.nm', 'K32', 0xBFF70000, 0xC0000000),
        ('USER32.DLL.nm', 'U32', 0xBF900000, 0xBFA00000),
        ('GDI32.DLL.nm', 'G32', 0xBF800000, 0xBF900000),
        ('W16HOST.DLL.nm', 'W16', 0xBF700000, 0xBF800000),
        ('COMCTL32.DLL.nm', 'CC', 0xBF500000, 0xBF600000),
        ('DDRAW.DLL.nm', 'DD', 0x6A000000, 0x6C000000),
        ('D3DIM.DLL.nm', 'D3D', 0x6C000000, 0x6E000000)]


def load(path):
    a, n = [], []
    for line in open(path):
        p = line.split()
        if len(p) >= 3 and p[1] in 'tT':
            a.append(int(p[0], 16))
            n.append(p[2])
    return a, n


def main():
    out, symdir = sys.argv[1], sys.argv[2]
    mods = [(lo, hi, tag, *load(os.path.join(symdir, f)))
            for f, tag, lo, hi in MODS if os.path.exists(os.path.join(symdir, f))]
    exes = [(f[:-7], *load(os.path.join(symdir, f)))
            for f in sorted(os.listdir(symdir)) if f.endswith('.EXE.nm')]

    def sym(pc):
        for lo, hi, tag, a, n in mods:
            if lo <= pc < hi:
                i = bisect.bisect_right(a, pc) - 1
                return tag + ':' + (n[i] if i >= 0 else '?')
        if pc < 0x110000:
            return 'V86:%05x' % (pc & ~0xFF)
        if 0x400000 <= pc < 0x800000 and exes:
            r = []
            for e, a, n in exes:
                i = bisect.bisect_right(a, pc) - 1
                r.append(e + ':' + (n[i] if i >= 0 else '?'))
            return 'EXE ' + '|'.join(r)
        return '?%08x' % (pc & ~0xFFF)

    entries = set()
    for lo, hi, tag, a, n in mods:
        entries.update(a)
    ph = collections.defaultdict(collections.Counter)
    calls = collections.defaultdict(collections.Counter)
    tot = {}
    for line in open(out):
        p = line.split()
        if p[0] == 'T':
            tot[int(p[1])] = tuple(int(x) for x in p[2:5])
        else:
            pc = int(p[1], 16)
            ph[int(p[0])][sym(pc)] += int(p[2])
            # a block that starts at a function's first instruction ran
            # once per call (or per jump back to the entry)
            if pc in entries:
                calls[int(p[0])][sym(pc)] += int(p[2]) // int(p[3])
    sel = [int(x) for x in sys.argv[3].split(',')] if len(sys.argv) > 3 else sorted(tot)
    top = int(sys.argv[4]) if len(sys.argv) > 4 else 25
    for p in sel:
        if p not in tot:
            continue
        t = tot[p]
        print('== phase %d %s: %d instructions, %d HLT, %d INT' % (p, PHASE_NAMES.get(p, ''), *t))
        mc = collections.Counter()
        for s, c in ph[p].items():
            mc[s.split(':')[0].split(' ')[0]] += c
        print('   ' + ', '.join('%s %.1f%%' % (m, 100 * c / t[0]) for m, c in mc.most_common()))
        print('%12s %6s %8s  %s' % ('instr', '', 'calls', 'function'))
        for s, c in ph[p].most_common(top):
            n = calls[p].get(s)
            print('%12d %5.1f%% %8s  %s' % (c, 100 * c / t[0], n if n else '', s[:100]))


if __name__ == '__main__':
    main()
