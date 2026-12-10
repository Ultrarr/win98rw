#!/usr/bin/env python3
"""Writes w32/kernel32/stubtab.c: the argument bytes of the Win32 system
functions win98rw does not export yet, for the loader's soft stubs.

A program that imports such a function still loads (w32/kernel32/pe.c);
when it calls one, the stub fails the call the way Windows 98 fails the
functions it only has as stubs: it returns 0 (or INVALID_HANDLE_VALUE
where that is the failure value), sets ERROR_CALL_NOT_IMPLEMENTED,
removes the arguments from the stack and logs the name. Without the
argument size a stub cannot return to a stdcall caller, so it raises
STATUS_ENTRYPOINT_NOT_FOUND instead.

    tools/w32stubs.py WINE_DLLS_DIR BUILD_DIR NAMES.tsv > w32/kernel32/stubtab.c

WINE_DLLS_DIR holds Wine's dlls/ tree or its .spec files flat
(kernel32.spec ...): the calling convention and argument types come
from there. BUILD_DIR holds our built DLLs: what they export is left
out. NAMES.tsv ("DLL<TAB>function" lines) picks the functions to list,
e.g. the exports of the Windows 98 system DLLs; without it every
function of the .spec files is listed. The output is committed.

Each entry is one 32-bit word: bits 31-6 the top 26 bits of the FNV-1a
hash of "MODULE!function" (MODULE upper case, no extension), bit 5 set
when the failure value is INVALID_HANDLE_VALUE, bits 4-0 the argument
dwords. The words are sorted; pe.c looks them up with a binary search.
SPDX-License-Identifier: GPL-2.0-or-later"""
import os
import re
import struct
import sys

SIZE = {'long': 4, 'ptr': 4, 'str': 4, 'wstr': 4, 'handle': 4, 'segptr': 4, 'segstr': 4,
        'word': 4, 's_word': 4, 'float': 4, 'int64': 8, 'double': 8, 'int128': 16}
# failure value -1 (INVALID_HANDLE_VALUE, INVALID_FILE_ATTRIBUTES, ...)
MINUS1 = {'CreateFileW', 'FindFirstFileW', 'FindFirstFileExA', 'FindFirstFileExW',
          'FindFirstChangeNotificationW', 'CreateMailslotW', 'CreateNamedPipeW',
          'GetFileAttributesW', 'CreateToolhelp32Snapshot', 'FindFirstVolumeW',
          'FindFirstVolumeA', 'GetCompressedFileSizeA', 'GetCompressedFileSizeW'}
DLLS = ['kernel32', 'user32', 'gdi32', 'advapi32', 'shell32', 'comctl32', 'comdlg32', 'version',
        'ole32', 'oleaut32', 'wsock32', 'winspool.drv', 'mpr', 'shlwapi', 'imm32', 'winmm',
        'msvfw32', 'avifil32', 'msacm32', 'ddraw']


def fnv(s):
    h = 0x811C9DC5
    for c in s.encode('latin1'):
        h = ((h ^ c) * 0x01000193) & 0xFFFFFFFF
    return h


def spec_file(root, stem):
    for p in (os.path.join(root, stem, stem + '.spec'), os.path.join(root, stem + '.spec')):
        if os.path.exists(p):
            return p
    return None


def exports(path):
    """the names a PE file exports"""
    d = open(path, 'rb').read()
    if d[:2] != b'MZ':
        return set()
    pe = struct.unpack_from('<I', d, 0x3C)[0]
    nsec = struct.unpack_from('<H', d, pe + 6)[0]
    opt = pe + 24
    osz = struct.unpack_from('<H', d, pe + 20)[0]
    rva, size = struct.unpack_from('<II', d, opt + 96)
    if not rva:
        return set()
    secs = [struct.unpack_from('<IIII', d, opt + osz + 40 * i + 8) for i in range(nsec)]

    def off(r):
        for vs, va, rs, ro in secs:
            if va <= r < va + max(vs, rs):
                return r - va + ro
        return None
    e = off(rva)
    n, names = struct.unpack_from('<I', d, e + 24)[0], struct.unpack_from('<I', d, e + 32)[0]
    out = set()
    for i in range(n):
        p = off(struct.unpack_from('<I', d, off(names) + 4 * i)[0])
        out.add(d[p:d.index(b'\0', p)].decode('latin1'))
    return out


def main():
    wine, build = sys.argv[1], sys.argv[2]
    pick = None
    if len(sys.argv) > 3:
        pick = set()
        for line in open(sys.argv[3]):
            dll, fn = line.rstrip('\n').split('\t')[:2]
            pick.add((dll.upper().rsplit('.', 1)[0], fn))
    words = {}
    for stem in DLLS:
        mod = stem.upper().rsplit('.', 1)[0]
        f = spec_file(wine, stem)
        if not f:
            sys.exit('no spec for ' + stem)
        built = os.path.join(build, stem.upper() if '.' in stem else stem.upper() + '.DLL')
        have = exports(built) if os.path.exists(built) else set()
        for line in open(f):
            m = re.match(r'\s*(?:@|\d+)\s+(stdcall|cdecl|varargs)\s+((?:-\S+\s+)*)(\w+)\s*\(([^)]*)\)', line)
            if not m:
                continue
            conv, flags, name, args = m.group(1), m.group(2), m.group(3), m.group(4).split()
            arch = re.search(r'-arch=(\S+)', flags)
            if arch and not re.search(r'i386|win32', arch.group(1)) or '-private' in flags:
                continue
            if name in have or (pick is not None and (mod, name) not in pick):
                continue
            if any(a not in SIZE for a in args):
                continue
            dw = sum(SIZE[a] for a in args) // 4 if conv == 'stdcall' else 0
            if dw > 31:
                continue
            w = (fnv(mod + '!' + name) & ~0x3F) | (0x20 if name in MINUS1 else 0) | dw
            key = w >> 6
            if key in words and words[key][0] != w:
                words[key] = (None, None)       # two functions, one hash: neither listed
            else:
                words[key] = (w, mod + '!' + name)
    ws = sorted(w for w, _ in words.values() if w is not None)
    print('/* Generated by tools/w32stubs.py from Wine\'s .spec files (the calling')
    print(' * convention and argument sizes, https://www.winehq.org/, LGPL-2.1-or-later,')
    print(' * THIRD_PARTY.md) for the Win32 functions we do not export yet. Do not')
    print(' * edit; run the tool again. Format: see the tool. */')
    print('#include "k32.h"')
    print()
    print('const u32 k32_stubtab_n = %d;' % len(ws))
    print('const u32 k32_stubtab[] = {')
    for i in range(0, len(ws), 6):
        print('    ' + ' '.join('0x%08X,' % w for w in ws[i:i + 6]))
    print('};')


main()
