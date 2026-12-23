#!/usr/bin/env python3
"""Windows raster font files (.FON) from BDF fonts.

A .FON file is a resource-only NE (16-bit Windows) module: one RT_FONT
resource per size or style (the Windows 3.0 font format, version 2.0)
and an RT_FONTDIR resource that lists them. Both formats are in the
Windows SDK documentation. GDI32 (w32/gdi32/font.c) reads these files,
and so does Windows itself.

Each font gets the 256 (OEM) or 224 (ANSI: 20h-FFh) characters of one code
page, the glyphs taken from a Unicode BDF font (fonts/*.bdf) through the
code page tables of tools/mkcp.py. Bytes the code page leaves undefined get
a hollow box.

usage: mkfon.py OUT.FON CODEPAGE MODULE FACE:BDF:WEIGHT:LEADING[:prop][:pad=N] [...]
  e.g. mkfon.py SYS1251.FON 1251 W98SYS "W98RW System:fonts/ter-u16b.bdf:700:3"
  prop: variable pitch, each glyph as wide as its ink (lowercase letters a
  column narrower where that loses nothing), as MS Sans Serif is; pad=N: N
  blank rows on top
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import struct
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mkcp  # noqa: E402

CHARSETS = {1250: 238, 1251: 204, 1252: 0, 437: 255, 850: 255, 866: 255}
COPYRIGHT = b'Terminus Font (c) Dimitar Zhekov, SIL OFL 1.1; win98rw'


def read_bdf(path):
    """{codepoint: rows of '0'/'1' strings in a width x height cell}, width, height, ascent"""
    lines = open(path, encoding='latin-1').read().split('\n')
    asc = desc = None
    glyphs = {}
    i = 0
    while i < len(lines):
        t = lines[i].split()
        if t and t[0] == 'FONT_ASCENT':
            asc = int(t[1])
        elif t and t[0] == 'FONT_DESCENT':
            desc = int(t[1])
        elif t and t[0] == 'ENCODING':
            enc = int(t[1])
        elif t and t[0] == 'DWIDTH':
            dw = int(t[1])
        elif t and t[0] == 'BBX':
            bw, bh, bx, by = map(int, t[1:5])
        elif t and t[0] == 'BITMAP':
            h = asc + desc
            cell = [[0] * dw for _ in range(h)]
            top = asc - (by + bh)
            i += 1
            r = 0
            while lines[i] != 'ENDCHAR':
                v = int(lines[i], 16)
                nb = len(lines[i]) * 4
                for c in range(bw):
                    if v >> (nb - 1 - c) & 1:
                        y, x = top + r, bx + c
                        if 0 <= y < h and 0 <= x < dw:
                            cell[y][x] = 1
                r += 1
                i += 1
            glyphs[enc] = cell
        i += 1
    width = glyphs[ord('M')] and len(glyphs[ord('M')][0])
    return glyphs, width, asc + desc, asc


def box(w, h, asc):
    cell = [[0] * w for _ in range(h)]
    top, bot = max(1, asc - (h * 2) // 3), asc - 1
    for y in range(top, bot + 1):
        for x in range(1, w - 1):
            if y in (top, bot) or x in (1, w - 2):
                cell[y][x] = 1
    return cell


# Proportional faces: glyphs that keep their full five columns (wide
# letters whose middle would suffer, and digits, which stay one width so
# that numbers line up)
KEEP_WIDE = set('mwMWЖжШшЩщЮюФфЫыЪъЬь%@#&0123456789')


def narrow(cell, ch, h):
    """a fixed-cell glyph as a proportional one: its inked columns, a
    lowercase five-column letter one column narrower where two neighbouring
    columns are the same, and one blank column after it"""
    cols = [[cell[y][x] for y in range(h)] for x in range(len(cell[0]))]
    ink = [i for i, c in enumerate(cols) if any(c)]
    if not ink:
        return None
    cols = cols[ink[0]:ink[-1] + 1]
    if len(cols) == 5 and ch not in KEEP_WIDE and not ch.isupper():
        for i in (2, 1, 3):
            if cols[i] == cols[i - 1] or cols[i] == cols[i + 1]:
                cols = cols[:i] + cols[i + 1:]
                break
    cols.append([0] * h)
    return [[cols[x][y] for x in range(len(cols))] for y in range(h)]


def fnt(cp, face, bdf, weight, leading, prop=False, pad=0):
    """one font resource. prop: variable pitch (narrow()); pad: blank rows
    added on top, which become internal leading"""
    glyphs, w, h, asc = read_bdf(bdf)
    oem = cp in mkcp.OEM
    first = 0 if oem else 0x20
    last = 0xFF
    hi = mkcp.table(cp)
    cells = []
    for b in range(first, last + 1):
        if b >= 0x80:
            u = hi[b - 0x80]
        elif oem and 0 < b < 0x20:
            u = mkcp.GLYPHS[b]
        elif oem and b == 0x7F:
            u = mkcp.GLYPH_7F
        else:
            u = b
        g = glyphs.get(u)
        if g is None or (u < 0x20 and not oem) or 0x7F <= u < 0xA0:
            g = box(w, h, asc) if b else [[0] * w for _ in range(h)]
        elif prop:
            g = narrow(g, chr(u), h) or [[0] * (w // 2) for _ in range(h)]
        cells.append([[0] * len(g[0]) for _ in range(pad)] + g)
    h += pad
    asc += pad
    leading += pad
    n = len(cells)
    hdr_size = 118
    table = hdr_size
    bits = table + (n + 1) * 4
    data = b''
    offsets = []
    for g in cells:
        offsets.append(bits + len(data))
        gw = len(g[0])
        for c in range((gw + 7) // 8):
            for r in range(h):
                v = 0
                for k in range(8):
                    x = c * 8 + k
                    if x < gw and g[r][x]:
                        v |= 0x80 >> k
                data += bytes([v])
    widths = [len(g[0]) for g in cells]
    cols = (w + 7) // 8
    # the absolute space ("sentinel") after the last character
    sentinel = bits + len(data)
    data += bytes(cols * h)
    face_off = bits + len(data)
    body = data + face.encode('ascii') + b'\0'
    size = bits + len(body)
    assert size < 0x10000, 'version 2.0 fonts keep offsets in 16 bits'
    default = ord('?') - first
    # pixel width 0 and bit 0 of the family byte: variable pitch
    pixw = 0 if prop else w
    family = 0x21 if prop else 0x30         # FF_SWISS or FF_MODERN
    avg = widths[ord('x') - first] if prop else w
    maxw = max(widths)
    width_bytes = sum((x + 7) // 8 for x in widths)
    hdr = struct.pack('<HI60sHHHHHHHBBBHBHHBHHBBBBHIIIIB',
                      0x200, size, COPYRIGHT, 0, (h * 72 + 48) // 96, 96, 96, asc, leading, 0,
                      0, 0, 0, weight, CHARSETS[cp], pixw, h, family, avg, maxw,
                      first, last, default, ord(' ') - first, width_bytes,
                      0, face_off, 0, bits, 0)
    assert len(hdr) == hdr_size, len(hdr)
    tab = b''.join(struct.pack('<HH', x, o) for x, o in zip(widths, offsets)) + struct.pack('<HH', w, sentinel)
    out = hdr + tab + body
    assert len(out) == size
    return out, face


def fontdir_entry(f, face):
    # FONTDIRENTRY: the font's header up to dfFace, a reserved dword, the
    # device and face names
    return f[:109] + b'\0' * 4 + b'\0' + face.encode('ascii') + b'\0'


def ne(module, desc, resources):
    """resources: list of (type, name, data); name an int or a string"""
    align = 4
    mz = bytearray(0x40)
    mz[0:2] = b'MZ'
    struct.pack_into('<HHHHHHHHHHHHH', mz, 2, 0x40, 1, 0, 4, 0, 0xFFFF, 0, 0xB8, 0, 0, 0, 0x40, 0)
    struct.pack_into('<I', mz, 0x3C, 0x40)
    # resource table
    types = []
    for t, nm, d in resources:
        if not types or types[-1][0] != t:
            types.append((t, []))
        types[-1][1].append((nm, d))
    names = b''
    rt_len = 2 + sum(8 + 12 * len(e) for _, e in types) + 2
    name_offs = {}
    for _, e in types:
        for nm, _ in e:
            if isinstance(nm, str) and nm not in name_offs:
                name_offs[nm] = rt_len + len(names)
                names += bytes([len(nm)]) + nm.encode('ascii')
    names += b'\0'
    rt_size = rt_len + len(names)
    resident = bytes([len(module)]) + module.encode('ascii') + b'\0\0' + b'\0'
    modref = b''
    imported = b'\0'
    entry = b'\0\0'
    hdr_len = 0x40
    off_rt = hdr_len
    off_res = off_rt + rt_size
    off_modref = off_res + len(resident)
    off_imp = off_modref + len(modref)
    off_entry = off_imp + len(imported)
    nonres = bytes([len(desc)]) + desc.encode('ascii') + b'\0\0' + b'\0'
    off_nonres = 0x40 + off_entry + len(entry)
    data_start = off_nonres + len(nonres)
    data_start = (data_start + (1 << align) - 1) & ~((1 << align) - 1)
    # resource data placement
    rt = struct.pack('<H', align)
    blobs = b''
    pos = data_start
    # Windows 98 takes the file only if FONTDIR (type 7) is preloaded (0C50h)
    for t, e in types:
        rt += struct.pack('<HHI', 0x8000 | t, len(e), 0)
        for nm, d in e:
            ln = (len(d) + (1 << align) - 1) >> align
            nid = (0x8000 | nm) if isinstance(nm, int) else name_offs[nm]
            rt += struct.pack('<HHHHI', pos >> align, ln, 0x0C50 if t == 7 else 0x1C30, nid, 0)
            pad = (ln << align) - len(d)
            blobs += d + b'\0' * pad
            pos += ln << align
    rt += struct.pack('<H', 0) + names
    assert len(rt) == rt_size
    neh = struct.pack('<2sBBHHIHHHHIIHHHHHHHHIHHHBBHHHH',
                      b'NE', 5, 10, off_entry, len(entry), 0, 0x8300, 0, 0, 0, 0, 0, 0, 0,
                      len(nonres), 0x40, off_rt, off_res, off_modref, off_imp, off_nonres, 0, align,
                      0, 2, 0, 0, 0, 0, 0x400)
    assert len(neh) == 0x40, len(neh)
    body = neh + rt + resident + modref + imported + entry
    f = bytes(mz) + body + nonres
    f += b'\0' * (data_start - len(f))
    return f + blobs


def main():
    out, cp, module = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    fonts = []
    for spec in sys.argv[4:]:
        face, bdf, weight, leading, *opt = spec.split(':')
        prop = 'prop' in opt
        pad = sum(int(o[4:]) for o in opt if o.startswith('pad='))
        fonts.append(fnt(cp, face, bdf, int(weight), int(leading), prop, pad))
    fdir = struct.pack('<H', len(fonts))
    for i, (f, face) in enumerate(fonts):
        fdir += struct.pack('<H', i + 1) + fontdir_entry(f, face)
    res = [(7, 'FONTDIR', fdir)] + [(8, i + 1, f) for i, (f, _) in enumerate(fonts)]
    desc = 'FONTRES 100,96,96 : %s (code page %d)' % (', '.join(sorted({f for _, f in fonts})), cp)
    open(out, 'wb').write(ne(module, desc, res))


if __name__ == '__main__':
    main()
