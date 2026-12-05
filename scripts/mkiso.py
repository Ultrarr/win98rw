#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# mkiso.py OUT.iso LABEL [PATH=FILE | PATH/ ...]: a small ISO 9660 image
# (ECMA-119) with a Joliet supplementary volume descriptor, for the CD-ROM
# tests (kernel/isofs.c). PATH is the name on the disc ("SUB/Long name.txt"),
# a trailing slash makes a directory. The primary tree gets level-1 names
# made from the long ones (upper case, 8.3, "_" for other characters, a
# counter on clashes); every directory fits in one block.
import struct
import sys
import time

BLK = 2048


def both16(v):
    return struct.pack('<H', v) + struct.pack('>H', v)


def both32(v):
    return struct.pack('<I', v) + struct.pack('>I', v)


def stamp7(t):
    return bytes([t.tm_year - 1900, t.tm_mon, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, 0])


def stamp17(t):
    return time.strftime('%Y%m%d%H%M%S', t).encode() + b'00' + b'\0'


class Node:
    def __init__(self, name, data=None):
        self.name, self.data, self.kids, self.parent = name, data, [], None
        self.is_dir = data is None
        self.lba = self.plba = self.jlba = 0


def short_names(kids):
    used = set()
    for k in kids:
        base, _, ext = k.name.rpartition('.') if '.' in k.name and not k.is_dir else (k.name, '', '')
        clean = lambda s, n: ''.join(c if c.isalnum() and c.isascii() or c == '_' else '_' for c in s.upper())[:n]
        b, e = clean(base, 8) or '_', clean(ext, 3)
        cand, n = b, 1
        while (cand + '.' + e if e else cand) in used:
            cand = b[:8 - len(str(n)) - 1] + '~' + str(n)
            n += 1
        k.short = cand + '.' + e if e else cand
        used.add(k.short)


def record(ident, lba, size, is_dir, t):
    n = len(ident)
    ln = 33 + n + (1 - n % 2)
    r = struct.pack('<BB', ln, 0) + both32(lba) + both32(size) + stamp7(t)
    r += bytes([2 if is_dir else 0, 0, 0]) + both16(1) + bytes([n]) + ident
    return r + b'\0' * (ln - len(r))


def main():
    out, label = sys.argv[1], sys.argv[2]
    t = time.gmtime(int(__import__('os').environ.get('SOURCE_DATE_EPOCH', '1733400000')))
    root = Node('')
    for arg in sys.argv[3:]:
        path, _, src = arg.partition('=')
        parts = [p for p in path.split('/') if p]
        node = root
        for i, p in enumerate(parts):
            last = i == len(parts) - 1
            hit = [k for k in node.kids if k.name == p]
            if hit:
                node = hit[0]
                continue
            k = Node(p, None if (not last or path.endswith('/')) else open(src, 'rb').read())
            k.parent = node
            node.kids.append(k)
            node = k
    dirs = []

    def collect(d):
        dirs.append(d)
        short_names(d.kids)
        for k in d.kids:
            if k.is_dir:
                collect(k)
    collect(root)
    nxt = 16 + 3 + 4                # descriptors, terminator, four path tables
    for d in dirs:
        d.plba, nxt = nxt, nxt + 1
    for d in dirs:
        d.jlba, nxt = nxt, nxt + 1
    files = [k for d in dirs for k in d.kids if not k.is_dir]
    for f in files:
        f.lba = nxt
        nxt += max(1, (len(f.data) + BLK - 1) // BLK)
    total = nxt
    img = bytearray(total * BLK)

    def put(lba, data):
        img[lba * BLK:lba * BLK + len(data)] = data

    for joliet in (0, 1):
        def ident(k):
            if joliet:
                return (k.name + ('' if k.is_dir else ';1')).encode('utf-16-be')
            return (k.short + ('' if k.is_dir else ';1')).encode()
        key = (lambda k: k.name.upper()) if joliet else (lambda k: k.short)
        for d in dirs:
            me = d.jlba if joliet else d.plba
            up = d.parent or d
            body = record(b'\0', me, BLK, True, t) + record(b'\1', up.jlba if joliet else up.plba, BLK, True, t)
            for k in sorted(d.kids, key=key):
                body += record(ident(k), (k.jlba if joliet else k.plba) if k.is_dir else k.lba,
                               BLK if k.is_dir else len(k.data), k.is_dir, t)
            assert len(body) <= BLK, 'directory too big'
            put(me, body)
        # path tables: L (little endian) and M (big endian)
        for big in (0, 1):
            pt = b''
            for i, d in enumerate(dirs):
                nm = ident(d) if d is not root else b'\0'
                par = dirs.index(d.parent) + 1 if d.parent else 1
                pt += bytes([len(nm), 0]) + struct.pack('>I' if big else '<I', d.jlba if joliet else d.plba)
                pt += struct.pack('>H' if big else '<H', par) + nm + (b'\0' if len(nm) % 2 else b'')
            put(19 + 2 * joliet + big, pt)
        vd = bytearray(BLK)
        vd[0] = 2 if joliet else 1
        vd[1:7] = b'CD001\1'
        if joliet:
            enc = lambda s, n: (s.encode('utf-16-be') + ' '.encode('utf-16-be') * n)[:n]
        else:
            enc = lambda s, n: s.upper().encode()[:n].ljust(n, b' ')
        vd[8:40] = enc('', 32)
        vd[40:72] = enc(label, 32)
        vd[80:88] = both32(total)
        if joliet:
            vd[88:91] = b'%/E'
        vd[120:124] = both16(1)
        vd[124:128] = both16(1)
        vd[128:132] = both16(BLK)
        ptsize = 0
        for d in dirs:
            nm = (ident(d) if d is not root else b'\0')
            ptsize += 8 + len(nm) + len(nm) % 2
        vd[132:140] = both32(ptsize)
        vd[140:144] = struct.pack('<I', 19 + 2 * joliet)
        vd[148:152] = struct.pack('>I', 20 + 2 * joliet)
        vd[156:190] = record(b'\0', root.jlba if joliet else root.plba, BLK, True, t)
        for off, n in ((190, 128), (318, 128), (446, 128), (574, 128), (702, 37), (739, 37), (776, 37)):
            vd[off:off + n] = enc('', n)
        for off in (813, 830, 847, 864):
            vd[off:off + 17] = stamp17(t) if off != 847 else b'0' * 16 + b'\0'
        vd[881] = 1
        put(16 + joliet, bytes(vd))
    term = bytearray(BLK)
    term[0] = 255
    term[1:7] = b'CD001\1'
    put(18, bytes(term))
    for f in files:
        put(f.lba, f.data)
    open(out, 'wb').write(img)


main()
