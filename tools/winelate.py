#!/usr/bin/env python3
"""winelate.py: lets Wine's test programs load on Windows 98
(scripts/winetest.sh, docs/directx/winetest.md).

Wine's tests import functions that Windows 98 does not have (Windows XP
and later ones, NTDLL's, whole DLLs such as HID.DLL). Windows 98 does not
start a program with an import it cannot bind, so the functions listed in
tests/wine/late.lst are not imported but looked up when first called: a
function the system lacks then fails the way an unsupported call does
(returns 0, GetLastError() = ERROR_CALL_NOT_IMPLEMENTED).

  winelate.py list REF.tsv EXE...  > late.lst
      the imports of the EXEs that REF.tsv (tools/apigap.py exports of an
      installed Windows 98's SYSTEM folder) lacks, as "dll<TAB>name"
  winelate.py asm LATE.lst LIBDIR  > late.s
      for the entries of LATE.lst, an object defining each import's
      __imp_ pointer (so the linker takes it instead of the import
      library's): it points to a thunk that resolves the function on the
      first call and patches the pointer; LIBDIR is Wine's build tree,
      whose import libraries give the decorated names (stdcall @N)
SPDX-License-Identifier: GPL-2.0-or-later
"""
import collections
import glob
import os
import re
import subprocess
import sys


def cmd_list(ref, exes):
    import pefile
    have = collections.defaultdict(set)
    for line in open(ref):
        p = line.rstrip('\n').split('\t')
        if len(p) >= 2:
            have[p[0].lower()].add(p[1])
    out = set()
    for exe in exes:
        pe = pefile.PE(exe, fast_load=True)
        pe.parse_data_directories(directories=[1])
        for e in getattr(pe, 'DIRECTORY_ENTRY_IMPORT', []):
            dll = e.dll.decode().lower()
            for i in e.imports:
                if i.name and i.name.decode() not in have.get(dll, ()):
                    out.add((dll, i.name.decode()))
    for dll, name in sorted(out):
        print(f'{dll}\t{name}')


def imp_symbols(libdir, dll):
    """name -> decorated __imp_ symbol, from Wine's import library"""
    base = dll[:-4] if dll.endswith('.dll') else dll
    libs = glob.glob(os.path.join(libdir, 'dlls', base, 'i386-windows', f'lib{base}.a'))
    syms = {}
    for lib in libs:
        nm = subprocess.run(['i686-w64-mingw32-nm', '-g', lib], capture_output=True, text=True).stdout
        for line in nm.splitlines():
            m = re.search(r' I (__imp__(\w+?)(@\d+)?)$', line)
            if m:
                syms.setdefault(m.group(2), (m.group(1), int((m.group(3) or '@0')[1:])))
    return syms


def cmd_asm(late, libdir):
    entries = []
    cache = {}
    for line in open(late):
        if line.startswith('#') or not line.strip():
            continue
        dll, name = line.split()[:2]
        if dll not in cache:
            cache[dll] = imp_symbols(libdir, dll)
        if name in cache[dll]:
            sym, args = cache[dll][name]
            entries.append((dll, name, sym, args))
    w = sys.stdout.write
    w('# made by tools/winelate.py from tests/wine/late.lst\n\t.data\n')
    for i, (dll, name, sym, args) in enumerate(entries):
        w(f'\t.globl {sym}\n{sym}:\t.long late_t{i}\n')
    w('\t.text\n')
    for i, (dll, name, sym, args) in enumerate(entries):
        # the function's own name too (a call without dllimport), so that
        # the import library's member is not linked in
        plain = sym[len('__imp_'):]
        w(f'\t.globl {plain}\n{plain}:\tjmp *{sym}\n')
    w('\t.section .rdata\n')
    for i, (dll, name, sym, args) in enumerate(entries):
        w(f'late_d{i}:\t.asciz "{dll}"\nlate_n{i}:\t.asciz "{name}"\n')
    w('\t.align 4\n\t.globl _late_table\n_late_table:\n')
    for i, (dll, name, sym, args) in enumerate(entries):
        w(f'\t.long late_d{i}, late_n{i}, {sym}, late_f{i}\n')
    w(f'\t.globl _late_count\n_late_count:\t.long {len(entries)}\n')
    w('\t.text\n')
    for i, (dll, name, sym, args) in enumerate(entries):
        # thunk: resolve entry i, then go on to the function with the
        # caller's arguments and return address untouched
        w(f'late_t{i}:\tpushl ${i}\n\tcall _late_resolve\n\taddl $4, %esp\n\tjmp *%eax\n')
        # the function is missing: fails and takes its stdcall arguments
        w(f'late_f{i}:\tpushl $120\n\tcall _SetLastError@4\n\txorl %eax, %eax\n\tret ${args}\n' if args else
          f'late_f{i}:\tpushl $120\n\tcall _SetLastError@4\n\txorl %eax, %eax\n\tret\n')


if __name__ == '__main__':
    if len(sys.argv) >= 4 and sys.argv[1] == 'list':
        cmd_list(sys.argv[2], sys.argv[3:])
    elif len(sys.argv) == 4 and sys.argv[1] == 'asm':
        cmd_asm(sys.argv[2], sys.argv[3])
    else:
        sys.exit(__doc__)
