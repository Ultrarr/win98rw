#!/usr/bin/env python3
"""Instructions of one NFS II SE race window by component (soundcost.sh).

    soundcost.py SETUP OUT LOG SYMDIR GAMEDIR [TOP]

OUT is the qprof plugin's output (phase 1 = the window DDRAP marks), LOG the
debug console log with the PHASEMARK and FPSMARK lines, SYMDIR the nm
listings and files.txt (function -> object) soundcost.sh makes, GAMEDIR the
game folder (its EXE and DLL ranges are read from their PE headers).
Under -icount every instruction takes the same guest time, so a share of the
window's instructions is a share of its processor time.
SPDX-License-Identifier: GPL-2.0-or-later"""
import bisect, collections, os, re, struct, sys

MODS = [('kernel.nm', 'kernel', 0xC0000000, 0xC1000000),
        ('KERNEL32.DLL.nm', 'KERNEL32', 0xBFF70000, 0xC0000000),
        ('USER32.DLL.nm', 'USER32', 0xBF900000, 0xBFA00000),
        ('GDI32.DLL.nm', 'GDI32', 0xBF800000, 0xBF900000),
        ('WINMM.DLL.nm', 'WINMM', 0xBF600000, 0xBF700000),
        ('RWCIRRUS.DLL.nm', 'RWCIRRUS', 0xBE000000, 0xBE010000),
        ('RWSB.DLL.nm', 'RWSB', 0xBE050000, 0xBE060000),
        ('RWAC97.DLL.nm', 'RWAC97', 0xBE070000, 0xBE080000),
        ('RWSPK.DLL.nm', 'RWSPK', 0xBE080000, 0xBE090000),
        ('DSOUND.DLL.nm', 'DSOUND', 0x6B000000, 0x6B100000),
        ('DDRAW.DLL.nm', 'DDRAW', 0x6A000000, 0x6B000000)]
# objects of each module in files.txt
OBJDIR = {'kernel': 'kernel/', 'WINMM': 'obj/WINMM/', 'DSOUND': 'obj/DS', 'DDRAW': 'obj/DDRAW/',
          'KERNEL32': 'obj/KERNEL32/', 'USER32': 'obj/USER32/', 'GDI32': 'obj/GDI32/'}


GROUPS = ['game code (NFS2SEN.EXE)', 'game sound (EACSND.DLL)', 'DirectSound mixer (mix*.c)',
          'DirectSound, the rest', 'WINMM and its device driver', 'kernel: IRQ 0 entry, PC speaker',
          'kernel, the rest', 'KERNEL32', 'USER32, GDI32, DDRAW, display', 'other']


def group(m, f):
    if m == 'game NFS2SEN.EXE':
        return GROUPS[0]
    if m == 'game EACSND.DLL':
        return GROUPS[1]
    if m == 'DSOUND':
        return GROUPS[2] if f.startswith('mix') else GROUPS[3]
    if m in ('WINMM', 'RWSB', 'RWSPK', 'RWAC97'):
        return GROUPS[4]
    if m == 'kernel':
        return GROUPS[5] if f in ('isr', 'pcspk') else GROUPS[6]
    if m == 'KERNEL32':
        return GROUPS[7]
    if m in ('USER32', 'GDI32', 'DDRAW', 'RWCIRRUS'):
        return GROUPS[8]
    return GROUPS[9]


def load(path):
    a, n = [], []
    for line in open(path):
        p = line.split()
        if len(p) >= 3 and p[1] in 'tT':
            a.append(int(p[0], 16))
            n.append(p[2].lstrip('_').split('@')[0])
    return a, n


def pe_range(path):
    d = open(path, 'rb').read(4096)
    o = struct.unpack_from('<I', d, 0x3C)[0] + 24
    return struct.unpack_from('<I', d, o + 28)[0], struct.unpack_from('<I', d, o + 56)[0]


def main():
    setup, out, log, symdir, game = sys.argv[1:6]
    top = int(sys.argv[6]) if len(sys.argv) > 6 else 12
    mods = [(lo, hi, tag, *load(os.path.join(symdir, f)))
            for f, tag, lo, hi in MODS if os.path.exists(os.path.join(symdir, f))]
    files = collections.defaultdict(dict)
    for line in open(os.path.join(symdir, 'files.txt')):
        name, obj = line.split()
        name = name.lstrip('_').split('@')[0]
        for tag, pre in OBJDIR.items():
            if obj.startswith(pre):
                files[tag].setdefault(name, os.path.basename(obj)[:-2])
    ranges = []
    for f in sorted(os.listdir(game)):
        if f.upper().endswith(('.EXE', '.DLL')):
            try:
                base, size = pe_range(os.path.join(game, f))
                ranges.append((base, base + size, f.upper()))
            except (struct.error, OSError):
                pass

    def where(pc):
        for lo, hi, tag, a, n in mods:
            if lo <= pc < hi:
                i = bisect.bisect_right(a, pc) - 1
                fn = n[i] if i >= 0 else '?'
                return tag, files[tag].get(fn, tag.lower() if tag.startswith('RW') else '?'), fn
        for lo, hi, f in ranges:
            if lo <= pc < hi:
                return 'game ' + f, '', ''
        if pc < 0x110000:
            return 'V86', '', ''
        return 'other', '', '%08x' % (pc & ~0xFFF)

    tot, comp, fil, fun = None, collections.Counter(), collections.Counter(), collections.Counter()
    for line in open(out):
        p = line.split()
        if p[0] == 'T':
            if p[1] == '1':
                tot = tuple(int(x) for x in p[2:5])
            continue
        if p[0] != '1':
            continue
        m, f, fn = where(int(p[1], 16))
        c = int(p[2])
        comp[m] += c
        fil[(m, f)] += c
        fun[(m, f, fn)] += c
    if not tot:
        sys.exit('no phase 1 in ' + out)
    text = open(log, 'rb').read().decode('latin1')
    marks = [tuple(int(x) for x in m.groups()) for m in re.finditer(r'PHASEMARK (\d+) (\d+) (\d+)', text)]
    rate = ''
    if len(marks) >= 2:
        (_, t0, u0), (_, t1, u1) = marks[0], marks[1]
        rate = ', %.1f primary unlocks/s over %.0f s of game time' % ((u1 - u0) * 1000 / (t1 - t0), (t1 - t0) / 1000)
    n = tot[0]
    print('== %s: %d instructions, %d HLT, %d INT%s' % (setup, n, tot[1], tot[2], rate))
    for m, c in comp.most_common():
        print('%-22s %6.2f%%' % (m, 100 * c / n))
    print('-- by part (share of the window, millions of instructions per second of it)')
    part = collections.Counter()
    for (m, f), c in fil.items():
        part[group(m, f)] += c
    sec = n / 125e6                 # -icount shift=3: 8 ns an instruction
    for g in GROUPS:
        print('%-34s %6.2f%% %7.2f' % (g, 100 * part[g] / n, part[g] / sec / 1e6))
    print('-- by source file')
    for (m, f), c in fil.most_common(top * 2):
        print('%-22s %6.2f%%  %s' % (m, 100 * c / n, f))
    print('-- by function')
    for (m, f, fn), c in fun.most_common(top * 3):
        if fn:
            print('%-22s %6.2f%%  %s %s' % (m, 100 * c / n, f, fn))


if __name__ == '__main__':
    main()
