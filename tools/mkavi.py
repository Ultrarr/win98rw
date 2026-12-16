#!/usr/bin/env python3
"""Make a silent RLE8 AVI clip, as the animation control plays it, from
8-bit indexed PNG frames that share one palette.

    tools/mkavi.py OUT.avi FPS FRAME.png...

Frame 0 is stored whole (the key frame); every later frame only as the
pixels that changed since the one before (delta escapes skip the rest),
run-length encoded (BI_RLE8: runs of one colour, literal runs, end of
line, delta, end of bitmap), bottom row first, in "00dc" chunks, with an
idx1 index. The control decodes from frame 0 on whenever it goes back. The control (and Windows')
takes the colour of frame 0's top left pixel as the background for
ACS_TRANSPARENT, so frames should keep the background there.

Written from the AVI RIFF format (avih, strh, strf, movi, idx1) and the
BI_RLE8 bitmap encoding of the Platform SDK. Needs Pillow; only used to
remake icons/avi/*.avi (icons/README.md), not by the build.

SPDX-License-Identifier: GPL-2.0-or-later"""
import struct
import sys

from PIL import Image


def chunk(tag, data):
    return tag + struct.pack('<I', len(data)) + data + (b'\0' if len(data) & 1 else b'')


def lst(kind, data):
    return chunk(b'LIST', kind + data)


def rle8_row(row):
    out = bytearray()
    i, n = 0, len(row)
    while i < n:
        # a run of one colour (at least 3, or what is left)
        j = i
        while j < n and j - i < 255 and row[j] == row[i]:
            j += 1
        if j - i >= 3 or j == n:
            out += bytes((j - i, row[i]))
            i = j
            continue
        # literal bytes up to the next run of 3 (at least 3 bytes: an
        # escape of 1 or 2 would be end of line / end of bitmap)
        j = i
        while j < n and j - i < 255:
            if j + 2 < n and row[j] == row[j + 1] == row[j + 2]:
                break
            j += 1
        if j - i < 3:
            for k in range(i, j):
                out += bytes((1, row[k]))
        else:
            out += bytes((0, j - i)) + bytes(row[i:j])
            if (j - i) & 1:
                out += b'\0'
        i = j
    return out


def rle8(img):
    w, h = img.size
    px = img.tobytes()
    out = bytearray()
    for y in range(h - 1, -1, -1):
        out += rle8_row(px[y * w:(y + 1) * w])
        out += b'\0\0'
    out[-2:] = b'\0\1'              # the last end of line becomes end of bitmap
    return bytes(out)


def delta(prev, img):
    """img's pixels that differ from prev's: delta escapes (00 02 dx dy)
    move over the rest"""
    w, h = img.size
    a, b = prev.tobytes(), img.tobytes()
    out = bytearray()
    cx = cy = 0                     # where the decoder is (rows from the bottom)
    for r in range(h):
        y = h - 1 - r
        ra, rb = a[y * w:(y + 1) * w], b[y * w:(y + 1) * w]
        if ra == rb:
            continue
        x0 = next(i for i in range(w) if ra[i] != rb[i])
        x1 = max(i for i in range(w) if ra[i] != rb[i]) + 1
        if r > cy:
            if cx:
                out += b'\0\0'      # end of line: to the start of the next row
                cx, cy = 0, cy + 1
            while r > cy:
                dy = min(r - cy, 255)
                out += bytes((0, 2, 0, dy))
                cy += dy
        while x0 > cx:              # within this row, rightwards only
            dx = min(x0 - cx, 255)
            out += bytes((0, 2, dx, 0))
            cx += dx
        if x0 < cx:                 # cannot happen: one segment per row
            raise AssertionError
        out += rle8_row(rb[x0:x1])
        cx = x1
    out += b'\0\1'
    return bytes(out)


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__.split('\n\n')[1])
    out, fps, files = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
    frames = [Image.open(f) for f in files]
    first = frames[0]
    if any(f.mode != 'P' for f in frames):
        sys.exit('mkavi: frames must be 8-bit indexed (palette) PNGs')
    pal = first.getpalette()[:768]
    if any(f.getpalette()[:768] != pal or f.size != first.size for f in frames):
        sys.exit('mkavi: frames must share one palette and one size')
    w, h = first.size
    ncol = max(max(f.tobytes()) for f in frames) + 1
    usec = 1000000 // fps
    data = [rle8(first)] + [delta(frames[i - 1], frames[i]) for i in range(1, len(frames))]
    big = max(len(d) for d in data)

    avih = struct.pack('<14I', usec, big * fps, 0, 0x10,       # AVIF_HASINDEX
                       len(frames), 0, 1, big, w, h, 0, 0, 0, 0)
    strh = struct.pack('<4s4sIHHIIIIIIIIhhhh', b'vids', b'mrle', 0, 0, 0, 0,
                       1, fps, 0, len(frames), big, 0xFFFFFFFF, 0, 0, 0, w, h)
    bih = struct.pack('<IiiHHIIiiII', 40, w, h, 1, 8, 1, w * h, 0, 0, ncol, ncol)   # BI_RLE8
    rgbq = b''.join(bytes((pal[3 * i + 2], pal[3 * i + 1], pal[3 * i], 0)) for i in range(ncol))
    hdrl = lst(b'hdrl', chunk(b'avih', avih) + lst(b'strl', chunk(b'strh', strh) + chunk(b'strf', bih + rgbq)))

    movi = b''
    idx = b''
    for i, d in enumerate(data):
        idx += struct.pack('<4sIII', b'00dc', 0 if i else 0x10, 4 + len(movi), len(d))   # AVIIF_KEYFRAME
        movi += chunk(b'00dc', d)
    body = b'AVI ' + hdrl + lst(b'movi', movi) + chunk(b'idx1', idx)
    with open(out, 'wb') as f:
        f.write(b'RIFF' + struct.pack('<I', len(body)) + body)


if __name__ == '__main__':
    main()
