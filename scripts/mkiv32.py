#!/usr/bin/env python3
"""Makes tests/video/IV32.AVI, a small Intel Indeo Video 3 file, and
tests/video/iv32.h, the CRC-32 of each frame as AVITEST must decode it.

FFmpeg has no Indeo 3 encoder, so the bitstream is put together here: not
a picture but every part of the format our decoder (w32/msvfw32/iv32.c)
handles, with random deltas from a fixed seed. 160x120, 10 fps, six
frames: an intra frame (cells in modes 0, 1, 3, 4 and 10, a table from the
second set so the prediction is requantised; no skipped blocks, so that a
seek back decodes the same picture), inter frames (cells moved by
motion vectors with mode 0, 10 and 11 deltas, a copied cell, an intra cell
in an inter frame), a null frame (repeats the picture) and a second intra
frame. FFmpeg's decoder gives the expected YUV 4:1:0 pictures; they are
turned into 24-bit BGR DIB rows (bottom up) with the formula of
w32/lib/yuvrgb.h. Run by scripts/mkvideo.sh, or alone:
    python3 scripts/mkiv32.py tests/video
"""
import struct
import subprocess
import sys
import tempfile
import zlib

W, H = 160, 120
FRMH = 0x46524D48

# number of two-pixel deltas and the quad base of each of the 24 tables
DYADS = [195, 159, 133, 115, 101, 93, 87, 77] * 2 + [128, 79, 79, 79, 79, 79, 79, 79]
QUAD = [7, 9, 10, 11, 12, 12, 12, 13] * 2 + [11, 13, 13, 13, 13, 13, 13, 13]
ALTQ = bytes(((i * 3) % 8) << 4 | (i + 5) % 8 for i in range(16))


class Rng:
    def __init__(self, seed):
        self.s = seed

    def __call__(self, n):
        self.s = (self.s * 1103515245 + 12345) & 0x7FFFFFFF
        return (self.s >> 8) % n


class Bits:
    """The tree codes (2 bits each, most significant first) with the cell
    bytes between them, placed as the decoder finds them: a cell's bytes
    start at the byte after the one the codes are in, and the codes go on
    past them once that byte is used up."""

    def __init__(self):
        self.out = bytearray()
        self.cur = -1
        self.used = 8

    def code(self, v):
        for b in (v >> 1 & 1, v & 1):
            if self.used == 8:
                self.cur = len(self.out)
                self.out.append(0)
                self.used = 0
            self.out[self.cur] |= b << (7 - self.used)
            self.used += 1

    def data(self, b):
        self.out += b


def split(n):
    return ((n + 2) >> 2) << 1 if n > 2 else 1


def cell_data(rng, w, h, mode, vq, key):
    """the bytes of one coded cell: the mode / table byte and the lines. In
    a key frame no block is skipped (F9, FA, FB with 20h): a skipped block
    keeps what the buffer held, which depends on what was decoded before."""
    if mode in (1, 4):
        prim, second = ALTQ[vq] >> 4, ALTQ[vq] & 15
    else:
        prim = second = vq
    tabs = (second, prim)
    hz, vz = {0: (0, 0), 1: (0, 0), 3: (0, 1), 4: (0, 1), 10: (1, 1), 11: (0, 1)}[mode]
    assert w % (1 + hz) == 0 and h % (1 + vz) == 0
    out = bytearray([mode << 4 | vq])
    rle = 0
    for _ in range(0, h, 1 + vz):
        for _ in range(0, w, 1 + hz):
            if rle:
                rle -= 1
                continue
            line = 0
            while line < 4:
                t = tabs[line & 1] if mode <= 4 else tabs[1]
                r = rng(100)
                n = 1
                if r < 50:                          # a pair of two-pixel deltas
                    out += bytes((rng(min(DYADS[t], 30)), rng(min(DYADS[t], 30))))
                elif r < 72:                        # a quad
                    out.append(DYADS[t] + rng(min(248 - DYADS[t], QUAD[t] * QUAD[t])))
                elif r < 78 and line <= 1:
                    out.append(0xFF)
                    n = 2 - line
                elif r < 83 and line <= 2:
                    out.append(0xFE)
                    n = 3 - line
                elif r < 87:
                    out.append(0xFD)
                    n = 4 - line
                elif r < 90:
                    out.append(0xFC)
                    rle, n = 1, 4 - line
                elif r < 94:
                    c = 1 + rng(3) | (0x20 if rng(2) and not key else 0)
                    out += bytes((0xFB, c))
                    rle, n = (c & 0x1F) - 1, 4 - line
                elif line == 0 and not key:
                    c = 0xF9 if rng(2) else 0xFA
                    out.append(c)
                    rle, n = (1 if c == 0xF9 else rle), 4
                else:
                    out += bytes((rng(8), rng(8)))
                line += n
    return bytes(out)


def plane(rng, pw, ph, strip, kind, mvs):
    """one plane: the motion vectors, then the trees. kind 'intra' cuts the
    plane into five intra cells, 'inter1' / 'inter2' into moved, copied and
    intra cells."""
    bw, bh = pw >> 2, ph >> 2
    b = Bits()
    top_h = split(bh)
    bot_h = bh - top_h
    if bw > strip:
        left_w = (1 if bw <= strip << 1 else 2) * strip
    else:
        left_w = split(bw)

    def vq_cell(w, h, mode, vq, inter):
        b.code(3)
        b.data(cell_data(rng, w, h, mode, vq, kind == 'intra'))

    # the root cell is intra in the motion tree until a code says otherwise
    if kind == 'intra':
        b.code(0)                                   # top / bottom
        b.code(2)                                   # top: intra, VQ tree
        b.code(1)                                   # top: left / right
        vq_cell(left_w, top_h, 0, 0, False)
        vq_cell(bw - left_w, top_h, 1, 1, False)
        b.code(2)                                   # bottom: intra
        b.code(1)
        vq_cell(left_w, bot_h, 10, 2, False)
        rw = bw - left_w
        b.code(1)                                   # bottom right: two more
        lw = split(rw)
        vq_cell(lw, bot_h, 3, 9, False)
        vq_cell(rw - lw, bot_h, 4, 3, False)
    else:
        second = kind == 'inter2'
        b.code(0)
        if second:                                  # top: an intra cell
            b.code(2)
            vq_cell(bw, top_h, 0, 1, False)
        else:                                       # top: moved, mode 0 deltas
            b.code(3)
            b.data(bytes((1,)))
            vq_cell(bw, top_h, 0, 4, True)
        b.code(1)                                   # bottom: left / right
        b.code(3)
        b.data(bytes((0,)))
        if second:
            vq_cell(left_w, bot_h, 11, 5, True)
        else:
            b.code(2)                               # copied as moved
            b.code(0)
        b.code(3)
        b.data(bytes((2,)))
        if second:
            vq_cell(bw - left_w, bot_h, 0, 9, True)
        else:
            vq_cell(bw - left_w, bot_h, 10, 6, True)
    mv = b''.join(struct.pack('<bb', y, x) for y, x in mvs)
    return struct.pack('<I', len(mvs)) + mv + bytes(b.out)


def frame(rng, num, kind, buf):
    key = kind == 'intra'
    flags = (4 if key else 0) | buf << 9
    if kind == 'null':
        bs = struct.pack('<HHIB3s', 32, flags, 16 * 8, 0, b'\0\0\0') + bytes(4)
    else:
        mvs = [(0, 0), (-1, 0), (-2, -4)]
        y = plane(rng, W, H, 40, kind, mvs)
        cw, ch = ((W >> 2) + 3) & ~3, ((H >> 2) + 3) & ~3
        v = plane(rng, cw, ch, 10, kind, mvs)
        u = plane(rng, cw, ch, 10, kind, mvs)
        yo = 48
        vo = yo + len(y)
        uo = vo + len(v)
        body = ALTQ + y + v + u + bytes(16)
        size = 32 + len(body)
        bs = struct.pack('<HHIB3sHHIIII', 32, flags, size * 8, 0, b'\0\0\0', H, W, yo, vo, uo, 0) + body
    return struct.pack('<4I', num, 0, num ^ 0 ^ len(bs) ^ FRMH, len(bs)) + bs, key


def chunk(fcc, data):
    return fcc + struct.pack('<I', len(data)) + data + (b'\0' if len(data) & 1 else b'')


def avi(frames):
    n = len(frames)
    big = max(len(f) for f, _ in frames)
    avih = struct.pack('<14I', 100000, big * 10, 0, 0x10, n, 0, 1, big, W, H, 0, 0, 0, 0)
    strh = struct.pack('<4s4sIHHIIIIIIIIhhhh', b'vids', b'IV32', 0, 0, 0, 0, 1, 10, 0, n, big, 0xFFFFFFFF, 0, 0, 0, W, H)
    strf = struct.pack('<IiiHHIIiiII', 40, W, H, 1, 24, struct.unpack('<I', b'IV32')[0], W * H * 3, 0, 0, 0, 0)
    hdrl = b'LIST' + struct.pack('<I', 4 + 8 + len(avih) + 12 + 8 + len(strh) + 8 + len(strf)) + b'hdrl' + \
        chunk(b'avih', avih) + b'LIST' + struct.pack('<I', 4 + 8 + len(strh) + 8 + len(strf)) + b'strl' + \
        chunk(b'strh', strh) + chunk(b'strf', strf)
    movi = bytearray(b'movi')
    idx = bytearray()
    for f, key in frames:
        idx += b'00dc' + struct.pack('<III', 0x10 if key else 0, len(movi), len(f))
        movi += chunk(b'00dc', f)
    body = b'AVI ' + hdrl + b'LIST' + struct.pack('<I', len(movi)) + bytes(movi) + chunk(b'idx1', bytes(idx))
    return b'RIFF' + struct.pack('<I', len(body)) + body


def clip(v):
    return 0 if v < 0 else 255 if v > 255 else v


def part(k, c):
    return (k * c + 128) >> 8


def bgr_crc(yuv):
    cw, ch = W // 4, H // 4
    Y, U, V = yuv[:W * H], yuv[W * H:W * H + cw * ch], yuv[W * H + cw * ch:]
    rows = []
    for y in range(H):
        row = bytearray()
        for x in range(W):
            u = U[(y >> 2) * cw + (x >> 2)] - 128
            v = V[(y >> 2) * cw + (x >> 2)] - 128
            l = part(298, Y[y * W + x] - 16)
            row += bytes((clip(l + part(516, u)), clip(l + part(-100, u) + part(-208, v)),
                          clip(l + part(409, v))))
        rows.append(bytes(row))
    return zlib.crc32(b''.join(reversed(rows)))


def main(out):
    rng = Rng(1999)
    kinds = ['intra', 'inter1', 'inter2', 'null', 'inter1', 'intra']
    frames = []
    buf = 0
    for i, k in enumerate(kinds):
        frames.append(frame(rng, i, k, buf))
        if k != 'null':
            buf ^= 1
    path = f'{out}/IV32.AVI'
    open(path, 'wb').write(avi(frames))
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.check_call(['ffmpeg', '-hide_banner', '-loglevel', 'error', '-y', '-i', path, '-fps_mode', 'passthrough',
                               '-f', 'rawvideo', '-pix_fmt', 'yuv410p', f'{tmp}/iv32.yuv'])
        d = open(f'{tmp}/iv32.yuv', 'rb').read()
    fs = W * H + 2 * (W // 4) * (H // 4)
    pics = [d[k * fs:(k + 1) * fs] for k in range(len(d) // fs)]
    assert len(pics) == len(kinds) - kinds.count('null'), len(pics)
    crcs = []
    p = -1
    for k in kinds:
        if k != 'null':
            p += 1
        crcs.append(bgr_crc(pics[p]))
    with open(f'{out}/iv32.h', 'w') as f:
        f.write('/* Made by scripts/mkiv32.py: CRC-32 of each frame of IV32.AVI (%dx%d) as\n'
                ' * 24-bit DIB rows, bottom up, from FFmpeg\'s decoding. */\n' % (W, H))
        f.write('static const unsigned iv32_crc[%d] = { %s };\n' % (len(crcs), ', '.join('0x%08xu' % c for c in crcs)))


if __name__ == '__main__':
    main(sys.argv[1])
