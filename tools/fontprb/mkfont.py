#!/usr/bin/env python3
"""The fonts of FONTPRB as a C header: .FON files of made-up raster fonts, so
that Windows 98 and win98rw choose from, enlarge and draw the same ones.
Their characters (20h to 4Fh) are noise, from two columns wide.
    mkfont.py > build/fontprb.h
SPDX-License-Identifier: GPL-2.0-or-later"""
import os
import struct
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import mkfon  # noqa: E402

FIRST, LAST = 0x20, 0x4F
seed = 1


def rnd():
    global seed
    seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
    return seed >> 16


def fnt(face, h, asc, ilead, elead, avg, maxw, weight=400, charset=0, fixed=0, italic=0, res=(96, 96)):
    widths = [fixed or (avg if c == 0x20 else maxw if c == 0x21 else 2 + rnd() % (maxw - 1))
              for c in range(FIRST, LAST + 1)]
    n = len(widths)
    bits = 118 + (n + 1) * 4
    data, offsets = b'', []
    for i, w in enumerate(widths + [avg]):
        offsets.append(bits + len(data))
        for c in range((w + 7) // 8):
            keep = 0xFF if w - c * 8 >= 8 else (0xFF00 >> (w - c * 8)) & 0xFF
            data += bytes((rnd() & keep) if 0 < i < n else 0 for _ in range(h))
    face_off = bits + len(data)
    body = data + face.encode() + b'\0'
    size = bits + len(body)
    hdr = struct.pack('<HI60sHHHHHHHBBBHBHHBHHBBBBHIIIIB',
                      0x200, size, b'win98rw FONTPRB', 0, (h - ilead) * 72 // res[1], res[1], res[0], asc, ilead, elead,
                      italic, 0, 0, weight, charset, fixed, h, 0x30 if fixed else 0x21, avg, max(widths),
                      FIRST, LAST, 0x2A - FIRST, 0, (sum((w + 7) // 8 for w in widths) + 1) & ~1,
                      0, face_off, 0, bits, 0)
    tab = b''.join(struct.pack('<HH', w, o) for w, o in zip(widths + [avg], offsets))
    out = hdr + tab + body
    assert len(hdr) == 118 and len(out) == size
    return out, face


fonts = [
    [fnt('Fprb0000', 16, 12, 3, 1, 7, 14)],
    [fnt('Fprb0000', 10, 8, 2, 0, 5, 9), fnt('Fprb0000', 13, 11, 2, 0, 6, 11), fnt('Fprb0000', 20, 16, 4, 2, 9, 18)],
    [fnt('Fprb0000', 12, 10, 2, 0, 8, 8, fixed=8), fnt('Fprb0000', 20, 16, 4, 0, 11, 11, fixed=11)],
    [fnt('Fprb0000', 16, 13, 3, 0, 7, 13), fnt('Fprb0000', 16, 13, 3, 0, 8, 14, weight=700)],
    [fnt('Fprb0000', 12, 10, 2, 0, 8, 8, charset=255, fixed=8)],
    [fnt('Fprb0000', 15, 12, 2, 0, 7, 12, italic=1)],
    [fnt('Fprb0000', 20, 16, 4, 0, 11, 11, fixed=11), fnt('Fprb0000', 12, 10, 2, 0, 8, 8, fixed=8)],
    # for characters of more than 255 pixels
    [fnt('Fprb0000', 36, 28, 6, 1, 30, 62)],
    [fnt('Fprb0000', 130, 100, 20, 0, 12, 15)],
    [fnt('Fprb0000', 300, 240, 40, 0, 10, 14)],
]
print('/* made by tools/fontprb/mkfont.py */')
print('static const struct { char id; int n; const BYTE *d; } fon[] = {')
for name, f in zip('OMFBDIRTHN', fonts):
    fdir = struct.pack('<H', len(f))
    for i, (d, face) in enumerate(f):
        fdir += struct.pack('<H', i + 1) + mkfon.fontdir_entry(d, face)
    file = mkfon.ne('Fprb0000', 'FONTRES 100,96,96 : Fprb0000', [(7, 'FONTDIR', fdir)] + [(8, i + 1, d) for i, (d, _) in enumerate(f)])
    print("{ '%c', %d, (const BYTE[]){" % (name, len(file)))
    for i in range(0, len(file), 24):
        print(''.join('%d,' % b for b in file[i:i + 24]))
    print('} },')
print('};')
