#!/usr/bin/env python3
"""Checks the linked kernel: nothing that stays in memory uses what is freed
when VM 1 starts (INIT and INITBSS, common/init.h; mm_init_free in
kernel/mm.c), and what stays uses the USB stack, which goes when there is
no controller, only through the functions ending in _ (kernel/usbgate.c).

    kerninit.py kernel.elf      (linked with --emit-relocs)

Code: any reference counts. Read-only and initialized data: the address of
a function does; the jump tables of the start's own switches do not (they
point into the middle of a function).
SPDX-License-Identifier: GPL-2.0-or-later"""
import bisect
import struct
import sys

R_386_32, R_386_PC32, R_386_PLT32 = 1, 2, 4
SHF_ALLOC, SHF_EXECINSTR = 2, 4
SHT_SYMTAB, SHT_NOBITS, SHT_REL = 2, 8, 9
STT_FUNC = 2
# the kernel's start itself, and the borders mm_init_free works with
START = ('.boot', '.init.text')
BORDERS = {'_init_end', '_usb_end', '_bss_start', '_init_bss_end', '_usb_bss_end'}


class Elf:
    def __init__(self, data):
        self.data = data
        if data[:5] != b'\x7fELF\x01':
            raise ValueError('not a 32-bit ELF file')
        shoff, = struct.unpack_from('<I', data, 32)
        size, count, names = struct.unpack_from('<HHH', data, 46)
        self.sections = [list(struct.unpack_from('<10I', data, shoff + i * size)) for i in range(count)]
        table = self.sections[names]
        for s in self.sections:
            s[0] = self.string(table, s[0])
        self.symbols = []
        for s in self.sections:
            if s[1] == SHT_SYMTAB:
                strings = self.sections[s[6]]
                for o in range(s[4], s[4] + s[5], 16):
                    name, value, _, info, _, _ = struct.unpack_from('<IIIBBH', data, o)
                    self.symbols.append((self.string(strings, name), value, info & 15))

    def string(self, table, offset):
        start = table[4] + offset
        return self.data[start:self.data.index(b'\0', start)].decode()

    def symbol(self, name):
        found = {v for n, v, _ in self.symbols if n == name}
        if len(found) != 1:
            raise ValueError(f'{len(found)} symbols {name}')
        return found.pop()


def check(elf):
    """The forbidden references: (user, what it uses)."""
    init = next(s for s in elf.sections if s[0] == '.init.text')
    freed = [(init[3], init[3] + init[5]), (elf.symbol('_bss_start'), elf.symbol('_init_bss_end'))]
    usb = [(elf.symbol('_init_end'), elf.symbol('_usb_end')), (elf.symbol('_init_bss_end'), elf.symbol('_usb_bss_end'))]
    gates = {v for n, v, _ in elf.symbols if n.endswith('_') and usb[0][0] <= v < usb[0][1]}
    functions = sorted((v, n) for n, v, t in elf.symbols if t == STT_FUNC)
    starts = {v for v, _ in functions}
    addresses = [v for v, _ in functions]

    def name(at):
        i = bisect.bisect_right(addresses, at) - 1
        return f'{functions[i][1]}+{at - functions[i][0]:x}' if i >= 0 else f'{at:x}'

    bad, seen = [], 0
    for rel in elf.sections:
        if rel[1] != SHT_REL:
            continue
        user = elf.sections[rel[7]]
        if not user[2] & SHF_ALLOC or user[1] == SHT_NOBITS or user[0] in START:
            continue
        for o in range(rel[4], rel[4] + rel[5], 8):
            at, info = struct.unpack_from('<II', elf.data, o)
            kind, symbol = info & 255, elf.symbols[info >> 8][0]
            seen += 1
            if symbol in BORDERS:
                continue
            value, = struct.unpack_from('<I', elf.data, user[4] + at - user[3])
            if kind in (R_386_PC32, R_386_PLT32):
                value = value + at + 4 & 0xFFFFFFFF
            elif kind != R_386_32:
                raise ValueError(f'relocation type {kind} at {at:x}')
            if user[0] != '.usb' and any(a <= value < b for a, b in usb) and value not in gates:
                bad.append((name(at), name(value)))
            if not any(a <= value < b for a, b in freed):
                continue
            if user[2] & SHF_EXECINSTR:
                bad.append((name(at), name(value) if value < init[3] + init[5] else f'data {value:x}'))
            elif value in starts:
                bad.append((f'{user[0]} {at:x}', name(value)))
    if not seen:
        raise ValueError('no relocations: link with --emit-relocs')
    return bad


def main():
    with open(sys.argv[1], 'rb') as f:
        bad = check(Elf(f.read()))
    for user, used in bad:
        print(f'{sys.argv[1]}: {user} uses {used}, which may be freed when VM 1 starts', file=sys.stderr)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
