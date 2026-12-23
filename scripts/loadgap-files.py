#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""loadgap-files.py DIR PROGRAM: the files LOADGAP reads (scripts/loadgap.sh READS=1).
PROGRAM is copied for its icon and its version."""
import os
import shutil
import struct
import sys

out, program = sys.argv[1:]
os.makedirs(out)


def put(name, data):
    with open(os.path.join(out, name), 'wb') as f:
        f.write(data)


ini = b''.join(b'[s%d]\r\nname=value of %d\r\n' % (i, i) for i in range(120)) + b'[last]\r\nkey=value\r\n'
put('ONE.INI', ini)
put('GAP1.BIN', bytes(300000))
put('TWO.INI', ini)
put('GAP2.BIN', bytes(300000))
pal = b''.join(bytes((i, i, i, 0)) for i in range(256))
pix = bytes(range(256)) * 300
put('PICTURE.BMP', b'BM' + struct.pack('<IHHI', 54 + 1024 + len(pix), 0, 0, 1078) +
    struct.pack('<IiiHHIIiiII', 40, 320, 240, 1, 8, 0, len(pix), 0, 0, 256, 0) + pal + pix)
shutil.copy(program, os.path.join(out, 'ICON.EXE'))
put('GAP3.BIN', bytes(300000))
shutil.copy(program, os.path.join(out, 'VER.EXE'))
wave = bytes(128 + (i // 20 % 2) * 8 for i in range(22050))
put('SOUND.WAV', b'RIFF' + struct.pack('<I', 36 + len(wave)) + b'WAVEfmt ' +
    struct.pack('<IHHIIHH', 16, 1, 1, 22050, 22050, 1, 8) + b'data' + struct.pack('<I', len(wave)) + wave)
put('GAP4.BIN', bytes(300000))
shutil.copy(os.path.join(out, 'SOUND.WAV'), os.path.join(out, 'SOUND2.WAV'))
put('BIG.BIN', os.urandom(2 << 20))
