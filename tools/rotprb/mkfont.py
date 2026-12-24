#!/usr/bin/env python3
"""The font of ROTPRB as a C header: a made-up TrueType font without
instructions, so that Windows 98 and win98rw turn the same shapes.
    mkfont.py > build/rotprb.h
SPDX-License-Identifier: GPL-2.0-or-later"""
import struct

NAME = 'Rotprb'


def box(x0, y0, x1, y1):
    return [(x0, y0, 1), (x0, y1, 1), (x1, y1, 1), (x1, y0, 1)]


def ring(cx, cy, r, turn):
    """eight curves; the points between the corners are implied"""
    p = [(r, 0), (r, r), (0, r), (-r, r), (-r, 0), (-r, -r), (0, -r), (r, -r)]
    p = [(cx + x, cy + y, 1 - (i & 1)) for i, (x, y) in enumerate(p)]
    return p[::-1] if turn else p


# character: advance width, contours (x, y, on the curve)
GLYPHS = [
    (None, 1000, [box(100, 0, 900, 1400)]),
    (' ', 569, []),
    ('A', 1365, [box(100, 0, 300, 1400), box(300, 1200, 1200, 1400), box(300, 600, 900, 760)]),
    ('B', 683, [box(0, 0, 400, 400)]),
    ('C', 1137, [box(-200, -300, 200, 300), box(200, -300, 1000, -100)]),   # left of its origin
    ('D', 211, [box(0, 0, 150, 1000)]),
    ('E', 1820, [box(100, 0, 1700, 200), box(100, 1000, 1700, 1200), box(100, 200, 300, 1000)]),
    ('O', 1500, [ring(750, 700, 650, 1), ring(750, 700, 430, 0)]),
    ('V', 1300, [[(50, 1400, 1), (270, 1400, 1), (650, 300, 1), (1030, 1400, 1), (1250, 1400, 1), (760, 0, 1), (540, 0, 1)]]),
    ('i', 455, [box(150, 0, 300, 1000), box(150, 1200, 300, 1400)]),
]


def bounds(contours):
    pts = [p for c in contours for p in c]
    if not pts:
        return 0, 0, 0, 0
    return min(p[0] for p in pts), min(p[1] for p in pts), max(p[0] for p in pts), max(p[1] for p in pts)


def glyph(contours):
    if not contours:
        return b''
    pts = [p for c in contours for p in c]
    out = struct.pack('>hhhhh', len(contours), *bounds(contours))
    end = -1
    for c in contours:
        end += len(c)
        out += struct.pack('>H', end)
    out += struct.pack('>H', 0) + bytes(p[2] for p in pts)
    for k in range(2):
        last = 0
        for p in pts:
            out += struct.pack('>h', p[k] - last)
            last = p[k]
    return out + b'\0' * (-len(out) % 4)


def tables():
    glyf, loca = b'', [0]
    for _, _, c in GLYPHS:
        glyf += glyph(c)
        loca.append(len(glyf))
    n = len(GLYPHS)
    b = [bounds(c) for _, _, c in GLYPHS]
    x0, y0, x1, y1 = (f(v[i] for v in b) for i, f in enumerate((min, min, max, max)))
    points = max(sum(map(len, c)) for _, _, c in GLYPHS)
    t = {'glyf': glyf, 'loca': struct.pack('>%dL' % len(loca), *loca)}
    t['head'] = struct.pack('>LLLLHHQQhhhhHHhhh', 0x10000, 0x10000, 0, 0x5F0F3CF5, 3, 2048, 0, 0, x0, y0, x1, y1, 0, 8, 2, 1, 0)
    t['hhea'] = struct.pack('>LhhhHhhhhhhhhhhhH', 0x10000, 1700, -500, 60, max(a for _, a, _ in GLYPHS), x0, 0, x1,
                            1, 0, 0, 0, 0, 0, 0, 0, n)
    t['hmtx'] = b''.join(struct.pack('>Hh', a, v[0]) for (_, a, _), v in zip(GLYPHS, b))
    t['maxp'] = struct.pack('>LHHHHHHHHHHHHHH', 0x10000, n, points, 3, 0, 0, 2, 0, 0, 0, 0, 64, 0, 0, 0)
    t['OS/2'] = struct.pack('>HhHHHhhhhhhhhhhh10s4L4sHHHhhhHH2L', 1, 1000, 400, 5, 0, 650, 600, 0, 75, 650, 600, 0, 350, 102, 530, 0,
                            bytes(10), 1, 0, 0, 0, b'none', 0x40, 0x20, 0x69, 1500, -450, 60, 1700, 500, 1, 0)
    t['post'] = struct.pack('>LLhhLLLLL', 0x30000, 0, -217, 150, 0, 0, 0, 0, 0)
    chars = sorted((ord(c), i) for i, (c, _, _) in enumerate(GLYPHS) if c)
    seg = [(c, c, i - c) for c, i in chars] + [(0xFFFF, 0xFFFF, 1)]
    k = len(seg)
    log = k.bit_length() - 1
    sub = struct.pack('>HHHH', k * 2, 2 << log, log, k * 2 - (2 << log))
    sub += b''.join(struct.pack('>H', s[1]) for s in seg) + b'\0\0' + b''.join(struct.pack('>H', s[0]) for s in seg)
    sub += b''.join(struct.pack('>H', s[2] & 0xFFFF) for s in seg) + bytes(2 * k)
    t['cmap'] = struct.pack('>HHHHL', 0, 1, 3, 1, 12) + struct.pack('>HHH', 4, len(sub) + 6, 0) + sub
    names = [(1, NAME), (2, 'Regular'), (3, NAME + ' 1'), (4, NAME), (5, 'Version 1.00'), (6, NAME)]
    text, recs = b'', b''
    for i, s in names:
        s = s.encode('utf-16-be')
        recs += struct.pack('>HHHHHH', 3, 1, 0x409, i, len(s), len(text))
        text += s
    t['name'] = struct.pack('>HHH', 0, len(names), 6 + len(recs)) + recs + text
    return t


def total(d):
    d += b'\0' * (-len(d) % 4)
    return sum(struct.unpack('>%dL' % (len(d) // 4), d)) & 0xFFFFFFFF


def font():
    t = sorted(tables().items(), key=lambda i: i[0].encode())
    k = len(t)
    log = k.bit_length() - 1
    head = struct.pack('>LHHHH', 0x10000, k, 16 << log, log, k * 16 - (16 << log))
    pos, body = 12 + 16 * k, b''
    for tag, d in t:
        head += struct.pack('>4sLLL', tag.encode(), total(d), pos + len(body), len(d))
        if tag == 'head':
            fix = pos + len(body) + 8
        body += d + b'\0' * (-len(d) % 4)
    out = head + body
    return out[:fix] + struct.pack('>L', (0xB1B0AFBA - total(out)) & 0xFFFFFFFF) + out[fix + 4:]


if __name__ == '__main__':
    data = font()
    print('/* made by tools/rotprb/mkfont.py */')
    print('static const unsigned char ttf[] = {')
    for i in range(0, len(data), 16):
        print('    ' + ' '.join('0x%02x,' % v for v in data[i:i + 16]))
    print('};')
