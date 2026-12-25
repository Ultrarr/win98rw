#!/usr/bin/env python3
"""Makes GDI.EXE, USER.EXE and KRNL386.EXE for C:\\WINDOWS\\SYSTEM.

W16HOST.DLL has the 16-bit system modules itself. Programs still ask these
files for their version: InstallShield 5's 16-bit SETUP.EXE takes the
system's language from GDI.EXE. So each file is an NE module without
segments whose only resource is a version
(docs/cleanroom/file-versions.md).
Usage: mksysne.py out/GDI.EXE ...
SPDX-License-Identifier: GPL-2.0-or-later"""
import os, struct, sys

VERSION = (4, 10, 2222)             # what GetVersion says
LANG, CODEPAGE = 0x0409, 0x04E4
FILES = {                           # file: module, description
    'GDI.EXE': ('GDI', 'win98rw 16-bit GDI'),
    'USER.EXE': ('USER', 'win98rw 16-bit USER'),
    'KRNL386.EXE': ('KERNEL', 'win98rw 16-bit kernel'),
}
ALIGN = 4                           # resources start at multiples of 16


def pad(b, n=4):
    return b + bytes(-len(b) % n)


def node(key, value=b'', kids=()):
    """a node of a 16-bit version block: two lengths, ANSI key, value, children"""
    b = pad(bytes(4) + key.encode('ascii') + b'\0') + value
    for k in kids:
        b = pad(b) + k
    return struct.pack('<HH', len(b), len(value)) + b[4:]


def text(key, s):
    return node(key, s.encode('ascii') + b'\0')


def version(file, module, desc):
    major, minor, build = VERSION
    num = '%d.%d.%d' % VERSION
    ms, ls = major << 16 | minor, build
    # signature, structure version, file and product version, flags mask,
    # flags, VOS_DOS_WINDOWS16, VFT_DLL, subtype, date
    fixed = struct.pack('<13I', 0xFEEF04BD, 0x10000, ms, ls, ms, ls, 0x3F, 0, 0x10001, 2, 0, 0, 0)
    strings = [text(k, v) for k, v in (
        ('CompanyName', 'win98rw'), ('FileDescription', desc), ('FileVersion', num),
        ('InternalName', module), ('LegalCopyright', 'GPL-2.0-or-later'), ('OriginalFilename', file),
        ('ProductName', 'win98rw'), ('ProductVersion', num))]
    return node('VS_VERSION_INFO', fixed, [
        node('StringFileInfo', b'', [node('%04X%04X' % (LANG, CODEPAGE), b'', strings)]),
        node('VarFileInfo', b'', [node('Translation', struct.pack('<HH', LANG, CODEPAGE))])])


def pstr(s):
    return bytes([len(s)]) + s.encode('ascii')


def ne(file):
    module, desc = FILES[file]
    ver = pad(version(file, module, desc), 1 << ALIGN)
    names = pstr(module) + bytes(3)                 # name, ordinal 0, end
    nonres = pstr(desc) + bytes(3)
    mz, hdr, rsrc = 0x40, 0x40, 2 + 8 + 12 + 2 + 1
    rnames = hdr + rsrc
    imports = rnames + len(names)                   # an empty name
    entries = imports + 1                           # an empty table
    end = mz + entries + 2
    data = (end + len(nonres) + (1 << ALIGN) - 1) & -(1 << ALIGN)
    res = struct.pack('<H', ALIGN)
    res += struct.pack('<HHI', 0x8010, 1, 0)        # RT_VERSION, one
    res += struct.pack('<HHHHI', data >> ALIGN, len(ver) >> ALIGN, 0x0C30, 0x8001, 0)
    res += bytes(3)                                 # no more types, no names
    head = struct.pack('<2sBBHHIHHHHIIHHHHHHHHIHHHBBHHHH', b'NE', 5, 10, entries, 2, 0,
                       0x8300, 0, 0, 0, 0, 0,       # flags: DLL, Windows API; no data, no code
                       0, 0, len(nonres), hdr, hdr, rnames, imports, imports,
                       end, 0, ALIGN, 1, 2, 0, 0, 0, 0, 0x030A)
    assert len(head) == hdr and len(res) == rsrc
    dos = struct.pack('<2s29HI', b'MZ', data % 512, (data + 511) // 512, 0, 4, *[0] * 25, mz)
    assert len(dos) == mz
    return pad(dos + head + res + names + b'\0' + bytes(2) + nonres, 1 << ALIGN) + ver


for path in sys.argv[1:]:
    with open(path, 'wb') as f:
        f.write(ne(os.path.basename(path)))
