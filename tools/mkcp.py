#!/usr/bin/env python3
"""Code page tables for KERNEL32 (w32/kernel32/nls.c) and the fonts.

Writes a C header with, for each single-byte code page we know, the
Unicode character of every byte 80h-FFh (cp_hi_<n>) and the reverse map,
sorted by Unicode (cp_rev_<n>, for the kernel). WideCharToMultiByte has
one with a single look-up instead: for a character c from 80h to
CP_TO_END - 1 the byte cp_to[cp_to_<n>[c >> 5]][c & 31], 0 where there is
none. It holds the best fits too, which are all bytes 20h-7Eh: nothing
else gives those. Then the case and type of the characters up to
CP_CLASS_END: cp_classes[cp_class[c]] is what to add for the upper and the
lower case and the C1_ bits. The characters after those have no case: spaces
are of CP_CLASS_SPACE, all others of CP_CLASS_OTHER. The mappings are the public ones of the Unicode Consortium, as Python's codecs carry them.
Bytes a code page leaves undefined map to the C1 control of the same value
(Windows does the same). The OEM code pages also get the glyph characters
of bytes 01h-1Fh and 7Fh (MB_USEGLYPHCHARS; the IBM PC character set).

usage: mkcp.py out.h
SPDX-License-Identifier: GPL-2.0-or-later
"""
import sys

ANSI = [1250, 1251, 1252]
OEM = [437, 850, 866]

# IBM PC glyphs of the control bytes (the OEM fonts draw these)
GLYPHS = [0x0000, 0x263A, 0x263B, 0x2665, 0x2666, 0x2663, 0x2660, 0x2022,
          0x25D8, 0x25CB, 0x25D9, 0x2642, 0x2640, 0x266A, 0x266B, 0x263C,
          0x25BA, 0x25C4, 0x2195, 0x203C, 0x00B6, 0x00A7, 0x25AC, 0x21A8,
          0x2191, 0x2193, 0x2192, 0x2190, 0x221F, 0x2194, 0x25B2, 0x25BC]
GLYPH_7F = 0x2302


# What stands in for a character the code page lacks (our choice; the same
# for every code page)
BEST = {0xA0: ' ', 0x2002: ' ', 0x2003: ' ', 0x2009: ' ',
        0xAB: '"', 0xBB: '"', 0x201C: '"', 0x201D: '"', 0x201E: '"',
        0x2018: "'", 0x2019: "'", 0x201A: "'", 0xB4: "'",
        0x2013: '-', 0x2014: '-', 0xAD: '-', 0x2212: '-',
        0x2026: '.', 0x2022: '*', 0xB7: '*', 0x2116: 'N',
        0xA9: 'c', 0xAE: 'R', 0xA6: '|'}
# Latin-1 letters C0h-FFh without their accents; the two signs have none
LATIN1 = 'AAAAAAACEEEEIIIIDNOOOOO\0OUUUUYPsaaaaaaaceeeeiiiidnooooo\0ouuuuypy'
BLOCK = 32


def table(cp):
    hi = []
    for b in range(0x80, 0x100):
        try:
            hi.append(ord(bytes([b]).decode('cp%d' % cp)))
        except UnicodeDecodeError:
            hi.append(b)
    return hi


def to_byte(cp, hi):
    """Unicode character -> byte, for the characters from 80h up"""
    to = {0xC0 + i: ord(c) for i, c in enumerate(LATIN1) if c != '\0'}
    to.update((u, ord(c)) for u, c in BEST.items())
    if cp in OEM:
        to[GLYPH_7F] = 0x7F
        to.update((g, i) for i, g in enumerate(GLYPHS) if i)
    to.update((u, 0x80 + i) for i, u in enumerate(hi))
    return to


# Case and CT_CTYPE1 of Latin, Greek and Cyrillic letters (our choice: SE's
# UTF-16 calls only fail)
UPPER, LOWER, DIGIT, SPACE, PUNCT, CNTRL, BLANK, XDIGIT, ALPHA = 1, 2, 4, 8, 16, 32, 64, 128, 256
CLASS_END = 0x4C0


def upper(c):
    if c < 0x80:
        return c - 32 if 0x61 <= c <= 0x7A else c
    if c in (0xFF, 0xB5):
        return {0xFF: 0x178, 0xB5: 0x39C}[c]
    if (0xE0 <= c <= 0xFE and c != 0xF7) or (0x3B1 <= c <= 0x3CB and c != 0x3C2) or 0x430 <= c <= 0x44F:
        return c - 0x20
    if 0x450 <= c <= 0x45F:
        return c - 0x50
    if 0x139 <= c <= 0x148 or 0x179 <= c <= 0x17E:
        return c if c & 1 else c - 1
    if (0x100 <= c <= 0x17F and c not in (0x131, 0x138, 0x149, 0x17F)) or 0x460 <= c <= 0x481 or 0x490 <= c <= 0x4BF:
        return c & ~1
    return c


def lower(c):
    if c < 0x80:
        return c + 32 if 0x41 <= c <= 0x5A else c
    if c == 0x178:
        return 0xFF
    if (0xC0 <= c <= 0xDE and c != 0xD7) or (0x391 <= c <= 0x3AB and c != 0x3A2) or 0x410 <= c <= 0x42F:
        return c + 0x20
    if 0x400 <= c <= 0x40F:
        return c + 0x50
    if 0x139 <= c <= 0x148 or 0x179 <= c <= 0x17E:
        return c + 1 if c & 1 else c
    if (0x100 <= c <= 0x17F and c not in (0x130, 0x138, 0x149, 0x17F)) or 0x460 <= c <= 0x481 or 0x490 <= c <= 0x4BF:
        return c | 1
    return c


def ctype(c):
    t = 0
    if c < 0x20 or 0x7F <= c < 0xA0:
        t |= CNTRL
    if 9 <= c <= 13 or c in (0x20, 0xA0, 0x2002, 0x2003, 0x2009):
        t |= SPACE
    if c in (0x20, 9, 0xA0):
        t |= BLANK
    if 0x30 <= c <= 0x39:
        t |= DIGIT
    if c < 0x80 and chr(c) in '0123456789abcdefABCDEF':
        t |= XDIGIT
    if upper(c) != c or c in (0xDF, 0xAA, 0xBA, 0x138, 0x149):
        t |= LOWER | ALPHA
    elif lower(c) != c:
        t |= UPPER | ALPHA
    return t if t & (CNTRL | SPACE | DIGIT | ALPHA) else t | PUNCT


def classes(out):
    of = [(upper(c) - c, lower(c) - c, ctype(c)) for c in range(CLASS_END)]
    known = sorted(set(of) | {(0, 0, SPACE), (0, 0, PUNCT)})
    assert len(known) <= 256
    out.append('#define CP_CLASS_END 0x%04X' % CLASS_END)
    out.append('#define CP_CLASS_SPACE %d' % known.index((0, 0, SPACE)))
    out.append('#define CP_CLASS_OTHER %d' % known.index((0, 0, PUNCT)))
    out.append('static const struct cp_class { short upper, lower; unsigned short type; } cp_classes[%d] = {' % len(known))
    out += ['    { %d, %d, 0x%X },' % k for k in known]
    out.append('};')
    out.append('static const unsigned char cp_class[CP_CLASS_END] = {')
    for i in range(0, CLASS_END, 32):
        out.append('    ' + ' '.join('%d,' % known.index(k) for k in of[i:i + 32]))
    out.append('};')


def main():
    out = ['/* Generated by tools/mkcp.py: do not edit. */',
           '#define CP_GLYPH_7F 0x%04X' % GLYPH_7F,
           'static const unsigned short cp_glyphs[32] = {%s};' % ', '.join('0x%04X' % g for g in GLYPHS)]
    for cp in ANSI + OEM:
        hi = table(cp)
        out.append('static const unsigned short cp_hi_%d[128] = {' % cp)
        for i in range(0, 128, 8):
            out.append('    ' + ', '.join('0x%04X' % u for u in hi[i:i + 8]) + ',')
        out.append('};')
        rev = sorted((u, 0x80 + i) for i, u in enumerate(hi))
        out.append('static const unsigned int cp_rev_%d[128] = {  /* unicode << 8 | byte */' % cp)
        for i in range(0, 128, 8):
            out.append('    ' + ', '.join('0x%06X' % (u << 8 | b) for u, b in rev[i:i + 8]) + ',')
        out.append('};')
    maps = {cp: to_byte(cp, table(cp)) for cp in ANSI + OEM}
    end = (max(max(m) for m in maps.values()) // BLOCK + 1) * BLOCK
    blocks = []
    for cp, m in maps.items():
        index = []
        for first in range(0, end, BLOCK):
            b = [m.get(u, 0) for u in range(first, first + BLOCK)]
            if b not in blocks:
                blocks.append(b)
            index.append(blocks.index(b))
        out.append('static const unsigned char cp_to_%d[%d] = {%s};' % (cp, len(index), ', '.join(map(str, index))))
    assert len(blocks) <= 256
    out.append('#define CP_TO_END 0x%04X' % end)
    out.append('static const unsigned char cp_to[%d][%d] = {' % (len(blocks), BLOCK))
    out += ['    {%s},' % ', '.join(map(str, b)) for b in blocks]
    out.append('};')
    classes(out)
    out.append('#define CP_TABLES(X) %s' % ' '.join('X(%d, %d)' % (cp, cp in OEM) for cp in ANSI + OEM))
    open(sys.argv[1], 'w').write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
