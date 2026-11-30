#!/usr/bin/env python3
"""Writes the test images for GUITEST's resources: a 32x32 16-colour icon
(a red square on a transparent background, a blue dot in the middle) and a
16x16 256-colour bitmap (green, with a yellow top-left quarter).
Usage: mkres.py out.ico out.bmp"""
import struct, sys

def ico():
    w = h = 32
    pal = [(0, 0, 0), (0, 0, 255), (255, 0, 0)] + [(0, 0, 0)] * 13   # RGB
    xor = bytearray()
    andm = bytearray()
    for y in range(h - 1, -1, -1):        # bottom-up
        row = []
        mrow = 0
        for x in range(w):
            inside = 8 <= x < 24 and 8 <= y < 24
            dot = 14 <= x < 18 and 14 <= y < 18
            row.append(1 if dot else 2 if inside else 0)
            if not inside:
                mrow |= 1 << (31 - x)
        for i in range(0, w, 2):
            xor.append(row[i] << 4 | row[i + 1])
        andm += struct.pack('>I', mrow)
    hdr = struct.pack('<IiiHHIIiiII', 40, w, h * 2, 1, 4, 0, 0, 0, 0, 16, 0)
    colors = b''.join(struct.pack('BBBB', b, g, r, 0) for r, g, b in pal)
    img = hdr + colors + bytes(xor) + bytes(andm)
    return struct.pack('<HHH', 0, 1, 1) + struct.pack('<BBBBHHII', w, h, 16, 0, 1, 4, len(img), 22) + img

def bmp():
    w = h = 16
    pal = [(0, 128, 0), (255, 255, 0)] + [(0, 0, 0)] * 254
    bits = bytearray()
    for y in range(h - 1, -1, -1):
        for x in range(w):
            bits.append(1 if x < 8 and y < 8 else 0)
    hdr = struct.pack('<IiiHHIIiiII', 40, w, h, 1, 8, 0, 0, 0, 0, 256, 0)
    colors = b''.join(struct.pack('BBBB', b, g, r, 0) for r, g, b in pal)
    body = hdr + colors + bytes(bits)
    return struct.pack('<2sIHHI', b'BM', 14 + len(body), 0, 0, 14 + 40 + 1024) + body

open(sys.argv[1], 'wb').write(ico())
open(sys.argv[2], 'wb').write(bmp())
