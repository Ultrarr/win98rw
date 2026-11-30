#!/usr/bin/env python3
"""Cuts a Unicode BDF font down to the characters of our code pages
(tools/mkcp.py: the ANSI and OEM code pages, the OEM glyphs of the control
bytes). Used once to make fonts/*.bdf from the Terminus Font sources;
missing characters are listed.

usage: bdfsubset.py in.bdf out.bdf
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mkcp  # noqa: E402


def wanted():
    u = set(range(0x20, 0x7F)) | set(mkcp.GLYPHS[1:]) | {mkcp.GLYPH_7F, 0xFFFD}
    for cp in mkcp.ANSI + mkcp.OEM:
        u |= set(c for c in mkcp.table(cp) if c >= 0xA0)
    return u


def main():
    src, dst = sys.argv[1:3]
    lines = open(src, encoding='latin-1').read().split('\n')
    want = wanted()
    head, chars, cur = [], [], None
    for line in lines:
        if line.startswith('STARTCHAR'):
            cur = [line]
        elif cur is not None:
            cur.append(line)
            if line == 'ENDCHAR':
                enc = int(next(x for x in cur if x.startswith('ENCODING')).split()[1])
                if enc in want:
                    chars.append((enc, cur))
                cur = None
        elif line.startswith('CHARS '):
            pass
        elif line.startswith('ENDFONT') or not line and not head:
            pass
        else:
            head.append(line)
    have = {e for e, _ in chars}
    for u in sorted(want - have):
        print('missing U+%04X %s' % (u, chr(u)), file=sys.stderr)
    while head and not head[-1]:
        head.pop()
    out = head + ['', 'CHARS %d' % len(chars)]
    for _, c in sorted(chars):
        out += c
    out.append('ENDFONT')
    open(dst, 'w', encoding='latin-1').write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
