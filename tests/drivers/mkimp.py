#!/usr/bin/env python3
# A minimal PE32 DLL that only imports the DLLs named on the command line
# (no code), for the DRVINST runtime check (tests/drivers/rttest.sh).
#   mkimp.py OUT DLL...
# SPDX-License-Identifier: GPL-2.0-or-later
import struct, sys
out, dlls = sys.argv[1], sys.argv[2:]
idata = bytearray(0x200)
names = 0x20 * (len(dlls) + 1)
for i, n in enumerate(dlls):
    struct.pack_into('<5I', idata, 20 * i, 0, 0, 0, 0x1000 + names, 0x1000 + 0x1F0)
    b = n.encode() + b'\0'
    idata[names:names + len(b)] = b
    names += len(b)
mz = bytearray(0x40); mz[:2] = b'MZ'; struct.pack_into('<I', mz, 0x3C, 0x40)
coff = struct.pack('<4sHHIIIHH', b'PE\0\0', 0x14C, 1, 0, 0, 0, 0xE0, 0x2102)
opt = bytearray(0xE0)
struct.pack_into('<HBBIIIIII', opt, 0, 0x10B, 6, 0, 0, 0x200, 0, 0, 0x1000, 0)
struct.pack_into('<IIIHHHHHHIIIIHHIIIIII', opt, 28, 0x10000000, 0x1000, 0x200, 4, 0, 0, 0, 4, 0,
                 0, 0x2000, 0x200, 0, 2, 0, 0x100000, 0x1000, 0x100000, 0x1000, 0, 16)
struct.pack_into('<II', opt, 96 + 8, 0x1000, 20 * (len(dlls) + 1))
sec = struct.pack('<8sIIIIIIHHI', b'.idata', 0x200, 0x1000, 0x200, 0x200, 0, 0, 0, 0, 0xC0000040)
hdr = bytes(mz) + coff + bytes(opt) + sec
open(out, 'wb').write(hdr + bytes(0x200 - len(hdr)) + bytes(idata))
